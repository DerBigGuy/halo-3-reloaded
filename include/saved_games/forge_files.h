#ifndef SAVED_GAMES_FORGE_FILES_H
#define SAVED_GAMES_FORGE_FILES_H

// The game still addresses its map as <content drive>:\sandbox.map. Only this
// saved-game path goes through the Forge codec. Keep cache and disc I/O separate.
#ifdef __cplusplus
extern "C" {
#define FORGE_CALL __cdecl
#else
#define FORGE_CALL PORT_MS_ABI
#endif
int FORGE_CALL port_forge_read(const char *path, void *native_file, unsigned int capacity);
int FORGE_CALL port_forge_write(const char *path, const void *native_file, unsigned int size);
int FORGE_CALL port_forge_metadata(const void *prefix, unsigned int size, void *metadata);
int FORGE_CALL port_forge_rewrite(const char *source, const char *destination, const void *metadata);
#undef FORGE_CALL
#ifdef __cplusplus
}
#endif
#endif
