#ifndef PLATFORM_MAP_DATA_H
#define PLATFORM_MAP_DATA_H

#include "abi.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Header and tag buffers are owned by the game. Only the host interprets
// page lookup tables and tracks converted allocations for an owner.
struct s_port_cache_swap_stats;
void PORT_ENGINE_CALL port_cache_swap_header(void *header);
int PORT_ENGINE_CALL port_cache_swap_tags(const void *header, void *tags, int from_big_endian,
    struct s_port_cache_swap_stats *stats);
void PORT_ENGINE_CALL port_cache_release_tags(const void *tags);
void *PORT_ENGINE_CALL port_havok_unpack_alloc_64(const void *tags, size_t bytes);

enum port_page_order { port_page_to_disc = 0, port_page_to_host = 1 };
int PORT_ENGINE_CALL port_cache_convert_page(const void *header, const void *tags, unsigned index,
    void *data, unsigned bytes, enum port_page_order direction);
// A relocated page with a different conversion layout must be read again.
// The checked result reports this value, a failed animation resource index,
// or 0xffffffffu for no rejection (including maps without a conversion table).
// Rejected bytes may have been partially converted. Discard them.
#define PORT_PAGE_LAYOUT_MISMATCH 0xfffffffeu
int PORT_ENGINE_CALL port_cache_convert_page_checked(const void *header, const void *tags, unsigned index,
    void *data, unsigned bytes, enum port_page_order direction, unsigned *failed_resource);
int PORT_ENGINE_CALL port_resource_trace_enabled(void);
int PORT_ENGINE_CALL port_resource_page_is_host_order(const void *data, unsigned bytes);

// Moved pages remain recognizable until the new map finishes adopting them.
void PORT_ENGINE_CALL port_resource_begin_map(void);
void PORT_ENGINE_CALL port_resource_finish_relocation(void);
void PORT_ENGINE_CALL port_resource_dispose_page_history(void);

#ifdef __cplusplus
}
#endif
#endif
