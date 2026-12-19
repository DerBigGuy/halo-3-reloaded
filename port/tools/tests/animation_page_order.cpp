// Standalone CPU test. Link cache_swap.cpp, resource_swap.cpp and geometry_swap.cpp.
#include "../../data/resource_swap.h"
#include "../../../include/animations/animation_codec_bounds.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REQUIRE(condition) do { if (!(condition)) { \
    fprintf(stderr, "line %d failed: %s\n", __LINE__, #condition); return 1; \
} } while (0)

extern "C" void *port_tag_arena_alloc(size_t bytes) { return calloc(1, bytes); }
extern "C" void port_tag_arena_free(void *p, size_t) { free(p); }

static void put(uint8_t *p, uint32_t value) { memcpy(p, &value, sizeof(value)); }
static uint32_t get(const uint8_t *p) { uint32_t value; memcpy(&value, p, 4); return value; }

using animation_codec_bounds::section;
using animation_codec_bounds::failure;

// Exercise the actual page converter and pose checks for both static translation
// failures. Compute the bad addresses as integers without touching them.
static int static_translation(uint8_t *header, uint8_t *tags, uint8_t *member,
                              unsigned rotations, unsigned translations, unsigned base, unsigned fault)
{
    const unsigned offset = 32 + 8 * rotations;
    const unsigned scale = offset + translations * 12;
    const unsigned bytes = scale + 4;
    const unsigned size = bytes + 24; // two words per component
    uint8_t host[416] = {1, (uint8_t)rotations, (uint8_t)translations, 1}, page[416], disc[416];
    REQUIRE(size <= sizeof(host));
    memset(member, 0, 0x30);
    member[8] = 1;
    member[10] = (uint8_t)rotations;
    member[12] = 24;
    put(member + 0x12, bytes);
    put(member + 0x1c, size);
    put(host + 4, 0x3f800000);
    put(host + 12, offset);
    put(host + 16, scale);
    put(host + 20, UINT32_MAX); // unused static stride
    put(host + 32, 0x12345678);
    put(host + offset + 8, 0x3f800000);
    put(host + scale, 0x40000000);
    put(host + bytes, UINT32_MAX);
    put(host + bytes + 4, UINT32_MAX); // padding above the node count is ignored
    put(host + bytes + 8, translations > 3 ? 7u : (1u << translations) - 1);
    if (translations > 3) put(host + bytes + 12, (1u << (translations - 3)) - 1);
    put(host + bytes + 16, 1);
    unsigned failed = 0;
    auto convert = [&](port_page_order order) {
        return port_cache_convert_page_checked(header, tags, 1, page, size, order, &failed);
    };
    memcpy(page, host, size);
    failure error;
    const section pose = {page, bytes, false};
    REQUIRE(pose.validate_pose(1, rotations, page + bytes, 24, error));
    REQUIRE(!pose.validate_pose(1, rotations, page + bytes, 23, error));
    REQUIRE(convert(port_page_to_disc) && failed == UINT32_MAX);
    memcpy(disc, page, size);
    REQUIRE(base + get(page + 12) + 8 == fault);
    REQUIRE(get(page + 32) == 0x34127856 && get(page + offset + 8) == 0x803f);
    REQUIRE(!pose.validate_pose(1, rotations, page + bytes, 24, error));
    REQUIRE(!strcmp(error.field, "translation") && error.value == get(disc + 12));
    REQUIRE(!convert(port_page_to_disc) && failed == 0 && !memcmp(page, disc, size));
    REQUIRE(convert(port_page_to_host) && failed == UINT32_MAX && !memcmp(page, host, size));
    REQUIRE(port_resource_page_is_host_order(page, size));
    port_resource_dispose_page_history();
    REQUIRE(!convert(port_page_to_host) && failed == 0 && !memcmp(page, host, size));
    REQUIRE(!port_resource_page_is_host_order(page, size));

    put(page + 16, bytes - 3);
    REQUIRE(!pose.validate(1, error) && !strcmp(error.field, "scale"));
    put(page + 16, scale);
    put(page + bytes + 8, 0xff);
    REQUIRE(!pose.validate_pose(1, rotations, page + bytes, 24, error) && !strcmp(error.field, "channels"));
    memcpy(page, disc, size);
    REQUIRE(convert(port_page_to_host) && !memcmp(page, host, size)); // fresh read
    port_resource_dispose_page_history();
    return 0;
}

