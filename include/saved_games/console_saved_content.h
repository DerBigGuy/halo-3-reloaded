#ifndef SAVED_GAMES_CONSOLE_SAVED_CONTENT_H
#define SAVED_GAMES_CONSOLE_SAVED_CONTENT_H

#include "../platform/abi.h"

// Byte offsets into a checked Xbox 360 game variant or screenshot. No pointers cross the host/game boundary.
typedef struct port_console_blf {
    unsigned int author, content, payload, footer, end;
    unsigned int screenshot;
} port_console_blf;

#ifdef __cplusplus
extern "C" {
#endif
// A prefix check only decides whether to read the rest. Inspect the complete file and authenticate its
// original footer before converting the same private buffer.
// The game variant's mpvr body still needs game_variant_decode_blf and game_variant_encode_blf.
int PORT_ENGINE_CALL port_console_blf_candidate(const unsigned char *prefix, unsigned int size);
int PORT_ENGINE_CALL port_console_blf_inspect(const unsigned char *file, unsigned int size, port_console_blf *layout);
void PORT_ENGINE_CALL port_console_blf_convert(unsigned char *file, const port_console_blf *layout);
#ifdef __cplusplus
}
#endif
#endif
