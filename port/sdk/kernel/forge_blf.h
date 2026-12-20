// Halo 3 TU2 uncompressed saved maps. All supported hosts are little endian.
#ifndef PORT_KERNEL_FORGE_BLF_H
#define PORT_KERNEL_FORGE_BLF_H

enum {
    PORT_FORGE_METADATA = 0x40,
    PORT_FORGE_METADATA_SIZE = 0xf8,
    PORT_FORGE_VARIANT = 0x148,
    PORT_FORGE_FOOTER = 0xe1d8,
    PORT_FORGE_FILE_SIZE = 0xe1e9,   // through the last byte of _eof
    PORT_FORGE_NATIVE_SIZE = 0xe1f0, // sizeof(s_blffile_map_variant)
    PORT_FORGE_MAX_SIZE = 0xf000     // a final partial 4 KiB disk block may be padded
};

// Decode either Xbox or old PC data in a scratch buffer. On failure discard the buffer.
// Encode a validated native image in place. Neither conversion touches trailing padding.
int port_forge_blf_decode(unsigned char *file, unsigned int size);
int port_forge_blf_encode(unsigned char *file, unsigned int size);
int port_forge_blf_header(const unsigned char *prefix, unsigned int size, void *metadata);
int port_blam_film_header(unsigned char *file, unsigned int footer);
// Strip session-local references only from a copy going into the running game.
void port_forge_blf_prepare_play(unsigned char *file);
void port_blam_native_header(unsigned char *file, unsigned int footer, int screenshot);

#endif
