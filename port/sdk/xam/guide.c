// port/sdk/xam (both hosts): the Guide (guide.h): its pages, who operates them, and how a request ends.
//
// The guide holds one request at a time. Its panes are the controllers': a sign-in request shows all four (each
// controller signs its own user in), any other request the pane of the controller that opened it. A pane is a stack of
// pages (the first is the request's; the menu leads to others), each a list of items with one selected, built from the
// state it shows (the profiles, the request) whenever it is drawn or acted on. Pages:
//   menu           Resume Game, Profile, Achievements, Friends, Party, Messages, Recent Players, Help, Sign Out, Quit
//   sign-in        each profile (one signed in on another controller cannot be chosen), Sign in to Halo 3 Online (when a Live
//                  server is configured and this slot is offline), Create Profile, Sign in as Guest (when XShowSigninUI
//                  or XEnableGuestSignin requests guest sign-in and a profile is signed in to sponsor one), Sign Out
//   create         a gamertag, submitted to Live first when configured, or explicitly created offline
//   message box    the title's text and buttons
//   devices        the storage devices to choose from
//   blades         achievements (the title's, earned or not, with gamerscore), friends (Add Friend, then Live's
//                  friend requests, friends and requests sent), party, recent players, messages and game invitations
//   messages       private letters, replies and the controller keyboard
//   invite         a game invite received: Accept (the invite accepted), Decline
//   friend         a Live friend: Invite to Game, Remove Friend (chosen twice); a friend request received: Accept,
//                  Decline; one sent: Cancel Request
//   add friend     a text field for a gamertag, and Send Friend Request
// Everything is under one lock, taken briefly by the controllers' polls (the game's thread) and the window's keys (its
// own). A sign-in change is posted (XN_SYS_SIGNINCHANGED) as it is made, under the lock, so it always precedes the
// XN_SYS_UI (0) of the request it is part of. What must not run under it is collected while it is held and done once it
// is released, in this order: creating a profile (a file written), loading achievements (files read),
// the clipboard (the host may wait for another program), Live's friends list,
// friend requests and invites (HTTP), checking an invite before accepting it and writing halo3.ini (a file flushed to the device), each
// putting its result in place if the opening of the guide that asked is still the one open; posting XN_SYS_UI (0) and
// calling the request's completion when it ended; accepting an invite (XN_LIVE_INVITE_ACCEPTED, so after the guide's
// XN_SYS_UI (0)); the trace; waking the window. Those that wait on the network, the clipboard or the disk (halo3.ini)
// run on the guide's worker thread (see "the worker"), the rest on the thread that acted.
#ifdef _WIN32
__declspec(dllimport) char *__cdecl getenv(const char *name);
#else
char *getenv(const char *name);
#endif

#include "guide.h"
#include "clipboard.h"
#include "guide_host.h"
#include "guide_ingame.h"
#include "xam_profile.h"
#include "xam_ui.h"
#include "../input/port_input.h"
#include "../online/invite.h"
#include "../online/keyboard_ui_host.h"
#include "../online/live.h"
#include "../online/blam_files.h"
#include "../online/lan_host.h"
#include "../online/live_social.h"
#include "guide_recent.h"
#include "../kernel/storage.h"
#include "../kernel/storage_host.h"
#include "../runtime/port_config.h"
#include "../runtime/port_runtime.h"
#include "../runtime/port_window.h"
#include "../xhv/xhv_voice.h"

#define GUIDE_ERROR_SUCCESS 0ul
#define GUIDE_ERROR_ACCESS_DENIED 5ul
#define GUIDE_ERROR_INVALID_PARAMETER 87ul

#define GUIDE_XSSUI_SHOWONLYONLINEENABLED 0x00000002ul
#define GUIDE_XSSUI_ENABLE_GUEST 0x00080000ul
#define GUIDE_XSSUI_CONVERTOFFLINETOGUEST 0x00400000ul

// XINPUT_GAMEPAD buttons the guide reads, and the triggers as two more (guide_controller)
#define GUIDE_PAD_UP 0x0001u
#define GUIDE_PAD_DOWN 0x0002u
#define GUIDE_PAD_LEFT 0x0004u
#define GUIDE_PAD_RIGHT 0x0008u
#define GUIDE_PAD_START 0x0010u
#define GUIDE_PAD_BACK 0x0020u
#define GUIDE_PAD_LEFT_THUMB 0x0040u
#define GUIDE_PAD_RIGHT_THUMB 0x0080u
#define GUIDE_PAD_LEFT_SHOULDER 0x0100u
#define GUIDE_PAD_RIGHT_SHOULDER 0x0200u
#define GUIDE_PAD_GUIDE 0x0400u
#define GUIDE_PAD_A 0x1000u
#define GUIDE_PAD_B 0x2000u
#define GUIDE_PAD_X 0x4000u
#define GUIDE_PAD_Y 0x8000u
#define GUIDE_PAD_LEFT_TRIGGER 0x10000u
#define GUIDE_PAD_RIGHT_TRIGGER 0x20000u
#define GUIDE_PAD_DPAD (GUIDE_PAD_UP | GUIDE_PAD_DOWN | GUIDE_PAD_LEFT | GUIDE_PAD_RIGHT)
#define GUIDE_BUTTONS_UNKNOWN 0xffffffffu // a pane's controller not polled since the guide opened
// The left stick as Halo 3's UI reads it: past XInput's dead zone, rescaled to the full range (udpate_game_stick,
// input_xinput.cpp), and a direction once an axis is 15000 or more (event_manager_update, event_manager_tab).
#define GUIDE_STICK_DEAD_ZONE 7849
#define GUIDE_STICK_THRESHOLD 15000

#define GUIDE_STACK 6
#define GUIDE_PAGE_STEP 8 // Page Up / Page Down when the rows shown are not known (no in-game layout yet)

typedef struct {
    int id;
    unsigned long arg;
    unsigned int image_id;
    char text[GUIDE_LABEL], detail[GUIDE_LABEL];
    int enabled, checked;
    const char *why; // a disabled item: why it cannot be chosen
    char about[GUIDE_LABEL * 2]; // an enabled item: what choosing it does (the hint), "" for nothing to add
} guide_item;

typedef struct {
    int page, arg, selected; // arg is the blade or category index
} guide_level;

// Hold-to-repeat, as Halo 3's menus (event_manager_tab, user_interface_controller.cpp; see guide.h): one per controller
// and one for the window's arrow keys.
typedef struct {
    long previous_x, previous_y; // the direction last given (g_event_manager_previous_stick)
    int active;                  // a direction was given at the last step (g_event_manager_tab_active)
    int timed;                   // an event was given since the direction was last let go: `last` and `start` hold
    unsigned long last;          // when the last event was given (when it was due: see repeat_step)
    unsigned long start;         // when the first was (the repeat's start: g_event_manager_repeat_start_times)
    int stepped;                 // a step was made: `step` is when
    unsigned long step;
} guide_repeat;

// A D-pad (a controller's, or the window's arrow keys): what is down, since when (GetTickCount), and which went down
// at the step being made (a press acts at once, as on the poll its button goes down).
enum { k_dpad_up, k_dpad_down, k_dpad_left, k_dpad_right, k_dpad_count };
typedef struct {
    unsigned char down[k_dpad_count], fresh[k_dpad_count];
    unsigned long since[k_dpad_count];
} guide_dpad;

typedef struct {
    int active;
    guide_level stack[GUIDE_STACK];
    int depth;
    int osk_key, osk_shift;                    // highlighted cell and letter case on the controller keyboard
    int osk_menu_focus;                        // the mouse or list navigation selected the action below the field
    int awaiting_live;                         // this page requested an existing profile connection
    char field[GUIDE_FIELD];                   // the profile name, Live gamertag or message
    char notice[GUIDE_LABEL * 2];             // the last action's outcome
    port_invite invite;                        // the invite page's invite
    live_letter letter;
    unsigned long long social_owner;
    char social_party[25];
    port_live_friend friend_;                  // the friend page's friend
    int confirm;                               // Remove Friend was chosen once on this page: again removes them
    unsigned long buttons;                    // the controller's buttons at its last poll (GUIDE_BUTTONS_UNKNOWN),
                                               // the triggers as GUIDE_PAD_LEFT_TRIGGER / GUIDE_PAD_RIGHT_TRIGGER
    unsigned char trigger_threshold[2];        // each trigger's (input_xinput_update_trigger)
    guide_dpad dpad;                           // the controller's D-pad
    unsigned long stale;                       // D-pad directions held since before the first poll (ignored)
    guide_repeat repeat;                       // ... and its left stick and D-pad's repeat
    int signin_user;                           // player slot (0..3) being edited by GUIDE_PAGE_SIGNIN/CREATE/LIVE_CONNECT, -1 own
} guide_pane;

static const char *const k_review_choices[] = {
    "Prefer This Player", "Avoid: Bad Attitude", "Avoid: Offensive Name", "Avoid: Cheating", "Avoid: Quitting Early",
};
#define GUIDE_REVIEW_CHOICES (sizeof(k_review_choices) / sizeof(k_review_choices[0]))

// Live's friends list (g_guide.friends_state). k_friends_rereading: read, and being read again (the list read before
// shows meanwhile).
enum { k_friends_none, k_friends_reading, k_friends_read, k_friends_unsupported, k_friends_failed, k_friends_rereading };

static const char *const k_blade_titles[GUIDE_BLADE_COUNT] = {
    "Achievements", "Friends", "Recent Players", "Messages", "Compose Message", "Invite to Game", "Friend Request",
    "Gamer Card", "Player Review", "Party", "Invite to Party",
};
// ... as LB / RB's tabs name them: the five social tabs fit a single card
static const char *const k_blade_tabs[GUIDE_BLADE_COUNT] = {
    "Achievements", "Friends", "Players", "Messages", "Compose Message", "Invite to Game", "Friend Request",
    "Gamer Card", "Player Review", "Party", "Invite to Party",
};

static struct {
    volatile char busy;
    int interactive; // -1 undecided
    int trace;       // -1 undecided
    int open;        // read without the lock by guide_showing
    unsigned int session, revision;
    unsigned int page_serial; // changes when a pane's page does (guide_page_serial)
    struct { int active, depth, page, blade; } pages[GUIDE_PANES]; // the pages page_serial was counted for
    guide_request request;
    guide_pane panes[GUIDE_PANES];
    int focus;               // the pane the window's keys drive
    int windowed;            // a window (its own, or the game's: in-game) shows this session: keys can operate a pane
                             // whose controller is gone
    unsigned long signins;   // users signed in through this request (at most request.panes)
    int working;             // a job of this session runs outside the lock: input waits
    int guest_enabled;       // XEnableGuestSignin
    guide_achievement achievements[GUIDE_ITEMS];
    unsigned long achievement_count;
    int achievements_user;              // whose achievements those are; -1 none
    unsigned long achievements_serial;  // ... as signed in then (port_profile_user_serial)
    // Live's friends list, read each time a page that lists it shows (the Friends and Invite to Game pages) and
    // after each change made to it here
    port_live_friend friends[GUIDE_ITEMS];
    unsigned long friend_count;
    int friends_state;                  // k_friends_*
    // the window's arrow keys: the focused pane's D-pad (guide_key_action), and their repeat
    guide_dpad keys;
    guide_repeat key_repeat;
    // XShowKeyboardUI (GUIDE_KIND_KEYBOARD) options
    unsigned int keyboard_max_length;
    int keyboard_password;
    int keyboard_highlight;
} g_guide = { .interactive = -1, .trace = -1, .achievements_user = -1 };

// The items of the page being drawn or acted on (build_items), under the lock: valid until the next build_items. A
// list is too large for the stacks of the game's threads, which poll the controllers.
static guide_item g_items[GUIDE_ITEMS];
// The inbox as the Messages page's items were last built from it (build_items), under the lock: what an item's
// index names when it is chosen (choose builds the items first), so a poll that adds an invite in between cannot
// make it open another.
static port_invite g_inbox[PORT_INVITE_INBOX];
static unsigned long g_inbox_count;
static int g_keyboard_has_field;
static int focus_has_field(void);

static void guide_lock(void)
{
    while (__atomic_test_and_set(&g_guide.busy, __ATOMIC_ACQUIRE))
        port_spin_wait_hint();
}
static void guide_unlock(void) { __atomic_clear(&g_guide.busy, __ATOMIC_RELEASE); }

// What to do once the lock is released (see the top of the file).
typedef struct {
    int create_pane;        // >= 0: create the profile named create_name for create_user
    unsigned long create_user;
    int create_online;
    char create_name[PORT_PROFILE_GAMERTAG_MAX + 1];
    int connect_live_pane;  // >= 0: start async Live connect for connect_live_user
    unsigned long connect_live_user;
    char connect_live_name[PORT_PROFILE_GAMERTAG_MAX + 1];
    char connect_live_profile[PORT_PROFILE_GAMERTAG_MAX + 1];
    unsigned int connect_live_generation;
    int load_achievements;  // >= 0: load that user's achievements
    int paste_pane;         // >= 0: the clipboard into that pane's field
    int load_friends;       // Live's friends list
    unsigned blam_page_number, blam_category, blam_generation;
    char blam_url[96], blam_search[64];
    int blam_download;
    int invite_pane;        // >= 0: invite that pane's friend (Live)
    int friend_pane;        // >= 0: friend_action (port_live_friend_action) for that pane, on the player friend_xuid
    int friend_action;      // names, or friend_name when it is 0 (the add friend page's gamertag)
    unsigned long long friend_xuid;
    char friend_name[PORT_PROFILE_GAMERTAG_MAX + 1];
    int accept_pane;       // >= 0: check `accept` for that pane's user, then accept it once the guide has closed
    port_invite accept;
    char decline_id[PORT_INVITE_ID]; // a Live invite declined ("" none)
    unsigned long session;  // the session that asked for any of the above
    int ended, result;
    unsigned long value;
    guide_request finished; // the request that ended
    int accepted;           // the request ended to accept `accept` for `accept_user`: done after XN_SYS_UI (0)
    unsigned long accept_user;
    int changed;            // something shown changed: trace, wake the window
    const char *social_action;
    unsigned long long social_owner, social_target;
    char social_id[25], social_text[161];
} guide_effects;

static void effects_init(guide_effects *fx)
{
    __builtin_memset(fx, 0, sizeof(*fx));
    fx->create_pane = -1;
    fx->connect_live_pane = -1;
    fx->load_achievements = -1;
    fx->paste_pane = fx->invite_pane = fx->friend_pane = fx->accept_pane = -1;
}

// A sign-in change made under the lock: XN_SYS_SIGNINCHANGED is posted at once, still under it (the listeners' lock
// is taken inside the guide's, never the other way), so it reaches the listeners before the XN_SYS_UI (0) of a request
// that the next holder of the lock ends.
static void signin_changed(unsigned long bits) { port_xam_signin_changed(bits); }

// Whether the achievements loaded are user `user`'s as signed in now.
static int achievements_current(long user)
{
    return user >= 0 && g_guide.achievements_user == user &&
           g_guide.achievements_serial == port_profile_user_serial((unsigned long)user);
}

// ---- text ----

#include "../runtime/menu_text.h"

static struct {
    unsigned generation;
    int loading, failed;
    blam_page results;
    // Only one download at a time. It owns a snapshot independent of list navigation.
    blam_file file;
    unsigned user, serial;
    int busy, ready, browser_failed;
    blam_payload payload;
    const char *status;
} blam; // protected by the guide lock

static void append_hex(char *to, unsigned long capacity, unsigned long long value)
{
    char text[19] = "0x";
    for (int i = 0; i < 16; i++)
        text[2 + i] = "0123456789ABCDEF"[(value >> (60 - 4 * i)) & 15];
    text[18] = 0;
    append(to, capacity, text);
}

// "12.3 GB" (no 64-bit division: the port's runtime has no helper for it)
static void append_size(char *to, unsigned long capacity, unsigned long long bytes)
{
    const unsigned long megabytes = (unsigned long)(bytes >> 20);
    const unsigned long tenths = megabytes / 1024 * 10 + (megabytes % 1024 * 10 + 512) / 1024; // to the nearest
    append_number(to, capacity, tenths / 10);
    append(to, capacity, ".");
    append_number(to, capacity, tenths % 10);
    append(to, capacity, " GB");
}

// ---- settings ----

int guide_interactive(void)
{
    int interactive = __atomic_load_n(&g_guide.interactive, __ATOMIC_ACQUIRE);
    if (interactive < 0) {
        const char *setting = getenv("HALO3_GUIDE");
        if (setting != 0 && (setting[0] == 'i' || setting[0] == '1'))
            interactive = 1;
        else if (setting != 0 && (setting[0] == 'a' || setting[0] == '0'))
            interactive = 0;
        else
            interactive = port_window_native_window() != 0;
        __atomic_store_n(&g_guide.interactive, interactive, __ATOMIC_RELEASE);
    }
    return interactive;
}

static int trace_on(void)
{
    int trace = __atomic_load_n(&g_guide.trace, __ATOMIC_ACQUIRE);
    if (trace < 0) {
        const char *setting = getenv("HALO3_GUIDE_TRACE");
        trace = setting != 0 && setting[0] == '1';
        __atomic_store_n(&g_guide.trace, trace, __ATOMIC_RELEASE);
    }
    return trace;
}

PORT_MS_ABI void guide_enable_guest_signin(int enable)
{
    guide_lock();
    g_guide.guest_enabled = enable != 0;
    guide_unlock();
}

// ---- Halo 3's menu sounds and timing (guide.h) ----
//
// The sounds wait in a queue under a lock of their own, the innermost (taken under the guide's, never the other way),
// until the game's UI update plays them on its thread (port/probe/extra/guide_menu.cpp: user_interface_play_sound).

extern PORT_MS_ABI unsigned long GetTickCount(void);

static struct {
    volatile char busy;
    struct { int sound; unsigned long at; } queue[GUIDE_SOUNDS];
    unsigned head, count;
} g_sounds;

static struct { unsigned long hold_delay, repeat_delay, repeat_interval; } g_timing = {
    GUIDE_HOLD_DELAY_DEFAULT, GUIDE_REPEAT_DELAY_DEFAULT, GUIDE_REPEAT_INTERVAL_DEFAULT,
};

static void sounds_lock(void)
{
    while (__atomic_test_and_set(&g_sounds.busy, __ATOMIC_ACQUIRE))
        port_spin_wait_hint();
}
static void sounds_unlock(void) { __atomic_clear(&g_sounds.busy, __ATOMIC_RELEASE); }

static const char *sound_name(int sound)
{
    switch (sound) {
    case GUIDE_SOUND_ERROR: return "error";
    case GUIDE_SOUND_VERTICAL_NAVIGATION: return "vertical_navigation";
    case GUIDE_SOUND_HORIZONTAL_NAVIGATION: return "horizontal_navigation";
    case GUIDE_SOUND_A_BUTTON: return "a_button";
    case GUIDE_SOUND_B_BUTTON: return "b_button";
    case GUIDE_SOUND_START_BUTTON: return "start_button";
    case GUIDE_SOUND_LEFT_BUMPER: return "left_bumper";
    case GUIDE_SOUND_RIGHT_BUMPER: return "right_bumper";
    case GUIDE_SOUND_LEFT_TRIGGER: return "left_trigger";
    case GUIDE_SOUND_RIGHT_TRIGGER: return "right_trigger";
    case GUIDE_SOUND_RANK_UP: return "rank_up";
    case GUIDE_SOUND_PARTY_UP: return "party_up";
    default: return "?";
    }
}

void guide_sound_post(int sound)
{
    if (sound < 0)
        return;
    const unsigned long now = GetTickCount();
    sounds_lock();
    const int queued = g_sounds.count < GUIDE_SOUNDS;
    if (queued) {
        const unsigned slot = (g_sounds.head + g_sounds.count++) % GUIDE_SOUNDS;
        g_sounds.queue[slot].sound = sound;
        g_sounds.queue[slot].at = now;
    }
    sounds_unlock();
    if (trace_on()) { // with the tick it was made at, for the cadence
        char line[96];
        copy(line, sizeof(line), queued ? "guide: sound " : "guide: sound dropped (queue full): ");
        append(line, sizeof(line), sound_name(sound));
        append(line, sizeof(line), " at ");
        append_number(line, sizeof(line), now);
        append(line, sizeof(line), "\n");
        port_write_error(line);
    }
}

PORT_MS_ABI int guide_sound_take(unsigned int now)
{
    int sound = -1, stale = 0;
    sounds_lock();
    while (g_sounds.count > 0 && sound < 0) {
        const unsigned slot = g_sounds.head;
        g_sounds.head = (g_sounds.head + 1) % GUIDE_SOUNDS;
        g_sounds.count--;
        // (tick differences are unsigned: right across the counter's wrap)
        if (now - g_sounds.queue[slot].at <= GUIDE_SOUND_STALE_MILLISECONDS)
            sound = g_sounds.queue[slot].sound;
        else
            stale++;
    }
    sounds_unlock();
    if (trace_on() && (sound >= 0 || stale != 0)) {
        if (stale != 0) {
            char line[64];
            copy(line, sizeof(line), "guide: stale sounds dropped: ");
            append_number(line, sizeof(line), (unsigned long)stale);
            append(line, sizeof(line), "\n");
            port_write_error(line);
        }
        if (sound >= 0) {
            port_write_error("guide: sound played: ");
            port_write_error(sound_name(sound));
            port_write_error("\n");
        }
    }
    return sound;
}

PORT_MS_ABI void guide_menu_timing(unsigned int hold_delay, unsigned int repeat_delay, unsigned int repeat_interval)
{
    if (hold_delay == 0 || repeat_interval == 0)
        return; // not a menu's timing: kept as it was
    __atomic_store_n(&g_timing.hold_delay, hold_delay, __ATOMIC_RELAXED);
    __atomic_store_n(&g_timing.repeat_delay, repeat_delay, __ATOMIC_RELAXED);
    __atomic_store_n(&g_timing.repeat_interval, repeat_interval, __ATOMIC_RELAXED);
    if (trace_on()) {
        char line[128];
        copy(line, sizeof(line), "guide: menu timing: hold_delay ");
        append_number(line, sizeof(line), hold_delay);
        append(line, sizeof(line), " ms, repeat_delay ");
        append_number(line, sizeof(line), repeat_delay);
        append(line, sizeof(line), " ms, repeat_interval ");
        append_number(line, sizeof(line), repeat_interval);
        append(line, sizeof(line), " ms\n");
        port_write_error(line);
    }
}

// ---- hold-to-repeat (guide.h): Halo 3's event_manager_update and event_manager_tab (user_interface_controller.cpp) ----

static long magnitude(long value) { return value < 0 ? -value : value; }

// When the key after one given at `last` is due, in milliseconds after the repeat's start (`last` too): the first time
// event_manager_tab's test holds, `now - last >= (now - start >= repeat_delay ? repeat_interval : hold_delay)`. Before
// repeat_delay a key comes every hold_delay; from then (from repeat_delay itself at the earliest) every
// repeat_interval.
static unsigned long repeat_due(unsigned long last, unsigned long hold_delay, unsigned long repeat_delay,
    unsigned long repeat_interval)
{
    const unsigned long by_interval = last + repeat_interval > repeat_delay ? last + repeat_interval : repeat_delay;
    return last + hold_delay < repeat_delay && last + hold_delay < by_interval ? last + hold_delay : by_interval;
}

// One step of event_manager_tab for direction (x, y) (each axis 0 or at least GUIDE_STICK_THRESHOLD) at `now`: the key
// it gives (GUIDE_KEY_UP / DOWN / LEFT / RIGHT), -1 none. An axis gives a key when it is the only one moved and was not
// moved at the step before (a new direction: `fresh_at` is when it began), or once the next key is due (repeat_due).
// The game counts from the frame that gave the last key; here from when that key was due, so the keys come at the same
// times however often the steps come (only later, by less than a step; a step more than a period late counts from
// itself, so a stall gives one key, not a burst).
static int repeat_step(guide_repeat *repeat, long x, long y, unsigned long now, unsigned long fresh_at)
{
    const unsigned long hold_delay = __atomic_load_n(&g_timing.hold_delay, __ATOMIC_RELAXED);
    const unsigned long repeat_delay = __atomic_load_n(&g_timing.repeat_delay, __ATOMIC_RELAXED);
    const unsigned long repeat_interval = __atomic_load_n(&g_timing.repeat_interval, __ATOMIC_RELAXED);
    const int moved_x = magnitude(x) >= GUIDE_STICK_THRESHOLD, moved_y = magnitude(y) >= GUIDE_STICK_THRESHOLD;
    const int previous_x = magnitude(repeat->previous_x) > GUIDE_STICK_THRESHOLD;
    const int previous_y = magnitude(repeat->previous_y) > GUIDE_STICK_THRESHOLD;
    // (times as offsets from the repeat's start: unsigned differences, right across the tick counter's wrap)
    const unsigned long due = repeat->timed ? repeat_due(repeat->last - repeat->start, hold_delay, repeat_delay,
                                                         repeat_interval)
                                            : 0;
    const int held = repeat->timed && now - repeat->start >= due;
    const int tab_x = moved_x && (!previous_x || held) && !moved_y && !previous_y;
    const int tab_y = moved_y && (!previous_y || held) && !moved_x && !previous_x;
    int key = -1;
    if (x == 0 && y == 0) {
        repeat->timed = 0; // let go: the next direction starts afresh
    } else if (tab_x || tab_y) {
        key = tab_x ? (x > 0 ? GUIDE_KEY_RIGHT : GUIDE_KEY_LEFT) : (y > 0 ? GUIDE_KEY_UP : GUIDE_KEY_DOWN);
        unsigned long at = fresh_at;
        if (!(tab_x ? !previous_x : !previous_y)) { // a repeat: given at when it was due, unless a period late
            const unsigned long late = now - repeat->start - due;
            at = late < repeat_interval && late < hold_delay ? repeat->start + due : now;
        }
        repeat->last = at;
        if (!repeat->timed) {
            repeat->start = at;
            repeat->timed = 1;
        }
    }
    repeat->previous_x = x;
    repeat->previous_y = y;
    return key;
}

