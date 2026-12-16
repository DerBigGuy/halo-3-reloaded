#ifndef PORT_D3D_GEOMETRY_CACHE_H
#define PORT_D3D_GEOMETRY_CACHE_H

#include <stdint.h>

struct s_placed_range {
    const void *base;
    uint32_t size;
    uint32_t streamed; // 0: a buffer header placed over memory, 1: the pager rewrote it
};
constexpr uint32_t k_placed_capacity = 512;

// A page load can announce both a whole page and hundreds of buffer headers inside it.
// Collect the changed byte ranges once per batch so looking up a cached upload takes
// logarithmic time. The input is bounded by the renderer's placement queue.
class c_geometry_changes {
    struct s_span {
        uintptr_t first, last;
    };
    s_span spans[k_placed_capacity];
    uint32_t count = 0;
    bool all;

    static s_span span(const void *data, uint32_t bytes)
    {
        const uintptr_t first = (uintptr_t)data;
        const uintptr_t last = first + (bytes - 1u);
        return { first, last < first ? UINTPTR_MAX : last };
    }

public:
    c_geometry_changes(const s_placed_range *changed, uint32_t size, bool overflow) : all(overflow || size > k_placed_capacity)
    {
        if (all)
            return;

        // Most placements arrive in address order. Sort the rest by start address.
        for (uint32_t i = 0; i < size; ++i) {
            if (!changed[i].base || !changed[i].size)
                continue;
            const s_span next = span(changed[i].base, changed[i].size);
            uint32_t j = count++;
            while (j && spans[j - 1].first > next.first) {
                spans[j] = spans[j - 1];
                --j;
            }
            spans[j] = next;
        }

        // Merge nested, overlapping and adjacent ranges in place.
        uint32_t used = 0;
        for (uint32_t i = 0; i < count; ++i) {
            if (used && spans[i].first - 1u <= spans[used - 1].last) {
                if (spans[i].last > spans[used - 1].last)
                    spans[used - 1].last = spans[i].last;
            } else {
                spans[used++] = spans[i];
            }
        }
        count = used;
    }

    bool overlaps(const void *data, uint32_t bytes) const
    {
        if (all)
            return true;
        if (!count || !data || !bytes)
            return false;
        const s_span source = span(data, bytes);
        if (source.first > spans[count - 1].last || source.last < spans[0].first)
            return false;
        // The merged spans are ordered by both endpoints. Find the first one
        // whose last byte is at or beyond the start of the upload.
        uint32_t lo = 0, hi = count;
        while (lo < hi) {
            const uint32_t mid = (lo + hi) / 2u;
            if (spans[mid].last < source.first)
                lo = mid + 1u;
            else
                hi = mid;
        }
        return spans[lo].first <= source.last;
    }

    // Reuse the cache slot on the next static upload. The backend defers destruction
    // of the old copy until any frames that reference it have finished.
    template <typename Entry, typename Retire>
    bool retire(Entry *entries, uint32_t n, Retire release) const
    {
        bool retired = false;
        for (uint32_t i = 0; i < n; ++i) {
            Entry &entry = entries[i];
            if (entry.buffer && overlaps(entry.data, entry.size)) {
                release(entry.buffer);
                entry.buffer = nullptr;
                retired = true;
            }
        }
        return retired;
    }
};

#endif
