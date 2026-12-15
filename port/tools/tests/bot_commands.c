// Offline CPU test of the spoken squad commands (port/sdk/online/bot_commands.c). Compile with the native host
// compiler and run:  cc -std=c11 -Wall -Wextra -Werror port/tools/tests/bot_commands.c -o /tmp/bot_commands && /tmp/bot_commands
#include "../../sdk/online/bot_commands.c"

#include <stdio.h>
#include <string.h>

static int g_failures;

static void expect(const char *text, const char *name, int everyone, int vehicle)
{
    port_bot_command c;
    int ok = port_bot_command_parse(text, &c);
    const char *got = ok ? port_bot_command_name(&c) : "none";
    if (strcmp(got, name) != 0 || (ok && (c.everyone != everyone || c.vehicle != vehicle))) {
        printf("FAIL \"%s\": %s everyone=%d vehicle=%d, wanted %s everyone=%d vehicle=%d\n", text, got,
            ok ? c.everyone : 0, ok ? c.vehicle : 0, name, everyone, vehicle);
        g_failures++;
    }
}

static void say(const char *text, const char *name) { expect(text, name, 0, PORT_BOT_VEHICLE_ANY); }

int main(void)
{
    // follow and cover
    say("follow me", "follow");
    say("on me", "follow");
    say("Regroup!", "follow");
    say("let's go", "follow");
    say("stay with me", "follow");
    say("get on me", "follow");
    say("cover me", "cover");
    say("watch my back", "cover");
    say("back me up", "cover");
    expect("everyone follow me", "follow", 1, PORT_BOT_VEHICLE_ANY);
    expect("squad on me", "follow", 1, PORT_BOT_VEHICLE_ANY);
    expect("guys cover me", "cover", 1, PORT_BOT_VEHICLE_ANY);

    // vehicles
    say("get on the gun", "board gunner");
    say("gunner", "board gunner");
    say("man the turret", "board gunner");
    expect("get on the gun in the warthog", "board gunner", 0, PORT_BOT_VEHICLE_WARTHOG);
    say("you drive", "board driver");
    say("take the wheel", "board driver");
    say("get in the driver's seat", "board driver");
    say("let me drive", "board crew");
    say("I'll drive", "board crew");
    say("i'm driving", "board crew");
    say("shotgun", "board passenger");
    say("ride with me", "board passenger");
    say("get in the back", "board passenger");
    say("get in", "board any");
    say("get in that", "board any");
    say("mount up", "board any");
    expect("get in the hog", "board any", 0, PORT_BOT_VEHICLE_WARTHOG);
    expect("come on get in the warthog", "board any", 0, PORT_BOT_VEHICLE_WARTHOG);
    expect("get on the mongoose", "board any", 0, PORT_BOT_VEHICLE_MONGOOSE);
    expect("get in the tank", "board any", 0, PORT_BOT_VEHICLE_SCORPION);
    expect("you fly the banshee", "board driver", 0, PORT_BOT_VEHICLE_BANSHEE);
    expect("everyone get in", "board any", 1, PORT_BOT_VEHICLE_ANY);
    say("get out", "exit");
    say("get out of the vehicle", "exit");
    say("bail out", "exit");
    expect("everyone get out", "exit", 1, PORT_BOT_VEHICLE_ANY);

    // places
    say("hold", "hold self");
    say("stay", "hold self");
    say("wait for me", "hold self");
    say("hold here", "hold speaker");
    say("hold this position", "hold speaker");
    say("wait here", "hold speaker");
    say("hold there", "hold aim");
    say("stay over there", "hold aim");
    say("go there", "hold aim");
    say("move up", "hold aim");
    say("push up", "hold aim");
    say("take point", "hold aim");
    expect("everyone hold there", "hold aim", 1, PORT_BOT_VEHICLE_ANY);

    // back to their own play
    say("as you were", "cancel");
    say("never mind", "cancel");
    say("stand down", "cancel");
    expect("everyone as you were", "cancel", 1, PORT_BOT_VEHICLE_ANY);

    // not commands
    say("", "none");
    say("[unk]", "none");
    say("[unk] [unk]", "none");
    say("hello there buddy how are you doing today in this game of ours tonight friend", "none");
    say("i'll follow you", "none");
    say("[unk] [unk] [unk] [unk] follow me", "none");
    say("nice shot", "none");
    say("[unk] follow me [unk]", "follow");

    // the grammar is a JSON array with "[unk]" last, and every phrase in it parses as a command (or names the team)
    const char *grammar = port_bot_command_grammar();
    size_t length = strlen(grammar);
    if (grammar[0] != '[' || length < 10 || strcmp(grammar + length - 9, ",\"[unk]\"]") != 0) {
        printf("FAIL grammar framing: %s\n", grammar);
        g_failures++;
    }
    for (const char *const *p = k_grammar_phrases; *p; p++) {
        port_bot_command c;
        int team_word = strcmp(*p, "everyone") == 0 || strcmp(*p, "everybody") == 0 || strcmp(*p, "team") == 0 ||
            strcmp(*p, "squad") == 0 || strcmp(*p, "guys") == 0;
        if (!team_word && !port_bot_command_parse(*p, &c)) {
            printf("FAIL grammar phrase \"%s\" is not a command\n", *p);
            g_failures++;
        }
        if (strstr(grammar, *p) == 0) {
            printf("FAIL grammar is missing \"%s\" (buffer too small?)\n", *p);
            g_failures++;
        }
    }

    if (g_failures) {
        printf("%d failures\n", g_failures);
        return 1;
    }
    printf("bot_commands: all passed\n");
    return 0;
}