// One step of event_manager_update's directions at `now`: the left stick (`stick_x`, `stick_y` as the UI reads it:
// guide_stick_axis) when it is past GUIDE_STICK_THRESHOLD, else the D-pad: a direction that went down at this step,
// or has been down for hold_delay (user_interface_controller_test_button_hold), and only one. Returns the key it gives,
// -1 none.
static int direction_step(guide_repeat *repeat, guide_dpad *dpad, long stick_x, long stick_y, unsigned long now)
{
    static const long k_vectors[k_dpad_count][2] = { { 0, 32767 }, { 0, -32767 }, { -32767, 0 }, { 32767, 0 } };
    const unsigned long hold_delay = __atomic_load_n(&g_timing.hold_delay, __ATOMIC_RELAXED);
    long x = magnitude(stick_x) >= GUIDE_STICK_THRESHOLD ? stick_x : 0;
    long y = magnitude(stick_y) >= GUIDE_STICK_THRESHOLD ? stick_y : 0;
    unsigned long fresh_at = now;
    if (x == 0 && y == 0) {
        int count = 0;
        for (int d = 0; d < k_dpad_count; d++) {
            if (!dpad->down[d] || !(dpad->fresh[d] || now - dpad->since[d] >= hold_delay))
                continue;
            count++;
            x = k_vectors[d][0];
            y = k_vectors[d][1];
            // pressed now: then; held for hold_delay since the last step (the steps between gave nothing): then is
            // when it began again; held for longer (another direction counted too until now): now, as the game
            const unsigned long held_at = dpad->since[d] + hold_delay;
            fresh_at = dpad->fresh[d]                                           ? dpad->since[d]
                       : !repeat->stepped || now - held_at < now - repeat->step ? held_at
                                                                                : now;
        }
        if (count > 1)
            x = y = 0;
    }
    for (int d = 0; d < k_dpad_count; d++)
        dpad->fresh[d] = 0;
    repeat->stepped = 1;
    repeat->step = now;
    int key = -1;
    if (x != 0 || y != 0) {
        key = repeat_step(repeat, x, y, now, fresh_at);
        repeat->active = 1;
    } else if (repeat->active) {
        repeat_step(repeat, 0, 0, now, now);
        repeat->active = 0;
    }
    return key;
}

// A stick axis as Halo 3's UI reads it (input_xinput_scale_axis): 0 within the dead zone, the rest rescaled to the
// full range.
static long guide_stick_axis(short value)
{
    const double v = value, dead_zone = GUIDE_STICK_DEAD_ZONE;
    double result = 0.0;
    if (v > dead_zone)
        result = (v - dead_zone) * 32767.0 / (32767.0 - dead_zone);
    if (v < -dead_zone)
        result = (v + dead_zone) * -32768.0 / (dead_zone - 32768.0);
    return (long)(short)result;
}

// A trigger as a button (input_xinput_update_trigger): down past a threshold that follows it (32 under a pull, 64
// over a release), so a trigger that rests partly pulled still clicks.
static int trigger_down(unsigned char *threshold, unsigned char value)
{
    const int down = value > *threshold;
    if (down) {
        const unsigned char lower = value < 32 ? 0 : (unsigned char)(value - 32);
        if (lower > *threshold)
            *threshold = lower;
    } else {
        const unsigned char upper = value > 191 ? 255 : (unsigned char)(value + 64);
        if (upper < *threshold)
            *threshold = upper;
    }
    return down;
}

// The D-pad key of a direction, and the other way round.
static int dpad_of_key(int key)
{
    switch (key) {
    case GUIDE_KEY_UP: return k_dpad_up;
    case GUIDE_KEY_DOWN: return k_dpad_down;
    case GUIDE_KEY_LEFT: return k_dpad_left;
    case GUIDE_KEY_RIGHT: return k_dpad_right;
    default: return -1;
    }
}

// ---- what a user shows as ----

static int user_on_live(unsigned long user, const port_profile_user_info *info)
{
    return user < PORT_PROFILE_USERS && info->kind == PORT_SIGNIN_PROFILE &&
           port_live_profile_identity((unsigned int)user, info->name, 0, 0, 0);
}

static int signin_user_on_live(unsigned long user)
{
    port_profile_user_info info, sponsor;
    if (!port_profile_user(user, &info))
        return 0;
    return user_on_live(user, &info) ||
           (info.kind == PORT_SIGNIN_GUEST && port_profile_user(info.sponsor, &sponsor) &&
            user_on_live(info.sponsor, &sponsor));
}

static void user_name(unsigned long user, char name[GUIDE_LABEL])
{
    port_profile_user_info info;
    if (!port_profile_user(user, &info)) {
        copy(name, GUIDE_LABEL, "Not signed in");
        return;
    }
    if (info.kind == PORT_SIGNIN_PROFILE && port_live_profile_identity((unsigned int)user, info.name, 0, name, GUIDE_LABEL))
        return;
    if (info.kind == PORT_SIGNIN_GUEST) {
        port_profile_user_info sponsor;
        char sponsor_name[PORT_PROFILE_GAMERTAG_MAX + 1];
        if (port_profile_user(info.sponsor, &sponsor) && sponsor.kind == PORT_SIGNIN_PROFILE &&
            port_live_profile_identity((unsigned int)info.sponsor, sponsor.name, 0, sponsor_name, sizeof(sponsor_name))) {
            char guest[PORT_PROFILE_GAMERTAG_MAX + 1];
            port_profile_live_guest_name(&info, sponsor_name, guest);
            copy(name, GUIDE_LABEL, guest);
            return;
        }
    }
    copy(name, GUIDE_LABEL, info.name);
}

// ---- the pages' items (under the lock) ----

static guide_level *pane_level(guide_pane *pane) { return &pane->stack[pane->depth - 1]; }

static unsigned long pane_user(int pane_index)
{
    const guide_pane *pane = &g_guide.panes[pane_index];
    const int page = pane->depth > 0 ? pane->stack[pane->depth - 1].page : GUIDE_PAGE_MENU;
    if ((page == GUIDE_PAGE_SIGNIN || page == GUIDE_PAGE_CREATE || page == GUIDE_PAGE_LIVE_CONNECT) &&
        pane->signin_user >= 0 && pane->signin_user < GUIDE_PANES)
        return (unsigned long)pane->signin_user;
    return (unsigned long)pane_index;
}

// One character per key, in display order. The editing keys use the same characters as their keyboard equivalents.
enum { OSK_COLUMNS = 10, OSK_ROWS = 4 };
static const char *osk_grid(const guide_pane *pane)
{
    const int page = pane->stack[pane->depth - 1].page;
    if (page == GUIDE_PAGE_CREATE || page == GUIDE_PAGE_LIVE_CONNECT || page == GUIDE_PAGE_KEYBOARD ||
        page == GUIDE_PAGE_ADD_FRIEND || page == GUIDE_PAGE_WRITE)
        return pane->osk_shift ? "1234567890" "QWERTYUIOP" "ASDFGHJKL^" "ZXCVBNM \b\r"
                               : "1234567890" "qwertyuiop" "asdfghjkl^" "zxcvbnm \b\r";
    return 0;
}

const char *guide_osk_label(char key, int compact, char literal[2])
{
    switch (key) {
    case '^': return compact ? "Aa" : "Shift";
    case ' ': return compact ? "Sp" : "Space";
    case '\t': return compact ? "^V" : "Paste";
    case '\b': return compact ? "<-" : "Del";
    case '\r': return compact ? "OK" : "Done";
    default:
        literal[0] = key;
        literal[1] = 0;
        return literal;
    }
}

static int guests_offered(void)
{
    const guide_request *request = &g_guide.request;
    if (request->kind != GUIDE_KIND_SIGNIN)
        return 0;
    if ((request->flags & GUIDE_XSSUI_ENABLE_GUEST) != 0)
        return 1;
    if ((request->flags & GUIDE_XSSUI_CONVERTOFFLINETOGUEST) != 0)
        return 1;
    return g_guide.guest_enabled;
}

static int signin_online_only(void)
{
    return g_guide.request.kind == GUIDE_KIND_SIGNIN && (g_guide.request.flags & GUIDE_XSSUI_SHOWONLYONLINEENABLED);
}

// Online-only requests count Live users once their connections are active.
static int signin_room(void)
{
    return g_guide.request.kind != GUIDE_KIND_SIGNIN || signin_online_only() || g_guide.signins < g_guide.request.panes;
}

static const char *live_failure_notice(const port_live_auth_result *result);

static void add_live_signin(unsigned long user, const port_profile_user_info *info, guide_item *items, int *count)
{
    if (!port_live_enabled() || info->kind != PORT_SIGNIN_PROFILE || user_on_live(user, info))
        return;
    guide_item *item = &items[(*count)++];
    item->id = GUIDE_ITEM_CONNECT_LIVE;
    copy(item->text, GUIDE_LABEL, "Sign in to Halo 3 Online");
    item->enabled = !port_live_user_connecting((unsigned int)user);
    copy(item->detail, GUIDE_LABEL, item->enabled ? "Play online with this profile" : "Signing in...");
    item->why = "Signing in to Halo 3 Online...";
    port_live_auth_result last;
    if (item->enabled && port_live_user_auth_result(user, port_live_user_generation(user), &last) &&
        last.status != PORT_LIVE_AUTH_NONE && last.status != PORT_LIVE_AUTH_OK &&
        last.status != PORT_LIVE_AUTH_RENAMED_SUFFIX)
        copy(item->about, sizeof(item->about), live_failure_notice(&last));
    else
        copy(item->about, sizeof(item->about), "Sign in to Halo 3 Online with this profile.");
}

static void signin_items(unsigned long user, guide_item *items, int *count)
{
    const guide_request *request = &g_guide.request;
    const int online_only = signin_online_only();
    const int guest_only = request->kind == GUIDE_KIND_SIGNIN && (request->flags & GUIDE_XSSUI_CONVERTOFFLINETOGUEST);
    port_profile_user_info info;
    port_profile_user(user, &info);
    if (!guest_only)
        add_live_signin(user, &info, items, count);
    const unsigned long profiles = port_profile_count();
    for (unsigned long i = 0; i < profiles && *count < GUIDE_ITEMS - 4 && !guest_only; i++) {
        guide_item *item = &items[(*count)++];
        item->id = GUIDE_ITEM_PROFILE;
        item->arg = i;
        port_profile_get(i, item->text, 0);
        const long on = port_profile_signed_in_on(i);
        const int live = on >= 0 && port_live_profile_identity((unsigned int)on, item->text, 0, item->text, GUIDE_LABEL);
        item->checked = on == (long)user;
        item->enabled = 1;
        if (item->checked) {
            copy(item->detail, GUIDE_LABEL, live ? "Signed in (Live)" : "Signed in");
        } else if (on >= 0) {
            copy(item->detail, GUIDE_LABEL, "Controller ");
            append_number(item->detail, GUIDE_LABEL, (unsigned long)on + 1);
            if (live)
                append(item->detail, GUIDE_LABEL, " (Live)");
            item->enabled = 0;
            item->why = "That profile is signed in on another controller.";
        }
        if (item->enabled && online_only && !live && !port_live_enabled()) {
            item->enabled = 0;
            item->why = "A Live server is required to sign in here.";
        }
        if (item->enabled && !item->checked && !signin_room()) {
            item->enabled = 0;
            item->why = "No more players can sign in now.";
        }
    }
    if (!guest_only && (!online_only || port_live_enabled())) {
        guide_item *item = &items[(*count)++];
        item->id = GUIDE_ITEM_CREATE;
        copy(item->text, GUIDE_LABEL, "Create Profile");
        item->enabled = port_profile_count() < PORT_PROFILE_CATALOG_MAX;
        item->why = "There is no room for another profile.";
    }
    if (guests_offered()) {
        guide_item *item = &items[(*count)++];
        item->id = GUIDE_ITEM_GUEST;
        copy(item->text, GUIDE_LABEL, "Sign in as Guest");
        const long sponsor = port_profile_guest_sponsor(user);
        item->enabled = sponsor >= 0;
        if (sponsor >= 0) {
            char name[GUIDE_LABEL];
            user_name((unsigned long)sponsor, name);
            copy(item->detail, GUIDE_LABEL, "of ");
            append(item->detail, GUIDE_LABEL, name);
            copy(item->about, sizeof(item->about), "Plays as a guest of ");
            append(item->about, sizeof(item->about), name);
            append(item->about, sizeof(item->about), ". Nothing a guest does is saved.");
        } else {
            item->why = "A guest needs a profile signed in on another controller.";
        }
        if (item->enabled && online_only && !signin_user_on_live((unsigned long)sponsor)) {
            item->enabled = 0;
            item->why = "A Live guest needs a sponsor signed in to Halo 3 Online.";
        }
        if (item->enabled && info.kind == PORT_SIGNIN_GUEST && info.sponsor == (unsigned long)sponsor) {
            item->checked = 1;
            copy(item->detail, GUIDE_LABEL, "Signed in");
        } else if (item->enabled && !signin_room()) {
            item->enabled = 0;
            item->why = "No more players can sign in now.";
        }
    }
    if (info.kind != PORT_SIGNIN_NONE) {
        guide_item *item = &items[(*count)++];
        item->id = GUIDE_ITEM_SIGN_OUT;
        copy(item->text, GUIDE_LABEL, "Sign Out");
        item->enabled = 1;
    }
}

// Only names and online IDs. Use the stable local profile key for the file and
// the Guide's owner check, including when Live is still connecting at launch.
static struct {
    unsigned long long owner;
    unsigned count;
    port_live_friend player[32];
} g_recent;
static live_social_view g_social_view;

void guide_social_updated(void)
{
    guide_lock();
    const int open = g_guide.open;
    if (open)
        __atomic_store_n(&g_guide.revision, g_guide.revision + 1, __ATOMIC_RELEASE);
    guide_unlock();
    if (open)
        guide_host_wake();
}

typedef struct {
    unsigned long long owner;
    unsigned count;
    guide_contact players[32];
} recent_job;

static void recent_add(recent_job *list, const guide_contact *player)
{
    if (list->count == 32 || !player->xuid || !player->gamertag[0] || player->gamertag[31]) return;
    for (unsigned i = 0; i < list->count; ++i)
        if (list->players[i].xuid == player->xuid) return;
    list->players[list->count++] = *player;
}

// The Live worker serializes updates. No storage access under the Guide lock
// or on the UI tick. A roster seen again after a match moves to the front.
static PORT_MS_ABI void recent_merge(const void *data)
{
    const recent_job *job = (const recent_job *)data;
    char path[] = "profiles/0000000000000000/recent-v1.bin";
    for (unsigned i = 0; i < 16; ++i)
        path[9 + i] = "0123456789ABCDEF"[(job->owner >> (60 - i * 4)) & 15];
    guide_contact prior[32] = {0};
    unsigned size = 0;
    const unsigned error = port_storage_data_read(path, prior, sizeof(prior), &size);
    recent_job merged = {0};
    for (unsigned i = 0; i < job->count; ++i)
        recent_add(&merged, &job->players[i]);
    if (!error && size <= sizeof(prior) && !(size % sizeof(*prior)))
        for (unsigned i = 0; i < size / sizeof(*prior); ++i)
            recent_add(&merged, &prior[i]);
    unsigned bytes = merged.count * sizeof(*prior);
    if (job->count && (error == 2 || (!error && (bytes != size || __builtin_memcmp(merged.players, prior, bytes)))))
        port_storage_data_write(path, merged.players, bytes);
    guide_lock();
    g_recent.owner = job->owner;
    g_recent.count = merged.count;
    for (unsigned i = 0; i < merged.count; ++i) {
        g_recent.player[i].xuid = merged.players[i].xuid;
        copy(g_recent.player[i].gamertag, sizeof(g_recent.player[i].gamertag), merged.players[i].gamertag);
    }
    guide_unlock();
    guide_social_updated();
}

PORT_MS_ABI void guide_recent_update(const guide_contact *players, unsigned count)
{
    static recent_job last; // game UI thread
    port_profile_user_info info;
    if (!port_profile_user(0, &info) || info.kind != PORT_SIGNIN_PROFILE) {
        last.owner = 0;
        return;
    }
    recent_job job = {0};
    job.owner = info.xuid;
    for (unsigned i = 0; i < count && i < 32; ++i)
        if (!port_profile_user_owns_xuid(0, players[i].xuid))
            recent_add(&job, &players[i]);
    if (job.owner == last.owner && job.count == last.count &&
        !__builtin_memcmp(job.players, last.players, job.count * sizeof(*players))) return;
    const int refresh = job.owner != last.owner || job.count;
    last = job;
    if (refresh) port_live_post(recent_merge, &job, sizeof(job));
}

static unsigned recent_count(int pane_index)
{
    port_profile_user_info info;
    return !pane_index && port_profile_user(0, &info) && info.kind == PORT_SIGNIN_PROFILE &&
           info.xuid == g_recent.owner ? g_recent.count : 0;
}

static void social_item(guide_item *items, int *count, int id, unsigned arg, const char *label, const char *detail)
{
    if (*count >= GUIDE_ITEMS)
        return;
    guide_item *item = &items[(*count)++];
    item->id = id;
    item->arg = arg;
    item->enabled = 1;
    copy(item->text, GUIDE_LABEL, label);
    copy(item->detail, GUIDE_LABEL, detail);
}

static const live_letter *party_member(unsigned long long xuid)
{
    for (unsigned i = 0; i < g_social_view.members; ++i)
        if (g_social_view.member[i].xuid == xuid)
            return &g_social_view.member[i];
    return 0;
}

static void party_items(guide_item *items, int *count)
{
    const live_social_view *v = &g_social_view;
    if (!v->owner)
        return;
    if (v->local) {
        if (v->supported)
            social_item(items, count, GUIDE_ITEM_PARTY_CREATE, 0, "Connect Party to Live", "");
        social_item(items, count, GUIDE_ITEM_PARTY_CHANNEL, 0,
                    v->channel ? "Switch to Game Chat" : "Switch to Party Chat", "");
        social_item(items, count, GUIDE_ITEM_MEMBER, 0, v->member[0].gamertag, "Party Leader");
        social_item(items, count, GUIDE_ITEM_PARTY_LEAVE, 0, "Leave Party", "");
        return;
    }
    if (v->channel == XHV_GAME_LISTEN_ONLY)
        social_item(items, count, GUIDE_ITEM_PARTY_CHANNEL, 0, "Resume Game Mic", "");
    if (!v->members) {
        social_item(items, count, GUIDE_ITEM_PARTY_CREATE, 0, "Start a Party", v->supported ? "" : "Local");
        for (unsigned i = 0; i < v->offers; i++)
            social_item(items, count, GUIDE_ITEM_OFFER, i, v->offer[i].gamertag, "Party Invite");
        return;
    }
    if (v->connected) {
        if (v->members < 8)
            social_item(items, count, GUIDE_ITEM_BLADE, GUIDE_BLADE_PARTY_PICK, "Invite Friends", "");
        social_item(items, count, GUIDE_ITEM_PARTY_CHANNEL, 0,
                    v->channel ? "Switch to Game Chat" : "Switch to Party Chat", "");
        if (v->channel)
            social_item(items, count, GUIDE_ITEM_PARTY_MIC, 0,
                        v->channel == XHV_PARTY_MUTED ? "Unmute Party Mic" : "Mute Party Mic", "");
    }
    for (unsigned i = 0; i < v->members; i++) {
        const live_letter *m = &v->member[i];
        social_item(items, count, GUIDE_ITEM_MEMBER, i, m->gamertag,
                    m->muted               ? "Muted"
                    : m->xuid == v->leader ? "Party Leader"
                    : m->xuid == v->owner  ? "You"
                                           : "Member");
    }
    social_item(items, count, GUIDE_ITEM_PARTY_LEAVE, 0, "Leave Party", "");
}

// What a player of the friends list is doing, or what waits between them and this user.
static const char *friend_status(const port_live_friend *f)
{
    return f->kind == PORT_LIVE_FRIEND_REQUEST ? "Friend Request"
           : f->kind == PORT_LIVE_FRIEND_SENT  ? "Request Sent"
           : f->online == PORT_LIVE_IN_MATCH   ? "In a Match"
           : f->online                         ? "Online"
                                               : "Offline";
}

// How many of the friends list are friend requests waiting for this user's answer.
static unsigned long friend_requests_waiting(void)
{
    unsigned long waiting = 0;
    for (unsigned long i = 0; i < g_guide.friend_count; i++)
        waiting += g_guide.friends[i].kind == PORT_LIVE_FRIEND_REQUEST;
    return waiting;
}

// Whether there is a friends list to show (read, or read and being read again).
static int friends_shown(void)
{
    return g_guide.friends_state == k_friends_read || g_guide.friends_state == k_friends_rereading;
}

// The friends list is to be read (again): the one read before, if any, shows until it has been.
static void friends_reload(guide_effects *fx)
{
    g_guide.friends_state = friends_shown() ? k_friends_rereading : k_friends_reading;
    fx->load_friends = 1;
    fx->session = g_guide.session;
}

// The friends list (Live) as items. The Friends page: Add Friend, then the friend requests to answer, the friends and
// the requests sent. Pickers show only accepted friends.
static void friend_items(int blade, guide_item *items, int *count)
{
    if (!friends_shown())
        return;
    if (blade == GUIDE_BLADE_FRIENDS) {
        guide_item *item = &items[(*count)++];
        item->id = GUIDE_ITEM_ADD_FRIEND;
        copy(item->text, GUIDE_LABEL, "Add Friend");
        item->enabled = 1;
        copy(item->about, sizeof(item->about), "Sends a friend request to a gamertag you type.");
    }
    for (unsigned long i = 0; i < g_guide.friend_count && *count < GUIDE_ITEMS; i++) {
        if (blade != GUIDE_BLADE_FRIENDS && g_guide.friends[i].kind != PORT_LIVE_FRIEND)
            continue;
        if (blade == GUIDE_BLADE_PARTY_PICK && party_member(g_guide.friends[i].xuid))
            continue;
        guide_item *item = &items[(*count)++];
        item->id = GUIDE_ITEM_FRIEND;
        item->arg = i;
        copy(item->text, GUIDE_LABEL, g_guide.friends[i].gamertag);
        copy(item->detail, GUIDE_LABEL, friend_status(&g_guide.friends[i]));
        item->enabled = 1;
        if (g_guide.friends[i].kind == PORT_LIVE_FRIEND_REQUEST)
            copy(item->about, sizeof(item->about), "Wants to be your friend: open to accept or decline.");
    }
}

static long local_user_of(unsigned long long xuid);
static unsigned long achievements_earned(unsigned long *gamerscore, unsigned long *total);

static const struct {
    const char *title, *text;
} k_help_topics[] = {
    { "Controller & Exit", "Press the Guide button to open this menu. If your system uses that button, enable "
      "Guide Shortcut in Settings > Controls, then hold Back and press Start. Choose Quit to Desktop to leave the game." },
    { "Getting Started", "Choose Profile to sign in. Matchmaking finds a game for you. For a practice match, "
      "host a Custom Game and pick a map and game type. Open the Start menu to change settings." },
    { "How Bots Work", "Bots run on the host's PC. They use made-up gamertags, play objectives and have "
      "different play styles. A human joining can replace a bot. Only people appear in Recent Players." },
    { "Matchmaking Bots", "In the Matchmaking lobby, the party leader can select Bot Backfill above Start. "
      "Normal adds bots after a short search. Delay 45s gives players more time to join. Humans Only disables bots." },
    { "Practice with Bots", "Host a Custom Game and open Edit Game Options > Bot Count in the lobby. "
      "Choose 1 to 15 bots or select Off to remove them. You can also practice offline." },
    { "Friends & Game Invites", "Open Friends > Add Friend and enter a gamertag. Once they accept, select their "
      "name and choose Invite to Game. To accept a game invite, open Messages." },
    { "Party & Voice", "A party is separate from a game lobby. Switch to Game Chat to talk in the match. "
      "Choose a microphone in Settings > Audio. Inviting friends and talking in a party require a compatible server." },
    { "Recent Players", "This profile remembers up to 32 people you met online, even after you quit. "
      "Select a name to send a friend request. Bots and players on this PC are left out." },
    { "Achievements", "The number beside Achievements is the Gamerscore you've earned. "
      "Open the list and highlight an achievement to see its requirements and point value." },
};

