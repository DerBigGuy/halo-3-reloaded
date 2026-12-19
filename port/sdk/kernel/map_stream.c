// Native PC map and sound reads. All game pointers stay on the consumer
// side. The OS only sees a private block and an independent file reference.
#include "map_stream.h"
#include "../runtime/diagnostics.h"
#include "map_swap.h"
#include "xapi_io.h"
#include "../runtime/port_runtime.h"

unsigned long PORT_MS_ABI GetTickCount(void);
void PORT_MS_ABI SetLastError(unsigned error);
void PORT_MS_ABI Sleep(unsigned milliseconds);

enum { stream_no_space = 8, stream_invalid = 87, stream_busy = 170, stream_cancelled = 995, stream_timeout = 1460 };

typedef struct {
    port_stream_block *block;
    void *arena, *marker;
    unsigned char *destination;
    unsigned long long offset;
    unsigned slot, logical, length, delivered, started, enqueued;
    int cancelled;
} stream_request;

// A block without a marker is waiting only for physical retirement. It can
// never publish a second completion or hold a game buffer open.
static stream_request requests[PORT_STREAM_SLOTS];
static unsigned detached;
static unsigned cursor;
static int stopping;
static char busy;

static void lock(void)
{
    while (__atomic_test_and_set(&busy, __ATOMIC_ACQUIRE)) port_spin_wait_hint();
}

static void unlock(void) { __atomic_clear(&busy, __ATOMIC_RELEASE); }

static void reap(void)
{
    if (!detached) return;
    for (unsigned i = 0; i < PORT_STREAM_SLOTS; ++i) {
        stream_request *r = &requests[i];
        if (r->block && !r->marker && port_stream_host_done(r->block)) {
            port_stream_host_close(r->block);
            r->block = 0;
            --detached;
        }
    }
}

static stream_request *find_marker(void *marker)
{
    for (unsigned i = 0; i < PORT_STREAM_SLOTS; ++i)
        if (requests[i].marker == marker) return &requests[i];
    return 0;
}

static int reject(unsigned error)
{
    SetLastError(error);
    return 0;
}

int PORT_MS_ABI port_stream_check_marker(void *marker)
{
    if (!marker) return reject(stream_invalid);
    lock();
    reap();
    int owned = find_marker(marker) != 0;
    unlock();
    return owned ? reject(stream_busy) : 1;
}

static unsigned chunk(unsigned length)
{
    return length < PORT_STREAM_BLOCK_SIZE ? length : PORT_STREAM_BLOCK_SIZE;
}

static unsigned start(stream_request *r)
{
    r->started = (unsigned)GetTickCount();
    return port_stream_host_start(r->block, r->offset + r->delivered, chunk(r->length - r->delivered));
}

static unsigned enqueue(void *arena, unsigned slot, void *file, unsigned long long offset, unsigned logical,
    unsigned length, void *destination, void *marker)
{
    unsigned error = 0;
    stream_request *free_slot = 0;
    lock();
    reap();
    if (stopping || !marker || !file || file == (void *)-1 || (!destination && length)
        || logical > length || offset + length < offset || (arena && slot >= 32))
        error = stream_invalid;
    for (unsigned i = 0; !error && i < PORT_STREAM_SLOTS; ++i) {
        if (requests[i].marker == marker) error = stream_busy;
        if (!requests[i].block && !free_slot) free_slot = &requests[i];
    }
    if (!error && !free_slot) error = stream_no_space;
    if (!error) {
        port_stream_block *block = port_stream_host_open(file, chunk(length), &error);
        if (block) {
            *free_slot = (stream_request){ .block = block, .arena = arena, .slot = slot, .offset = offset,
                .logical = logical, .length = length, .destination = destination, .marker = marker };
            error = start(free_slot);
            free_slot->enqueued = free_slot->started;
            if (error) {
                port_stream_host_close(block);
                *free_slot = (stream_request){0};
            }
        } else if (!error) error = stream_no_space;
    }
    unlock();
    return error;
}