static int mixed_sections()
{
    // A 100-frame rotation stride is one encoding that fits the other
    // Windows offset. The log alone cannot distinguish it from 116 frames.
    constexpr unsigned frames = 100, fixed = 52, animated = 32 + 3 * frames * 8;
    constexpr unsigned bytes = fixed + animated + 24;
    uint8_t member[0x30] = {}, blob[bytes] = {1, 1, 1}, saved[bytes];
    member[8] = frames;
    member[10] = 4;
    member[12] = member[13] = 12;
    put(member + 0x12, fixed);
    put(member + 0x18, animated);
    put(blob + 12, 40);
    put(blob + 16, UINT32_MAX); // no scale channels
    put(blob + 32, 0x12345678);
    uint8_t *keys = blob + fixed;
    keys[0] = 3;
    keys[1] = 3;
    put(keys + 20, frames * 8);
    put(keys + animated, 1);
    put(keys + animated + 4, 1);
    put(keys + animated + 12, 14);
    memcpy(saved, blob, bytes);
    REQUIRE(port_resource_swap_animation_data(member, blob, bytes, 0, nullptr));
    REQUIRE(32u + 2u * get(keys + 20) == 0x40060020u);
    REQUIRE(port_resource_swap_animation_data(member, blob, bytes, 1, nullptr));
    REQUIRE(!memcmp(saved, blob, bytes));
    // A bad second section must leave the first section AND the flags intact.
    put(keys + 20, 0x20030000);
    memcpy(saved, blob, bytes);
    s_port_resource_swap_stats stats = {};
    REQUIRE(!port_resource_swap_animation_data(member, blob, bytes, 0, &stats));
    REQUIRE(stats.bounds_errors == 1 && stats.animation_codecs == 0 && !memcmp(saved, blob, bytes));
    REQUIRE(!port_resource_swap_animation_data(member, blob, bytes - 1, 0, nullptr));
    REQUIRE(!memcmp(saved, blob, bytes));
    return 0;
}

static int other_codecs()
{
    uint8_t member[0x30] = {}, blob[120], saved[120];
    member[8] = 2;
    member[10] = 3;
    put(member + 0x18, sizeof(blob));
    for (unsigned codec = 2; codec <= 8; ++codec) {
        memset(blob, 0, sizeof(blob));
        blob[0] = (uint8_t)codec;
        blob[1] = blob[2] = blob[3] = 1;
        const bool keyed = codec >= 4 && codec <= 7;
        if (keyed) {
            const unsigned offsets[] = {52, 56, 60, 64, 68, 72, 88, 112};
            memcpy(blob + 12, offsets, sizeof(offsets));
            for (unsigned i = 48; i <= 56; i += 4) put(blob + i, 2);
            for (unsigned i = 60; i <= 68; i += 4)
                put(blob + i, codec == 4 || codec == 6 ? 0x100u : 0x10000u);
            put(blob + 72, 0x12345678);
        } else {
            const unsigned layout[] = {64, 88, codec == 3 ? 16u : 32u, 24, 8};
            memcpy(blob + 12, layout, sizeof(layout));
            put(blob + 32, 0x12345678);
        }
        put(blob + 88, 0x3f800000);
        memcpy(saved, blob, sizeof(blob));
        REQUIRE(port_resource_swap_animation_data(member, blob, sizeof(blob), 0, nullptr));
        REQUIRE(get(blob + 88) == 0x803f);
        if (keyed) {
            REQUIRE(get(blob + 60) == (codec == 4 || codec == 6 ? 0x100u : 0x1000000u));
            REQUIRE(get(blob + 72) == 0x34127856);
        } else {
            REQUIRE(get(blob + 32) == (codec == 3 ? 0x34127856u : 0x78563412u));
        }
        REQUIRE(port_resource_swap_animation_data(member, blob, sizeof(blob), 1, nullptr));
        REQUIRE(!memcmp(saved, blob, sizeof(blob)));
        if (keyed) {
            failure error;
            const section pose = {blob, sizeof(blob), false};
            put(blob + 48, 0);
            REQUIRE(!pose.validate(2, error) && !strcmp(error.field, "keys"));
            put(blob + 48, 2);
            put(blob + 60, 0);
            REQUIRE(!pose.validate(2, error) && !strcmp(error.field, "last_key"));
            memcpy(blob, saved, sizeof(blob));
        }
        // Last component cannot run off the section or wrap the calculation.
        put(blob + (keyed ? 40 : 28), 0xfffffffc);
        memcpy(saved, blob, sizeof(blob));
        REQUIRE(!port_resource_swap_animation_data(member, blob, sizeof(blob), 0, nullptr));
        REQUIRE(!memcmp(saved, blob, sizeof(blob)));
    }
    return 0;
}