static int build_level_items(int pane_index, const guide_level *level, guide_item *items)
{
    __builtin_memset(items, 0, sizeof(guide_item) * GUIDE_ITEMS);
    guide_pane *pane = &g_guide.panes[pane_index];
    const guide_request *request = &g_guide.request;
    const unsigned long user =
        (level->page == GUIDE_PAGE_SIGNIN || level->page == GUIDE_PAGE_CREATE || level->page == GUIDE_PAGE_LIVE_CONNECT) &&
        pane->signin_user >= 0 && pane->signin_user < GUIDE_PANES
            ? (unsigned long)pane->signin_user
            : (unsigned long)pane_index;
    int count = 0;
    port_profile_user_info info;
    port_profile_user(user, &info);
    live_social_view *social = &g_social_view;
    live_social_snapshot(social);
    if (user || !social->owner || !port_profile_user_owns_xuid(user,social->owner))
        __builtin_memset(social,0,sizeof(*social));
    switch (level->page) {
    case GUIDE_PAGE_SIGNIN_GRID:
        for (int q = 0; q < GUIDE_PANES; q++) {
            guide_item *item = &items[count++];
            item->id = GUIDE_ITEM_SIGNIN_SLOT;
            item->arg = (unsigned long)q;
            copy(item->text, GUIDE_LABEL, "Player ");
            append_number(item->text, GUIDE_LABEL, (unsigned long)q + 1);
            item->enabled = 1;
        }
        break;
    case GUIDE_PAGE_MENU: {
        static const struct {
            int id, blade;
            const char *text;
        } k_menu[] = {
            { GUIDE_ITEM_RESUME, 0, "Resume Game" },
            { GUIDE_ITEM_PROFILES, 0, "Profile" },
            { GUIDE_ITEM_CONNECT_LIVE, 0, 0 },
            { GUIDE_ITEM_BLADE, GUIDE_BLADE_ACHIEVEMENTS, "Achievements" },
            { GUIDE_ITEM_BLADE, GUIDE_BLADE_FRIENDS, "Friends" },
            { GUIDE_ITEM_BLADE, GUIDE_BLADE_PARTY, "Party" },
            { GUIDE_ITEM_BLADE, GUIDE_BLADE_MESSAGES, "Messages" },
            { GUIDE_ITEM_BLADE, GUIDE_BLADE_PLAYERS, "Recent Players" },
            { GUIDE_ITEM_HELP, 0, "Help" },
        };
        for (unsigned i = 0; i < sizeof(k_menu) / sizeof(k_menu[0]); i++) {
            if (k_menu[i].id == GUIDE_ITEM_CONNECT_LIVE) {
                add_live_signin(user, &info, items, &count);
                continue;
            }
            guide_item *item = &items[count++];
            item->id = k_menu[i].id;
            item->arg = (unsigned long)k_menu[i].blade;
            copy(item->text, GUIDE_LABEL, k_menu[i].text);
            item->enabled = 1;
            if (item->id == GUIDE_ITEM_BLADE && info.kind == PORT_SIGNIN_NONE) {
                item->enabled = 0;
                item->why = "Sign in to a profile first.";
            } else if (item->id == GUIDE_ITEM_BLADE && k_menu[i].blade == GUIDE_BLADE_ACHIEVEMENTS &&
                       info.kind == PORT_SIGNIN_GUEST) {
                item->enabled = 0;
                item->why = "Guests do not earn achievements.";
            } else if (item->id == GUIDE_ITEM_BLADE && k_menu[i].blade == GUIDE_BLADE_ACHIEVEMENTS &&
                       achievements_current(pane_index)) {
                unsigned long score, total;
                achievements_earned(&score, &total);
                append_number(item->detail, GUIDE_LABEL, score);
                append(item->detail, GUIDE_LABEL, " G");
            } else if (item->id == GUIDE_ITEM_BLADE && k_menu[i].blade == GUIDE_BLADE_MESSAGES) {
                unsigned unread = port_invite_inbox_count();
                for (unsigned j = 0; j < social->messages; j++)
                    unread += !!social->message[j].unread;
                if (unread)
                    append_number(item->detail, GUIDE_LABEL, unread);
            } else if (item->id == GUIDE_ITEM_BLADE && k_menu[i].blade == GUIDE_BLADE_FRIENDS) {
                unsigned online = 0, requests = port_live_friend_requests();
                port_live_friends_online(0, 0, &online);
                if (online)
                    append_number(item->detail, GUIDE_LABEL, online);
                if (requests) {
                    if (online)
                        append(item->detail, GUIDE_LABEL, "  /  ");
                    append_number(item->detail, GUIDE_LABEL, requests);
                    append(item->detail, GUIDE_LABEL, requests == 1 ? " request" : " requests");
                }
            } else if (item->id == GUIDE_ITEM_BLADE && k_menu[i].blade == GUIDE_BLADE_PARTY) {
                if (social->members)
                    append_number(item->detail, GUIDE_LABEL, social->members);
                else if (social->offers) {
                    append_number(item->detail, GUIDE_LABEL, social->offers);
                    append(item->detail, GUIDE_LABEL, social->offers == 1 ? " invite" : " invites");
                }
            } else if (item->id == GUIDE_ITEM_BLADE && k_menu[i].blade == GUIDE_BLADE_PLAYERS) {
                if (recent_count(pane_index))
                    append_number(item->detail, GUIDE_LABEL, recent_count(pane_index));
            }
        }
        if (info.kind != PORT_SIGNIN_NONE) {
            guide_item *item = &items[count++];
            item->id = GUIDE_ITEM_SIGN_OUT;
            copy(item->text, GUIDE_LABEL, "Sign Out");
            user_name(user, item->detail);
            item->enabled = 1;
        }
        {
            guide_item *item = &items[count++];
            item->id = GUIDE_ITEM_CLOSE_GAME;
            copy(item->text, GUIDE_LABEL, "Quit to Desktop");
            item->enabled = 1;
        }
        break;
    }
    case GUIDE_PAGE_SIGNIN:
        signin_items(user, items, &count);
        break;
    case GUIDE_PAGE_CREATE:
    case GUIDE_PAGE_LIVE_CONNECT: {
        const int create = level->page == GUIDE_PAGE_CREATE;
        const int online = port_live_enabled();
        guide_item *item = &items[count++];
        item->id = create ? GUIDE_ITEM_CREATE_CONFIRM : GUIDE_ITEM_CONNECT_LIVE_CONFIRM;
        copy(item->text, GUIDE_LABEL, create ? "Create and Sign In" : "Sign in to Halo 3 Online");
        if (create && online)
            copy(item->detail, GUIDE_LABEL, "Halo 3 Online");
        item->enabled = port_profile_gamertag_valid(pane->field) &&
                        (create || !port_live_user_connecting((unsigned int)user));
        item->why = "Use 1 to 15 letters, digits or spaces. Start with a letter.";
        if (create && online && !signin_online_only()) {
            guide_item *offline = &items[count++];
            offline->id = GUIDE_ITEM_CREATE_OFFLINE;
            copy(offline->text, GUIDE_LABEL, "Offline Only");
            copy(offline->detail, GUIDE_LABEL, "Create on this device");
            offline->enabled = item->enabled;
            offline->why = item->why;
        }
        break;
    }
    case GUIDE_PAGE_MESSAGE_BOX:
        for (unsigned long i = 0; i < request->button_count && i < GUIDE_BUTTONS; i++) {
            guide_item *item = &items[count++];
            item->id = GUIDE_ITEM_BUTTON;
            item->arg = i;
            copy(item->text, GUIDE_LABEL, request->buttons[i]);
            item->enabled = 1;
        }
        break;
    case GUIDE_PAGE_DEVICES:
        for (unsigned long i = 0; i < request->device_count && i < GUIDE_DEVICES; i++) {
            guide_item *item = &items[count++];
            item->id = GUIDE_ITEM_DEVICE;
            item->arg = i;
            copy(item->text, GUIDE_LABEL, request->devices[i].name);
            append_size(item->detail, GUIDE_LABEL, request->devices[i].free_bytes);
            append(item->detail, GUIDE_LABEL, " free");
            item->enabled = request->devices[i].selectable;
            item->why = "That device does not have enough free space.";
        }
        break;
    case GUIDE_PAGE_BLADE:
        if (level->arg == GUIDE_BLADE_ACHIEVEMENTS && achievements_current(pane_index)) {
            for (unsigned long i = 0; i < g_guide.achievement_count && count < GUIDE_ITEMS; i++) {
                guide_item *item = &items[count++];
                item->id = GUIDE_ITEM_INFO;
                item->image_id = g_guide.achievements[i].image_id;
                copy(item->text, GUIDE_LABEL, g_guide.achievements[i].label);
                append_number(item->detail, GUIDE_LABEL, g_guide.achievements[i].gamerscore);
                append(item->detail, GUIDE_LABEL, " G");
                item->checked = g_guide.achievements[i].earned;
                item->enabled = 1;
            }
        } else if (level->arg == GUIDE_BLADE_FRIENDS || level->arg == GUIDE_BLADE_INVITE ||
                   level->arg == GUIDE_BLADE_COMPOSE || level->arg == GUIDE_BLADE_PARTY_PICK) {
            if ((level->arg == GUIDE_BLADE_COMPOSE || level->arg == GUIDE_BLADE_PARTY_PICK) && !social->supported) break;
            friend_items(level->arg, items, &count);
        } else if (level->arg == GUIDE_BLADE_MESSAGES) {
            if (social->supported)
                social_item(items,&count,GUIDE_ITEM_BLADE,GUIDE_BLADE_COMPOSE,"New Message","");
            g_inbox_count = port_invite_inbox(g_inbox, PORT_INVITE_INBOX);
            const port_invite *inbox = g_inbox;
            for (unsigned long i = 0; i < g_inbox_count; i++) {
                guide_item *item = &items[count++];
                item->id = GUIDE_ITEM_INVITE;
                item->arg = i;
                copy(item->text, GUIDE_LABEL, inbox[i].inviter[0] != 0 ? inbox[i].inviter : "A friend");
                copy(item->detail, GUIDE_LABEL, "Game Invite");
                item->enabled = 1;
                copy(item->about, sizeof(item->about), "Opens the invite to accept or decline it.");
            }
            for (unsigned i = 0; i < social->messages; i++)
                social_item(items, &count, GUIDE_ITEM_LETTER, i, social->message[i].gamertag,
                            social->message[i].unread ? "Unread" : "Message");
        } else if (level->arg == GUIDE_BLADE_PARTY) {
            party_items(items, &count);
        } else if (level->arg == GUIDE_BLADE_PLAYERS) {
            for (unsigned i = 0; i < recent_count(pane_index); i++)
                social_item(items, &count, GUIDE_ITEM_RECENT, i, g_recent.player[i].gamertag,
                            port_live_is_friend(g_recent.player[i].xuid) ? "Friend" : "");
        } else if (level->arg == GUIDE_BLADE_REVIEW) {
            for (unsigned long i = 0; i < GUIDE_REVIEW_CHOICES; i++) {
                guide_item *item = &items[count++];
                item->id = GUIDE_ITEM_REVIEW;
                item->arg = i;
                copy(item->text, GUIDE_LABEL, k_review_choices[i]);
                item->enabled = 1;
            }
        } else if (level->arg == GUIDE_BLADE_FRIEND_REQUEST) {
            // the player the title named (XShowFriendRequestUI): one who is not this console's, nor a friend already
            guide_item *item = &items[count++];
            item->id = GUIDE_ITEM_FRIEND_SEND;
            copy(item->text, GUIDE_LABEL, "Send Friend Request");
            item->enabled = 0;
            if (!port_live_signed_in())
                item->why = "Sign in to Halo 3 Online first.";
            else if (request->xuid == 0 || local_user_of(request->xuid) >= 0)
                item->why = "That player is on this console.";
            else if (port_live_is_friend(request->xuid))
                item->why = "That player is your friend already.";
            else
                item->enabled = 1;
        }
        break;
    case GUIDE_PAGE_INVITE: {
        guide_item *item = &items[count++];
        item->id = GUIDE_ITEM_ACCEPT;
        copy(item->text, GUIDE_LABEL, "Accept");
        item->enabled = 1;
        copy(item->about, sizeof(item->about), "Joins their lobby.");
        item = &items[count++];
        item->id = GUIDE_ITEM_DECLINE;
        copy(item->text, GUIDE_LABEL, "Decline");
        item->enabled = 1;
        break;
    }
    case GUIDE_PAGE_FRIEND: {
        guide_item *item = &items[count++];
        if (pane->friend_.kind == PORT_LIVE_FRIEND_REQUEST) {
            item->id = GUIDE_ITEM_FRIEND_ACCEPT;
            copy(item->text, GUIDE_LABEL, "Accept");
            item->enabled = 1;
            copy(item->about, sizeof(item->about), "Adds them to your friends, and you to theirs.");
            item = &items[count++];
            item->id = GUIDE_ITEM_FRIEND_DECLINE;
            copy(item->text, GUIDE_LABEL, "Decline");
            item->enabled = 1;
        } else if (pane->friend_.kind == PORT_LIVE_FRIEND_SENT) {
            item->id = GUIDE_ITEM_FRIEND_REMOVE;
            copy(item->text, GUIDE_LABEL, "Cancel Request");
            item->enabled = 1;
            copy(item->about, sizeof(item->about), "Takes your friend request back.");
        } else {
            if (pane->friend_.kind == PORT_LIVE_FRIEND_NONE) {
                item->id = GUIDE_ITEM_FRIEND_SEND;
                copy(item->text, GUIDE_LABEL, "Send Friend Request");
                item->enabled = port_live_signed_in();
                item->why = "Sign in to Halo 3 Online to add this player.";
                break;
            }
            const char *why = "";
            item->id = GUIDE_ITEM_SEND_INVITE;
            copy(item->text, GUIDE_LABEL, "Invite to Game");
            item->enabled = port_invite_current_lobby(0, &why);
            item->why = why;
            if (social->supported)
                social_item(items, &count, GUIDE_ITEM_WRITE, 0, "Send Message", "");
            if (social->connected && social->members < 8 && !party_member(pane->friend_.xuid))
                social_item(items, &count, GUIDE_ITEM_PARTY_INVITE, 0, "Invite to Party", "");
            item = &items[count++];
            item->id = GUIDE_ITEM_FRIEND_REMOVE;
            copy(item->text, GUIDE_LABEL, "Remove Friend");
            item->enabled = 1;
            copy(item->about, sizeof(item->about), "Takes them off your friends list, and you off theirs.");
        }
        break;
    }
    case GUIDE_PAGE_HELP:
        for (unsigned i = 0; i < sizeof(k_help_topics) / sizeof(k_help_topics[0]); ++i)
            social_item(items, &count, GUIDE_ITEM_HELP_TOPIC, i, k_help_topics[i].title, "");
        break;
    case GUIDE_PAGE_WRITE:
        if (social->owner && social->owner == pane->social_owner) {
            social_item(items, &count, GUIDE_ITEM_SEND, 0, "Send Message", "");
            const char *p = pane->field;
            while (*p == ' ')
                ++p;
            items[0].enabled = *p != 0;
            items[0].why = "Type a message first.";
        }
        break;
    case GUIDE_PAGE_LETTER:
        if (social->owner && social->owner == pane->social_owner) {
            social_item(items, &count, GUIDE_ITEM_WRITE, 0, "Reply", "");
            social_item(items, &count, GUIDE_ITEM_DELETE, 0, "Delete Message", "");
        }
        break;
    case GUIDE_PAGE_OFFER:
        if (social->owner && social->owner == pane->social_owner && !social->members) {
            social_item(items, &count, GUIDE_ITEM_OFFER_ACCEPT, 0, "Join Party", "");
            social_item(items, &count, GUIDE_ITEM_OFFER_DECLINE, 0, "Decline", "");
        }
        break;
    case GUIDE_PAGE_MEMBER: {
        const live_letter *m = party_member(pane->letter.xuid);
        if (!m || !social->owner || social->owner != pane->social_owner || !social->connected)
            break;
        if (m->xuid != social->owner) {
            social_item(items, &count, GUIDE_ITEM_MEMBER_MUTE, 0, m->muted ? "Unmute" : "Mute", "");
            if (social->owner == social->leader)
                social_item(items, &count, GUIDE_ITEM_MEMBER_KICK, 0, "Remove from Party", "");
        } else if (social->channel) {
            social_item(items, &count, GUIDE_ITEM_PARTY_MIC, 0,
                        social->channel == XHV_PARTY_MUTED ? "Unmute Party Mic" : "Mute Party Mic", "");
        }
        break;
    }
    case GUIDE_PAGE_ADD_FRIEND: {
        guide_item *item = &items[count++];
        item->id = GUIDE_ITEM_FRIEND_SEND;
        copy(item->text, GUIDE_LABEL, "Send Friend Request");
        item->enabled = port_profile_gamertag_valid(pane->field);
        item->why = "Type their gamertag: 1 to 15 letters, digits or spaces.";
        item = &items[count++];
        item->id = GUIDE_ITEM_PASTE;
        copy(item->text, GUIDE_LABEL, "Paste");
        copy(item->detail, GUIDE_LABEL, "Ctrl+V");
        item->enabled = 1;
        copy(item->about, sizeof(item->about), "Puts the clipboard's text in the field.");
        break;
    }
    case GUIDE_PAGE_KEYBOARD: {
        guide_item *ok = &items[count++];
        ok->id = GUIDE_ITEM_KEYBOARD_OK;
        copy(ok->text, GUIDE_LABEL, "Done");
        ok->enabled = 1;
        guide_item *cancel = &items[count++];
        cancel->id = GUIDE_ITEM_KEYBOARD_CANCEL;
        copy(cancel->text, GUIDE_LABEL, "Cancel");
        cancel->enabled = 1;
        break;
    }
    }
    return count;
}

static int build_items(int pane_index, guide_item *items)
{
    return build_level_items(pane_index, pane_level(&g_guide.panes[pane_index]), items);
}

// ---- LB / RB: the blades the menu leads to (under the lock) ----
//
// On a blade the menu leads to (Achievements, Friends, Recent Players, Messages, opened from the menu), LB and
// RB go to the one before or after it in the menu's order, wrapping round as the menu's list does and passing over those
// the menu cannot open now (no profile signed in, a guest's achievements), as the console's Guide moved between its
// blades.
// The menu's selection follows, so B goes back to the menu on the blade last shown.

static guide_item g_menu_items[GUIDE_ITEMS]; // the menu's items for tab_target (g_items holds the page's meanwhile)

// The menu item index of the blade `step` (-1, 1) from pane `pane_index`'s page, -1 when LB / RB switch nothing there.
static int tab_target(int pane_index, int step)
{
    guide_pane *pane = &g_guide.panes[pane_index];
    if (pane->depth < 2 || pane_level(pane)->page != GUIDE_PAGE_BLADE || pane->stack[pane->depth - 2].page != GUIDE_PAGE_MENU)
        return -1;
    const int blade = pane_level(pane)->arg;
    const int count = build_level_items(pane_index, &pane->stack[pane->depth - 2], g_menu_items);
    int current = -1;
    for (int i = 0; i < count && current < 0; i++)
        if (g_menu_items[i].id == GUIDE_ITEM_BLADE && (int)g_menu_items[i].arg == blade)
            current = i;
    if (current < 0)
        return -1;
    for (int k = 1; k < count; k++) {
        const int i = ((current + step * k) % count + count) % count;
        if (g_menu_items[i].id == GUIDE_ITEM_BLADE && g_menu_items[i].enabled)
            return i;
    }
    return -1;
}

// The blades LB / RB switch between from pane `pane_index`'s page (tab_target's), in the menu's order, for its view.
static void tab_list(int pane_index, guide_view_pane *view)
{
    view->tab_count = 0;
    view->tab_current = -1;
    if (tab_target(pane_index, 1) < 0)
        return; // (g_menu_items: the menu's items, built by tab_target)
    const int blade = pane_level(&g_guide.panes[pane_index])->arg;
    for (int i = 0; i < GUIDE_ITEMS && view->tab_count < GUIDE_TABS; i++) {
        const guide_item *item = &g_menu_items[i];
        if (item->id != GUIDE_ITEM_BLADE || !(item->enabled || (int)item->arg == blade))
            continue;
        if ((int)item->arg == blade)
            view->tab_current = view->tab_count;
        copy(view->tabs[view->tab_count++], GUIDE_LABEL, k_blade_tabs[item->arg]);
    }
}

// ---- the pages' text (under the lock) ----

static unsigned long achievements_earned(unsigned long *gamerscore, unsigned long *total)
{
    unsigned long earned = 0;
    *gamerscore = *total = 0;
    for (unsigned long i = 0; i < g_guide.achievement_count; i++) {
        *total += g_guide.achievements[i].gamerscore;
        if (g_guide.achievements[i].earned) {
            earned++;
            *gamerscore += g_guide.achievements[i].gamerscore;
        }
    }
    return earned;
}

// The local user whose data `xuid` names, -1 for none.
static long local_user_of(unsigned long long xuid)
{
    for (unsigned long user = 0; user < PORT_PROFILE_USERS; user++)
        if (xuid != 0 && port_profile_signed_in(user) && port_profile_user_owns_xuid(user, xuid))
            return (long)user;
    return -1;
}