static void retire(stream_request *r, int still_running)
{
    port_stream_block *block = r->block;
    if (still_running && !r->cancelled) {
        port_stream_host_cancel(block);
        still_running = !port_stream_host_done(block);
    }
    *r = (stream_request){0};
    if (still_running) {
        r->block = block;
        ++detached;
    } else port_stream_host_close(block);
}

// Only log failed payloads, not a short final alignment block or a normal map change.
// Write after releasing the stream lock. No file names or player paths are needed.
static void report_read(unsigned error, unsigned bytes, unsigned logical)
{
    if (error != stream_cancelled && (error || bytes < logical)) PD_ADD(PM_STREAM_FAILURES, 1);
    PD_EVENT(PD_STREAM, error, bytes, logical, error == stream_timeout);
    if (error == stream_timeout)
        port_write_error("port: native map read timed out. Check the game drive or try disabling Native Streaming.\n");
    else if (error == PORT_ERROR_HANDLE_EOF || (!error && bytes < logical))
        port_write_error("port: native map read ended early. Check the disc folder and installed maps.\n");
    else if (error && error != stream_cancelled)
        port_write_error("port: native map read failed. Check the game drive and installed maps.\n");
}

// Never wait under the lock. A transfer is committed to the caller only by
// its own callback thread or by the owning arena's completion pump.
static int advance(stream_request *r, unsigned *error, unsigned *bytes)
{
    int done = port_stream_host_done(r->block);
    if (r->cancelled) *error = stream_cancelled;
    else if (!done) {
        if ((unsigned)GetTickCount() - r->started < PORT_STREAM_DEADLINE_MS) return 0;
        *error = stream_timeout;
    } else {
        unsigned moved = r->block->done;
        unsigned requested = chunk(r->length - r->delivered);
        *error = r->block->error;
        if (moved > requested) *error = stream_invalid;
        if (!*error) {
            if (moved) __builtin_memcpy(r->destination + r->delivered, r->block->data, moved);
            r->delivered += moved;
            if (moved == requested && r->delivered < r->length) {
                *error = start(r);
                if (!*error) return 0;
            }
        }
    }
    if (port_diag_enabled()) {
        unsigned elapsed = (unsigned)GetTickCount() - r->enqueued;
        (void)elapsed; // unused where diagnostics are compiled out (macOS)
        PD_ADD(PM_STREAM_READS, 1);
        PD_MAX(PM_STREAM_MAX_MS, elapsed);
        PD_EVENT(PD_LOAD, elapsed, r->delivered, r->length, *error);
    }
    *bytes = r->delivered;
    if (!*error && r->length == PORT_MAP_SWAP_HEADER_SIZE)
        port_map_swap_after_read(r->destination, r->length, *bytes, r->offset);
    // Report the physical result unchanged to the consumer. Both game
    // readers compare the count against the payload, excluding padding.
    retire(r, !done);
    return 1;
}

int PORT_MS_ABI port_stream_submit(void *arena, unsigned slot, void *file, unsigned offset, unsigned logical,
    unsigned capacity, void *destination, void *marker)
{
    unsigned long long padded = ((unsigned long long)logical + 4095) & ~4095ull;
    unsigned length = padded < capacity ? (unsigned)padded : capacity;
    if (!arena) return reject(stream_invalid);
    unsigned error = enqueue(arena, slot, file, offset, logical, length, destination, marker);
    SetLastError(error);
    return error == 0;
}

