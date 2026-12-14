// Host declarations for game-visible allocations and the low address window.
#pragma once

#include "../runtime/port_abi.h"

#ifdef __cplusplus
extern "C" {
#else
// Host C implementations and callers share the SDK's pointer-width size,
// address and alignment. SDK C++ gets its declarations from xbox.h.
void *PORT_MS_ABI XPhysicalAlloc(__SIZE_TYPE__ size, __SIZE_TYPE__ address,
    __SIZE_TYPE__ alignment, unsigned int protect);
void PORT_MS_ABI XPhysicalFree(void *address);
#endif

// The automatic game allocators search two disjoint address ranges. Fixed
// Xbox pages and their cached aliases occupy the hole, keep it reserved.
#define PORT_LOW4G_LO 0x20000000ull
#define PORT_LOW4G_HOLE_BEGIN 0xa0000000ull
#define PORT_LOW4G_HOLE_END 0xe0000000ull
#define PORT_LOW4G_HI 0xf8000000ull
#define PORT_LOW4G_GRANULE 0x10000ull

static inline int port_memory_in_window(unsigned long long address)
{
    return (address >= PORT_LOW4G_LO && address < PORT_LOW4G_HOLE_BEGIN) ||
           (address >= PORT_LOW4G_HOLE_END && address < PORT_LOW4G_HI);
}

// Native data conversion keeps tag and Havok references in 32-bit fields.
// The arena size is a 64 KiB multiple and is needed by POSIX hosts at release.
void *port_tag_arena_alloc(__SIZE_TYPE__ bytes);
void port_tag_arena_free(void *address, __SIZE_TYPE__ bytes);

#ifdef __cplusplus
}
#endif