static void blade_text(int pane_index, int blade, guide_view_pane *view)
{
    const guide_request *request = &g_guide.request;
    const int live = port_live_enabled() && port_live_signed_in();
    switch (blade) {
    case GUIDE_BLADE_ACHIEVEMENTS:
        if (!achievements_current(pane_index)) {
            copy(view->body, GUIDE_TEXT, "Reading achievements...");
        } else if (g_guide.achievement_count == 0) {
            copy(view->body, GUIDE_TEXT, "This game's achievements are not available.");
        } else {
            unsigned long gamerscore, total;
            const unsigned long earned = achievements_earned(&gamerscore, &total);
            append_number(view->body, GUIDE_TEXT, earned);
            append(view->body, GUIDE_TEXT, " of ");
            append_number(view->body, GUIDE_TEXT, g_guide.achievement_count);
            append(view->body, GUIDE_TEXT, " achievements unlocked, ");
            append_number(view->body, GUIDE_TEXT, gamerscore);
            append(view->body, GUIDE_TEXT, " of ");
            append_number(view->body, GUIDE_TEXT, total);
            append(view->body, GUIDE_TEXT, " G");
        }
        break;
    case GUIDE_BLADE_FRIENDS:
    case GUIDE_BLADE_INVITE: {
        if (!live) {
            copy(view->body, GUIDE_TEXT, "Friends need a Live server. ");
        } else if (g_guide.friends_state == k_friends_unsupported) {
            copy(view->body, GUIDE_TEXT, "This Live server keeps no friends list. ");
        } else if (g_guide.friends_state == k_friends_failed) {
            copy(view->body, GUIDE_TEXT, "The Live server could not be reached. ");
        } else if (!friends_shown()) {
            copy(view->body, GUIDE_TEXT, "Reading friends...");
        } else if (blade == GUIDE_BLADE_INVITE) {
            copy(view->body, GUIDE_TEXT, "Choose a friend to invite to your lobby.");
        } else if (g_guide.friend_count == 0) {
            copy(view->body, GUIDE_TEXT, "No friends yet. Add one by gamertag here, or choose a player in a lobby "
                                         "and send them a friend request.");
        } else {
            const unsigned long requests = friend_requests_waiting();
            if (requests != 0) {
                append_number(view->body, GUIDE_TEXT, requests);
                append(view->body, GUIDE_TEXT, requests == 1 ? " friend request to answer. " : " friend requests to answer. ");
            }
            append(view->body, GUIDE_TEXT, "Choose a player for more.");
        }
        break;
    }
    case GUIDE_BLADE_MESSAGES:
        copy(view->body, GUIDE_TEXT,
             g_social_view.supported
                 ? (g_social_view.messages || port_invite_inbox_count() ? "Messages and game invites"
                                                                        : "Your inbox is empty.")
             : live ? "Game invites appear here. Friend messaging is unavailable on this connection."
                    : "Sign in to Halo 3 Online for messages and game invites.");
        break;
    case GUIDE_BLADE_PARTY:
        if (!g_social_view.owner)
            copy(view->body, GUIDE_TEXT, "Open Party with the primary signed-in profile.");
        else if (g_social_view.local) {
            copy(view->body, GUIDE_TEXT, g_social_view.channel ? "Local party   /   Game chat off" :
                                                                "Local party   /   Game chat on");
            append(view->body, GUIDE_TEXT, g_social_view.supported ?
                   "\nConnect to Live to invite friends and talk." :
                   "\nInvites and voice need a server with party support.");
        } else if (!g_social_view.supported)
            copy(view->body, GUIDE_TEXT, "Start a local party. Invites and voice need a server with party support.");
        else if (!g_social_view.members)
            copy(view->body, GUIDE_TEXT,
                 "Invite up to seven friends. Party voice stays private when you change games.");
        else {
            append_number(view->body, GUIDE_TEXT, g_social_view.members);
            append(view->body, GUIDE_TEXT, " of 8   /   ");
            append(view->body, GUIDE_TEXT,
                   !g_social_view.connected                   ? "Voice disconnected"
                   : !g_social_view.channel                   ? "Game Chat"
                   : g_social_view.channel == XHV_PARTY_MUTED ? "Party Chat (mic muted)"
                                                              : "Party Chat");
            if (g_social_view.connected && g_social_view.channel && !(xhv_voice_headset_mask() & 1))
                append(view->body, GUIDE_TEXT, "\nListen only. Choose a microphone in Settings > Audio.");
            if (g_social_view.offers)
                append(view->body, GUIDE_TEXT, "\nLeave this party to join another.");
        }
        break;
    case GUIDE_BLADE_PLAYERS:
        copy(view->body, GUIDE_TEXT,
             recent_count(pane_index) ? "People you played with online. Select a name for friend options."
                                      : "No players saved yet. People you meet online appear here. Bots are excluded.");
        break;
    case GUIDE_BLADE_PARTY_PICK:
    case GUIDE_BLADE_COMPOSE:
        copy(view->body, GUIDE_TEXT,
             !g_social_view.supported                    ? "Unavailable on this connection."
             : g_guide.friends_state == k_friends_failed ? "Could not load friends."
             : !friends_shown()                          ? "Reading friends..."
             : !view->item_count                         ? "No friends available."
             : blade == GUIDE_BLADE_COMPOSE              ? "Choose a friend to message."
                                                         : "Choose a friend to invite to your party.");
        break;
    case GUIDE_BLADE_FRIEND_REQUEST:
        copy(view->body, GUIDE_TEXT, live ? "Send this player a friend request? They answer it from their Guide (Friends)."
                                          : "Friend requests need Halo 3 Online.");
        break;
    case GUIDE_BLADE_GAMERCARD:
    case GUIDE_BLADE_REVIEW: {
        const long user = local_user_of(request->xuid);
        char name[GUIDE_LABEL] = "Unknown gamer";
        if (user >= 0)
            user_name((unsigned long)user, name);
        else if (blade == GUIDE_BLADE_GAMERCARD && request->text[0] != 0)
            copy(name, GUIDE_LABEL, request->text);
        copy(view->body, GUIDE_TEXT, "Gamertag: ");
        append(view->body, GUIDE_TEXT, name);
        append(view->body, GUIDE_TEXT, "\nXUID: ");
        append_hex(view->body, GUIDE_TEXT, request->xuid);
        if (blade == GUIDE_BLADE_GAMERCARD && achievements_current(user)) {
            unsigned long gamerscore, total;
            achievements_earned(&gamerscore, &total);
            append(view->body, GUIDE_TEXT, "\nGamerscore: ");
            append_number(view->body, GUIDE_TEXT, gamerscore);
            append(view->body, GUIDE_TEXT, " G");
        }
        if (blade == GUIDE_BLADE_GAMERCARD && user < 0)
            append(view->body, GUIDE_TEXT, "\nThis gamer's card is kept online and is not available here.");
        if (blade == GUIDE_BLADE_REVIEW)
            append(view->body, GUIDE_TEXT, "\nHow was playing with this gamer?");
        break;
    }
    default:
        break;
    }
}

static void pane_view(int pane_index, guide_view_pane *view)
{
    __builtin_memset(view, 0, sizeof(*view));
    guide_pane *pane = &g_guide.panes[pane_index];
    const guide_level *level = pane_level(pane);
    const guide_request *request = &g_guide.request;
    const unsigned long user = pane_user(pane_index);
    copy(view->heading, GUIDE_LABEL, "Player ");
    append_number(view->heading, GUIDE_LABEL, user + 1);
    user_name(user, view->status);
    guide_item *items = g_items;
    view->item_count = build_items(pane_index, items);
    for (int i = 0; i < view->item_count; i++) {
        view->items[i].id = items[i].id;
        view->items[i].arg = (int)items[i].arg;
        view->items[i].image_id = items[i].image_id;
        copy(view->items[i].text, GUIDE_LABEL, items[i].text);
        copy(view->items[i].detail, GUIDE_LABEL, items[i].detail);
        view->items[i].enabled = (unsigned char)items[i].enabled;
        view->items[i].checked = (unsigned char)items[i].checked;
        view->items[i].name =
            (unsigned char)(items[i].id == GUIDE_ITEM_PROFILE || items[i].id == GUIDE_ITEM_FRIEND || items[i].id == GUIDE_ITEM_INVITE ||
             items[i].id == GUIDE_ITEM_MEMBER || items[i].id == GUIDE_ITEM_RECENT || items[i].id == GUIDE_ITEM_LETTER ||
             items[i].id == GUIDE_ITEM_OFFER);
    }
    // A poll can shrink the inbox or roster while the Guide is open.
    if (level->selected >= view->item_count)
        pane_level(pane)->selected = view->item_count ? view->item_count - 1 : 0;
    view->selected = view->item_count > 0 ? level->selected : -1;
    view->focused = pane_index == g_guide.focus;
    view->page = level->page;
    view->page_arg = level->arg;
    view->depth = pane->depth - 1;
    tab_list(pane_index, view);
    switch (level->page) {
    case GUIDE_PAGE_MENU:
        copy(view->title, GUIDE_LABEL, "Guide");
        break;
    case GUIDE_PAGE_SIGNIN:
        copy(view->title, GUIDE_LABEL, "Choose Profile");
        copy(view->body, GUIDE_TEXT, "Select a profile for Player ");
        append_number(view->body, GUIDE_TEXT, user + 1);
        append(view->body, GUIDE_TEXT, ".");
        break;
    case GUIDE_PAGE_CREATE:
        copy(view->title, GUIDE_LABEL, "Create Profile");
        copy(view->body, GUIDE_TEXT, "Type a gamertag: letters, digits and spaces, starting with a letter.");
        copy(view->field, GUIDE_FIELD, pane->field);
        view->has_field = 1;
        break;
    case GUIDE_PAGE_LIVE_CONNECT:
        copy(view->title, GUIDE_LABEL, "Choose an online gamertag");
        copy(view->body, GUIDE_TEXT, "This gamertag will be linked to your current profile.");
        copy(view->field, GUIDE_FIELD, pane->field);
        view->has_field = 1;
        break;
    case GUIDE_PAGE_INVITE:
        copy(view->title, GUIDE_LABEL, "Game Invite");
        copy(view->body, GUIDE_TEXT, pane->invite.inviter[0] != 0 ? pane->invite.inviter : "A friend");
        append(view->body, GUIDE_TEXT, " invited you to play Halo 3 in their ");
        append(view->body, GUIDE_TEXT, pane->invite.session_class == PORT_INVITE_CLASS_LIVE ? "Live" : "System Link");
        append(view->body, GUIDE_TEXT, " lobby.");
        break;
    case GUIDE_PAGE_FRIEND:
        copy(view->title, GUIDE_LABEL, pane->friend_.gamertag);
        if (pane->friend_.kind == PORT_LIVE_FRIEND_REQUEST) {
            copy(view->body, GUIDE_TEXT, pane->friend_.gamertag);
            append(view->body, GUIDE_TEXT, " wants to be your friend.");
        } else if (pane->friend_.kind == PORT_LIVE_FRIEND_SENT) {
            copy(view->body, GUIDE_TEXT, "Your friend request waits for their answer.");
        } else if (pane->friend_.kind == PORT_LIVE_FRIEND_NONE) {
            copy(view->body, GUIDE_TEXT, "You played together recently.");
        } else {
            copy(view->body, GUIDE_TEXT, friend_status(&pane->friend_));
            append(view->body, GUIDE_TEXT, ". An invite takes them to the lobby you are in.");
        }
        break;
    case GUIDE_PAGE_HELP:
        copy(view->title, GUIDE_LABEL, "Help");
        copy(view->body, GUIDE_TEXT, "Choose a topic for tips and instructions.");
        break;
    case GUIDE_PAGE_HELP_TOPIC:
        copy(view->title, GUIDE_LABEL, k_help_topics[level->arg].title);
        copy(view->body, GUIDE_TEXT, k_help_topics[level->arg].text);
        break;
    case GUIDE_PAGE_LETTER:
    case GUIDE_PAGE_WRITE:
    case GUIDE_PAGE_OFFER:
    case GUIDE_PAGE_MEMBER:
        if (!g_social_view.owner || pane->social_owner != g_social_view.owner) {
            copy(view->title, GUIDE_LABEL, "Guide");
            copy(view->body, GUIDE_TEXT, "Profile changed. Go back to the Guide.");
            break;
        }
        copy(view->title, GUIDE_LABEL, pane->letter.gamertag);
        if (level->page == GUIDE_PAGE_WRITE) {
            copy(view->title, GUIDE_LABEL, "New Message");
            copy(view->body, GUIDE_TEXT, "To ");
            append(view->body, GUIDE_TEXT, pane->letter.gamertag);
            append(view->body, GUIDE_TEXT, "    ");
            append_number(view->body, GUIDE_TEXT, text_length(pane->field));
            append(view->body, GUIDE_TEXT, "/160");
            copy(view->field, GUIDE_FIELD, pane->field);
            view->has_field = 1;
        } else if (level->page == GUIDE_PAGE_LETTER)
            copy(view->body, GUIDE_TEXT, pane->letter.text);
        else if (level->page == GUIDE_PAGE_OFFER)
            copy(view->body, GUIDE_TEXT, "Invited you to a private voice party.");
        else
            copy(view->body, GUIDE_TEXT,
                 !party_member(pane->letter.xuid)            ? "Left the party."
                 : pane->letter.xuid == g_social_view.leader ? "Party Leader"
                                                             : "Party Member");
        break;
    case GUIDE_PAGE_ADD_FRIEND:
        copy(view->title, GUIDE_LABEL, "Add Friend");
        copy(view->body, GUIDE_TEXT, "Type the gamertag of the player to send a friend request to.");
        copy(view->field, GUIDE_FIELD, pane->field);
        view->has_field = 1;
        break;
    case GUIDE_PAGE_MESSAGE_BOX:
        copy(view->title, GUIDE_LABEL, request->title);
        copy(view->body, GUIDE_TEXT, request->text);
        break;
    case GUIDE_PAGE_DEVICES:
        copy(view->title, GUIDE_LABEL, request->title[0] != 0 ? request->title : "Select Storage Device");
        copy(view->body, GUIDE_TEXT, "Choose where to save this game's data.");
        break;
    case GUIDE_PAGE_BLADE:
        copy(view->title, GUIDE_LABEL, k_blade_titles[level->arg]);
        blade_text(pane_index, level->arg, view);
        break;
    case GUIDE_PAGE_KEYBOARD:
        copy(view->title, GUIDE_LABEL, request->title[0] != 0 ? request->title : "Enter Text");
        copy(view->body, GUIDE_TEXT, request->text);
        if (g_guide.keyboard_password) {
            unsigned long n = text_length(pane->field);
            if (n >= GUIDE_FIELD)
                n = GUIDE_FIELD - 1;
            for (unsigned long k = 0; k < n; k++)
                view->field[k] = '*';
            view->field[n] = 0;
        } else {
            copy(view->field, GUIDE_FIELD, pane->field);
        }
        view->has_field = 1;
        break;
    }
    // the hint: the selected item's description or why it cannot be chosen, the last notice, the keys
    if (view->selected >= 0 && view->selected < view->item_count) {
        const guide_item *item = &items[view->selected];
        if (item->enabled && item->about[0] != 0)
            copy(view->hint, sizeof(view->hint), item->about);
        else if (!item->enabled && item->why != 0)
            copy(view->hint, sizeof(view->hint), item->why);
        else if (level->page == GUIDE_PAGE_BLADE && level->arg == GUIDE_BLADE_ACHIEVEMENTS &&
                 (unsigned long)view->selected < g_guide.achievement_count) {
            const guide_achievement *achievement = &g_guide.achievements[view->selected];
            copy(view->hint, sizeof(view->hint), achievement->earned ? "Unlocked. " : "Locked. ");
            append(view->hint, sizeof(view->hint), achievement->description);
        }
    }
    if (pane->notice[0] != 0 && !same_text(view->hint, pane->notice)) { // (A on a disabled item: its why, once)
        if (view->hint[0] != 0)
            append(view->hint, sizeof(view->hint), "\n");
        append(view->hint, sizeof(view->hint), pane->notice);
    }
    const char *grid = osk_grid(pane);
    if (grid) {
        char help[sizeof(view->hint)], literal[2];
        copy(help, sizeof(help), pane->notice[0] ? pane->notice : view->hint);
        if (help[0])
            append(help, sizeof(help), "\n");
        if (port_input_last_source_is_kbm()) {
            append(help, sizeof(help), port_input_guide_button_label(k_kbm_guide_text, GUIDE_PAD_A));
            append(help, sizeof(help), ": Select   ");
            append(help, sizeof(help), port_input_guide_button_label(k_kbm_guide_text, GUIDE_PAD_X));
            append(help, sizeof(help), ": Delete");
            copy(view->hint, sizeof(view->hint), help);
            return;
        }
        append(help, sizeof(help), "A: ");
        append(help, sizeof(help), guide_osk_label(grid[pane->osk_key], 0, literal));
        append(help, sizeof(help), "   X: Delete   Y: Shift   Start: Done");
        if (level->page == GUIDE_PAGE_CREATE && port_live_enabled() && !signin_online_only())
            append(help, sizeof(help), "   RB: Offline Only");
        copy(view->hint, sizeof(view->hint), help);
    }
}

static void signin_grid_view(int pane_index, guide_view *view, const char **grids, int *selected)
{
    guide_pane *pane = &g_guide.panes[pane_index];
    const guide_level *level = pane_level(pane);
    const int focus_slot = level->selected >= 0 && level->selected < GUIDE_PANES ? level->selected : 0;
    view->pane_count = GUIDE_PANES;
    for (int q = 0; q < GUIDE_PANES; q++) {
        guide_view_pane *vp = &view->panes[q];
        __builtin_memset(vp, 0, sizeof(*vp));
        copy(vp->heading, GUIDE_LABEL, "Player ");
        append_number(vp->heading, GUIDE_LABEL, (unsigned long)q + 1);
        copy(vp->title, GUIDE_LABEL, "Sign In");
        port_profile_user_info info;
        port_profile_user((unsigned long)q, &info);
        const int live = signin_user_on_live((unsigned long)q);
        const int connected = port_xam_controller_connected((unsigned long)q);
        if (info.kind == PORT_SIGNIN_PROFILE) {
            user_name((unsigned long)q, vp->status);
            copy(vp->body, GUIDE_TEXT,
                 !connected ? "Controller Disconnected" : (live ? "Halo 3 Online" : "Local Profile"));
        } else if (info.kind == PORT_SIGNIN_GUEST) {
            user_name((unsigned long)q, vp->status);
            if (!connected) {
                copy(vp->body, GUIDE_TEXT, "Controller Disconnected");
            } else {
                copy(vp->body, GUIDE_TEXT, "Guest");
                if (info.sponsor < PORT_PROFILE_USERS) {
                    char sponsor_name[GUIDE_LABEL];
                    user_name(info.sponsor, sponsor_name);
                    append(vp->body, GUIDE_TEXT, " of ");
                    append(vp->body, GUIDE_TEXT, sponsor_name);
                }
            }
        } else if (connected) {
            copy(vp->status, GUIDE_LABEL, "Controller Connected");
            copy(vp->body, GUIDE_TEXT, "Ready to Sign In");
        } else {
            copy(vp->status, GUIDE_LABEL, vp->heading);
            copy(vp->body, GUIDE_TEXT, "Connect Controller");
        }
        vp->focused = q == focus_slot;
        vp->depth = pane->depth - 1;
        vp->page = GUIDE_PAGE_SIGNIN_GRID;
        vp->items[0].id = GUIDE_ITEM_SIGNIN_SLOT;
        vp->items[0].arg = q;
        vp->item_count = 1;
        vp->selected = vp->focused ? 0 : -1;
        copy(vp->items[0].text, GUIDE_LABEL,
             info.kind != PORT_SIGNIN_NONE ? "Manage" : "Sign In");
        if (info.kind == PORT_SIGNIN_GUEST)
            copy(vp->items[0].detail, GUIDE_LABEL, "Guest");
        else if (info.kind == PORT_SIGNIN_PROFILE)
            copy(vp->items[0].detail, GUIDE_LABEL, live ? "Halo 3 Online" : "Local");
        vp->items[0].enabled = 1;
        vp->items[0].checked = (unsigned char)(info.kind != PORT_SIGNIN_NONE);
        vp->items[0].name = (unsigned char)(connected != 0); // 1: controller connected to this slot
        if (vp->focused && pane->notice[0] != 0)
            copy(vp->hint, sizeof(vp->hint), pane->notice);
        if (grids) {
            grids[q] = 0;
            selected[q] = 0;
        }
    }
}

static void view_build(guide_view *view, const char **grids, int *selected)
{
    view->open = g_guide.open;
    view->session = g_guide.session;
    view->revision = g_guide.revision;
    view->page_serial = g_guide.page_serial;
    view->pane_count = 0;
    view->caption[0] = 0;
    if (!g_guide.open)
        return;
    copy(view->caption, GUIDE_LABEL, "System Guide");
    if (g_guide.focus >= 0 && g_guide.focus < GUIDE_PANES && g_guide.panes[g_guide.focus].active &&
        g_guide.panes[g_guide.focus].depth > 0 &&
        pane_level(&g_guide.panes[g_guide.focus])->page == GUIDE_PAGE_SIGNIN_GRID) {
        signin_grid_view(g_guide.focus, view, grids, selected);
        return;
    }
    for (int i = 0; i < GUIDE_PANES; i++) {
        if (!g_guide.panes[i].active)
            continue;
        const int index = view->pane_count++;
        pane_view(i, &view->panes[index]);
        if (grids) {
            grids[index] = osk_grid(&g_guide.panes[i]);
            selected[index] = g_guide.panes[i].osk_key;
            if (grids[index] && !g_guide.panes[i].osk_menu_focus)
                view->panes[index].selected = -1;
        }
    }
}

// Host renderers take the field, immutable grid and cursor in one snapshot. The game's guide_view ABI stays fixed.
int guide_view_get_osk(guide_view *view, const char **grids, int *selected)
{
    guide_lock();
    view_build(view, grids, selected);
    guide_unlock();
    return OSK_COLUMNS;
}

PORT_MS_ABI guide_view_word guide_view_get(guide_view *view)
{
    guide_view_get_osk(view, 0, 0);
    return view->revision;
}

unsigned long guide_revision(void) { return __atomic_load_n(&g_guide.revision, __ATOMIC_ACQUIRE); }

unsigned long guide_page_serial(void) { return __atomic_load_n(&g_guide.page_serial, __ATOMIC_ACQUIRE); }

PORT_MS_ABI int guide_showing(void) { return __atomic_load_n(&g_guide.open, __ATOMIC_ACQUIRE); }

int guide_keyboard_has_field(void) { return __atomic_load_n(&g_keyboard_has_field, __ATOMIC_ACQUIRE); }

unsigned long guide_showing_session(void)
{
    guide_lock();
    const unsigned long session = g_guide.open ? g_guide.session : 0;
    guide_unlock();
    return session;
}

// ---- acting (under the lock) ----

static void changed(guide_effects *fx)
{
    __atomic_store_n(&g_keyboard_has_field, focus_has_field(), __ATOMIC_RELEASE);
    __atomic_store_n(&g_guide.revision, g_guide.revision + 1, __ATOMIC_RELEASE);
    // a pane opened, closed or on another page: what a host drew of the old pages is no longer there
    int pages_changed = 0;
    for (int i = 0; i < GUIDE_PANES; i++) {
        const guide_pane *pane = &g_guide.panes[i];
        const int active = g_guide.open && pane->active && pane->depth > 0;
        const guide_level *top = active ? &pane->stack[pane->depth - 1] : 0;
        const int depth = active ? pane->depth : 0, page = top ? top->page : -1, blade = top ? top->arg : -1;
        if (g_guide.pages[i].active != active || g_guide.pages[i].depth != depth || g_guide.pages[i].page != page ||
            g_guide.pages[i].blade != blade) {
            g_guide.pages[i].active = active;
            g_guide.pages[i].depth = depth;
            g_guide.pages[i].page = page;
            g_guide.pages[i].blade = blade;
            pages_changed = 1;
        }
    }
    if (pages_changed)
        __atomic_store_n(&g_guide.page_serial, g_guide.page_serial + 1, __ATOMIC_RELEASE);
    fx->changed = 1;
}

static void end_request(guide_effects *fx, int result, unsigned long value)
{
    if (!g_guide.open)
        return;
    __atomic_store_n(&g_guide.open, 0, __ATOMIC_RELEASE);
    fx->ended = 1;
    fx->result = result;
    fx->value = value;
    fx->finished = g_guide.request;
    changed(fx);
}

static void push_page(int pane_index, int page, int arg, guide_effects *fx)
{
    guide_pane *pane = &g_guide.panes[pane_index];
    if (pane->depth == GUIDE_STACK)
        return;
    guide_level *level = &pane->stack[pane->depth++];
    level->page = page;
    level->arg = arg;
    level->selected = 0;
    pane->notice[0] = 0;
    pane->awaiting_live = 0;
    pane->confirm = 0;
    pane->osk_key = OSK_COLUMNS; // Q, at the start of the first letter row
    pane->osk_shift = 0;
    pane->osk_menu_focus = 0;
    if (page == GUIDE_PAGE_SIGNIN) {
        // start on the profile the user has, else on the first that can be chosen
        const int count = build_items(pane_index, g_items);
        int chosen = -1, first_enabled = -1;
        for (int i = 0; i < count; i++) {
            if (g_items[i].checked && chosen < 0)
                chosen = i;
            if (g_items[i].enabled && first_enabled < 0)
                first_enabled = i;
        }
        level->selected = chosen >= 0 ? chosen : first_enabled >= 0 ? first_enabled : 0;
        const unsigned int user = (unsigned int)pane_index;
        port_live_auth_result result;
        if (port_live_user_auth_result(user, port_live_user_generation(user), &result) &&
            result.status == PORT_LIVE_AUTH_RENAMED_SUFFIX)
            copy(pane->notice, sizeof(pane->notice), result.detail);
    }
    if (page == GUIDE_PAGE_CREATE)
        port_profile_suggest_gamertag(pane->field);
    if (page == GUIDE_PAGE_LIVE_CONNECT) {
        port_profile_user_info profile;
        port_profile_user((unsigned long)pane_index, &profile);
        copy(pane->field, sizeof(pane->field), profile.name);
    }
    if (page == GUIDE_PAGE_ADD_FRIEND || page == GUIDE_PAGE_WRITE)
        pane->field[0] = 0;
    if (page == GUIDE_PAGE_BLADE && (arg == GUIDE_BLADE_FRIENDS || arg == GUIDE_BLADE_INVITE ||
         arg == GUIDE_BLADE_COMPOSE || arg == GUIDE_BLADE_PARTY_PICK) && port_live_signed_in() &&
        g_guide.friends_state != k_friends_reading && g_guide.friends_state != k_friends_rereading &&
        g_guide.friends_state != k_friends_unsupported)
        friends_reload(fx);
    if (page == GUIDE_PAGE_MENU ||
        (page == GUIDE_PAGE_BLADE && (arg == GUIDE_BLADE_ACHIEVEMENTS || arg == GUIDE_BLADE_GAMERCARD))) {
        const long user = page == GUIDE_PAGE_MENU || arg == GUIDE_BLADE_ACHIEVEMENTS
                              ? pane_index : local_user_of(g_guide.request.xuid);
        if (user >= 0 && !achievements_current(user)) {
            fx->load_achievements = (int)user;
            fx->session = g_guide.session;
        }
    }
    changed(fx);
}

static int online_signin_complete(const guide_request *request)
{
    unsigned long online = 0, count = 0;
    for (unsigned long user = 0; user < PORT_PROFILE_USERS; user++) {
        if ((request->panes != 1 || user == request->user) && signin_user_on_live(user)) {
            online |= 1ul << user;
            count++;
        }
    }
    return count >= request->panes || (request->connected != 0 && (online & request->connected) == request->connected);
}

