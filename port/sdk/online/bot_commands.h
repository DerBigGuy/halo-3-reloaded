// port/sdk/online/bot_commands.h: spoken squad commands for the bots ("follow me", "get on the gun", "let me drive",
// "hold there", "get out", "as you were"). What was said, as text, becomes one command here (bot_commands.c); the
// host's bots carry it out (mp_bots_orders.inl). No language model: a fixed list of words and phrases, matched by
// rule, so the same words always give the same command.
//
// The text can come from any recognizer. The port's own (port/sdk/xhv/bot_voice.c) limits Vosk to the phrases of
// port_bot_command_grammar(), so whatever it hears is one of them, or "[unk]" for anything else.
//
// Host C, called from the MS ABI bots and from host C: ints and pointers only, the same on both ABIs.
#ifndef PORT_ONLINE_BOT_COMMANDS_H
#define PORT_ONLINE_BOT_COMMANDS_H

#include "../runtime/port_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

enum port_bot_command_kind {
    PORT_BOT_COMMAND_NONE = 0,
    PORT_BOT_COMMAND_CANCEL, // "as you were": back to the bots' own play
    PORT_BOT_COMMAND_FOLLOW, // "follow me", "on me", "regroup"
    PORT_BOT_COMMAND_COVER,  // "cover me", "watch my back": follow, closer
    PORT_BOT_COMMAND_HOLD,   // "hold here", "stay", "go there", "move up": stay around a place
    PORT_BOT_COMMAND_BOARD,  // "get in", "get on the gun", "you drive", "let me drive"
    PORT_BOT_COMMAND_EXIT,   // "get out"
};

// The seat a BOARD command asks for.
enum port_bot_command_seat {
    PORT_BOT_SEAT_ANY = 0,  // any free seat ("get in")
    PORT_BOT_SEAT_DRIVER,   // "you drive", "take the wheel"
    PORT_BOT_SEAT_GUNNER,   // "get on the gun"
    PORT_BOT_SEAT_PASSENGER, // "ride with me", "shotgun"
    PORT_BOT_SEAT_CREW,     // "let me drive": the gun, else a passenger seat, and out of the driver's seat
};

// Where a HOLD command means.
enum port_bot_command_place {
    PORT_BOT_PLACE_SELF = 0, // "stay", "hold", "wait": where the bot is
    PORT_BOT_PLACE_SPEAKER,  // "hold here", "wait here": where the speaker stands
    PORT_BOT_PLACE_AIM,      // "hold there", "go there", "move up": where the speaker is looking
};

// The vehicle a command names ("get in the warthog"), or ANY ("get in", "get in that").
enum port_bot_command_vehicle {
    PORT_BOT_VEHICLE_ANY = 0,
    PORT_BOT_VEHICLE_WARTHOG,
    PORT_BOT_VEHICLE_MONGOOSE,
    PORT_BOT_VEHICLE_GHOST,
    PORT_BOT_VEHICLE_WRAITH,
    PORT_BOT_VEHICLE_BANSHEE,
    PORT_BOT_VEHICLE_HORNET,
    PORT_BOT_VEHICLE_SCORPION,
    PORT_BOT_VEHICLE_CHOPPER,
    PORT_BOT_VEHICLE_PROWLER,
};

typedef struct port_bot_command {
    int kind;     // port_bot_command_kind
    int seat;     // port_bot_command_seat (BOARD)
    int place;    // port_bot_command_place (HOLD)
    int vehicle;  // port_bot_command_vehicle (BOARD, EXIT)
    int everyone; // said to the whole team ("everyone", "team", "squad", "guys"); else to one bot
} port_bot_command;

// The command `text` (a recognizer's words, any case; "[unk]" for a word it did not know) gives: 1 and *out, or 0
// when it is not one (chatter, too much that is not a command, nothing at all).
PORT_MS_ABI int port_bot_command_parse(const char *text, port_bot_command *out);

// Every phrase the parser knows, as a recognizer's grammar: a JSON array of strings, "[unk]" last.
PORT_MS_ABI const char *port_bot_command_grammar(void);

// A short name for a command (logs and tests): "follow", "board gunner", "hold aim", ...
PORT_MS_ABI const char *port_bot_command_name(const port_bot_command *command);

#ifdef __cplusplus
}
#endif

#endif
