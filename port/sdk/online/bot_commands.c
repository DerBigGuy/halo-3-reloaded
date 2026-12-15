// port/sdk/online/bot_commands.c: spoken squad commands, text to command (interface: bot_commands.h).
//
// The words are split (letters and digits; an apostrophe joins: "i'll" is "ill"), and the command is the first of
// these that the words hold, in this order: cancel, get out, let me drive, the gun, the wheel, a passenger seat, get
// in (or a vehicle's name), cover me, follow me, hold, go. So "come on, get in the hog" boards and "let me drive" is
// never "drive". "Everyone", "team", "squad" or "guys" anywhere sends it to the whole team.
//
// Chatter is not a command: an utterance of more than MAX_WORDS words, or with more than MAX_UNKNOWN words the
// recognizer did not know ("[unk]"), is left alone, and so is "I'll follow you".
#include "bot_commands.h"

#define MAX_WORDS 14
#define MAX_UNKNOWN 3
#define WORD_BYTES 16

typedef struct words {
    char text[MAX_WORDS][WORD_BYTES]; // "?" for a word the recognizer did not know
    int count, unknown;
} words;

static int is_letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }
static char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

static int same(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

// 0 when there are too many words to be a command.
static int split(const char *text, words *out)
{
    out->count = 0;
    out->unknown = 0;
    const char *p = text;
    while (*p) {
        if (*p == '[') {
            // "[unk]": a word, but not one of ours (keeps "follow [unk] me" from reading as "follow me")
            const char *close = p;
            while (*close && *close != ']')
                close++;
            if (out->count >= MAX_WORDS)
                return 0;
            out->text[out->count][0] = '?';
            out->text[out->count][1] = 0;
            out->count++;
            out->unknown++;
            p = *close ? close + 1 : close;
            continue;
        }
        if (!is_letter(*p)) {
            p++;
            continue;
        }
        if (out->count >= MAX_WORDS)
            return 0;
        char *w = out->text[out->count++];
        int n = 0;
        while (*p && (is_letter(*p) || *p == '\'')) {
            if (*p != '\'' && n + 1 < WORD_BYTES)
                w[n++] = lower(*p);
            p++;
        }
        w[n] = 0;
    }
    return out->unknown <= MAX_UNKNOWN;
}

// Does `phrase` (words with single spaces) appear in the words, in order and side by side?
static int has(const words *w, const char *phrase)
{
    char want[MAX_WORDS][WORD_BYTES];
    int count = 0;
    const char *p = phrase;
    while (*p && count < MAX_WORDS) {
        while (*p == ' ')
            p++;
        if (!*p)
            break;
        int n = 0;
        while (*p && *p != ' ') {
            if (n + 1 < WORD_BYTES)
                want[count][n++] = *p;
            p++;
        }
        want[count][n] = 0;
        count++;
    }
    if (count == 0)
        return 0;
    for (int start = 0; start + count <= w->count; start++) {
        int k = 0;
        while (k < count && same(w->text[start + k], want[k]))
            k++;
        if (k == count)
            return 1;
    }
    return 0;
}

static int any(const words *w, const char *const *phrases)
{
    for (; *phrases; phrases++) {
        if (has(w, *phrases))
            return 1;
    }
    return 0;
}

// ---- the words (as split: no apostrophes) ----

static const char *const k_everyone[] = { "everyone", "everybody", "team", "squad", "guys", "all of you", "you all",
    "yall", "all units", 0 };
static const char *const k_cancel[] = { "cancel", "as you were", "never mind", "nevermind", "stand down", "carry on",
    "at ease", "dismissed", "forget it", "do your thing", "do your own thing", "go play", 0 };
static const char *const k_exit[] = { "get out", "hop out", "jump out", "bail", "dismount", "exit", "get off",
    "out of the", 0 };
static const char *const k_let_me_drive[] = { "let me drive", "ill drive", "i will drive", "im driving",
    "i am driving", "i drive", "let me take the wheel", "ill take the wheel", "i got the wheel", "let me fly",
    "ill fly", "i will fly", "im flying", 0 };
static const char *const k_gunner[] = { "gun", "guns", "gunner", "turret", "chaingun", "chain gun", 0 };
static const char *const k_driver[] = { "you drive", "drive", "take the wheel", "driver", "drivers", "you fly", "fly",
    "pilot", 0 };
static const char *const k_passenger[] = { "passenger", "shotgun", "ride", "in the back", "on the back",
    "side seat", 0 };
static const char *const k_board[] = { "get in", "hop in", "jump in", "climb in", "get inside", "get on", "hop on",
    "jump on", "board", "mount up", "load up", "saddle up", "vehicle", 0 };
static const char *const k_cover[] = { "cover me", "cover", "watch my back", "back me up", "got my back",
    "protect me", "guard me", "watch my six", "escort me", "keep me covered", 0 };
static const char *const k_follow[] = { "follow", "on me", "with me", "come with", "come on", "come here",
    "over here", "regroup", "lets go", "form up", "group up", "rally", "come to me", "this way", 0 };
static const char *const k_hold[] = { "hold", "stay", "wait", "camp", "defend", "guard", "stop", "halt", "post up",
    "stand by", 0 };
static const char *const k_move[] = { "go", "move", "push", "head", "take point", "get over", "run", 0 };
static const char *const k_there[] = { "there", "that", "point", 0 };
static const char *const k_here[] = { "here", "this", 0 }; // "hold this position"

static const struct {
    const char *word;
    int vehicle;
} k_vehicles[] = {
    { "warthog", PORT_BOT_VEHICLE_WARTHOG },   { "hog", PORT_BOT_VEHICLE_WARTHOG },
    { "jeep", PORT_BOT_VEHICLE_WARTHOG },      { "mongoose", PORT_BOT_VEHICLE_MONGOOSE },
    { "quad", PORT_BOT_VEHICLE_MONGOOSE },     { "ghost", PORT_BOT_VEHICLE_GHOST },
    { "wraith", PORT_BOT_VEHICLE_WRAITH },     { "banshee", PORT_BOT_VEHICLE_BANSHEE },
    { "hornet", PORT_BOT_VEHICLE_HORNET },     { "scorpion", PORT_BOT_VEHICLE_SCORPION },
    { "tank", PORT_BOT_VEHICLE_SCORPION },     { "chopper", PORT_BOT_VEHICLE_CHOPPER },
    { "prowler", PORT_BOT_VEHICLE_PROWLER },
};

static int vehicle_named(const words *w)
{
    for (unsigned i = 0; i < sizeof(k_vehicles) / sizeof(k_vehicles[0]); i++) {
        if (has(w, k_vehicles[i].word))
            return k_vehicles[i].vehicle;
    }
    return PORT_BOT_VEHICLE_ANY;
}

PORT_MS_ABI int port_bot_command_parse(const char *text, port_bot_command *out)
{
    if (out == 0)
        return 0;
    out->kind = PORT_BOT_COMMAND_NONE;
    out->seat = PORT_BOT_SEAT_ANY;
    out->place = PORT_BOT_PLACE_SELF;
    out->vehicle = PORT_BOT_VEHICLE_ANY;
    out->everyone = 0;
    if (text == 0)
        return 0;
    words w;
    if (!split(text, &w) || w.count == w.unknown)
        return 0;

    out->everyone = any(&w, k_everyone);
    out->vehicle = vehicle_named(&w);
    const int get_on_me = has(&w, "get on me");
    if (any(&w, k_cancel)) {
        out->kind = PORT_BOT_COMMAND_CANCEL;
    } else if (any(&w, k_exit)) {
        out->kind = PORT_BOT_COMMAND_EXIT;
    } else if (any(&w, k_let_me_drive)) {
        out->kind = PORT_BOT_COMMAND_BOARD;
        out->seat = PORT_BOT_SEAT_CREW;
    } else if (any(&w, k_gunner)) {
        out->kind = PORT_BOT_COMMAND_BOARD;
        out->seat = PORT_BOT_SEAT_GUNNER;
    } else if (any(&w, k_driver)) {
        out->kind = PORT_BOT_COMMAND_BOARD;
        out->seat = PORT_BOT_SEAT_DRIVER;
    } else if (any(&w, k_passenger)) {
        out->kind = PORT_BOT_COMMAND_BOARD;
        out->seat = PORT_BOT_SEAT_PASSENGER;
    } else if (!get_on_me && (any(&w, k_board) || out->vehicle != PORT_BOT_VEHICLE_ANY)) {
        out->kind = PORT_BOT_COMMAND_BOARD;
    } else if (any(&w, k_cover)) {
        out->kind = PORT_BOT_COMMAND_COVER;
    } else if (get_on_me || (any(&w, k_follow) && !(has(&w, "follow") && has(&w, "you") && !has(&w, "me")))) {
        out->kind = PORT_BOT_COMMAND_FOLLOW;
    } else if (any(&w, k_hold)) {
        out->kind = PORT_BOT_COMMAND_HOLD;
        out->place = any(&w, k_there) ? PORT_BOT_PLACE_AIM : any(&w, k_here) ? PORT_BOT_PLACE_SPEAKER : PORT_BOT_PLACE_SELF;
    } else if (any(&w, k_move)) {
        out->kind = PORT_BOT_COMMAND_HOLD;
        out->place = PORT_BOT_PLACE_AIM;
    }
    if (out->kind == PORT_BOT_COMMAND_NONE) {
        out->everyone = 0;
        out->vehicle = PORT_BOT_VEHICLE_ANY;
        return 0;
    }
    return 1;
}

// ---- the recognizer's grammar (as spoken: with apostrophes, as the recognizer's dictionary spells them) ----

static const char *const k_grammar_phrases[] = {
    // cancel
    "cancel", "as you were", "never mind", "stand down", "carry on", "at ease", "forget it", "do your thing",
    // get out
    "get out", "hop out", "bail out", "get out of the vehicle", "get off",
    // let me drive
    "let me drive", "i'll drive", "i'm driving", "let me take the wheel", "let me fly", "i'll fly",
    // the gun
    "get on the gun", "get on the turret", "gunner", "man the gun", "take the gun", "hop on the gun",
    // the wheel
    "you drive", "take the wheel", "get in the driver's seat", "you fly", "drive",
    // a passenger seat
    "ride with me", "get in the back", "passenger", "shotgun", "hop on the back",
    // get in
    "get in", "hop in", "jump in", "get in that", "get in this", "mount up", "load up", "get in the vehicle",
    "get in the warthog", "get in the hog", "get on the mongoose", "get in the ghost", "get in the wraith",
    "get in the banshee", "get in the hornet", "get in the scorpion", "get in the tank", "get on the chopper",
    "get in the prowler",
    // cover me
    "cover me", "watch my back", "back me up", "protect me", "guard me", "watch my six",
    // follow me
    "follow me", "on me", "with me", "come with me", "come here", "over here", "regroup", "let's go", "form up",
    "group up", "stick with me", "stay with me", "come on",
    // hold
    "hold", "hold here", "hold there", "hold position", "hold this position", "stay", "stay here", "stay there",
    "wait", "wait here", "wait there", "stop", "defend here", "defend there", "guard this", "camp there",
    // go
    "go there", "move there", "move up", "push up", "go over there", "take point", "get over there",
    // the whole team
    "everyone", "everybody", "team", "squad", "guys", "everyone follow me", "everyone on me", "everyone regroup",
    "everyone cover me", "everyone get in", "everyone get out", "everyone hold", "everyone hold here",
    "everyone hold there", "everyone go there", "everyone as you were", "team follow me", "squad on me",
    "squad follow me", "guys follow me",
    0
};

PORT_MS_ABI const char *port_bot_command_grammar(void)
{
    static char json[4096];
    if (json[0])
        return json;
    unsigned n = 0;
    const unsigned limit = (unsigned)sizeof(json) - 16; // room for "\"[unk]\"]" and the terminator
    json[n++] = '[';
    for (const char *const *p = k_grammar_phrases; *p; p++) {
        unsigned length = 0;
        while ((*p)[length])
            length++;
        if (n + length + 4 > limit)
            break;
        json[n++] = '"';
        for (unsigned i = 0; i < length; i++)
            json[n++] = (*p)[i];
        json[n++] = '"';
        json[n++] = ',';
    }
    const char *tail = "\"[unk]\"]";
    for (unsigned i = 0; tail[i]; i++)
        json[n++] = tail[i];
    json[n] = 0;
    return json;
}

PORT_MS_ABI const char *port_bot_command_name(const port_bot_command *command)
{
    if (command == 0)
        return "none";
    switch (command->kind) {
    case PORT_BOT_COMMAND_CANCEL: return "cancel";
    case PORT_BOT_COMMAND_FOLLOW: return "follow";
    case PORT_BOT_COMMAND_COVER: return "cover";
    case PORT_BOT_COMMAND_EXIT: return "exit";
    case PORT_BOT_COMMAND_HOLD:
        return command->place == PORT_BOT_PLACE_AIM ? "hold aim"
            : command->place == PORT_BOT_PLACE_SPEAKER ? "hold speaker" : "hold self";
    case PORT_BOT_COMMAND_BOARD:
        switch (command->seat) {
        case PORT_BOT_SEAT_DRIVER: return "board driver";
        case PORT_BOT_SEAT_GUNNER: return "board gunner";
        case PORT_BOT_SEAT_PASSENGER: return "board passenger";
        case PORT_BOT_SEAT_CREW: return "board crew";
        default: return "board any";
        }
    default: return "none";
    }
}