// Whether a sign-in request is answered: as many users signed in through it as it has panes (XShowSigninUI's cPanes),
// or every controller connected has its user signed in.
static int signin_complete(void)
{
    if (signin_online_only())
        return online_signin_complete(&g_guide.request);
    if (g_guide.request.panes != 0 && g_guide.signins >= g_guide.request.panes)
        return 1;
    for (unsigned long user = 0; user < PORT_PROFILE_USERS; user++)
        if ((g_guide.request.connected & (1ul << user)) != 0 && !port_profile_signed_in(user))
            return 0;
    return 1;
}

// After `user` signed in through pane `pane_index`: the notice, and the page or request that this ends.
static void show_signed_in(int pane_index, guide_effects *fx)
{
    guide_pane *pane = &g_guide.panes[pane_index];
    pane->awaiting_live = 0;
    const unsigned long user = pane_user(pane_index);
    const int online = signin_user_on_live(user);
    char name[GUIDE_LABEL];
    user_name(user, name);
    copy(pane->notice, sizeof(pane->notice), online ? "Signed in to Halo 3 Online as " : "Signed in as ");
    append(pane->notice, sizeof(pane->notice), name);
    append(pane->notice, sizeof(pane->notice), ".");
    while (pane->depth > 1 && pane_level(pane)->page != GUIDE_PAGE_SIGNIN)
        pane->depth--; // back from the create page
    if (g_guide.request.kind == GUIDE_KIND_SIGNIN) {
        if (signin_complete()) {
            if (online)
                guide_toast_post(GUIDE_TOAST_SIGNIN, "Signed in to Halo 3 Online as", name, "", "");
            end_request(fx, GUIDE_RESULT_CHOSEN, 0);
        } else if (pane->depth > 1 && pane->stack[pane->depth - 2].page == GUIDE_PAGE_SIGNIN_GRID) {
            pane->depth--; // return to the 2x2 grid for remaining players
            pane->signin_user = -1;
        }
    } else if (pane->depth > 1 && (!port_live_enabled() || online)) {
        pane->depth--; // from Choose Profile back to the 2x2 Sign-In grid
        if (pane_level(pane)->page == GUIDE_PAGE_SIGNIN_GRID || pane_level(pane)->page == GUIDE_PAGE_MENU)
            pane->signin_user = -1;
    }
    changed(fx);
}

static void signed_in(int pane_index, unsigned long bits, guide_effects *fx)
{
    signin_changed(bits);
    if (bits != 0)
        g_guide.signins++;
    show_signed_in(pane_index, fx);
}

// An action that failed: its notice, and Halo 3's error sound.
static void error_notice(guide_pane *pane, const char *what, unsigned long error)
{
    guide_sound_post(GUIDE_SOUND_ERROR);
    copy(pane->notice, sizeof(pane->notice), what);
    switch (error) {
    case 85: append(pane->notice, sizeof(pane->notice), ": that profile is signed in on another controller."); break;
    case 68: append(pane->notice, sizeof(pane->notice), ": that profile has 3 guests already."); break;
    case 82: append(pane->notice, sizeof(pane->notice), ": maximum number of local profiles reached."); break;
    case 183: append(pane->notice, sizeof(pane->notice), ": a profile has that gamertag already."); break;
    case 123: append(pane->notice, sizeof(pane->notice), ": that gamertag cannot be used."); break;
    case 1317: append(pane->notice, sizeof(pane->notice), ": no profile is signed in to sponsor a guest."); break;
    default:
        append(pane->notice, sizeof(pane->notice), " (error ");
        append_number(pane->notice, sizeof(pane->notice), error);
        append(pane->notice, sizeof(pane->notice), ").");
        break;
    }
}

static void back(int pane_index, guide_effects *fx);

static void social_request(guide_effects *fx, const char *action, unsigned long long target, const char *id)
{
    fx->social_action = action;
    fx->social_target = target;
    fx->social_owner = g_social_view.owner;
    copy(fx->social_id, sizeof(fx->social_id), id);
}

static void write_friend(int pane_index, guide_effects *fx)
{
    guide_pane *pane = &g_guide.panes[pane_index];
    pane->letter.xuid = pane->friend_.xuid;
    copy(pane->letter.gamertag, sizeof(pane->letter.gamertag), pane->friend_.gamertag);
    pane->social_owner = g_social_view.owner;
    push_page(pane_index, GUIDE_PAGE_WRITE, 0, fx);
}

static void choose(int pane_index, guide_effects *fx)
{
    guide_pane *pane = &g_guide.panes[pane_index];
    guide_level *level = pane_level(pane);
    const int count = build_items(pane_index, g_items);
    if (level->selected < 0 || level->selected >= count)
        return;
    const guide_item chosen = g_items[level->selected]; // copied: acting may build another page's items
    const guide_item *item = &chosen;
    if (!item->enabled) { // handle_focused_widget_selected: a disabled item plays the error sound
        guide_sound_post(GUIDE_SOUND_ERROR);
        copy(pane->notice, sizeof(pane->notice), item->why != 0 ? item->why : "That cannot be chosen now.");
        changed(fx);
        return;
    }
    guide_sound_post(GUIDE_SOUND_A_BUTTON);
    const unsigned long user = pane_user(pane_index);
    unsigned long bits = 0, error = 0;
    switch (item->id) {
    case GUIDE_ITEM_RESUME:
        end_request(fx, GUIDE_RESULT_CHOSEN, 0);
        break;
    case GUIDE_ITEM_PROFILES:
        pane->signin_user = -1;
        push_page(pane_index, GUIDE_PAGE_SIGNIN_GRID, 0, fx);
        pane_level(pane)->selected = pane_index;
        changed(fx);
        break;
    case GUIDE_ITEM_SIGNIN_SLOT:
        pane->signin_user = (int)item->arg;
        push_page(pane_index, GUIDE_PAGE_SIGNIN, 0, fx);
        break;
    case GUIDE_ITEM_BLADE:
        push_page(pane_index, GUIDE_PAGE_BLADE, (int)item->arg, fx);
        break;
    case GUIDE_ITEM_SIGN_OUT: {
        char name[GUIDE_LABEL];
        user_name(user, name);
        error = port_profile_sign_out(user, &bits); // also clears Live and cancels this profile's connect
        signin_changed(bits);
        copy(pane->notice, sizeof(pane->notice), name);
        append(pane->notice, sizeof(pane->notice), " signed out.");
        if (g_guide.request.kind == GUIDE_KIND_MENU && level->page == GUIDE_PAGE_MENU) {
            end_request(fx, GUIDE_RESULT_CHOSEN, 0); // the console's guide closes once its player signs out from main menu
        } else if (pane->depth > 1 && pane->stack[pane->depth - 2].page == GUIDE_PAGE_SIGNIN_GRID) {
            pane->depth--; // return to 2x2 grid showing the signed-out slot
            pane->signin_user = -1;
        }
        changed(fx);
        break;
    }
    case GUIDE_ITEM_CLOSE_GAME:
        if (port_request_game_exit())
            break;
        port_exit_flush();
        port_exit(0);
        break;
    case GUIDE_ITEM_PROFILE:
        error = port_profile_sign_in(user, item->arg, &bits);
        if (error == 0) {
            port_profile_user_info cur;
            if (port_live_enabled() && port_profile_user(user, &cur) && cur.kind == PORT_SIGNIN_PROFILE &&
                !port_live_user_signed_in((unsigned int)user) && !port_live_user_connecting((unsigned int)user)) {
                signin_changed(bits);
                if (bits != 0)
                    g_guide.signins++;
                fx->connect_live_pane = pane_index;
                fx->connect_live_user = user;
                copy(fx->connect_live_profile, sizeof(fx->connect_live_profile), cur.name);
                copy(fx->connect_live_name, sizeof(fx->connect_live_name), cur.name);
                fx->connect_live_generation = port_live_user_generation((unsigned int)user);
                fx->session = g_guide.session;
                pane->awaiting_live = 1;
                copy(pane->notice, sizeof(pane->notice), "Signing in to Halo 3 Online...");
            } else {
                signed_in(pane_index, bits, fx);
            }
        } else {
            error_notice(pane, "Cannot sign in", error);
        }
        changed(fx);
        break;
    case GUIDE_ITEM_CONNECT_LIVE:
    case GUIDE_ITEM_CONNECT_LIVE_CONFIRM: {
        port_profile_user_info cur;
        if (port_live_enabled() && port_profile_user(user, &cur) && cur.kind == PORT_SIGNIN_PROFILE &&
            !port_live_user_signed_in((unsigned int)user) && !port_live_user_connecting((unsigned int)user)) {
            fx->connect_live_pane = pane_index;
            fx->connect_live_user = user;
            copy(fx->connect_live_profile, sizeof(fx->connect_live_profile), cur.name);
            copy(fx->connect_live_name, sizeof(fx->connect_live_name),
                 item->id == GUIDE_ITEM_CONNECT_LIVE ? cur.name : pane->field);
            fx->connect_live_generation = port_live_user_generation((unsigned int)user);
            fx->session = g_guide.session;
            pane->awaiting_live = 1;
            copy(pane->notice, sizeof(pane->notice), "Signing in to Halo 3 Online...");
            changed(fx);
        }
        break;
    }
    case GUIDE_ITEM_GUEST:
        error = port_profile_sign_in_guest(user, &bits);
        if (error == 0)
            signed_in(pane_index, bits, fx);
        else
            error_notice(pane, "Cannot sign in a guest", error);
        changed(fx);
        break;
    case GUIDE_ITEM_CREATE:
        push_page(pane_index, GUIDE_PAGE_CREATE, 0, fx);
        break;
    case GUIDE_ITEM_CREATE_CONFIRM:
    case GUIDE_ITEM_CREATE_OFFLINE:
        fx->create_online = item->id == GUIDE_ITEM_CREATE_CONFIRM && port_live_enabled();
        if (fx->create_online) {
            copy(pane->notice, sizeof(pane->notice), "Signing in to Halo 3 Online...");
            changed(fx);
        }
        fx->create_pane = pane_index;
        fx->create_user = user;
        copy(fx->create_name, sizeof(fx->create_name), pane->field);
        fx->session = g_guide.session;
        g_guide.working = 1;
        break;
    case GUIDE_ITEM_BUTTON:
        end_request(fx, GUIDE_RESULT_CHOSEN, item->arg);
        break;
    case GUIDE_ITEM_DEVICE:
        end_request(fx, GUIDE_RESULT_CHOSEN, g_guide.request.devices[item->arg].id);
        break;
    case GUIDE_ITEM_REVIEW:
        // The review is Xbox Live's to keep; this console's Live service takes none, so it goes to the log only.
        port_write_error("port: guide: player review: ");
        port_write_error(k_review_choices[item->arg]);
        port_write_error(" (not sent: no review service)\n");
        end_request(fx, GUIDE_RESULT_CHOSEN, item->arg);
        break;
    case GUIDE_ITEM_PASTE:
        fx->paste_pane = pane_index;
        fx->session = g_guide.session;
        g_guide.working = 1;
        break;
    case GUIDE_ITEM_INVITE: {
        if (item->arg < g_inbox_count) { // the inbox build_items read just now
            pane->invite = g_inbox[item->arg];
            push_page(pane_index, GUIDE_PAGE_INVITE, 0, fx);
        }
        break;
    }
    case GUIDE_ITEM_ACCEPT:
        fx->accept = pane->invite;
        fx->accept_pane = pane_index;
        fx->session = g_guide.session;
        g_guide.working = 1;
        break;
    case GUIDE_ITEM_DECLINE:
        copy(fx->decline_id, sizeof(fx->decline_id), pane->invite.id);
        back(pane_index, fx);
        copy(pane->notice, sizeof(pane->notice), "Invite declined.");
        changed(fx);
        break;
    case GUIDE_ITEM_HELP:
        push_page(pane_index, GUIDE_PAGE_HELP, 0, fx);
        break;
    case GUIDE_ITEM_HELP_TOPIC:
        push_page(pane_index, GUIDE_PAGE_HELP_TOPIC, (int)item->arg, fx);
        break;
    case GUIDE_ITEM_RECENT:
        if (item->arg < recent_count(pane_index)) {
            pane->friend_ = g_recent.player[item->arg];
            pane->friend_.kind = port_live_is_friend(pane->friend_.xuid) ? PORT_LIVE_FRIEND : PORT_LIVE_FRIEND_NONE;
            push_page(pane_index, GUIDE_PAGE_FRIEND, 0, fx);
        }
        break;
    case GUIDE_ITEM_WRITE:
        if (level->page == GUIDE_PAGE_LETTER)
            push_page(pane_index, GUIDE_PAGE_WRITE, 0, fx);
        else
            write_friend(pane_index, fx);
        break;
    case GUIDE_ITEM_SEND:
        social_request(fx, "send", pane->letter.xuid, "");
        copy(fx->social_text, sizeof(fx->social_text), pane->field);
        back(pane_index, fx);
        if (pane->depth && pane_level(pane)->page == GUIDE_PAGE_BLADE && pane_level(pane)->arg == GUIDE_BLADE_COMPOSE)
            back(pane_index, fx);
        break;
    case GUIDE_ITEM_LETTER:
        pane->letter = g_social_view.message[item->arg];
        pane->social_owner = g_social_view.owner;
        if (pane->letter.unread)
            social_request(fx, "read", 0, pane->letter.id);
        push_page(pane_index, GUIDE_PAGE_LETTER, 0, fx);
        break;
    case GUIDE_ITEM_DELETE:
        social_request(fx, "delete", 0, pane->letter.id);
        back(pane_index, fx);
        break;
    case GUIDE_ITEM_PARTY_CREATE:
        social_request(fx, g_social_view.supported ? "create" : "local_start", 0, "");
        break;
    case GUIDE_ITEM_PARTY_INVITE:
        social_request(fx, "invite", pane->friend_.xuid, g_social_view.party);
        break;
    case GUIDE_ITEM_PARTY_LEAVE:
        social_request(fx, g_social_view.local ? "local_leave" : "leave", 0, g_social_view.party);
        break;
    case GUIDE_ITEM_PARTY_CHANNEL:
        social_request(fx, g_social_view.local ? "local_chat" : "channel", 0, g_social_view.party);
        break;
    case GUIDE_ITEM_PARTY_MIC:
        social_request(fx, "mic", 0, g_social_view.party);
        break;
    case GUIDE_ITEM_OFFER:
    case GUIDE_ITEM_MEMBER:
        pane->social_owner = g_social_view.owner;
        copy(pane->social_party, sizeof(pane->social_party), g_social_view.party);
        pane->letter = item->id == GUIDE_ITEM_OFFER ? g_social_view.offer[item->arg] : g_social_view.member[item->arg];
        push_page(pane_index, item->id == GUIDE_ITEM_OFFER ? GUIDE_PAGE_OFFER : GUIDE_PAGE_MEMBER, 0, fx);
        break;
    case GUIDE_ITEM_OFFER_ACCEPT:
    case GUIDE_ITEM_OFFER_DECLINE:
        social_request(fx, item->id == GUIDE_ITEM_OFFER_ACCEPT ? "join" : "decline", 0, pane->letter.id);
        back(pane_index, fx);
        break;
    case GUIDE_ITEM_MEMBER_MUTE:
    case GUIDE_ITEM_MEMBER_KICK:
        social_request(fx, item->id == GUIDE_ITEM_MEMBER_MUTE ? "mute" : "kick", pane->letter.xuid, pane->social_party);
        back(pane_index, fx);
        break;
    case GUIDE_ITEM_FRIEND:
        if (item->arg < g_guide.friend_count) {
            pane->friend_ = g_guide.friends[item->arg];
            if (level->arg == GUIDE_BLADE_COMPOSE)
                write_friend(pane_index, fx);
            else if (level->arg == GUIDE_BLADE_PARTY_PICK) {
                social_request(fx, "invite", pane->friend_.xuid, g_social_view.party);
                back(pane_index, fx);
            } else
                push_page(pane_index, GUIDE_PAGE_FRIEND, 0, fx);
        }
        break;
    case GUIDE_ITEM_SEND_INVITE:
        fx->invite_pane = pane_index;
        fx->session = g_guide.session;
        g_guide.working = 1;
        break;
    case GUIDE_ITEM_ADD_FRIEND:
        push_page(pane_index, GUIDE_PAGE_ADD_FRIEND, 0, fx);
        break;
    case GUIDE_ITEM_FRIEND_REMOVE:
        if (pane->friend_.kind == PORT_LIVE_FRIEND && !pane->confirm) { // a friend goes only when chosen twice
            pane->confirm = 1;
            copy(pane->notice, sizeof(pane->notice), "Choose Remove Friend again to remove ");
            append(pane->notice, sizeof(pane->notice), pane->friend_.gamertag);
            append(pane->notice, sizeof(pane->notice), ".");
            changed(fx);
            break;
        }
        __attribute__((fallthrough));
    case GUIDE_ITEM_FRIEND_SEND:
    case GUIDE_ITEM_FRIEND_ACCEPT:
    case GUIDE_ITEM_FRIEND_DECLINE:
        fx->friend_action = item->id == GUIDE_ITEM_FRIEND_SEND      ? PORT_LIVE_FRIEND_ADD
                            : item->id == GUIDE_ITEM_FRIEND_ACCEPT  ? PORT_LIVE_FRIEND_ACCEPT
                            : item->id == GUIDE_ITEM_FRIEND_DECLINE ? PORT_LIVE_FRIEND_DECLINE
                                                                    : PORT_LIVE_FRIEND_REMOVE;
        // the add friend page's gamertag, the friend request page's player (the title's), the friend page's player
        fx->friend_xuid = level->page == GUIDE_PAGE_ADD_FRIEND ? 0
                          : level->page == GUIDE_PAGE_BLADE    ? g_guide.request.xuid
                                                               : pane->friend_.xuid;
        copy(fx->friend_name, sizeof(fx->friend_name), level->page == GUIDE_PAGE_ADD_FRIEND ? pane->field : "");
        fx->friend_pane = pane_index;
        fx->session = g_guide.session;
        g_guide.working = 1;
        break;
    case GUIDE_ITEM_KEYBOARD_OK: {
        keyboard_ui_host_request *kb = (keyboard_ui_host_request *)g_guide.request.context;
        if (kb != 0) {
            const unsigned long max_units = g_guide.keyboard_max_length < KEYBOARD_UI_HOST_TEXT_MAX
                                                ? g_guide.keyboard_max_length
                                                : KEYBOARD_UI_HOST_TEXT_MAX;
            unsigned long out = 0;
            for (const unsigned char *s = (const unsigned char *)pane->field; *s != 0 && out < max_units; ) {
                unsigned long code = *s++;
                if (code >= 0x80) {
                    int extra = code >= 0xf0 ? 3 : code >= 0xe0 ? 2 : code >= 0xc0 ? 1 : 0;
                    code &= extra == 3 ? 0x07u : extra == 2 ? 0x0fu : 0x1fu;
                    for (; extra > 0 && (*s & 0xc0) == 0x80; extra--)
                        code = (code << 6) | (*s++ & 0x3fu);
                    if (extra != 0 || code > 0xffff)
                        code = '?';
                }
                kb->text[out++] = (unsigned short)code;
            }
            kb->text[out] = 0;
        }
        end_request(fx, GUIDE_RESULT_CHOSEN, 1);
        break;
    }
    case GUIDE_ITEM_KEYBOARD_CANCEL:
        end_request(fx, GUIDE_RESULT_CANCELLED, 0);
        break;
    default:
        break;
    }
}

// Selects item `selected` of pane `pane_index`'s page (`count` items). Returns whether the selection changed.
static int select_item(int pane_index, int selected, int count, guide_effects *fx)
{
    guide_pane *pane = &g_guide.panes[pane_index];
    guide_level *level = pane_level(pane);
    if (!pane->osk_menu_focus && osk_grid(pane)) {
        pane->osk_menu_focus = 1;
        changed(fx);
    }
    selected = selected < 0 ? 0 : selected >= count ? count - 1 : selected;
    if (count == 0 || selected == level->selected)
        return 0;
    level->selected = selected;
    pane->notice[0] = 0;
    pane->confirm = 0;
    changed(fx);
    return 1;
}

// Moves pane `pane_index`'s selection by `delta` (-1, 1), wrapping round the list's ends as Halo 3's menus' lists do
// (`wrap`: the D-pad, the stick, the arrows) or stopping at them (the mouse's wheel). Returns whether it moved: a list
// of one item, or an end with `wrap` 0, does nothing and plays nothing (handle_tab_direction is not handled).
static int move_selection(int pane_index, int delta, int wrap, guide_effects *fx)
{
    const int count = build_items(pane_index, g_items);
    if (count == 0)
        return 0;
    int selected = pane_level(&g_guide.panes[pane_index])->selected + delta;
    if (wrap)
        selected = (selected % count + count) % count;
    return select_item(pane_index, selected, count, fx);
}

// The rows of pane `pane_index`'s list the in-game guide shows (guide_ingame_rows_shown): 1 with the first and last.
static int rows_shown(int pane_index, int *first, int *last)
{
    int shown = 0; // the pane as the renderer counts them: the panes shown
    for (int i = 0; i < pane_index; i++)
        shown += g_guide.panes[i].active != 0;
    return guide_ingame_rows_shown(g_guide.session, shown, first, last);
}

// LT / RT (Page Up / Page Down), as handle_tab_direction pages a list: to the top (bottom) row shown, or, from there,
// to the first (last) item; no wrap. Without the rows shown (the in-game guide has not drawn this page), by
// GUIDE_PAGE_STEP items. Returns whether the selection moved.
static int page_selection(int pane_index, int down, guide_effects *fx)
{
    const int count = build_items(pane_index, g_items);
    if (count == 0)
        return 0;
    const int selected = pane_level(&g_guide.panes[pane_index])->selected;
    int first, last, target;
    if (rows_shown(pane_index, &first, &last))
        target = down ? (selected < last ? last : count - 1) : (selected > first ? first : 0);
    else
        target = selected + (down ? GUIDE_PAGE_STEP : -GUIDE_PAGE_STEP);
    return select_item(pane_index, target, count, fx);
}

static void back(int pane_index, guide_effects *fx)
{
    guide_pane *pane = &g_guide.panes[pane_index];
    if (pane->depth > 1) {
        pane->depth--;
        pane->awaiting_live = 0;
        pane->notice[0] = 0;
        pane->confirm = 0;
        const int page = pane_level(pane)->page;
        if (page == GUIDE_PAGE_SIGNIN_GRID || page == GUIDE_PAGE_MENU)
            pane->signin_user = -1;
        if (page == GUIDE_PAGE_MENU && !achievements_current(pane_index)) {
            fx->load_achievements = pane_index;
            fx->session = g_guide.session;
        }
        // back on the friends list (from a player's page, from Add Friend): as it is now
        if (page == GUIDE_PAGE_BLADE && friends_shown() && port_live_signed_in() &&
            (pane_level(pane)->arg == GUIDE_BLADE_FRIENDS || pane_level(pane)->arg == GUIDE_BLADE_INVITE))
            friends_reload(fx);
        changed(fx);
    } else {
        end_request(fx, GUIDE_RESULT_CANCELLED, 0);
    }
}

// The window's keys to the next pane shown `delta` (-1, 1) away. Returns whether the focus moved (one pane: never).
static int next_pane(int delta, guide_effects *fx)
{
    for (int step = 1; step <= GUIDE_PANES; step++) {
        const int pane = ((g_guide.focus + delta * step) % GUIDE_PANES + GUIDE_PANES) % GUIDE_PANES;
        if (g_guide.panes[pane].active) {
            if (pane == g_guide.focus)
                return 0;
            g_guide.focus = pane;
            changed(fx);
            return 1;
        }
    }
    return 0;
}

// LB / RB (`step` -1, 1): the blade before / after (tab_target); else, for the window's keys (Shift+Tab / Tab), the
// pane before / after. Returns whether either changed.
static int switch_tab(int pane_index, int step, int keyboard, guide_effects *fx)
{
    const int item = tab_target(pane_index, step);
    if (item >= 0) {
        guide_pane *pane = &g_guide.panes[pane_index];
        const int blade = (int)g_menu_items[item].arg;
        pane->depth--;                        // the blade shown goes
        pane_level(pane)->selected = item;   // the menu's selection follows
        push_page(pane_index, GUIDE_PAGE_BLADE, blade, fx);
        return 1;
    }
    return keyboard && next_pane(step, fx);
}

// Whether a page accepts text input.
static int text_page(int page)
{
    return page == GUIDE_PAGE_CREATE || page == GUIDE_PAGE_LIVE_CONNECT ||
           page == GUIDE_PAGE_KEYBOARD || page == GUIDE_PAGE_ADD_FRIEND || page == GUIDE_PAGE_WRITE;
}

