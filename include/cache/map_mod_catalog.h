#ifndef CACHE_MAP_MOD_CATALOG_H
#define CACHE_MAP_MOD_CATALOG_H

// Local Xbox 360 metadata only. Do not change the network/DLC BLF verifier.
// Restrict map keys to a single filename stem, never a drive or a relative path.
static inline bool map_mod_stem_valid(const char *name, bool allow_empty = false)
{
    if (!name[0])
        return allow_empty;
    for (unsigned int i = 0; i < 96; ++i)
    {
        const char c = name[i];
        if (!c)
            return name[i - 1] != ' ';
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-' || (i && c == ' ')))
            return false;
    }
    return false;
}

static inline unsigned int map_mod_be32(const unsigned char *p)
{
    return ((unsigned int)p[0] << 24) | ((unsigned int)p[1] << 16) |
        ((unsigned int)p[2] << 8) | p[3];
}

// Accept a bounded, complete BLF, including an editor's stale signature or
// unsigned footer. Ignore optional chunks, never trust their declared lengths.
static inline const unsigned char *map_mod_blf(const unsigned char *data, unsigned int size,
    bool campaign, unsigned int *payload_size)
{
    const unsigned char *payload = 0;
    const unsigned int wanted = campaign ? 0x636d706e : 0x6c65766c; // cmpn / levl
    for (unsigned int pos = 0; size - pos >= 12; )
    {
        const unsigned char *chunk = data + pos;
        const unsigned int type = map_mod_be32(chunk);
        const unsigned int length = map_mod_be32(chunk + 4);
        const unsigned int version = map_mod_be32(chunk + 8) >> 16;
        if (length < 12 || length > size - pos)
            return 0;
        if (!pos)
        {
            if (type != 0x5f626c66 || version != 1 || length < 48 ||
                chunk[12] != 0xff || chunk[13] != 0xfe)
                return 0;
        }
        else if (type == wanted)
        {
            if (payload || version != (campaign ? 1u : 3u) || (pos & 3))
                return 0;
            payload = chunk;
            *payload_size = length;
        }
        else if (type == 0x5f656f66) // _eof
        {
            if (length != size - pos || length < 17 || version != 1 ||
                map_mod_be32(chunk + 12) != pos)
                return 0;
            return payload;
        }
        pos += length;
    }
    return 0;
}

#endif
