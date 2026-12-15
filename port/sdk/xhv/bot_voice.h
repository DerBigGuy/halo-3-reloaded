// port/sdk/xhv/bot_voice.h: the bots' ears. What the local player says into the voice chat microphone, recognized
// on the player's own machine by Vosk (loaded at run time, limited to the squad commands' phrases), as text for the
// host's bots to act on (port/sdk/online/bot_commands.h, mp_bots_orders.inl). Off unless [audio] bot_voice_commands
// is on, and silent until the bots ask for it (bot_voice_listen): nothing is recognized or kept otherwise, and no
// audio leaves the machine. The setup and the threads: bot_voice.c.
//
// Host C, called from the MS ABI bots and from the capture thread: ints and pointers only, the same on both ABIs.
#ifndef PORT_XHV_BOT_VOICE_H
#define PORT_XHV_BOT_VOICE_H

#include "../runtime/port_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

enum bot_voice_state {
    BOT_VOICE_OFF = 0,     // not asked for yet
    BOT_VOICE_LOADING,     // the recognizer is starting (a second or two, on its own thread)
    BOT_VOICE_READY,       // listening whenever bot_voice_listen is being called
    BOT_VOICE_UNAVAILABLE, // no libvosk, no model, or no thread: logged once, and the bots take no spoken orders
};

// The capture thread (xhv_voice.c), each 20 ms frame of player 1's microphone and whether the voice activity detector
// has it as speech. Cheap when nobody is listening.
void bot_voice_capture_frame(const short *pcm, int talking);

// The game's thread, every tick the host's bots can take orders: starts the recognizer the first time and keeps it
// listening for two seconds more. When the calls stop (the match is over, the setting went off), it stops hearing.
PORT_MS_ABI void bot_voice_listen(void);

// The next thing heard, as the recognizer's words ("get on the gun"), into `out`: 1, or 0 when nothing is waiting.
PORT_MS_ABI int bot_voice_take(char *out, unsigned capacity);

PORT_MS_ABI int bot_voice_state(void);

#ifdef __cplusplus
}
#endif

#endif