// Gamertags use letters, numbers and spaces. Messages and the title keyboard accept printable ASCII.
static int type_character(int pane_index, unsigned long character, guide_effects *fx)
{
    guide_pane *pane = &g_guide.panes[pane_index];
    const int page = pane_level(pane)->page;
    if (page == GUIDE_PAGE_KEYBOARD || page == GUIDE_PAGE_WRITE) {
        if (character < 0x20 || character >= 0x7f)
            return 0;
        if (page == GUIDE_PAGE_KEYBOARD && g_guide.keyboard_highlight) {
            pane->field[0] = 0;
            g_guide.keyboard_highlight = 0;
        }
        const unsigned long n = text_length(pane->field);
        const unsigned long limit = page == GUIDE_PAGE_WRITE ? 160 : g_guide.keyboard_max_length < GUIDE_FIELD - 1
                                        ? g_guide.keyboard_max_length
                                        : (unsigned long)(GUIDE_FIELD - 1);
        if (n >= limit)
            return 0;
        pane->field[n] = (char)character;
        pane->field[n + 1] = 0;
        pane->notice[0] = 0;
        pane_level(pane)->selected = 0;
        pane->osk_menu_focus = 0;
        changed(fx);
        return 1;
    }
    const unsigned long n = text_length(pane->field);
    const int alphanumeric = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
                             (character >= '0' && character <= '9');
    if ((!alphanumeric && character != ' ') || n >= PORT_PROFILE_GAMERTAG_MAX)
        return 0;
    pane->field[n] = (char)character;
    pane->field[n + 1] = 0;
    if (osk_grid(pane)) {
        pane->notice[0] = 0;
        if (page == GUIDE_PAGE_CREATE) {
            pane_level(pane)->selected = 0;
            pane->osk_menu_focus = 0;
        }
    }
    changed(fx);
    return 1;
}

// Controller-only shortcuts. On other pages the guide ignores these buttons.
enum { OSK_ERASE = GUIDE_KEY_SCROLL_DOWN + 1, OSK_SHIFT, OSK_SUBMIT };

static void osk_move(guide_pane *pane, int key, guide_effects *fx)
{
    int row = pane->osk_key / OSK_COLUMNS, col = pane->osk_key % OSK_COLUMNS;
    if (key == GUIDE_KEY_UP || key == GUIDE_KEY_DOWN) {
        row = (row + (key == GUIDE_KEY_UP ? OSK_ROWS - 1 : 1)) % OSK_ROWS;
        guide_sound_post(GUIDE_SOUND_VERTICAL_NAVIGATION);
    } else {
        col = (col + (key == GUIDE_KEY_LEFT ? OSK_COLUMNS - 1 : 1)) % OSK_COLUMNS;
        guide_sound_post(GUIDE_SOUND_HORIZONTAL_NAVIGATION);
    }
    pane->osk_key = row * OSK_COLUMNS + col;
    changed(fx);
}

// Translate a controller press into the ordinary field action. Navigation, Shift and Done act here and consume it.
static int osk_pad_key(int pane_index, int key, unsigned long *character, int *sound, guide_effects *fx)
{
    guide_pane *pane = &g_guide.panes[pane_index];
    const char *grid = osk_grid(pane);
    if (!grid)
        return key;
    const int direction = dpad_of_key(key);
    if (direction < 0) {
        switch (key) {
        case GUIDE_KEY_ACCEPT:
            *character = (unsigned char)grid[pane->osk_key];
            *sound = GUIDE_SOUND_A_BUTTON;
            break;
        case OSK_ERASE: *character = '\b'; break;
        case OSK_SHIFT: *character = '^'; break;
        case GUIDE_KEY_NEXT_TAB:
            if (pane_level(pane)->page != GUIDE_PAGE_CREATE || !port_live_enabled() || signin_online_only())
                return key;
            pane_level(pane)->selected = 1;
            choose(pane_index, fx);
            pane_level(pane)->selected = 0;
            return -1;
        case OSK_SUBMIT: *character = '\r'; break;
        default: return key;
        }
    }
    if (g_guide.focus != pane_index || pane->osk_menu_focus) {
        g_guide.focus = pane_index; // physical typing follows the controller editing this pane
        pane->osk_menu_focus = 0;
        changed(fx);
    }
    if (direction >= 0) {
        osk_move(pane, key, fx);
        return -1;
    }
    switch (*character) {
    case '^':
        pane->osk_shift = !pane->osk_shift;
        changed(fx);
        guide_sound_post(GUIDE_SOUND_A_BUTTON);
        return -1;
    case '\r':
        // Done always chooses the primary action, even when the mouse selected Paste.
        pane_level(pane)->selected = 0;
        choose(pane_index, fx);
        return -1;
    case '\b': return GUIDE_KEY_ERASE;
    case '\t': return GUIDE_KEY_PASTE;
    default: return GUIDE_KEY_CHARACTER;
    }
}

static int guide_button_event(unsigned button);

int guide_host_navigation_key(int code, int shift)
{
    // Printable keys arrive as text, where the focused field gets first use of them.
    if ((code >= k_port_key_a && code <= k_port_key_z) || code == k_port_key_space || code == k_port_key_grave)
        return -1;
    if (port_kbm_guide_button(k_kbm_guide_text, code) == GUIDE_PAD_X) return GUIDE_KEY_ERASE;
    if (code == k_port_key_tab) return shift ? GUIDE_KEY_PREVIOUS_TAB : GUIDE_KEY_NEXT_TAB;
    return guide_button_event(port_kbm_guide_button(k_kbm_guide, code));
}

static int guide_character_event(unsigned long character)
{
    if (character > 127)
        return -1;
    char c = (char)character;
    int code;
    switch (c) {
    case ' ': code = k_port_key_space; break;
    case '`': code = k_port_key_grave; break;
    default: code = port_kbm_code_of(&c, 1); break;
    }
    return guide_button_event(port_kbm_guide_button(k_kbm_guide, code));
}

void guide_host_footer(char *text, unsigned long capacity, int closes)
{
    copy(text, capacity, port_input_guide_button_label(k_kbm_guide, GUIDE_PAD_A));
    append(text, capacity, ": Select   ");
    append(text, capacity, port_input_guide_button_label(k_kbm_guide, GUIDE_PAD_B));
    append(text, capacity, closes ? ": Close" : ": Back");
}

// A key (guide_key, or a controller's button as one: `keyboard` 0) for pane `pane_index`, with the sound Halo 3's
// window manager plays for its input when it did something (window_manager_play_input_sound; guide.h).
static void act(int pane_index, int key, unsigned long character, int keyboard, guide_effects *fx)
{
    if (!g_guide.open || g_guide.working || pane_index < 0 || pane_index >= GUIDE_PANES ||
        !g_guide.panes[pane_index].active)
        return;
    guide_pane *pane = &g_guide.panes[pane_index];
    const int field = text_page(pane_level(pane)->page);
    if (key == GUIDE_KEY_CHARACTER && !field)
        key = guide_character_event(character);
    if (key == GUIDE_KEY_ERASE && !field) // Backspace outside a text field: B
        key = GUIDE_KEY_BACK;
    int sound = -1;
    if (!keyboard) {
        key = osk_pad_key(pane_index, key, &character, &sound, fx);
        if (key < 0)
            return;
    }
    if (pane_level(pane)->page == GUIDE_PAGE_SIGNIN_GRID) {
        guide_level *level = pane_level(pane);
        if (level->selected < 0 || level->selected >= GUIDE_PANES)
            level->selected = 0;
        switch (key) {
        case GUIDE_KEY_UP:
        case GUIDE_KEY_DOWN:
            level->selected ^= 2;
            pane->notice[0] = 0;
            changed(fx);
            sound = GUIDE_SOUND_VERTICAL_NAVIGATION;
            break;
        case GUIDE_KEY_LEFT:
        case GUIDE_KEY_RIGHT:
            level->selected ^= 1;
            pane->notice[0] = 0;
            changed(fx);
            sound = GUIDE_SOUND_HORIZONTAL_NAVIGATION;
            break;
        case GUIDE_KEY_PREVIOUS_TAB:
        case GUIDE_KEY_NEXT_TAB:
        case GUIDE_KEY_SCROLL_UP:
        case GUIDE_KEY_SCROLL_DOWN: {
            const int step = (key == GUIDE_KEY_PREVIOUS_TAB || key == GUIDE_KEY_SCROLL_UP) ? GUIDE_PANES - 1 : 1;
            level->selected = (level->selected + step) % GUIDE_PANES;
            pane->notice[0] = 0;
            changed(fx);
            sound = GUIDE_SOUND_HORIZONTAL_NAVIGATION;
            break;
        }
        case GUIDE_KEY_ACCEPT:
            choose(pane_index, fx);
            break;
        case OSK_SHIFT: { // Gamepad Y / keyboard Y: quick sign-out of the focused signed-in slot
            const unsigned long slot = (unsigned long)level->selected;
            port_profile_user_info info;
            if (port_profile_user(slot, &info) && info.kind != PORT_SIGNIN_NONE) {
                char name[GUIDE_LABEL];
                user_name(slot, name);
                unsigned long bits = 0;
                port_profile_sign_out(slot, &bits);
                signin_changed(bits);
                copy(pane->notice, sizeof(pane->notice), name);
                append(pane->notice, sizeof(pane->notice), " signed out.");
                changed(fx);
                sound = GUIDE_SOUND_A_BUTTON;
            }
            break;
        }
        case GUIDE_KEY_BACK:
            back(pane_index, fx);
            sound = GUIDE_SOUND_B_BUTTON;
            break;
        case GUIDE_KEY_CLOSE:
            end_request(fx, GUIDE_RESULT_CANCELLED, 0);
            sound = GUIDE_SOUND_START_BUTTON;
            break;
        default:
            break;
        }
        guide_sound_post(sound);
        return;
    }
    switch (key) {
    case GUIDE_KEY_UP:
    case GUIDE_KEY_DOWN:
        if (move_selection(pane_index, key == GUIDE_KEY_UP ? -1 : 1, 1, fx))
            sound = GUIDE_SOUND_VERTICAL_NAVIGATION;
        break;
    case GUIDE_KEY_SCROLL_UP:
    case GUIDE_KEY_SCROLL_DOWN:
        if (move_selection(pane_index, key == GUIDE_KEY_SCROLL_UP ? -1 : 1, 0, fx))
            sound = GUIDE_SOUND_VERTICAL_NAVIGATION;
        break;
    case GUIDE_KEY_PAGE_UP:
    case GUIDE_KEY_PAGE_DOWN:
        if (page_selection(pane_index, key == GUIDE_KEY_PAGE_DOWN, fx))
            sound = key == GUIDE_KEY_PAGE_UP ? GUIDE_SOUND_LEFT_TRIGGER : GUIDE_SOUND_RIGHT_TRIGGER;
        break;
    case GUIDE_KEY_LEFT:
    case GUIDE_KEY_RIGHT:
    {
        if (keyboard) { // the panes side by side
            if (next_pane(key == GUIDE_KEY_LEFT ? -1 : 1, fx))
                sound = GUIDE_SOUND_HORIZONTAL_NAVIGATION;
        } else if (g_guide.focus != pane_index) { // a controller's own pane: the window's keys follow it, silently
            g_guide.focus = pane_index;
            changed(fx);
        }
        break;
    }
    case GUIDE_KEY_PREVIOUS_TAB:
    case GUIDE_KEY_NEXT_TAB:
        if (switch_tab(pane_index, key == GUIDE_KEY_PREVIOUS_TAB ? -1 : 1, keyboard, fx))
            sound = key == GUIDE_KEY_PREVIOUS_TAB ? GUIDE_SOUND_LEFT_BUMPER : GUIDE_SOUND_RIGHT_BUMPER;
        break;
    case GUIDE_KEY_ACCEPT:
        choose(pane_index, fx); // its own sound: a_button, or error for a disabled item
        break;
    case GUIDE_KEY_BACK:
        back(pane_index, fx);
        sound = GUIDE_SOUND_B_BUTTON;
        break;
    case GUIDE_KEY_CLOSE: // the Guide button: it closes the guide as Start closes the start menu
        end_request(fx, GUIDE_RESULT_CANCELLED, 0);
        sound = GUIDE_SOUND_START_BUTTON;
        break;
    case GUIDE_KEY_ERASE:
        if (pane->field[0] != 0) {
            if (pane_level(pane)->page == GUIDE_PAGE_KEYBOARD && g_guide.keyboard_highlight) {
                pane->field[0] = 0;
                g_guide.keyboard_highlight = 0;
            } else {
                pane->field[text_length(pane->field) - 1] = 0;
            }
            if (osk_grid(pane))
                pane->notice[0] = 0;
            changed(fx);
        }
        break;
    case GUIDE_KEY_CHARACTER:
        if (type_character(pane_index, character, fx) == 0)
            sound = GUIDE_SOUND_ERROR;
        break;
    case GUIDE_KEY_PASTE: // the clipboard is read once the lock is released
        if (field) {
            fx->paste_pane = pane_index;
            fx->session = g_guide.session;
            g_guide.working = 1;
        }
        break;
    default:
        break;
    }
    guide_sound_post(sound);
}

// ---- the controllers and the window's keys (under the lock) ----

// The window's arrow keys, as a D-pad, at `now`: the key a held one gives (direction_step), acted on.
static void keys_step(unsigned long now, guide_effects *fx)
{
    const int key = direction_step(&g_guide.key_repeat, &g_guide.keys, 0, 0, now);
    if (key >= 0)
        act(g_guide.focus, key, 0, 1, fx);
}

// Every key and button is up (a new opening of the guide, the window's focus lost): nothing repeats.
static void keys_reset(void)
{
    __builtin_memset(&g_guide.keys, 0, sizeof(g_guide.keys));
    __builtin_memset(&g_guide.key_repeat, 0, sizeof(g_guide.key_repeat));
}

// ---- after the lock ----

static void trace_view(void)
{
    static guide_view view; // the trace's (under trace_busy)
    static volatile char trace_busy;
    while (__atomic_test_and_set(&trace_busy, __ATOMIC_ACQUIRE))
        port_spin_wait_hint();
    guide_view_get(&view);
    static char line[GUIDE_TEXT * 4];
    if (!view.open) {
        port_write_error("guide: closed\n");
    }
    for (int p = 0; p < view.pane_count; p++) {
        const guide_view_pane *pane = &view.panes[p];
        if (pane->page == GUIDE_PAGE_WRITE || pane->page == GUIDE_PAGE_LETTER ||
            pane->page == GUIDE_PAGE_MEMBER || pane->page == GUIDE_PAGE_OFFER ||
            (pane->page == GUIDE_PAGE_BLADE && (pane->page_arg == GUIDE_BLADE_MESSAGES ||
                                                pane->page_arg == GUIDE_BLADE_PARTY))) {
            port_write_error("guide: private social page\n");
            continue;
        }
        copy(line, sizeof(line), "guide: [");
        append(line, sizeof(line), pane->heading);
        append(line, sizeof(line), ": ");
        append(line, sizeof(line), pane->status);
        append(line, sizeof(line), pane->focused ? "]* " : "] ");
        append(line, sizeof(line), pane->title);
        if (pane->body[0] != 0) {
            append(line, sizeof(line), " -- ");
            append(line, sizeof(line), pane->body);
        }
        if (pane->has_field) {
            append(line, sizeof(line), " [");
            append(line, sizeof(line), pane->field);
            append(line, sizeof(line), pane->field_readonly ? "]" : "_]");
        }
        for (int i = 0; i < pane->item_count; i++) {
            append(line, sizeof(line), i == pane->selected ? " | > " : " | ");
            if (pane->items[i].checked)
                append(line, sizeof(line), "* ");
            append(line, sizeof(line), pane->items[i].text);
            if (pane->items[i].detail[0] != 0) {
                append(line, sizeof(line), " (");
                append(line, sizeof(line), pane->items[i].detail);
                append(line, sizeof(line), ")");
            }
            if (!pane->items[i].enabled)
                append(line, sizeof(line), " [x]");
        }
        if (pane->hint[0] != 0) {
            append(line, sizeof(line), " -- ");
            append(line, sizeof(line), pane->hint);
        }
        for (char *c = line; *c != 0; c++)
            if (*c == '\n')
                *c = ' ';
        append(line, sizeof(line), "\n");
        port_write_error(line);
    }
    __atomic_clear(&trace_busy, __ATOMIC_RELEASE);
}

static void run_effects_now(guide_effects *fx);

static const char *live_failure_notice(const port_live_auth_result *result)
{
    switch (result->status) {
    case PORT_LIVE_AUTH_GAMERTAG_TAKEN:
        return "That gamertag is already taken. Choose another name.";
    case PORT_LIVE_AUTH_INVALID_GAMERTAG:
        return "Enter a Halo 3 Online gamertag with 1 to 15 letters, digits or spaces.";
    case PORT_LIVE_AUTH_TOKEN_REJECTED:
        return "The saved Live token was rejected. Retry or choose another profile.";
    case PORT_LIVE_AUTH_PROFILE_HAS_ACCOUNT:
    case PORT_LIVE_AUTH_UPGRADE_REQUIRED:
        return result->detail;
    case PORT_LIVE_AUTH_RATE_LIMITED:
        return "Rate limited. Wait a moment and try again.";
    case PORT_LIVE_AUTH_UNREACHABLE:
        return "Could not reach Halo 3 Online. Check your connection and try again.";
    case PORT_LIVE_AUTH_STORAGE_ERROR:
        return result->detail;
    default:
        return "The Halo 3 Online server could not sign you in. Try again later.";
    }
}

static void live_connect_done(unsigned int user_index, unsigned int generation, void *context)
{
    const unsigned long session = (unsigned long)(__SIZE_TYPE__)context;
    guide_effects fx;
    effects_init(&fx);
    guide_lock();
    port_live_auth_result result;
    if (!port_live_user_auth_result(user_index, generation, &result)) {
        guide_unlock();
        return;
    }
    const int ok = result.status == PORT_LIVE_AUTH_OK || result.status == PORT_LIVE_AUTH_RENAMED_SUFFIX;
    if (ok)
        signin_changed(1ul << user_index);
    int target_pane = (int)user_index;
    for (int i = 0; i < GUIDE_PANES; i++) {
        if (g_guide.panes[i].active && g_guide.panes[i].awaiting_live && pane_user(i) == user_index) {
            target_pane = i;
            break;
        }
    }
    guide_pane *pane = &g_guide.panes[target_pane];
    if (g_guide.open && g_guide.session == session && pane->awaiting_live) {
        pane->awaiting_live = 0;
        if (ok) {
            show_signed_in(target_pane, &fx);
        } else {
            guide_sound_post(GUIDE_SOUND_ERROR);
            if (result.status == PORT_LIVE_AUTH_GAMERTAG_TAKEN && pane_level(pane)->page != GUIDE_PAGE_LIVE_CONNECT) {
                push_page(target_pane, GUIDE_PAGE_LIVE_CONNECT, 0, &fx);
                copy(pane->notice, sizeof(pane->notice), pane->field);
                append(pane->notice, sizeof(pane->notice), " is taken on Halo 3 Online. Pick an online gamertag:");
            } else {
                copy(pane->notice, sizeof(pane->notice), live_failure_notice(&result));
            }
        }
        changed(&fx);
    } else if (ok && g_guide.open) {
        changed(&fx);
    }
    guide_unlock();
    run_effects_now(&fx);
}

// Publish a validated file to saved_game_files_update. Never manipulate the
// game's catalogue from the Guide worker or hold the Guide lock during I/O.
static void blam_finish(const char *status)
{
    guide_lock();
    blam.status = status;
    blam.busy = 0;
    guide_unlock();
}

static void blam_transfer(void)
{
    blam_payload payload = {0};
    if (!blam_download(&blam.file, &payload)) {
        blam_finish("Download failed or unsupported file. Try again or open on the web.");
        return;
    }
    if (blam_film(&blam.file) && !blam_prepare_film(&blam.file, &payload)) {
        char path[PORT_STORAGE_PATH], name[64];
        copy(name, sizeof(name), "blam/");
        append(name, sizeof(name), blam.file.id);
        append(name, sizeof(name), blam.file.type == 11 ? ".film" : ".clip");
        unsigned long error = port_storage_data_file(name, path)
            ? port_host_create_file_atomic(path, payload.data, payload.size) : 3;
        blam_release(&payload);
        blam_finish(error && error != 183 ? "Could not save the Xbox recording." :
                    blam.file.type == 12 ? "No compatible match for this clip. Xbox file saved in blam/."
                                         : "Unsupported replay. Xbox file saved in blam/.");
        return;
    }
    blam.payload = payload;
    __atomic_store_n(&blam.ready, 1, __ATOMIC_RELEASE);
}

PORT_MS_ABI unsigned char *port_blam_take(unsigned *user, unsigned *size)
{
    if (!__atomic_load_n(&blam.ready, __ATOMIC_ACQUIRE)) return 0;
    __atomic_store_n(&blam.ready, 0, __ATOMIC_RELAXED);
    if (port_profile_user_serial(blam.user) != blam.serial) {
        blam_release(&blam.payload);
        blam_finish("Profile changed. File was not installed.");
        return 0;
    }
    *user = blam.user;
    *size = blam.payload.size;
    return blam.payload.data;
}

PORT_MS_ABI void port_blam_complete(int result)
{
    blam_release(&blam.payload);
    blam_finish(result == 1 && blam_film(&blam.file) ? "Installed in Theater."
                : result == 4 ? "This replay version is incompatible with Theater."
                : result == 3 ? "Install the original map before importing this film."
                : result == 1 ? "Installed in your profile."
                : result == 2 ? "A file with this name already exists."
                : "Could not install. Check profile storage and file compatibility.");
}