// A shared page can expose more members in the incoming map. The page
// verifier samples only the ends, which are deliberately identical here.
static int shared_page(uint8_t *header, uint8_t *tags)
{
    constexpr unsigned first = 1200, second = 2208;
    uint8_t page[4096] = {}, disc[4096];
    auto *zone = tags + 0x40;
    auto *entry = tags + 0x290;
    auto *control = tags + 0x300;
    put(tags + 0x2dc, 0x40000000u + first);
    put(tags + 0x2e0, 0x34 + 0x30);
    put(tags + 0x2e4, 0x40000000u + second);
    for (unsigned i = 0; i < 2; ++i) {
        auto *member = control + 12 + i * 0x30;
        memset(member, 0, 0x30);
        member[8] = member[10] = 1;
        member[12] = 12;
        put(member + 0x12, 52);
        put(member + 0x1c, 64);
        auto *blob = page + (i ? second : first);
        blob[0] = blob[1] = blob[2] = 1;
        put(blob + 12, 40);
        put(blob + 52, 1);
        put(blob + 56, 1);
        REQUIRE(port_resource_swap_animation_data(member, blob, 64, 0, nullptr));
    }
    unsigned failed = 0;
    auto convert = [&](port_page_order order) {
        return port_cache_convert_page_checked(header, tags, 1, page, sizeof(page), order, &failed);
    };
    memcpy(disc, page, sizeof(page));
    REQUIRE(convert(port_page_to_host) && failed == UINT32_MAX);
    REQUIRE(get(page + first + 12) == 40 && get(page + second + 12) == 0x28000000);
    REQUIRE(!memcmp(page, disc, 1024) && !memcmp(page + 3072, disc + 3072, 1024));
    port_resource_begin_map();
    REQUIRE(port_resource_page_is_host_order(page, sizeof(page)));
    put(control, 2);
    put(zone + 0x13c, 0x6c);
    put(entry + 0x18, 0x6c);
    put(entry + 0x28, 3);
    REQUIRE(!convert(port_page_to_disc) && failed == 0);
    REQUIRE(!memcmp(page + second, disc + second, 64));

    // Refill the entire rejected page from disc. A broken segment, member
    // block or fixup list must fail even when no statistics are collected.
    memcpy(page, disc, sizeof(page));
    put(tags + 0x284, sizeof(page) + 1);
    REQUIRE(!convert(port_page_to_host) && failed == 0);
    put(tags + 0x284, 0);
    put(tags + 0x2d4, 0x20000100);
    REQUIRE(!convert(port_page_to_host) && failed == 0);
    put(tags + 0x2d4, 0x2000000c);
    const unsigned fixups = get(entry + 0x2c);
    put(entry + 0x2c, fixups + 0x400);
    REQUIRE(!convert(port_page_to_host) && failed == 0);
    put(entry + 0x2c, fixups);
    REQUIRE(!port_resource_page_is_host_order(page, sizeof(page)));
    REQUIRE(convert(port_page_to_host) && failed == UINT32_MAX);
    REQUIRE(get(page + first + 12) == 40 && get(page + second + 12) == 40);
    port_resource_finish_relocation();
    REQUIRE(port_resource_page_is_host_order(page, sizeof(page)));

    // Once the previous map's history expires, the verifier still sees disc
    // bytes at both ends. Do not flip the resident animation headers again.
    port_resource_begin_map();
    port_resource_finish_relocation();
    REQUIRE(!port_resource_page_is_host_order(page, sizeof(page)));
    REQUIRE(!memcmp(page, disc, 1024) && !memcmp(page + 3072, disc + 3072, 1024));
    REQUIRE(!convert(port_page_to_host) && failed == 0);
    REQUIRE(get(page + first + 12) == 40 && get(page + second + 12) == 40);
    REQUIRE(!port_resource_page_is_host_order(page, sizeof(page)));
    memcpy(page, disc, sizeof(page));
    REQUIRE(convert(port_page_to_host) && failed == UINT32_MAX);
    REQUIRE(port_resource_page_is_host_order(page, sizeof(page)));
    return 0;
}

