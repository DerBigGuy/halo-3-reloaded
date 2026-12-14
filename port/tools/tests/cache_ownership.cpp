// Run with cache_ownership.py. Exercise the actual PC methods on a 256-byte window.
#include <xtl.h>
#include "cache/cache_file_tag_resource_runtime_interface.h"
#include "cache/tag_resource_runtime_access.h"
#include "cache/tag_resource_external_access_calls.h"
#include "cache_slots.inl"

// The retail release view and the allocation view overlay the same storage.
// Pin absolute Win64 offsets as well as agreement between descriptions.
using stack_view = s_tag_resource_cache_external_access_block_stack;
using block_view = s_tag_resource_cache_external_access_block;
using slots_view = s_cache_file_tag_resource_slots;
using request_view = s_cache_file_tag_resource_request;
#define SAME_FIELD(a, x, b, y, offset) \
    static_assert(offsetof(a, x) == offset && offsetof(b, y) == offset && sizeof(a::x) == sizeof(b::y), #x)
static_assert(sizeof(stack_view) == 232 && sizeof(slots_view) == 232);
static_assert(sizeof(block_view) == 32 && sizeof(request_view) == 32);
SAME_FIELD(stack_view, enabled, slots_view, m_reclaim_expired, 8);
static_assert(offsetof(stack_view, frame_index) == 16 && offsetof(slots_view, request_data.current_timestamp) == 16);
static_assert(offsetof(stack_view, blocks) == 24 && offsetof(slots_view, request_data.requests) == 24);
static_assert(sizeof(stack_view::blocks) == sizeof(s_cache_file_tag_resource_requests::requests));
SAME_FIELD(stack_view, pending_frees, slots_view, bitmap, 216);
SAME_FIELD(stack_view, allocator, slots_view, loader, 224);
SAME_FIELD(block_view, allocation_frame, request_view, timestamp, 0);
SAME_FIELD(block_view, locked, request_view, external, 4);
SAME_FIELD(block_view, free_deferred, request_view, valid, 5);
SAME_FIELD(block_view, address, request_view, resource, 8);
SAME_FIELD(block_view, size, request_view, token, 16);
SAME_FIELD(block_view, owner, request_view, owner, 24);
#undef SAME_FIELD

extern "C" int printf(const char *, ...);
#define CHECK(x) do { if (!(x)) { printf("FAIL slots line %d  %s\n", __LINE__, #x); return false; } } while (0)

struct window : c_cache_file_tag_resource_window_allocator {
    char data[256];
    long used = 0;
    int advances = 0;
    bool invalid = false;
    void *allocate_lruv(unsigned long count) override {
        if (count > sizeof(data) - used) return 0;
        used += count;
        return data + sizeof(data) - used;
    }
    void *allocate(unsigned long count) override { return allocate_lruv(count); }
    void advance_window(int unused, long count) override {
        invalid |= unused != 0 || count <= 0 || count > used;
        ++advances;
        used -= count;
    }
};

struct pool {
    window storage;
    s_cache_file_tag_resource_slots slots;
    pool() {
        slots.request_data = {};
        slots.bitmap[0] = 0;
        slots.loader = &storage;
        slots.m_reclaim_expired = true;
    }
    void *take(int id, int bytes) { return slots.game_state_proc_handler_allocate(id, 0, bytes, 0); }
    void release(int id) {
        slots.game_state_proc_handler_release(id, slots.request_data.requests[id].resource);
    }
};

static bool release_order(int middle)
{
    pool p;
    CHECK(p.take(0, 32));
    CHECK(p.take(middle, 64));
    CHECK(p.take(5, 16));
    p.release(0);
    CHECK(p.storage.used == 112);
    p.release(5);
    CHECK(p.storage.used == 96); // still held beneath the live middle block
    CHECK(p.slots.bitmap[0] == 1);
    p.release(middle);
    CHECK(p.storage.used == 0 && p.slots.bitmap[0] == 0);
    CHECK(!p.storage.invalid && p.storage.advances == 2);
    return true;
}

static bool resize(int bytes)
{
    pool p;
    void *first = p.take(0, 32);
    CHECK(first && p.take(4, 16));
    p.release(0);
    CHECK(p.storage.used == 48 && p.slots.bitmap[0] == 1);
    void *again = p.take(0, bytes);
    if (bytes > 32) {
        CHECK(!again && p.slots.bitmap[0] == 1);
        p.release(4);
        CHECK(p.storage.used == 0);
        CHECK(p.take(0, bytes) && p.storage.used == bytes);
    } else {
        CHECK(again == first && p.slots.bitmap[0] == 0);
        p.release(4);
        CHECK(p.storage.used == 32);
    }
    p.release(0);
    CHECK(p.storage.used == 0);
    return true;
}

// Compare all 6! release orders with a simple model. Storage stays allocated
// up to the highest live slot, including any holes below it.
static bool order(int *ids, int depth, unsigned taken)
{
    if (depth != 6) {
        for (int id = 0; id < 6; ++id) {
            if (taken & (1u << id)) continue;
            ids[depth] = id;
            if (!order(ids, depth + 1, taken | (1u << id))) return false;
        }
        return true;
    }
    pool p;
    for (int id = 0; id < 6; ++id) CHECK(p.take(id, 4 << id));
    for (int i = 0; i < 6; ++i) {
        p.release(ids[i]);
        taken &= ~(1u << ids[i]);
        unsigned allocated = 0;
        for (unsigned remaining = taken; remaining; remaining >>= 1)
            allocated = (allocated << 1) | 1;
        CHECK(!p.storage.invalid && p.storage.used == (long)(4 * allocated));
        CHECK(p.slots.bitmap[0] == (allocated & ~taken));
        for (int id = 0; id < 6; ++id)
            CHECK((p.slots.request_data.requests[id].resource != 0) == ((allocated >> id) & 1));
    }
    return true;
}

bool test_cache_slots()
{
    bool ok = release_order(1);
    ok &= release_order(3);
    ok &= resize(32);
    ok &= resize(16);
    ok &= resize(128);
    int ids[6];
    ok &= order(ids, 0, 0);
    if (ok) printf("720 release orders, sparse slots and capacity changes passed\n");
    return ok;
}

// Run the font cache's actual setup and cleanup with a borrowed pixel buffer.
// Record heap calls without ever passing an interior pointer to the OS.

static char arena[16 + 0x14000];
static int heap_frees, lru_deletes;
static void *runtime_state_malloc(const char *, const char *, long bytes)
{
    return bytes == 0x14000 ? arena + 16 : nullptr;
}

struct c_font_cache_scope_lock {};
struct s_lruv_cache { long hole_algorithm; };
static s_lruv_cache lru;
static struct { bool disabled; } g_font_globals;
static struct { void set(long) {} } g_font_cache_initialized;
static struct { s_lruv_cache *pixel_lru; char *pixels; } cache;
static auto *g_font_cache_globals = &cache;
static void character_data_initialize() {}
static void lruv_delete(s_lruv_cache *p)
{
    if (p == &lru)
        ++lru_deletes;
}
#define lruv_new(...) (&lru)
#define RtlFreeHeap(heap, flags, pointer) (++heap_frees)
#include "font_pixels.inl"

bool test_font_pixels()
{
    heap_frees = lru_deletes = 0;
    font_cache_initialize_pixels();
    if (cache.pixels != arena + 16 || cache.pixel_lru != &lru)
        return false;
    font_cache_pixels_delete();
    if (cache.pixels || cache.pixel_lru || lru_deletes != 1)
        return false;
    font_cache_pixels_delete();
    bool ok = !cache.pixels && !cache.pixel_lru && lru_deletes == 1 && !heap_frees;
    printf("font pixels: %d heap frees, %d LRU deletes, repeated cleanup %s\n",
        heap_frees, lru_deletes, ok ? "passed" : "FAILED");
    return ok;
}

int main()
{
    bool slots = test_cache_slots();
    bool fonts = test_font_pixels();
    return slots && fonts ? 0 : 1;
}
