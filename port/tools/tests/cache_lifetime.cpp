// Run via cache_ownership.py. Include the converter here to check its
// private allocation records without shipping test hooks.
#include "../../data/cache_swap.cpp"
#include "../../data/resource_swap.h"
#include <stdio.h>

#define REQUIRE(condition) do { if (!(condition)) { \
    fprintf(stderr, "line %d failed: %s\n", __LINE__, #condition); return 1; \
} } while (0)

static unsigned live;
static bool reject;

extern "C" void *port_tag_arena_alloc(size_t bytes)
{
    if (reject) return nullptr;
    void *p = calloc(1, bytes);
    if (p) ++live;
    return p;
}

extern "C" void port_tag_arena_free(void *p, size_t)
{
    --live;
    free(p);
}

void check_teardown();

int main()
{
    uint8_t first[64] = {}, second[64] = {};
    uint8_t header[0x3000] = {};
    REQUIRE(!port_havok_unpack_alloc_64(nullptr, 16));
    REQUIRE(!port_havok_unpack_alloc_64(first, (size_t)UINT32_MAX + 1));
    for (unsigned cycle = 0; cycle < 32; ++cycle) {
        uint32_t va = 0;
        REQUIRE(private_copy_alloc(first, 9, 0, 123, 1, 2, &va));
        REQUIRE(private_copy_find(first, va));
        auto *a = (uint8_t *)port_havok_unpack_alloc_64(first, 21);
        REQUIRE(a && ((uintptr_t)a & 15) == 0 && !a[20] && live == 1);
        a[20] = 91;
        reject = true;
        s_swap_ctx context = {};
        context.tag_base = second;
        privatize_shared_block(&context, second, 0, 1, 2, 12);
        REQUIRE(context.private_copy_failed);
        port_cache_release_tags(second);
        REQUIRE(live == 1 && g_private_count == 1 && a[20] == 91);
        reject = false;
        REQUIRE(private_copy_alloc(second, 12, 0, 456, 1, 2, &va));
        auto *b = (uint8_t *)port_havok_unpack_alloc_64(second, 16);
        REQUIRE(b && live == 2 && g_private_count == 2);
        b[7] = 42;

        // Reusing a tag address for an empty or truncated cache retires
        // its previous generation even when conversion exits early.
        header[0x18] = cycle & 1;
        REQUIRE(port_cache_swap_tags(header, first, 1, nullptr) == !(cycle & 1));
        port_cache_release_tags(first);
        port_cache_release_tags(nullptr);
        REQUIRE(live == 1 && g_private_count == 1 && private_copy_find(second, va));
        REQUIRE(b[7] == 42);
        port_cache_release_tags(second);
        port_cache_release_tags(second);
        REQUIRE(!live && !g_private_arenas && !g_private_copies && !g_private_capacity && !g_private_count);
    }

    // One zone with no paged resources. The host resolves its own view,
    // and leaves the page alone in both directions.
    uint32_t tags[0x280 / 4] = {};
    uint32_t shared = 0x12345678;
    REQUIRE(!port_cache_convert_page(header, tags, 1, &shared, sizeof(shared), port_page_to_host));
    constexpr uint32_t base = 0x1000;
    const uint32_t size = sizeof(tags);
    memcpy(header + 0x2e8, &base, 4);
    memcpy(header + 0x10, &base, 4);
    memcpy(header + 0x18, &size, 4);
    tags[0] = 1;
    tags[1] = base + 0x20;
    tags[2] = 1;
    tags[3] = base + 0x30;
    tags[0x20 / 4] = 0x7a6f6e65; // zone
    tags[0x34 / 4] = base + 0x40;
    REQUIRE(port_cache_convert_page(header, tags, 1, &shared, sizeof(shared), port_page_to_host));
    REQUIRE(port_cache_convert_page(header, tags, 1, &shared, sizeof(shared), port_page_to_disc));
    REQUIRE(shared == 0x12345678);
    port_cache_release_tags(tags);

    port_resource_page_mark_host_order(&shared, sizeof(shared));
    for (uint32_t map = 1; map <= 64; ++map) {
        // Use different addresses and force the history table to grow.
        for (unsigned i = 0; i < 2304; ++i) {
            uint32_t page[] = {map, i};
            port_resource_page_mark_host_order(page, sizeof(page));
        }
        uint32_t old[] = {map, 2222}, moved = shared;
        port_resource_begin_map();
        REQUIRE(port_resource_page_is_host_order(old, sizeof(old)));
        REQUIRE(port_resource_page_is_host_order(&moved, sizeof(moved)));
        port_resource_page_mark_host_order(&moved, sizeof(moved));
        port_resource_finish_relocation();
        REQUIRE(!port_resource_page_is_host_order(old, sizeof(old)));
        REQUIRE(port_resource_page_is_host_order(&shared, sizeof(shared)));
    }
    port_resource_begin_map();
    port_resource_page_mark_host_order(first, sizeof(first));
    port_resource_dispose_page_history();
    port_resource_dispose_page_history();
    REQUIRE(!port_resource_page_is_host_order(first, sizeof(first)));
    REQUIRE(!port_resource_page_is_host_order(&shared, sizeof(shared)));
    check_teardown();
    puts("32 tag owner cycles and 64 page relocations passed");
    return 0;
}
