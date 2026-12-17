#ifndef SAVED_GAMES_CONSOLE_SAVED_CONTENT_H
#define SAVED_GAMES_CONSOLE_SAVED_CONTENT_H

// Byte offsets into a checked Xbox 360 game variant or screenshot. No pointers cross the host/game boundary.
typedef struct port_console_blf {
    unsigned int author, content, payload, footer, end;
    unsigned int screenshot;
} port_console_blf;

#ifdef __cplusplus
extern "C" {
#define CONSOLE_BLF_CALL __cdecl
#else
#define CONSOLE_BLF_CALL PORT_MS_ABI
#endif
// Inspect the original bytes first. Authenticate any signed footer before converting the same private buffer.
// The game variant's mpvr body still needs game_variant_decode_blf and game_variant_encode_blf.
int CONSOLE_BLF_CALL port_console_blf_inspect(const unsigned char *file, unsigned int size, port_console_blf *layout);
void CONSOLE_BLF_CALL port_console_blf_convert(unsigned char *file, const port_console_blf *layout);
#undef CONSOLE_BLF_CALL
#ifdef __cplusplus
}
#endif
#endif
