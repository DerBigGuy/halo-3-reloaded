// port/sdk/xam (macOS host): the guide's host side. The guide is drawn in the game's own frame by default
// (guide_ingame.h) and macOS has no separate guide window (the Linux host's Xlib one): guide_host_show reports that it
// cannot show one, so HALO3_GUIDE_RENDER=window falls back to the in-game guide / controllers. Keys of the game window
// are mapped by guide_host_x11_key (a keysym based mapping the window code feeds with X11 keysym values).
#include "guide.h"
#include "guide_host.h"

#include <pthread.h>
#include <stdlib.h>
#include "guide_url_posix.inl"


#define X_SHIFT_MASK 0x1u
#define X_CONTROL_MASK 0x4u

int guide_host_show(unsigned long session)
{
    (void)session;
    return 0;
}

void guide_host_wake(void) {}

int guide_host_x11_key(unsigned long keysym, unsigned int state, const char *typed, int typed_count,
                       unsigned long *character)
{
    *character = 0;
    switch (keysym) {
    case 0xff52: case 0xff97: return GUIDE_KEY_UP;                  // Up, KP_Up
    case 0xff54: case 0xff99: return GUIDE_KEY_DOWN;                // Down, KP_Down
    case 0xff51: case 0xff96: return GUIDE_KEY_LEFT;                // Left, KP_Left
    case 0xff53: case 0xff98: return GUIDE_KEY_RIGHT;               // Right, KP_Right
    case 0xff55: case 0xff9a: return GUIDE_KEY_PAGE_UP;             // Prior, KP_Prior
    case 0xff56: case 0xff9b: return GUIDE_KEY_PAGE_DOWN;           // Next, KP_Next
    case 0xff0d: case 0xff8d: return GUIDE_KEY_ACCEPT;              // Return, KP_Enter
    case 0xff1b: return GUIDE_KEY_BACK;                             // Escape
    case 0xff08: return GUIDE_KEY_ERASE;                            // BackSpace
    case 0xff09: return (state & X_SHIFT_MASK) != 0 ? GUIDE_KEY_PREVIOUS_TAB : GUIDE_KEY_NEXT_TAB; // Tab: RB, LB
    case 0xfe20: return GUIDE_KEY_PREVIOUS_TAB;                     // ISO_Left_Tab (Shift+Tab): LB
    case 0xff50: case 0xff95: return GUIDE_KEY_CLOSE;               // Home, KP_Home: the Guide button
    case 0x0060: *character = '`'; return GUIDE_KEY_CHARACTER;      // grave: closes Guide outside a text field
    case 0xff63: case 0xff9e:                                       // Insert, KP_Insert: Shift+Insert pastes
        return (state & X_SHIFT_MASK) != 0 ? GUIDE_KEY_PASTE : -1;
    case 0x0076: case 0x0056:                                       // v, V: Ctrl+V pastes
        if ((state & X_CONTROL_MASK) != 0)
            return GUIDE_KEY_PASTE;
        break;
    default: break;
    }
    if (typed_count == 1 && (unsigned char)typed[0] >= 0x20 && (unsigned char)typed[0] < 0x7f) {
        *character = (unsigned char)typed[0];
        return GUIDE_KEY_CHARACTER;
    }
    return -1;
}

// ---- the guide's worker threads (guide_host.h) ----

typedef struct {
    void (*entry)(void *argument);
    void *argument;
} guide_thread_start;

static void *guide_thread_main(void *start_argument)
{
    guide_thread_start start = *(guide_thread_start *)start_argument;
    free(start_argument);
    start.entry(start.argument);
    return 0;
}

int guide_host_thread_start(void (*entry)(void *argument), void *argument)
{
    guide_thread_start *start = (guide_thread_start *)malloc(sizeof(*start));
    if (start == 0)
        return 0;
    start->entry = entry;
    start->argument = argument;
    pthread_attr_t attributes;
    pthread_t thread;
    pthread_attr_init(&attributes);
    pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
    const int started = pthread_create(&thread, &attributes, guide_thread_main, start) == 0;
    pthread_attr_destroy(&attributes);
    if (!started)
        free(start);
    return started;
}
