#ifndef CACHE_CACHE_FILE_BYTE_SWAP_H
#define CACHE_CACHE_FILE_BYTE_SWAP_H

// Cache files are stored big-endian. The Xbox reads them in place; a little-endian host
// converts the header and the tag section once, where the raw file bytes become structures,
// and each resource page once, when it has been read and its hash checked.

struct s_cache_file_header;
class c_tag_resource_page_datum;

#if defined(_XBOX) && !defined(__clang__)

static __forceinline void cache_file_header_to_host(s_cache_file_header *)
{
}

static __forceinline void cache_file_header_to_disk(s_cache_file_header *)
{
}

static __forceinline bool cache_file_tags_to_host(const s_cache_file_header *, void *)
{
    return true;
}

static __forceinline void cache_file_resource_page_to_host(const s_cache_file_header *, const void *, c_tag_resource_page_datum *)
{
}

static __forceinline void cache_file_resource_page_moved(const void *, unsigned long)
{
}

static __forceinline long cache_file_checksum_to_host(long checksum)
{
    return checksum;
}

#else

#include "cache/tag_resource_page_table.h"
#include "cache/tag_resource_page_allocator.h"

#include "platform/map_data.h"
#include "platform/renderer.h"

// The header swap is its own inverse, so one call converts in either direction.
static __forceinline void cache_file_header_to_host(s_cache_file_header *header)
{
    port_cache_swap_header(header);
}

static __forceinline void cache_file_header_to_disk(s_cache_file_header *header)
{
    port_cache_swap_header(header);
}

static __forceinline bool cache_file_tags_to_host(const s_cache_file_header *header, void *tag_buffer)
{
    return port_cache_swap_tags(header, tag_buffer, 1, 0) != 0;
}

// The page's layout index is the low half of its handle, the one the datum handler sizes it by.
static __forceinline bool cache_file_resource_page_to_host(const s_cache_file_header *header, const void *tag_buffer,
    c_tag_resource_page_datum *page, unsigned *failed)
{
    void *data = (void *)page->m_page->buffer.m_address;
    unsigned bytes = page->m_datum_handler->get_page_size(page->m_handle);
    // No conversion table is normal on some maps. Only a known bad animation
    // rejects the page. Never retry conversion on partially modified bytes.
    port_cache_convert_page_checked(header, tag_buffer, page->m_handle & 0xffff, data, bytes, port_page_to_host, failed);
    if (*failed != 0xffffffffu) return false;
    // A read replaces texels even on maps without a resource conversion table.
    port_renderer_memory_streamed(data, bytes);
    return true;
}

// Compaction moved a ready page (lruv_move_tag_resource_page): its new memory holds the page's bytes now.
static __forceinline void cache_file_resource_page_moved(const void *data, unsigned long size)
{
    port_renderer_memory_streamed(data, (unsigned int)size);
}

// The inverse of cache_file_resource_page_to_host: back to the order the page has on disc.
static __forceinline bool cache_file_resource_page_to_big_endian(const s_cache_file_header *header, const void *tag_buffer,
    c_tag_resource_page_datum *page, unsigned *failed)
{
    port_cache_convert_page_checked(header, tag_buffer, page->m_handle & 0xffff,
        (void *)page->m_page->buffer.m_address, page->m_datum_handler->get_page_size(page->m_handle), port_page_to_disc, failed);
    return *failed == 0xffffffffu;
}

// The copy checksum XORs the file's 64-bit words as the host reads them; the XOR commutes with the
// byte order, so a little-endian sum is the big-endian one byte-reversed.
static __forceinline long cache_file_checksum_to_host(long checksum)
{
#if defined(__clang__) || defined(__GNUC__)
    return (long)__builtin_bswap32((unsigned long)checksum);
#else
    return (long)_byteswap_ulong((unsigned long)checksum);
#endif
}

#endif

#endif // CACHE_CACHE_FILE_BYTE_SWAP_H
