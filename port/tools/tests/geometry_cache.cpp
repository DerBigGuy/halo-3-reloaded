// CPU-only regression for the lifetime of immutable vertex and index uploads across map changes.
#include "../../sdk/d3d/geometry_cache.h"
#include <assert.h>

struct s_test_upload {
    const void *data;
    uint32_t size;
    int *buffer;
};

int main()
{
    uint8_t page[160] = {};
    int retired[5] = {};
    auto retire = [](int *buffer) {
        assert(*buffer == 0);
        ++*buffer;
    };
    s_test_upload vertices[] = {
        { page + 8, 24, retired },
        { page + 32, 16, retired + 1 },
        { page + 48, 16, nullptr },
        { page + 64, 16, retired + 2 },
    };
    s_test_upload indices[] = {
        { page + 48, 16, retired + 3 },
        { page + 80, 16, retired + 4 },
    };

    // The same address and length can refer to a different mesh after the next load.
    // A partial overwrite of a cached source also requires a new upload.
    const s_placed_range writes[] = {
        { page + 57, 7, 1 }, { page + 8, 24, 0 }, { page + 55, 3, 1 },
        { page + 11, 2, 0 }, { page + 8, 24, 1 }, { page + 48, 7, 0 },
        { nullptr, 12, 1 }, { page + 70, 0, 1 },
    };
    const c_geometry_changes changed(writes, sizeof(writes) / sizeof(*writes), false);
    assert(changed.retire(vertices, 4, retire));
    assert(changed.retire(indices, 2, retire));
    assert(!vertices[0].buffer && !indices[0].buffer);
    assert(vertices[1].buffer && vertices[3].buffer && indices[1].buffer);
    assert(!changed.retire(vertices, 4, retire) && !changed.retire(indices, 2, retire));
    assert(retired[0] == 1 && retired[3] == 1 && !retired[1] && !retired[2] && !retired[4]);

    // Check every subrange against the two exact spans, including both sides of each boundary.
    for (uint32_t start = 0; start < sizeof(page); ++start) {
        for (uint32_t end = start; end <= sizeof(page); ++end) {
            const bool expected = end > start && ((start < 32 && end > 8) || (start < 64 && end > 48));
            assert(changed.overlaps(page + start, end - start) == expected);
        }
    }

    // A source reaching the top of the address space must not wrap into low memory.
    const s_placed_range tail = { (const void *)(UINTPTR_MAX - 3), 8, 1 };
    const c_geometry_changes high(&tail, 1, false);
    assert(high.overlaps((const void *)(UINTPTR_MAX - 1), 2));
    assert(!high.overlaps((const void *)1, 8));

    // A full queue is still exact. Only a missing notification requires discarding every upload.
    s_placed_range full[k_placed_capacity];
    uint8_t bytes[2 * k_placed_capacity] = {};
    for (uint32_t i = 0; i < k_placed_capacity; ++i)
        full[i] = { bytes + 2 * (k_placed_capacity - 1 - i), 1, 1 };
    const c_geometry_changes exact(full, k_placed_capacity, false);
    for (uint32_t i = 0; i < sizeof(bytes); ++i)
        assert(exact.overlaps(bytes + i, 1) == (i % 2 == 0));
    const c_geometry_changes empty(nullptr, 0, false);
    assert(!empty.retire(vertices, 4, retire));
    const c_geometry_changes overflow(nullptr, 0, true);
    assert(overflow.retire(vertices, 4, retire) && overflow.retire(indices, 2, retire));
    for (int value : retired)
        assert(value == 1);
}
