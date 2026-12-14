#ifndef PHYSICS_HAVOK_TAG_UNPACK_64_H
#define PHYSICS_HAVOK_TAG_UNPACK_64_H

#ifdef HALO3_64BIT

#include <stddef.h>
#include <string.h>
#include "tag_files/tag_types.h"
#if !defined(_XBOX) || defined(__clang__)
#include "cache/cache_file_globals.h"
#include "platform/map_data.h"
#endif

extern "C" {
void *GetProcessHeap(void);
void *RtlAllocateHeap(void *heap, unsigned long flags, size_t bytes);
#if defined(_XBOX) && !defined(__clang__)
void *port_havok_unpack_alloc_64(size_t bytes);
#endif
}

// Sentinel written into s_tag_block::definition.value once a 32-bit on-disk Havok tag block
// has been unpacked into a low-4GB 64-bit array, ensuring fixup calls are O(1) idempotent.
static const unsigned long k_tag_block_unpacked_64_sentinel = 0x48363455u; // 'H64U'

static __forceinline bool tag_block_is_unpacked_64(const s_tag_block *block)
{
    return block->definition.value == k_tag_block_unpacked_64_sentinel;
}

static __forceinline void tag_block_mark_unpacked_64(s_tag_block *block)
{
    block->definition.value = k_tag_block_unpacked_64_sentinel;
}

// The unpacked arrays stay attached to the tags for the whole map. The arena
// returns zeroed, aligned storage representable by s_tag_block::address.
static __forceinline void *havok_unpack_alloc_64(size_t bytes)
{
    if (bytes == 0)
        bytes = 16;
#if !defined(_XBOX) || defined(__clang__)
    const void *owner = g_cache_file_globals.tag_cache_base_address;
    if (owner)
        return port_havok_unpack_alloc_64(owner, bytes);
    return RtlAllocateHeap(GetProcessHeap(), 0x08u /* HEAP_ZERO_MEMORY */, bytes);
#elif defined(__x86_64__) && defined(__ELF__)
    return port_havok_unpack_alloc_64(bytes);
#else
    return RtlAllocateHeap(GetProcessHeap(), 0x08u /* HEAP_ZERO_MEMORY */, bytes);
#endif
}

#endif // HALO3_64BIT

#endif // PHYSICS_HAVOK_TAG_UNPACK_64_H