// One zone, one resource and one primary page. All addresses are relative
// to the same synthetic tag base in each map.
template <size_t N>
static void single_resource_zone(uint8_t *header, uint8_t *tags, const uint32_t (&type)[4],
                                 unsigned control_size, const uint32_t (&fixups)[N])
{
    constexpr unsigned base = 0x1000;
    put(header + 0x2e8, base);
    put(header + 0x10, base);
    put(header + 0x18, 0x400);
    put(tags, 1);
    put(tags + 4, base + 0x20);
    put(tags + 8, 1);
    put(tags + 12, base + 0x30);
    put(tags + 0x20, 0x7a6f6e65); // zone
    put(tags + 0x34, base + 0x40);
    auto *zone = tags + 0x40;
    put(zone + 4, 1);
    put(zone + 8, base + 0x260);
    memcpy(tags + 0x260, type, sizeof(type));
    put(zone + 0x4c, 1);
    put(zone + 0x50, base + 0x280);
    put(tags + 0x280, 0xffff0001); // primary page 1, absent secondary
    put(zone + 0x58, 1);
    put(zone + 0x5c, base + 0x290);
    auto *entry = tags + 0x290;
    put(entry + 0x18, control_size);
    put(entry + 0x24, 0x20000000); // root at control offset 0
    put(entry + 0x28, N / 2);
    put(entry + 0x2c, base + 0x2d0);
    static_assert(N % 2 == 0 && sizeof(fixups) <= 0x30);
    memcpy(tags + 0x2d0, fixups, sizeof(fixups));
    put(zone + 0x13c, control_size);
    put(zone + 0x148, base + 0x300);
}

