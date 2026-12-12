// CPU-only, synthetic headers. Compile with the halo3_game flags.
#include "cache/cache_file_mods.h"
#include "cache/map_mod_catalog.h"

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)

static void be32(unsigned char *p, unsigned int value)
{
    p[0] = value >> 24;
    p[1] = value >> 16;
    p[2] = value >> 8;
    p[3] = value;
}

int main()
{
    static s_cache_file_header h = {};
    h.file_size = 0x7000;
    h.tags_offset = 0x4000;
    h.map_file_offsets[2] = -0x1000;
    h.total_tags_size = 0x4000;
    h.tag_memory_base = 0xbfbfc000;
    h.ranges[0].start = h.tag_memory_base;
    h.ranges[0].size = 0x1000;
    h.ranges[4].start = h.tag_memory_base + 0x1000;
    h.ranges[4].size = 0x3000;
    CHECK(!cache_file_mod_layout_error(h));
    CHECK(cache_file_mod_table_in_range(h, h.tag_memory_base));
    CHECK(!cache_file_mod_table_in_range(h, h.tag_memory_base - 1));
    CHECK(!cache_file_mod_table_in_range(h, h.tag_memory_base + h.total_tags_size - 1));
    h.cached_map_checksum ^= 0x100;
    CHECK(!cache_file_mod_layout_error(h));
    --h.file_size;
    CHECK(cache_file_mod_layout_error(h));
    ++h.file_size;
    ++h.ranges[4].start;
    CHECK(cache_file_mod_layout_error(h));
    --h.ranges[4].start;
    --h.ranges[4].size;
    CHECK(cache_file_mod_layout_error(h));
    ++h.ranges[4].size;
    --h.total_tags_size;
    CHECK(cache_file_mod_layout_error(h));
    ++h.total_tags_size;
    for (unsigned int i = 0; i < sizeof(h.build); ++i)
        h.build[i] = 'X';
    CHECK(cache_file_mod_layout_error(h));

    CHECK(map_mod_stem_valid("Example 01-beta"));
    CHECK(map_mod_stem_valid("", true));
    CHECK(!map_mod_stem_valid(""));
    CHECK(!map_mod_stem_valid("..\\disc"));
    CHECK(!map_mod_stem_valid("dlc:level"));
    CHECK(!map_mod_stem_valid("foo.map"));
    CHECK(!map_mod_stem_valid("folder/level"));
    CHECK(!map_mod_stem_valid("level "));
    char long_name[96];
    for (int i = 0; i < 96; ++i) long_name[i] = 'x';
    CHECK(!map_mod_stem_valid(long_name));

    unsigned char b[48 + 20 + 17] = {};
    be32(b, 0x5f626c66);
    be32(b + 4, 48);
    be32(b + 8, 0x10002);
    b[12] = 255;
    b[13] = 254;
    be32(b + 48, 0x6c65766c);
    be32(b + 52, 20);
    be32(b + 56, 0x30000);
    be32(b + 68, 0x5f656f66);
    be32(b + 72, 17);
    be32(b + 76, 0x10000);
    be32(b + 80, 68);
    unsigned int n = 0;
    CHECK(map_mod_blf(b, sizeof(b), false, &n) == b + 48 && n == 20);
    CHECK(!map_mod_blf(b, sizeof(b), true, &n));
    for (unsigned int i = 0; i < sizeof(b); ++i)
        CHECK(!map_mod_blf(b, i, false, &n));
    be32(b + 48, 0x636d706e);
    be32(b + 56, 0x10000);
    CHECK(map_mod_blf(b, sizeof(b), true, &n) == b + 48);
    be32(b + 80, 67);
    CHECK(!map_mod_blf(b, sizeof(b), true, &n));
    be32(b + 80, 68);
    be32(b + 52, 0xffffffff);
    CHECK(!map_mod_blf(b, sizeof(b), true, &n));
    be32(b + 52, 0);
    CHECK(!map_mod_blf(b, sizeof(b), true, &n));
    return 0;
}