// Does the effects in `fx` on this thread (each slow one, below, on the worker).
static void run_effects_now(guide_effects *fx)
{
    if (fx->blam_download) blam_transfer();
    if (fx->blam_page_number) {
        blam_page results;
        guide_lock();
        int current = blam.generation == fx->blam_generation;
        guide_unlock();
        if (current) {
            int ok = blam_fetch(fx->blam_category, fx->blam_page_number, fx->blam_search, &results);
            guide_lock();
            if (blam.generation == fx->blam_generation) {
                if (ok) blam.results = results;
                blam.failed = !ok;
                blam.loading = 0;
            }
            guide_unlock();
        }
    }
    if (fx->blam_url[0] && !guide_host_open_file_url(fx->blam_url)) {
        guide_lock();
        blam.browser_failed = 1;
        guide_unlock();
    }
    for (;;) {
        if (fx->connect_live_pane >= 0) {
            const int pane_index = fx->connect_live_pane;
            const unsigned long user = fx->connect_live_user;
            fx->connect_live_pane = -1;
            const int started = port_live_connect_user_async((unsigned int)user, fx->connect_live_profile,
                fx->connect_live_name, fx->connect_live_generation, live_connect_done, (void *)(__SIZE_TYPE__)fx->session);
            if (started != 0) {
                guide_lock();
                if (g_guide.open && g_guide.session == fx->session && g_guide.panes[pane_index].awaiting_live &&
                    fx->connect_live_generation == port_live_user_generation((unsigned int)user)) {
                    g_guide.panes[pane_index].awaiting_live = 0;
                    guide_sound_post(GUIDE_SOUND_ERROR);
                    copy(g_guide.panes[pane_index].notice, sizeof(g_guide.panes[pane_index].notice),
                         "Could not start Halo 3 Online sign-in.");
                    changed(fx);
                }
                guide_unlock();
            }
            continue;
        }
        if (fx->create_pane >= 0) {
            const int pane_index = fx->create_pane;
            const unsigned long user = fx->create_user;
            char name[PORT_PROFILE_GAMERTAG_MAX + 1];
            copy(name, sizeof(name), fx->create_name);
            fx->create_pane = -1;
            const int online = fx->create_online;
            port_live_account account;
            port_live_auth_result auth = { 0 };
            unsigned long index = 0;
            unsigned long error = online ? port_profile_create_error(name) : 0;
            const int rejected = online && !error && !port_live_prepare_profile(name, &account, &auth);
            if (!error && !rejected)
                error = port_profile_create(name, &index);
            int activated = 0;
            guide_lock();
            if (g_guide.open && g_guide.session == fx->session) {
                guide_pane *pane = &g_guide.panes[pane_index];
                g_guide.working = 0;
                if (rejected) {
                    guide_sound_post(GUIDE_SOUND_ERROR);
                    copy(pane->notice, sizeof(pane->notice),
                        auth.status == PORT_LIVE_AUTH_UNREACHABLE && !signin_online_only()
                        ? "Could not reach Halo 3 Online. Try again or choose Offline Only." : live_failure_notice(&auth));
                } else if (error) {
                    error_notice(pane, "Cannot create the profile", error);
                } else {
                    unsigned long bits = 0;
                    error = port_profile_sign_in(user, index, &bits);
                    if (error) {
                        error_notice(pane, "Cannot sign in", error);
                    } else {
                        if (online)
                            activated = port_live_activate_profile((unsigned int)user,
                                port_live_user_generation((unsigned int)user), name, &account, &auth);
                        signed_in(pane_index, bits, fx);
                    }
                }
                changed(fx);
            }
            guide_unlock();
            if (activated)
                port_live_finish_signin((unsigned int)user);
            continue;
        }
        if (fx->load_achievements >= 0) {
            // One load at a time (loaded[] is shared by every thread that runs effects). What it read is kept only for
            // the session that asked and for the sign-in it was read for; a sign-in that changed meanwhile reads again.
            static guide_achievement loaded[GUIDE_ITEMS];
            static volatile char loading;
            const int user = fx->load_achievements;
            fx->load_achievements = -1;
            while (__atomic_test_and_set(&loading, __ATOMIC_ACQUIRE))
                port_spin_wait_hint();
            const unsigned long serial = port_profile_user_serial((unsigned long)user);
            const unsigned long count = port_guide_achievements((unsigned long)user, loaded, GUIDE_ITEMS);
            guide_lock();
            if (g_guide.open && g_guide.session == fx->session) {
                if (serial == port_profile_user_serial((unsigned long)user)) {
                    __builtin_memcpy(g_guide.achievements, loaded, sizeof(loaded[0]) * count);
                    g_guide.achievement_count = count;
                    g_guide.achievements_user = user;
                    g_guide.achievements_serial = serial;
                    changed(fx);
                } else {
                    fx->load_achievements = user;
                }
            }
            guide_unlock();
            __atomic_clear(&loading, __ATOMIC_RELEASE);
            continue;
        }
        if (fx->paste_pane >= 0) {
            const int pane_index = fx->paste_pane;
            fx->paste_pane = -1;
            char text[PORT_CLIPBOARD_MAX];
            const int got = port_clipboard_get(text, sizeof(text));
            guide_lock();
            guide_pane *pane = &g_guide.panes[pane_index];
            if (g_guide.open && g_guide.session == fx->session) {
                g_guide.working = 0;
                const int page = pane->active ? pane_level(pane)->page : -1;
                if (text_page(page)) {
                    int taken = 0;
                    for (const char *c = text; got && *c != 0; c++)
                        taken += type_character(pane_index, (unsigned char)*c, fx) > 0;
                    copy(pane->notice, sizeof(pane->notice), taken ? "" :
                         got ? "No more text can be pasted here." : "The clipboard is empty.");
                    if (!taken)
                        guide_sound_post(GUIDE_SOUND_ERROR);
                    changed(fx);
                }
            }
            guide_unlock();
            continue;
        }
        if (fx->load_friends) {
            fx->load_friends = 0;
            static port_live_friend loaded[GUIDE_ITEMS]; // one read at a time (shared by the threads running effects)
            static volatile char reading;
            while (__atomic_test_and_set(&reading, __ATOMIC_ACQUIRE))
                port_spin_wait_hint();
            unsigned int count = 0;
            const int result = port_live_friends(loaded, GUIDE_ITEMS, &count);
            guide_lock();
            if (g_guide.open && g_guide.session == fx->session) {
                g_guide.friends_state = result == 0                       ? k_friends_read
                                        : result == PORT_LIVE_UNSUPPORTED ? k_friends_unsupported
                                                                          : k_friends_failed;
                g_guide.friend_count = result == 0 ? count : 0;
                __builtin_memcpy(g_guide.friends, loaded, sizeof(loaded[0]) * g_guide.friend_count);
                // a list that got shorter while a page showed it: the selection stays on the list
                for (int i = 0; i < GUIDE_PANES; i++) {
                    guide_pane *pane = &g_guide.panes[i];
                    if (!pane->active || pane->depth == 0 || pane_level(pane)->page != GUIDE_PAGE_BLADE)
                        continue;
                    const int blade = pane_level(pane)->arg;
                    if (blade != GUIDE_BLADE_FRIENDS && blade != GUIDE_BLADE_INVITE &&
                        blade != GUIDE_BLADE_COMPOSE && blade != GUIDE_BLADE_PARTY_PICK)
                        continue;
                    const int items = build_items(i, g_items);
                    if (blade == GUIDE_BLADE_COMPOSE && g_guide.request.xuid)
                        for (int j=0;j<items;j++)
                            if (g_guide.friends[g_items[j].arg].xuid == g_guide.request.xuid)
                                pane_level(pane)->selected = j;
                    if (pane_level(pane)->selected >= items)
                        pane_level(pane)->selected = items > 0 ? items - 1 : 0;
                }
                changed(fx);
            }
            guide_unlock();
            __atomic_clear(&reading, __ATOMIC_RELEASE);
            continue;
        }
        if (fx->invite_pane >= 0) {
            const int pane_index = fx->invite_pane;
            fx->invite_pane = -1;
            port_live_friend to;
            __builtin_memset(&to, 0, sizeof(to));
            guide_lock();
            if (g_guide.open && g_guide.session == fx->session)
                to = g_guide.panes[pane_index].friend_;
            guide_unlock();
            port_invite_lobby lobby;
            const char *why = "";
            const int result = !port_invite_current_lobby(&lobby, &why) ? 1
                               : to.xuid == 0                            ? -1
                                    : port_live_invite_send(to.xuid, lobby.session, lobby.session_class);
            guide_lock();
            guide_pane *pane = &g_guide.panes[pane_index];
            if (g_guide.open && g_guide.session == fx->session) {
                g_guide.working = 0;
                if (result == 0) {
                    copy(pane->notice, sizeof(pane->notice), "Invite sent to ");
                    append(pane->notice, sizeof(pane->notice), to.gamertag);
                    append(pane->notice, sizeof(pane->notice), ".");
                } else {
                    static const char k_unsupported[] =
                        "This Live server does not support game invites.";
                    static const char k_unreached[] =
                        "The invite could not be sent: the Live server could not be reached.";
                    copy(pane->notice, sizeof(pane->notice),
                         result == 1 ? why : result == PORT_LIVE_UNSUPPORTED ? k_unsupported : k_unreached);
                    guide_sound_post(GUIDE_SOUND_ERROR);
                }
                changed(fx);
            }
            guide_unlock();
            continue;
        }
        if (fx->friend_pane >= 0) {
            // a friend request sent, answered or taken back, or a friend removed (Live: HTTP)
            const int pane_index = fx->friend_pane, action = fx->friend_action;
            fx->friend_pane = -1;
            port_live_friend who;
            char detail[GUIDE_LABEL * 2];
            const int result =
                port_live_friend_action(action, fx->friend_xuid, fx->friend_name, &who, detail, sizeof(detail));
            guide_lock();
            guide_pane *pane = &g_guide.panes[pane_index];
            if (g_guide.open && g_guide.session == fx->session) {
                g_guide.working = 0;
                pane->confirm = 0;
                if (result == 0) {
                    const char *name = who.gamertag[0] != 0 ? who.gamertag
                                       : fx->friend_name[0] != 0 ? fx->friend_name
                                                                 : "that player";
                    // back from the player's page or the add friend page to the list, which is read again
                    const int page = pane->active ? pane_level(pane)->page : -1;
                    if ((page == GUIDE_PAGE_FRIEND || page == GUIDE_PAGE_ADD_FRIEND) && pane->depth > 1) {
                        pane->depth--;
                        pane_level(pane)->selected = 0;
                    }
                    if (who.kind == PORT_LIVE_FRIEND) {
                        copy(pane->notice, sizeof(pane->notice), "You and ");
                        append(pane->notice, sizeof(pane->notice), name);
                        append(pane->notice, sizeof(pane->notice), " are friends now.");
                    } else {
                        copy(pane->notice, sizeof(pane->notice),
                             who.kind == PORT_LIVE_FRIEND_SENT        ? "Friend request sent to "
                             : action == PORT_LIVE_FRIEND_DECLINE     ? "Declined the friend request from "
                             : fx->friend_xuid != 0 && action == PORT_LIVE_FRIEND_REMOVE &&
                                       pane->friend_.kind == PORT_LIVE_FRIEND_SENT
                                 ? "Took back the friend request to "
                                 : "Removed ");
                        append(pane->notice, sizeof(pane->notice), name);
                        append(pane->notice, sizeof(pane->notice), ".");
                    }
                    friends_reload(fx);
                } else {
                    copy(pane->notice, sizeof(pane->notice),
                         result == PORT_LIVE_REFUSED && detail[0] != 0 ? detail
                         : result == PORT_LIVE_UNSUPPORTED             ? "This Live server takes no friend requests."
                                                                       : "The Live server could not be reached.");
                    guide_sound_post(GUIDE_SOUND_ERROR);
                }
                changed(fx);
            }
            guide_unlock();
            continue;
        }
        if (fx->decline_id[0] != 0) {
            char id[PORT_INVITE_ID];
            copy(id, sizeof(id), fx->decline_id);
            fx->decline_id[0] = 0;
            port_invite_answered(id, 0); // Live is told (HTTP)
            continue;
        }
        if (fx->accept_pane >= 0) {
            // checked now (whether the user can join it may need Live); accepted once the guide has closed
            const int pane_index = fx->accept_pane;
            fx->accept_pane = -1;
            const int error = port_invite_check((unsigned long)pane_index, &fx->accept);
            guide_lock();
            if (g_guide.open && g_guide.session == fx->session) {
                g_guide.working = 0;
                if (error != PORT_INVITE_OK) {
                    copy(g_guide.panes[pane_index].notice, sizeof(g_guide.panes[pane_index].notice),
                         port_invite_error_message(error));
                    guide_sound_post(GUIDE_SOUND_ERROR);
                    changed(fx);
                } else {
                    fx->accepted = 1;
                    fx->accept_user = (unsigned long)pane_index;
                    end_request(fx, GUIDE_RESULT_CHOSEN, 0); // the console's guide closes on Accept
                }
            }
            guide_unlock();
            continue;
        }
        break;
    }
    if (fx->ended) {
        port_xam_guide_end();
        if (fx->finished.kind == GUIDE_KIND_KEYBOARD && fx->finished.context != 0) {
            keyboard_ui_host_request *kb = (keyboard_ui_host_request *)fx->finished.context;
            if (kb->done != 0)
                kb->done(kb, fx->result == GUIDE_RESULT_CHOSEN ? 1 : 0);
        } else if (fx->finished.done != 0) {
            fx->finished.done(&fx->finished, fx->result, fx->value);
        }
    }
    if (fx->accepted) // XN_LIVE_INVITE_ACCEPTED after the guide's XN_SYS_UI (0)
        port_invite_accept(fx->accept_user, &fx->accept);
    if (fx->changed) {
        if (trace_on())
            trace_view();
        guide_host_wake();
    }
}

// ---- the worker ----
//
// The effects that wait on something outside the port run on a worker thread (guide_host_thread_start), never on the
// thread that acted: that is the game's (a controller's poll) or the window's (keys, clicks; for the in-game guide the
// presenting thread), and neither may stall for the network or another program. Slow are pasting (the X11 owner answers, or
// its deadline passes), Live's friends list, friend requests and invites sent, a decline told to Live, an accept's
// check (whether the user is on Live), enumerating/reopening the host microphone, and writing halo3.ini (flushed to the device). Their
// jobs queue under the lock, in order (so halo3.ini's writes follow the changes in the order they were made); one worker
// drains the queue and ends when it is empty (none waits idle). Each job checks, as before, that the opening of the
// guide that asked is still the one showing before it shows anything. Without a thread (or with the queue full) the
// acting thread does them itself.
#define GUIDE_JOBS 8

static struct {
    guide_effects jobs[GUIDE_JOBS]; // the oldest first
    unsigned count;
    int running;                    // a worker drains the queue
} g_worker; // under the lock

static int effects_slow(const guide_effects *fx)
{
    return fx->blam_download || fx->blam_page_number || fx->blam_url[0] || fx->load_achievements >= 0 || (fx->create_pane >= 0 && fx->create_online) ||
           fx->paste_pane >= 0 || fx->load_friends || fx->invite_pane >= 0 || fx->friend_pane >= 0 ||
           fx->decline_id[0] != 0 || fx->accept_pane >= 0;
}

// Moves the slow effects of `fx` to `job` (otherwise empty, of the same session).
static void effects_take_slow(guide_effects *fx, guide_effects *job)
{
    effects_init(job);
    job->session = fx->session;
    job->load_achievements = fx->load_achievements;
    fx->load_achievements = -1;
    job->create_pane = fx->create_pane;
    job->create_user = fx->create_user;
    job->create_online = fx->create_online;
    copy(job->create_name, sizeof(job->create_name), fx->create_name);
    fx->create_pane = -1;
    job->paste_pane = fx->paste_pane;
    job->load_friends = fx->load_friends;
    job->blam_download = fx->blam_download;
    fx->blam_download = 0;
    job->blam_page_number = fx->blam_page_number;
    job->blam_category = fx->blam_category;
    copy(job->blam_search, sizeof(job->blam_search), fx->blam_search);
    job->blam_generation = fx->blam_generation;
    copy(job->blam_url, sizeof(job->blam_url), fx->blam_url);
    fx->blam_page_number = 0;
    fx->blam_url[0] = 0;
    job->invite_pane = fx->invite_pane;
    job->friend_pane = fx->friend_pane;
    job->friend_action = fx->friend_action;
    job->friend_xuid = fx->friend_xuid;
    copy(job->friend_name, sizeof(job->friend_name), fx->friend_name);
    job->accept_pane = fx->accept_pane;
    job->accept = fx->accept;
    copy(job->decline_id, sizeof(job->decline_id), fx->decline_id);
    fx->paste_pane = fx->invite_pane = fx->friend_pane = fx->accept_pane = -1;
    fx->load_friends = 0;
    fx->decline_id[0] = 0;
}

static void worker_main(void *unused)
{
    (void)unused;
    static guide_effects job; // one worker at a time (g_worker.running)
    for (;;) {
        guide_lock();
        if (g_worker.count == 0) {
            g_worker.running = 0;
            guide_unlock();
            return;
        }
        job = g_worker.jobs[0];
        for (unsigned i = 1; i < g_worker.count; i++)
            g_worker.jobs[i - 1] = g_worker.jobs[i];
        g_worker.count--;
        guide_unlock();
        run_effects_now(&job);
    }
}

// What the lock's holder decided, once it is released: the slow effects to the worker, the rest at once.
static void run_effects(guide_effects *fx)
{
    if (fx->social_action)
        live_social_action(fx->social_action, fx->social_owner, fx->social_target, fx->social_id, fx->social_text);
    if (effects_slow(fx)) {
        int start = 0;
        guide_lock();
        if (g_worker.count < GUIDE_JOBS) {
            effects_take_slow(fx, &g_worker.jobs[g_worker.count++]);
            start = !g_worker.running;
            g_worker.running = 1;
        } else if (fx->blam_download || fx->blam_page_number || fx->blam_url[0]) {
            if (fx->blam_download) {
                fx->blam_download = blam.busy = 0;
                blam.status = "Service busy. Please try again.";
            }
            // Never fall back to blocking HTTPS or browser launch on the input thread.
            if (fx->blam_page_number && blam.generation == fx->blam_generation) {
                blam.loading = 0;
                blam.failed = 1;
            }
            if (fx->blam_url[0]) blam.browser_failed = 1;
            fx->blam_page_number = 0;
            fx->blam_url[0] = 0;
        }
        guide_unlock();
        if (start && !guide_host_thread_start(worker_main, 0))
            worker_main(0); // no thread: this one drains the queue
    }
    run_effects_now(fx);
}

// The native Start Menu owns navigation. Only immutable snapshots cross the worker lock.
PORT_MS_ABI unsigned port_blam_request(unsigned category, unsigned number, const char *query)
{
    guide_effects fx;
    effects_init(&fx);
    guide_lock();
    fx.blam_category = category;
    fx.blam_page_number = number;
    copy(fx.blam_search, sizeof(fx.blam_search), query);
    unsigned generation = fx.blam_generation = ++blam.generation;
    blam.loading = 1;
    blam.failed = 0;
    guide_unlock();
    run_effects(&fx);
    return generation;
}

PORT_MS_ABI int port_blam_poll(unsigned generation, blam_page *page)
{
    guide_lock();
    int result = generation != blam.generation || blam.failed ? -1 : blam.loading ? 0 : 1;
    if (result == 1) *page = blam.results;
    guide_unlock();
    return result;
}

PORT_MS_ABI const char *port_blam_action(unsigned user, const blam_file *file, int action)
{
    guide_effects fx;
    if (action == 1 || action == 2) effects_init(&fx);
    guide_lock();
    const char *status = 0;
    if (action == 2) {
        blam.browser_failed = 0;
        copy(fx.blam_url, sizeof(fx.blam_url), "https://blam.network/halo3/file/");
        append(fx.blam_url, sizeof(fx.blam_url), file->id);
    } else if (blam.busy) {
        status = blam.user == user && blam.file.unique == file->unique ?
            "Downloading from Blam Network..." : "Another download is in progress.";
    } else if (file->size > blam_size_limit(file)) {
        status = "File too large. Open on Blam Network.";
    } else if (action == 1) {
        port_profile_user_info info;
        if (!port_profile_user(user, &info) || info.kind != PORT_SIGNIN_PROFILE)
            status = "Sign in to a local profile to download files.";
        else {
            blam.file = *file;
            blam.user = user;
            blam.serial = info.serial;
            blam.status = "Downloading from Blam Network...";
            blam.busy = fx.blam_download = 1;
        }
    } else if (blam.user == user && blam.file.unique == file->unique)
        status = blam.status;
    if (action == 3) status = blam.browser_failed ? "Could not open your browser." : 0;
    // Only immediate validation failures need a pane-local notice.
    if (action == 1 && blam.busy) status = 0;
    guide_unlock();
    if (action == 2 || (action == 1 && fx.blam_download)) run_effects(&fx);
    return status;
}

// Screenshot previews for the Blam grid. They download on a thread of their own,
// so a page of previews never holds up browsing or an install. The menu pins an
// image while the game decodes it, and only unpinned images it has stopped asking
// for are replaced.
#define BLAM_THUMBS 32
#define BLAM_THUMB_STALE_MS 2000
enum { BLAM_THUMB_EMPTY, BLAM_THUMB_QUEUED, BLAM_THUMB_LOADING, BLAM_THUMB_READY, BLAM_THUMB_FAILED };
static struct {
    blam_file file;
    unsigned char *data; // the JPEG, lan_host pages of `size` bytes
    unsigned size, pins, order;
    unsigned long used;  // GetTickCount of the menu's last request
    int state;
} blam_thumbs[BLAM_THUMBS]; // under the guide lock
static unsigned blam_thumb_order;
static int blam_thumb_running;

static void blam_thumb_main(void *unused)
{
    (void)unused;
    for (;;) {
        guide_lock();
        const unsigned long now = GetTickCount();
        int pick = -1;
        for (int i = 0; i < BLAM_THUMBS; i++) {
            if (blam_thumbs[i].state != BLAM_THUMB_QUEUED) continue;
            // Left behind by a page change: no longer worth the download.
            if (now - blam_thumbs[i].used > BLAM_THUMB_STALE_MS) blam_thumbs[i].state = BLAM_THUMB_EMPTY;
            else if (pick < 0 || blam_thumbs[i].order < blam_thumbs[pick].order) pick = i;
        }
        if (pick < 0) {
            blam_thumb_running = 0;
            guide_unlock();
            return;
        }
        blam_file file = blam_thumbs[pick].file;
        blam_thumbs[pick].state = BLAM_THUMB_LOADING;
        guide_unlock();

        unsigned char *jpeg = 0;
        unsigned size = 0;
        blam_payload payload;
        if (blam_download(&file, &payload)) {
            // blam_unpack checked the scnd chunk: the JPEG runs from byte 696 to the _eof footer.
            size = payload.size - 17 - 696;
            jpeg = lan_host_pages_alloc(size);
            if (jpeg) __builtin_memcpy(jpeg, payload.data + 696, size);
            blam_release(&payload);
        }
        guide_lock();
        blam_thumbs[pick].data = jpeg;
        blam_thumbs[pick].size = jpeg ? size : 0;
        blam_thumbs[pick].state = jpeg ? BLAM_THUMB_READY : BLAM_THUMB_FAILED;
        guide_unlock();
    }
}

// 1: `data` holds the screenshot's JPEG until port_blam_thumb_release. 0: still downloading. -1: none.
PORT_MS_ABI int port_blam_thumb_acquire(const blam_file *file, const void **data, unsigned *size)
{
    if (file->type != 13 || !file->unique || !file->share || file->size > blam_size_limit(file)) return -1;
    int result = 0, start = 0;
    guide_lock();
    const unsigned long now = GetTickCount();
    int slot = -1, spare = -1;
    for (int i = 0; i < BLAM_THUMBS && slot < 0; i++) {
        const int state = blam_thumbs[i].state;
        if (state != BLAM_THUMB_EMPTY && blam_thumbs[i].file.unique == file->unique &&
            blam_thumbs[i].file.share == file->share)
            slot = i;
        else if (state == BLAM_THUMB_EMPTY) {
            if (spare < 0 || blam_thumbs[spare].state != BLAM_THUMB_EMPTY) spare = i;
        } else if ((state == BLAM_THUMB_READY || state == BLAM_THUMB_FAILED) && !blam_thumbs[i].pins &&
                   now - blam_thumbs[i].used > BLAM_THUMB_STALE_MS &&
                   (spare < 0 || (blam_thumbs[spare].state != BLAM_THUMB_EMPTY && blam_thumbs[i].used < blam_thumbs[spare].used)))
            spare = i;
    }
    if (slot >= 0) {
        blam_thumbs[slot].used = now;
        if (blam_thumbs[slot].state == BLAM_THUMB_READY) {
            blam_thumbs[slot].pins++;
            *data = blam_thumbs[slot].data;
            *size = blam_thumbs[slot].size;
            result = 1;
        } else if (blam_thumbs[slot].state == BLAM_THUMB_FAILED) {
            result = -1;
        }
        start = blam_thumbs[slot].state == BLAM_THUMB_QUEUED && !blam_thumb_running;
    } else if (spare >= 0) {
        if (blam_thumbs[spare].data) lan_host_pages_free(blam_thumbs[spare].data, blam_thumbs[spare].size);
        blam_thumbs[spare].file = *file;
        blam_thumbs[spare].data = 0;
        blam_thumbs[spare].size = blam_thumbs[spare].pins = 0;
        blam_thumbs[spare].order = ++blam_thumb_order;
        blam_thumbs[spare].used = now;
        blam_thumbs[spare].state = BLAM_THUMB_QUEUED;
        start = !blam_thumb_running;
    }
    if (start) blam_thumb_running = 1;
    guide_unlock();
    // Never download on the game thread: if no thread starts, the next request tries again.
    if (start && !guide_host_thread_start(blam_thumb_main, 0)) {
        guide_lock();
        blam_thumb_running = 0;
        guide_unlock();
    }
    return result;
}

PORT_MS_ABI void port_blam_thumb_release(const void *data)
{
    guide_lock();
    for (int i = 0; i < BLAM_THUMBS; i++) {
        if (blam_thumbs[i].data == data && blam_thumbs[i].pins) {
            blam_thumbs[i].pins--;
            break;
        }
    }
    guide_unlock();
}

// ---- requests ----

// A request that completes at once (nobody operates the guide): what the user would most likely have answered.
static unsigned long complete_at_once(const guide_request *request)
{
    if (!port_xam_guide_pulse())
        return GUIDE_ERROR_ACCESS_DENIED;
    guide_request finished = *request;
    int result = GUIDE_RESULT_CHOSEN;
    unsigned long value = 0, changed_bits = 0;
    switch (request->kind) {
    case GUIDE_KIND_SIGNIN:
        // every connected controller whose user is not signed in signs in to its own built-in profile (or the first
        // free one), unless only Live profiles may sign in (one pane: only the controller that asked)
        if ((request->flags & GUIDE_XSSUI_SHOWONLYONLINEENABLED) == 0) {
            for (unsigned long user = 0; user < PORT_PROFILE_USERS; user++) {
                if ((request->connected & (1ul << user)) == 0 || port_profile_signed_in(user))
                    continue;
                if (request->panes == 1 && user != request->user)
                    continue;
                const unsigned long count = port_profile_count();
                unsigned long bits = 0;
                if (user < count && port_profile_signed_in_on(user) < 0)
                    port_profile_sign_in(user, user, &bits);
                for (unsigned long profile = 0; profile < count && bits == 0; profile++)
                    if (port_profile_signed_in_on(profile) < 0)
                        port_profile_sign_in(user, profile, &bits);
                changed_bits |= bits;
            }
        } else if (!online_signin_complete(request)) {
            result = GUIDE_RESULT_CANCELLED;
        }
        break;
    case GUIDE_KIND_MESSAGE_BOX:
        value = request->focus < request->button_count ? request->focus : 0;
        break;
    case GUIDE_KIND_DEVICE_SELECTOR:
        result = GUIDE_RESULT_CANCELLED;
        for (unsigned long i = 0; i < request->device_count && result != GUIDE_RESULT_CHOSEN; i++)
            if (request->devices[i].selectable) {
                result = GUIDE_RESULT_CHOSEN;
                value = request->devices[i].id;
            }
        break;
    default:
        break;
    }
    port_xam_signin_changed(changed_bits);
    if (trace_on()) {
        static const char *const k_kinds[] = { "menu", "sign-in", "message box", "device selector", "page" };
        port_write_error("guide: (automatic) ");
        port_write_error(k_kinds[request->kind]);
        port_write_error(result == GUIDE_RESULT_CHOSEN ? " answered\n" : " cancelled\n");
    }
    if (finished.done != 0)
        finished.done(&finished, result, value);
    return GUIDE_ERROR_SUCCESS;
}