// A lobby can keep a weapon page without having any resources on it. The
// verifier samples the first and last KiB, missing all the geometry here.
static int model_page()
{
    constexpr unsigned vertices = 1200, indices = 2048, stride = 24;
    uint8_t header[0x3000] = {}, tags[0x400] = {};
    uint8_t disc[4096] = {}, page[4096], moved[4096];
    disc[vertices] = 0x12;
    disc[vertices + 1] = 0x34;
    disc[indices + 3] = 1;
    disc[indices + 5] = 2;

    // One vertex buffer, one index buffer and a single rigid triangle.
    const uint32_t geometry_type[] = {0x8aeb8021, 0xf60a4164, 0x970c7091, 0x23365545};
    constexpr unsigned vb = 0x48, ib = vb + 0x1c;
    const uint32_t fixups[] = {
        0x1c, 0x20000030, 0x28, 0x2000003c, 0x30, 0x20000000 + vb, 0x3c, 0x20000000 + ib,
        vb + 20, 0x40000000 + vertices, ib + 16, 0x40000000 + indices,
    };
    single_resource_zone(header, tags, geometry_type, ib + 0x18, fixups);
    auto *control = tags + 0x300;
    put(control + 0x18, 1);
    put(control + 0x24, 1);
    put(control + vb, 3);
    put(control + vb + 4, (stride << 16) | 2);
    put(control + vb + 8, 3 * stride);
    put(control + ib + 4, 6);

    port_resource_dispose_page_history();
    auto convert = [&](uint8_t *data, port_page_order order) {
        return port_cache_convert_page(header, tags, 1, data, sizeof(page), order);
    };
    memcpy(page, disc, sizeof(page));
    REQUIRE(convert(page, port_page_to_host));
    REQUIRE(get(page + vertices) == 0x1234 && get(page + indices + 2) == 0x00020001);
    REQUIRE(!memcmp(page, disc, 1024) && !memcmp(page + 3072, disc + 3072, 1024));
    memcpy(moved, page, sizeof(page));

    // The next map has no conversion entry for page 1. A fresh precache of
    // the same page must stay in disc order, even at a recycled address.
    put(tags + 0x280, 0xffff0002); // this map only references page 2
    port_resource_begin_map();
    REQUIRE(port_resource_page_is_host_order(moved, sizeof(moved)));
    REQUIRE(convert(moved, port_page_to_disc) && convert(moved, port_page_to_host));
    memcpy(page, disc, sizeof(page));
    REQUIRE(convert(page, port_page_to_host));
    port_resource_finish_relocation();
    REQUIRE(!port_resource_page_is_host_order(page, sizeof(page)) && !memcmp(page, disc, sizeof(page)));

    // Mirror the pager's decision on returning to gameplay. A lost record
    // makes the second conversion succeed with indices 0, 256, 512.
    put(tags + 0x280, 0xffff0001);
    port_resource_begin_map();
    if (port_resource_page_is_host_order(moved, sizeof(moved)))
        REQUIRE(convert(moved, port_page_to_disc));
    REQUIRE(convert(moved, port_page_to_host));
    REQUIRE(convert(page, port_page_to_host));
    port_resource_finish_relocation();
    REQUIRE(get(moved + indices + 2) == 0x00020001 && !memcmp(moved, page, sizeof(page)));

    // A snow vehicle can use fewer resources on a shared page than its
    // standard variant. Model this with a vertex buffer but no index buffer.
    // Both layouts pass the sampled hash and neither has an animation guard.
    port_resource_dispose_page_history();
    put(control + 0x24, 0);
    memcpy(moved, disc, sizeof(moved));
    REQUIRE(convert(moved, port_page_to_host));
    REQUIRE(get(moved + vertices) == 0x1234 && get(moved + indices + 2) == 0x02000100);
    put(tags + 0x280, 0xffff0002);
    port_resource_begin_map();
    REQUIRE(convert(moved, port_page_to_disc) && convert(moved, port_page_to_host));
    port_resource_finish_relocation();
    REQUIRE(port_resource_page_is_host_order(moved, sizeof(moved)));

    // The incoming map needs both buffers. The pager must request a clean
    // read instead of reversing the untouched indices and publishing them.
    put(tags + 0x280, 0xffff0001);
    put(control + 0x24, 1);
    port_resource_begin_map();
    unsigned failed;
    REQUIRE(!port_cache_convert_page_checked(header, tags, 1, moved, sizeof(moved), port_page_to_disc, &failed));
    REQUIRE(failed == PORT_PAGE_LAYOUT_MISMATCH);
    port_resource_finish_relocation();
    REQUIRE(!port_resource_page_is_host_order(moved, sizeof(moved)));
    memcpy(moved, disc, sizeof(moved));
    REQUIRE(convert(moved, port_page_to_host) && !memcmp(moved, page, sizeof(page)));

    // Maps without a zone have no conversion table at all. Preserve known
    // contents there too, and forget them when no subsequent map adopts them.
    put(tags + 8, 0);
    port_resource_begin_map();
    REQUIRE(!convert(moved, port_page_to_host) && !convert(disc, port_page_to_host));
    port_resource_finish_relocation();
    REQUIRE(port_resource_page_is_host_order(moved, sizeof(moved)));
    REQUIRE(!port_resource_page_is_host_order(disc, sizeof(disc)));
    port_resource_begin_map();
    port_resource_finish_relocation();
    REQUIRE(!port_resource_page_is_host_order(moved, sizeof(moved)));
    port_cache_release_tags(tags);
    return 0;
}

