#ifndef CACHE_CACHE_FILE_MODS_H
#define CACHE_CACHE_FILE_MODS_H

#if !defined(_XBOX) || defined(__clang__)
#include "cache/cache_file_header.h"

extern "C" int __cdecl port_config_modded_maps(void);
extern "C" void __cdecl port_write_error(const char *text);

static inline void cache_file_mod_log(const char *path, const char *reason)
{
    if (!port_config_modded_maps())
        return;
    port_write_error("modded maps: ");
    port_write_error(path ? path : "(unknown)");
    port_write_error(" - ");
    port_write_error(reason);
    port_write_error("\n");
}

template <unsigned int N>
static inline bool cache_file_mod_terminated(const char (&field)[N])
{
    for (unsigned int i = 0; i < N; ++i)
        if (!field[i])
            return true;
    return false;
}

// An editor may leave a stale digest. Bound the page-rounded read and the
// six allocation ranges before scenario_tags_load hashes or protects any tag memory.
static inline const char *cache_file_mod_layout_error(const s_cache_file_header &header)
{
    const long bytes = header.total_tags_size;
    if (!cache_file_mod_terminated(header.build) || !cache_file_mod_terminated(header.scenario_path) ||
        !cache_file_mod_terminated(header.name))
        return "unterminated build, scenario path or name";
    if (header.file_size < (long)sizeof(header))
        return "declared size smaller than the cache header";
    if (bytes < 0 || (bytes & 0xfff) != 0)
        return "tag size must be a nonnegative multiple of 4096";
    if (bytes != 0)
    {
        // tags_offset is virtual. cached_map_file_read_header adds the section's signed delta.
        const long long offset = (long long)header.map_file_offsets[2] + header.tags_offset;
        if (header.map_file_offsets[2] == -1 || offset < (long long)sizeof(header) ||
            offset + bytes > header.file_size)
            return "tag section outside the declared file";
    }

    long remaining = bytes;
    for (int i = 0; i < 6; ++i)
    {
        const cache_file_allocation_range &range = header.ranges[i];
        if (range.size < 0 || range.size > remaining)
            return "tag allocation range exceeds the section";
        if (range.size && (unsigned long)range.start != header.tag_memory_base + (bytes - remaining))
            return "noncontiguous tag allocation ranges";
        remaining -= range.size;
    }
    return remaining == 0 ? 0 : "tag allocation ranges do not cover the section";
}

static inline bool cache_file_mod_table_in_range(const s_cache_file_header &header, unsigned int address)
{
    return header.total_tags_size >= (long)sizeof(s_cache_file_tags_header) &&
        address >= header.tag_memory_base &&
        address - header.tag_memory_base <= header.total_tags_size - sizeof(s_cache_file_tags_header);
}
#endif

#endif