static void kbd_utf16_to_utf8(const unsigned short *from, char *to, unsigned long capacity)
{
    unsigned long out = 0;
    for (unsigned long i = 0; from != 0 && from[i] != 0 && out + 1 < capacity; i++) {
        const unsigned long code = from[i];
        if (code >= 0x20 && code < 0x7f)
            to[out++] = (char)code;
        else if (code >= 0x80 && code < 0x800 && out + 2 < capacity) {
            to[out++] = (char)(0xc0 | (code >> 6));
            to[out++] = (char)(0x80 | (code & 0x3f));
        } else if (code >= 0x800 && (code < 0xd800 || code > 0xdfff) && out + 3 < capacity) {
            to[out++] = (char)(0xe0 | (code >> 12));
            to[out++] = (char)(0x80 | ((code >> 6) & 0x3f));
            to[out++] = (char)(0x80 | (code & 0x3f));
        }
    }
    to[out] = 0;
}

PORT_MS_ABI unsigned int guide_open(const guide_request *request)
{
    if (request == 0 || request->user >= GUIDE_PANES || request->kind < GUIDE_KIND_MENU ||
        request->kind > GUIDE_KIND_KEYBOARD ||
        (request->kind == GUIDE_KIND_SIGNIN && request->panes != 1 && request->panes != 2 && request->panes != 4) ||
        (request->kind == GUIDE_KIND_BLADE && (request->blade < 0 || request->blade >= GUIDE_BLADE_COUNT)))
        return GUIDE_ERROR_INVALID_PARAMETER;
    if (!guide_interactive())
        return complete_at_once(request);
    if (!port_xam_guide_begin())
        return GUIDE_ERROR_ACCESS_DENIED;
    guide_effects fx;
    effects_init(&fx);
    guide_lock();
    g_guide.request = *request;
    guide_request *copy_of = &g_guide.request;
    if (copy_of->kind == GUIDE_KIND_MESSAGE_BOX && copy_of->button_count == 0) {
        copy(copy_of->buttons[0], GUIDE_LABEL, "OK");
        copy_of->button_count = 1;
    }
    if (copy_of->button_count > GUIDE_BUTTONS)
        copy_of->button_count = GUIDE_BUTTONS;
    if (copy_of->device_count > GUIDE_DEVICES)
        copy_of->device_count = GUIDE_DEVICES;
    __builtin_memset(g_guide.panes, 0, sizeof(g_guide.panes));
    g_guide.signins = 0;
    g_guide.working = 0;
    g_guide.windowed = 0;
    g_guide.focus = (int)request->user;
    g_guide.achievements_user = -1;
    g_guide.friends_state = k_friends_none;
    g_guide.friend_count = 0;
    g_guide.keyboard_max_length = GUIDE_FIELD - 1;
    g_guide.keyboard_password = 0;
    g_guide.keyboard_highlight = 0;
    keys_reset(); // a key held as the guide opens acts only once let go and pressed again
    g_guide.session++;
    __atomic_store_n(&g_guide.open, 1, __ATOMIC_RELEASE);
    for (int i = 0; i < GUIDE_PANES; i++) {
        guide_pane *pane = &g_guide.panes[i];
        pane->buttons = GUIDE_BUTTONS_UNKNOWN;
        pane->signin_user = -1;
        pane->active = i == (int)request->user;
        if (!pane->active)
            continue;
        int page = GUIDE_PAGE_MENU, blade = 0;
        switch (request->kind) {
        case GUIDE_KIND_SIGNIN:
            page = request->panes > 1 ? GUIDE_PAGE_SIGNIN_GRID : GUIDE_PAGE_SIGNIN;
            if (page == GUIDE_PAGE_SIGNIN)
                pane->signin_user = (int)request->user;
            break;
        case GUIDE_KIND_MESSAGE_BOX:
            page = GUIDE_PAGE_MESSAGE_BOX;
            blade = (int)(request->flags & GUIDE_MESSAGE_STARTUP_MOTD);
            break;
        case GUIDE_KIND_DEVICE_SELECTOR: page = GUIDE_PAGE_DEVICES; break;
        case GUIDE_KIND_BLADE: page = GUIDE_PAGE_BLADE; blade = request->blade; break;
        case GUIDE_KIND_KEYBOARD: page = GUIDE_PAGE_KEYBOARD; break;
        default: break;
        }
        push_page(i, page, blade, &fx);
        if (page == GUIDE_PAGE_KEYBOARD && request->context != 0) {
            const keyboard_ui_host_request *kb = (const keyboard_ui_host_request *)request->context;
            g_guide.keyboard_max_length = kb->max_length < GUIDE_FIELD - 1 ? kb->max_length : (unsigned int)(GUIDE_FIELD - 1);
            g_guide.keyboard_password = kb->password != 0;
            g_guide.keyboard_highlight = kb->highlight != 0;
            kbd_utf16_to_utf8(kb->default_text, pane->field, g_guide.keyboard_max_length + 1);
        }
        if (page == GUIDE_PAGE_SIGNIN_GRID)
            pane->stack[0].selected = (int)request->user;
        if (page == GUIDE_PAGE_MESSAGE_BOX && request->focus < copy_of->button_count)
            pane->stack[0].selected = (int)request->focus;
        if (page == GUIDE_PAGE_MENU && (request->flags & GUIDE_MENU_INVITE) != 0) {
            // the newest invite, over Messages (B goes back to the list, then the menu)
            port_invite newest;
            push_page(i, GUIDE_PAGE_BLADE, GUIDE_BLADE_MESSAGES, &fx);
            if (port_invite_inbox(&newest, 1) == 1) {
                pane->invite = newest;
                push_page(i, GUIDE_PAGE_INVITE, 0, &fx);
            }
        }
    }
    const unsigned long session = g_guide.session;
    // In-game when the game's renderer can draw it (the game window's keys and mouse reach it while it shows; decided
    // under the lock, so no later opening's decision is overwritten by this one's), else the guide's own window;
    // without a window the controllers operate it.
    const int ingame = guide_ingame_show(session);
    if (ingame && port_window_native_window() != 0)
        g_guide.windowed = 1;
    changed(&fx);
    guide_unlock();
    if (!ingame && guide_host_show(session)) {
        guide_lock();
        if (g_guide.session == session)
            g_guide.windowed = 1;
        guide_unlock();
    }
    run_effects(&fx);
    return GUIDE_ERROR_SUCCESS;
}

// Main-menu thread only. The Guide owns input, including the release of the button used for sign-in.
// A pending registration may complete after this screen goes away. Never interrupt a later menu or game.
PORT_MS_ABI void port_guide_startup_motd_update(int menu_ready)
{
    enum { waiting, shown, finished };
    static int state;
    if (!menu_ready) {
        if (state == finished)
            return;
        if (state != shown)
            port_live_cancel_startup_motd();
        else if (guide_showing()) {
            guide_effects fx;
            effects_init(&fx);
            guide_lock();
            if (g_guide.open && g_guide.request.kind == GUIDE_KIND_MESSAGE_BOX &&
                (g_guide.request.flags & GUIDE_MESSAGE_STARTUP_MOTD))
                end_request(&fx, GUIDE_RESULT_CANCELLED, 0);
            guide_unlock();
            run_effects(&fx);
        }
        state = finished;
        return;
    }
    if (state != waiting)
        return;
    const port_startup_motd *motd = port_live_startup_motd();
    if (!motd || guide_showing() || !guide_ingame_live())
        return;
    if (!guide_ingame_wanted() || !guide_interactive()) {
        port_live_cancel_startup_motd();
        state = finished;
        return;
    }
    for (unsigned int user = 0; user < GUIDE_PANES; ++user) {
        if (!port_live_user_signed_in(user) || port_live_user_xuid(user) != motd->xuid)
            continue;
        guide_request request = {0};
        request.kind = GUIDE_KIND_MESSAGE_BOX;
        request.flags = GUIDE_MESSAGE_STARTUP_MOTD;
        request.user = user;
        request.button_count = 1;
        copy(request.buttons[0], GUIDE_LABEL, "Continue");
        copy(request.title, GUIDE_LABEL, motd->title);
        copy(request.text, GUIDE_TEXT, motd->body);
        if (guide_open(&request) == GUIDE_ERROR_SUCCESS) {
            port_live_startup_motd_shown();
            state = shown;
        }
        return;
    }
}

PORT_MS_ABI int port_guide_show_keyboard(keyboard_ui_host_request *request, unsigned int user)
{
    if (request == 0)
        return (int)GUIDE_ERROR_INVALID_PARAMETER;
    if (!guide_interactive() || !guide_ingame_wanted())
        return -1;
    guide_request gr;
    __builtin_memset(&gr, 0, sizeof(gr));
    gr.kind = GUIDE_KIND_KEYBOARD;
    gr.user = user < GUIDE_PANES ? user : port_xam_last_used_controller();
    if (gr.user >= GUIDE_PANES)
        gr.user = 0;
    gr.context = request;
    kbd_utf16_to_utf8(request->title, gr.title, sizeof(gr.title));
    kbd_utf16_to_utf8(request->description, gr.text, sizeof(gr.text));
    return (int)guide_open(&gr);
}

int guide_button(unsigned long user)
{
    if (user >= GUIDE_PANES || !guide_interactive() || guide_showing())
        return 0;
    // Ignore Guide button presses during boot splash / loading screens before the in-game UI renderer is drawable
    // (never fall back to the separate host Guide window unless HALO3_GUIDE_RENDER=window).
    if (guide_ingame_wanted() && !guide_ingame_live())
        return 0;
    guide_request request;
    __builtin_memset(&request, 0, sizeof(request));
    request.kind = GUIDE_KIND_MENU;
    request.user = user;
    if (guide_toast_invite_showing()) // the console's Guide button opens the notification it shows
        request.flags |= GUIDE_MENU_INVITE;
    const int opened = guide_open(&request) == GUIDE_ERROR_SUCCESS;
    if (opened) // as Start opens the start menu
        guide_sound_post(GUIDE_SOUND_START_BUTTON);
    return opened;
}

// Halo 3's order for buttons that go down at one poll (event_manager_update): the first acts, the others are lost, and
// the stick and D-pad wait for a poll without one. -1: a button the guide has no use for (it still takes the poll).
static const struct {
    unsigned long button;
    int key;
} k_button_order[] = {
    { GUIDE_PAD_A, GUIDE_KEY_ACCEPT },
    { GUIDE_PAD_B, GUIDE_KEY_BACK },
    { GUIDE_PAD_X, OSK_ERASE },
    { GUIDE_PAD_Y, OSK_SHIFT },
    { GUIDE_PAD_LEFT_SHOULDER, GUIDE_KEY_PREVIOUS_TAB },
    { GUIDE_PAD_RIGHT_SHOULDER, GUIDE_KEY_NEXT_TAB },
    { GUIDE_PAD_START, OSK_SUBMIT },
    { GUIDE_PAD_BACK, -1 },
    { GUIDE_PAD_LEFT_TRIGGER, GUIDE_KEY_PAGE_UP },
    { GUIDE_PAD_RIGHT_TRIGGER, GUIDE_KEY_PAGE_DOWN },
    { GUIDE_PAD_LEFT_THUMB, -1 },
    { GUIDE_PAD_RIGHT_THUMB, -1 },
};

static int guide_button_event(unsigned button)
{
    switch (button) {
    case GUIDE_PAD_UP: return GUIDE_KEY_UP;
    case GUIDE_PAD_DOWN: return GUIDE_KEY_DOWN;
    case GUIDE_PAD_LEFT: return GUIDE_KEY_LEFT;
    case GUIDE_PAD_RIGHT: return GUIDE_KEY_RIGHT;
    case GUIDE_PAD_GUIDE: return GUIDE_KEY_CLOSE;
    }
    for (unsigned i = 0; i < sizeof(k_button_order) / sizeof(k_button_order[0]); ++i)
        if (k_button_order[i].button == button)
            return k_button_order[i].key;
    return -1;
}

// The D-pad's directions down in `state` (a poll's buttons) at `now`: one that went down now is fresh.
static void dpad_poll(guide_dpad *dpad, unsigned long state, unsigned long now)
{
    static const unsigned long k_bits[k_dpad_count] = { GUIDE_PAD_UP, GUIDE_PAD_DOWN, GUIDE_PAD_LEFT, GUIDE_PAD_RIGHT };
    for (int d = 0; d < k_dpad_count; d++) {
        const int down = (state & k_bits[d]) != 0;
        if (down && !dpad->down[d]) {
            dpad->fresh[d] = 1;
            dpad->since[d] = now;
        }
        dpad->down[d] = (unsigned char)down;
    }
}

void guide_controller(unsigned long user, unsigned short buttons, unsigned char left_trigger,
    unsigned char right_trigger, short thumb_lx, short thumb_ly)
{
    if (user >= GUIDE_PANES || !guide_showing())
        return;
    const unsigned long now = GetTickCount();
    guide_effects fx;
    effects_init(&fx);
    guide_lock();
    keys_step(now, &fx); // a held arrow key repeats on the polls
    guide_pane *pane = &g_guide.panes[user];
    int target_pane = pane->active ? (int)user : -1;
    if (target_pane < 0 && g_guide.open && g_guide.focus >= 0 && g_guide.focus < GUIDE_PANES &&
        g_guide.panes[g_guide.focus].active && g_guide.panes[g_guide.focus].depth > 0) {
        const guide_pane *fp = &g_guide.panes[g_guide.focus];
        const int fpage = fp->stack[fp->depth - 1].page;
        if (fpage == GUIDE_PAGE_SIGNIN_GRID ||
            ((fpage == GUIDE_PAGE_SIGNIN || fpage == GUIDE_PAGE_CREATE || fpage == GUIDE_PAGE_LIVE_CONNECT) &&
             fp->signin_user == (int)user))
            target_pane = g_guide.focus;
    }
    if (g_guide.open && target_pane >= 0) {
        unsigned long state = buttons;
        if (trigger_down(&pane->trigger_threshold[0], left_trigger))
            state |= GUIDE_PAD_LEFT_TRIGGER;
        if (trigger_down(&pane->trigger_threshold[1], right_trigger))
            state |= GUIDE_PAD_RIGHT_TRIGGER;
        const long stick_x = guide_stick_axis(thumb_lx), stick_y = guide_stick_axis(thumb_ly);
        const unsigned long previous = pane->buttons;
        pane->buttons = state;
        g_guide.request.connected |= 1ul << user;
        if (previous == GUIDE_BUTTONS_UNKNOWN) {
            // The first poll only learns what is held already: a button or D-pad direction acts once let go and
            // pressed again, and a stick held over must come back first (it is the step before, and nothing has
            // been given for it to repeat).
            __builtin_memset(&pane->dpad, 0, sizeof(pane->dpad));
            __builtin_memset(&pane->repeat, 0, sizeof(pane->repeat));
            pane->stale = state & GUIDE_PAD_DPAD;
            pane->repeat.previous_x = magnitude(stick_x) >= GUIDE_STICK_THRESHOLD ? stick_x : 0;
            pane->repeat.previous_y = magnitude(stick_y) >= GUIDE_STICK_THRESHOLD ? stick_y : 0;
            pane->repeat.active = pane->repeat.previous_x != 0 || pane->repeat.previous_y != 0;
        } else {
            pane->stale &= state; // a direction held over is fresh again once let go
            dpad_poll(&pane->dpad, state & ~pane->stale, now);
            const unsigned long pressed = state & ~previous;
            if ((pressed & GUIDE_PAD_GUIDE) != 0) {
                if (user == 0)
                    port_input_note_gamepad_activity();
                act(target_pane, GUIDE_KEY_CLOSE, 0, 0, &fx);
            } else {
                int key = -2; // -2: no button went down
                for (unsigned i = 0; i < sizeof(k_button_order) / sizeof(k_button_order[0]) && key == -2; i++)
                    if ((pressed & k_button_order[i].button) != 0)
                        key = k_button_order[i].key;
                if (key == -2) {
                    key = direction_step(&pane->repeat, &pane->dpad, stick_x, stick_y, now);
                } else {
                    for (int d = 0; d < k_dpad_count; d++)
                        pane->dpad.fresh[d] = 0; // a D-pad press at the same poll is lost, as the game's
                }
                if (key >= 0) {
                    if (user == 0)
                        port_input_note_gamepad_activity();
                    guide_pane *tp = &g_guide.panes[target_pane];
                    if (target_pane != (int)user && (key == GUIDE_KEY_ACCEPT || key == OSK_SHIFT) && tp->depth > 0 &&
                        pane_level(tp)->page == GUIDE_PAGE_SIGNIN_GRID)
                        pane_level(tp)->selected = (int)user;
                    act(target_pane, key, 0, 0, &fx);
                }
            }
        }
    }
    guide_unlock();
    run_effects(&fx);
}

void guide_controller_lost(unsigned long user)
{
    if (user >= GUIDE_PANES || !guide_showing())
        return;
    guide_effects fx;
    effects_init(&fx);
    guide_lock();
    if (g_guide.open) {
        g_guide.request.connected &= ~(1ul << user);
        g_guide.panes[user].buttons = GUIDE_BUTTONS_UNKNOWN;
        // its player is gone and nobody else can answer it (with a window, its keys still can)
        if (g_guide.request.kind != GUIDE_KIND_SIGNIN && user == g_guide.request.user && !g_guide.windowed)
            end_request(&fx, GUIDE_RESULT_CANCELLED, 0);
    }
    guide_unlock();
    run_effects(&fx);
}

// Whether the focused pane shows a text field (its typing takes the host's own key repeat).
static int focus_has_field(void)
{
    const guide_pane *pane = &g_guide.panes[g_guide.focus];
    return g_guide.open && pane->active && pane->depth > 0 && text_page(pane->stack[pane->depth - 1].page);
}

void guide_key_action(int key, unsigned long character, int action)
{
    const unsigned long now = GetTickCount();
    guide_effects fx;
    effects_init(&fx);
    guide_lock();
    const int d = dpad_of_key(key);
    if (d >= 0) { // an arrow: the window's D-pad (its repeat is the guide's, at Halo 3's pace)
        if (action == GUIDE_KEY_PRESSED && g_guide.keys.down[d]) {
            // pressed while down: the host saw it go up (its release lost), so it was let go first
            g_guide.keys.down[d] = 0;
            keys_step(now, &fx);
        }
        if (action == GUIDE_KEY_PRESSED) {
            g_guide.keys.down[d] = 1;
            g_guide.keys.fresh[d] = 1;
            g_guide.keys.since[d] = now;
        } else if (action == GUIDE_KEY_RELEASED) {
            g_guide.keys.down[d] = 0;
        }
        if (action != GUIDE_KEY_REPEATED)
            keys_step(now, &fx);
    } else if (action == GUIDE_KEY_PRESSED ||
               (action == GUIDE_KEY_REPEATED &&
                (((key == GUIDE_KEY_CHARACTER || key == GUIDE_KEY_ERASE) && focus_has_field()) ||
                 (key == GUIDE_KEY_CHARACTER && dpad_of_key(guide_character_event(character)) >= 0)))) {
        act(g_guide.focus, key, character, 1, &fx);
    }
    guide_unlock();
    run_effects(&fx);
}

PORT_MS_ABI void guide_key(int key, guide_view_word character) { guide_key_action(key, character, GUIDE_KEY_PRESSED); }

void guide_keys_released(void)
{
    guide_lock();
    keys_reset();
    guide_unlock();
}

// A click or the pointer on item `item` of the `pane`-th pane shown (-1: the pane only): the window's keys to that
// pane, the item selected (with the move's sound when `hover` changes it), and chosen when `choose_it`.
static void pointer_at(int pane, int item, int choose_it, int hover)
{
    guide_effects fx;
    effects_init(&fx);
    guide_lock();
    if (g_guide.open && !g_guide.working && g_guide.focus >= 0 && g_guide.focus < GUIDE_PANES &&
        g_guide.panes[g_guide.focus].active && g_guide.panes[g_guide.focus].depth > 0 &&
        pane_level(&g_guide.panes[g_guide.focus])->page == GUIDE_PAGE_SIGNIN_GRID) {
        if (pane >= 0 && pane < GUIDE_PANES) {
            guide_pane *active_pane = &g_guide.panes[g_guide.focus];
            guide_level *level = pane_level(active_pane);
            if (level->selected != pane) {
                level->selected = pane;
                active_pane->notice[0] = 0;
                changed(&fx);
                if (hover)
                    guide_sound_post(GUIDE_SOUND_HORIZONTAL_NAVIGATION);
            }
            if (choose_it && item >= 0)
                choose(g_guide.focus, &fx);
        }
        guide_unlock();
        run_effects(&fx);
        return;
    }
    int index = -1;
    for (int i = 0, shown = 0; i < GUIDE_PANES && index < 0; i++)
        if (g_guide.panes[i].active && shown++ == pane)
            index = i;
    if (g_guide.open && !g_guide.working && index >= 0) {
        const int count = build_items(index, g_items);
        if (index != g_guide.focus) {
            g_guide.focus = index;
            changed(&fx);
        }
        if (item >= 0 && item < count) {
            if (select_item(index, item, count, &fx) && hover)
                guide_sound_post(GUIDE_SOUND_VERTICAL_NAVIGATION);
            if (choose_it)
                choose(index, &fx);
        }
    }
    guide_unlock();
    run_effects(&fx);
}

void guide_click(int pane, int item, int choose_it) { pointer_at(pane, item, choose_it, 0); }

void guide_hover(int pane, int item) { pointer_at(pane, item, 0, 1); }

void guide_select_tab(int tab_index)
{
    if (tab_index < 0 || tab_index >= GUIDE_TABS)
        return;
    guide_effects fx;
    effects_init(&fx);
    guide_lock();
    const int pane_index = g_guide.focus;
    if (g_guide.open && !g_guide.working && pane_index >= 0 && pane_index < GUIDE_PANES &&
        g_guide.panes[pane_index].active) {
        guide_pane *pane = &g_guide.panes[pane_index];
        if (pane->depth >= 2 && pane_level(pane)->page == GUIDE_PAGE_BLADE &&
            pane->stack[pane->depth - 2].page == GUIDE_PAGE_MENU) {
            const int current_blade = pane_level(pane)->arg;
            const int count = build_level_items(pane_index, &pane->stack[pane->depth - 2], g_menu_items);
            int tab = 0, current_tab = -1, target_item = -1;
            for (int i = 0; i < count && tab < GUIDE_TABS; i++) {
                const guide_item *item = &g_menu_items[i];
                if (item->id != GUIDE_ITEM_BLADE || !(item->enabled || (int)item->arg == current_blade))
                    continue;
                if ((int)item->arg == current_blade)
                    current_tab = tab;
                if (tab == tab_index)
                    target_item = i;
                tab++;
            }
            if (target_item >= 0 && g_menu_items[target_item].enabled &&
                (int)g_menu_items[target_item].arg != current_blade) {
                const int blade = (int)g_menu_items[target_item].arg;
                pane->depth--;
                pane_level(pane)->selected = target_item;
                push_page(pane_index, GUIDE_PAGE_BLADE, blade, &fx);
                guide_sound_post(tab_index < current_tab ? GUIDE_SOUND_LEFT_BUMPER : GUIDE_SOUND_RIGHT_BUMPER);
            }
        }
    }
    guide_unlock();
    run_effects(&fx);
}

void guide_osk_pointer(int pane, int key_index, int choose_it)
{
    if (key_index < 0 || key_index >= OSK_COLUMNS * OSK_ROWS)
        return;
    guide_effects fx;
    effects_init(&fx);
    guide_lock();
    int index = -1;
    for (int i = 0, shown = 0; i < GUIDE_PANES && index < 0; i++)
        if (g_guide.panes[i].active && shown++ == pane)
            index = i;
    if (g_guide.open && !g_guide.working && index >= 0) {
        guide_pane *p = &g_guide.panes[index];
        const char *grid = osk_grid(p);
        if (grid != 0) {
            int grid_len = 0;
            while (grid[grid_len] != 0)
                grid_len++;
            if (key_index < grid_len) {
                if (g_guide.focus != index || p->osk_menu_focus) {
                    g_guide.focus = index;
                    p->osk_menu_focus = 0;
                    changed(&fx);
                }
                if (p->osk_key != key_index) {
                    p->osk_key = key_index;
                    changed(&fx);
                    if (!choose_it)
                        guide_sound_post(GUIDE_SOUND_HORIZONTAL_NAVIGATION);
                }
                if (choose_it)
                    act(index, GUIDE_KEY_ACCEPT, 0, 0, &fx);
            }
        }
    }
    guide_unlock();
    run_effects(&fx);
}