int main()
{
    constexpr unsigned frames = 38, stride = frames * 8, bytes = 32 + 4 * stride;
    uint8_t header[0x3000] = {}, tags[0x400] = {};
    const uint32_t animation_type[] = {0x09439be6, 0x3bda48b1, 0x9947ad2e, 0xa1280611};
    const uint32_t fixups[] = {4, 0x2000000c, 0x0c + 0x1c + 12, 0x40000000};
    single_resource_zone(header, tags, animation_type, 0x3c, fixups);
    put(tags + 0x300, 1); // one group member
    auto *member = tags + 0x30c;
    member[8] = frames;
    member[10] = 4;
    put(member + 0x18, bytes);
    put(member + 0x1c, bytes);

    uint8_t host[bytes] = {3, 4}, disc[bytes], moved[bytes];
    put(host + 12, bytes);
    put(host + 16, bytes);
    put(host + 20, stride);
    put(host + 32, 0x12345678);
    memcpy(disc, host, bytes);
    unsigned failed = 0;
    auto convert = [&](uint8_t *data, port_page_order order) {
        return port_cache_convert_page_checked(header, tags, 1, data, bytes, order, &failed);
    };
    REQUIRE(convert(disc, port_page_to_disc) && failed == UINT32_MAX);
    uint32_t reversed;
    memcpy(&reversed, disc + 20, 4);
    REQUIRE(32u + 3u * reversed + 8u == 0x90030028u); // channel 3, frame 1
    failure error;
    const section rotation = {host, bytes, false};
    REQUIRE((!section{disc, bytes, false}.validate(frames, error)) && error.value == reversed);
    REQUIRE((!section{host, bytes - 1, false}.validate(frames, error)));
    REQUIRE((!section{host, 12, false}.validate(frames, error)));
    REQUIRE(!rotation.validate(frames + 1, error));
    REQUIRE(rotation.validate(frames, error));
    memcpy(moved, disc, bytes);
    REQUIRE(convert(moved, port_page_to_host) && failed == UINT32_MAX);
    REQUIRE(!memcmp(moved, host, bytes));
    port_resource_begin_map();
    REQUIRE(port_resource_page_is_host_order(host, bytes));
    REQUIRE(convert(moved, port_page_to_disc) && !memcmp(moved, disc, bytes));
    REQUIRE(convert(moved, port_page_to_host) && !memcmp(moved, host, bytes));
    port_resource_finish_relocation();
    REQUIRE(port_resource_page_is_host_order(moved, bytes));

    // A failed page must not acquire a host-order record in a new history.
    port_resource_dispose_page_history();
    REQUIRE(!convert(moved, port_page_to_host) && failed == 0);
    REQUIRE(!memcmp(moved, host, bytes)); // reject before reversing the valid header
    REQUIRE(!port_resource_page_is_host_order(moved, bytes));
    REQUIRE(!convert(disc, port_page_to_disc) && failed == 0);
    REQUIRE(!memcmp(disc + 20, &reversed, 4));
    REQUIRE(!port_cache_convert_page(header, tags, 1, host, bytes, port_page_to_host));
    REQUIRE(!port_resource_page_is_host_order(host, bytes));
    REQUIRE(!static_translation(header, tags, member, 35, 1, 0xab581140, 0xe3591148));
    REQUIRE(!static_translation(header, tags, member, 36, 5, 0xaa4906a0, 0xea4a06a8));
    REQUIRE(!mixed_sections());
    REQUIRE(!other_codecs());
    REQUIRE(!shared_page(header, tags));
    port_cache_release_tags(tags);
    REQUIRE(!model_page());
    port_resource_dispose_page_history();
    puts("Animation data, weapon and vehicle geometry, relocation and page recovery passed");
    return 0;
}