int PORT_MS_ABI port_stream_next(void *arena, int wait, unsigned *slot, unsigned *bytes, void **marker)
{
    *marker = 0;
    if (!arena) return 0;
    for (;;) {
        int pending = 0, progressed = 0;
        lock();
        reap();
        for (unsigned i = 0; i < PORT_STREAM_SLOTS; ++i) {
            unsigned index = (cursor + i) % PORT_STREAM_SLOTS;
            stream_request *r = &requests[index];
            if (r->arena != arena) continue;
            pending = 1;
            unsigned key = r->slot, logical = r->logical, error;
            void *token = r->marker;
            unsigned before = r->delivered;
            if (!advance(r, &error, bytes)) {
                progressed |= before != r->delivered;
                continue;
            }
            *slot = key;
            *marker = token;
            cursor = (index + 1) % PORT_STREAM_SLOTS;
            unlock();
            report_read(error, *bytes, logical);
            SetLastError(error);
            return error ? -1 : 1;
        }
        unlock();
        if (!wait || !pending) return 0;
        // A just-submitted continuation may already have completed.
        // Sleep only after a whole scan with no progress.
        if (!progressed) Sleep(1);
    }
}

static int page_ready(void *context, unsigned *error, unsigned *bytes)
{
    int ready = 0;
    lock();
    reap();
    // Shutdown can release the host side before an issuing thread makes
    // its last alertable wait. The queue still owes it one failed callback.
    if (stopping) {
        *error = stream_cancelled;
        *bytes = 0;
        ready = 1;
    }
    stream_request *r = find_marker(context);
    unsigned logical = r && !r->arena ? r->logical : 0;
    if (r && !r->arena) ready = advance(r, error, bytes);
    unlock();
    if (ready) {
        report_read(*error, *bytes, logical);
        port_callback_context *overlapped = context;
        overlapped->internal = *error == PORT_ERROR_HANDLE_EOF ? 0xc0000011u : *error;
        overlapped->internal_high = *bytes;
    }
    return ready;
}

int PORT_MS_ABI port_stream_read_page(void *file, void *destination, unsigned logical, unsigned bytes,
    void *context, void *routine)
{
    port_callback_context *request = context;
    if (!request || !routine) return reject(stream_invalid);
    if (!port_apc_reserve()) return reject(stream_no_space);
    unsigned long long offset = ((unsigned long long)request->offset_high << 32) | request->offset;
    unsigned error = enqueue(0, 0, file, offset, logical, bytes, destination, context);
    if (error) {
        port_apc_commit(0, 0, 0, 0, 0);
        if (error != stream_busy) {
            request->internal = error == PORT_ERROR_HANDLE_EOF ? 0xc0000011u : error;
            request->internal_high = 0;
        }
    } else {
        request->internal = 0x103u; // STATUS_PENDING
        request->internal_high = 0;
        port_apc_commit((port_completion_routine)routine, 0, 0, context, page_ready);
    }
    SetLastError(error);
    return error == 0;
}

void PORT_MS_ABI port_stream_cancel_page(void *context)
{
    if (!context) return;
    lock();
    stream_request *r = find_marker(context);
    if (r && !r->arena && !r->cancelled) {
        // Cancel physical work now even if the issuing thread is not yet
        // alertable. Its callback remains queued and owns the marker until then.
        r->cancelled = 1;
        r->destination = 0;
        if (!port_stream_host_done(r->block)) port_stream_host_cancel(r->block);
    }
    unlock();
}

void PORT_MS_ABI port_stream_shutdown(void)
{
    lock();
    if (stopping) {
        // A late completion may now own no references to its private block.
        // The exit fallback can collect it without another blocking wait.
        reap();
        unlock();
        return;
    }
    stopping = 1;
    for (unsigned i = 0; i < PORT_STREAM_SLOTS; ++i) {
        stream_request *r = &requests[i];
        if (r->marker) retire(r, !port_stream_host_done(r->block));
    }
    unlock();
    port_stream_host_stop();
    for (unsigned i = 0; i <= PORT_STREAM_SHUTDOWN_POLLS; ++i) {
        lock();
        reap();
        unsigned pending = detached;
        unlock();
        if (!pending || i == PORT_STREAM_SHUTDOWN_POLLS) break;
        Sleep(1);
    }
}
