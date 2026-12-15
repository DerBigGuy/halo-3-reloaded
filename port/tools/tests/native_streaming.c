// CPU-only. From the repository root, compile with
// clang -O1 -Wall -Wextra -Werror port/tools/tests/native_streaming.c -o native_streaming
// The real request queue and callback code run against a manually completed device.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../sdk/runtime/port_abi.h"

// Keep test stubs separate from the Windows CRT's system imports.
#define SwitchToThread test_yield
#define GetTickCount test_ticks
#define Sleep test_sleep
#define SleepEx test_wait
#define GetCurrentThreadId test_thread
#define SetLastError test_error
#define SetFileInformationByHandle test_file_info
#define ReadFileEx test_read
#define WriteFileEx test_write
#include "../../sdk/kernel/xapi_io.c"
#define GetLastError test_last_error
#define ReadFile test_submit
#define CreateIoCompletionPort test_bind
#define GetQueuedCompletionStatus test_packet
#define CloseHandle test_close
#include "../../sdk/kernel/map_stream.c"
#include "../../sdk/kernel/cache_io.c"
#include "../../sdk/runtime/exit_flush.c"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

typedef struct {
    port_stream_block block;
    unsigned capacity, length;
    unsigned long long offset;
    int ready, cancelled;
} test_read_block;

static test_read_block *latest;
static unsigned clock_ms, error_code, owner = 1, live, stops, callbacks;
static unsigned timeouts, short_reads;
void PORT_MS_ABI port_write_error(const char *text)
{
    CHECK(!busy);
    if (strstr(text, "timed out")) ++timeouts;
    else if (strstr(text, "ended early")) ++short_reads;
    else abort();
}
static int file;

unsigned long PORT_MS_ABI GetTickCount(void) { return clock_ms; }
void PORT_MS_ABI Sleep(unsigned ms) { clock_ms += ms; }
unsigned PORT_MS_ABI GetCurrentThreadId(void) { return owner; }
void PORT_MS_ABI SetLastError(unsigned code) { error_code = code; }

int PORT_MS_ABI SetFileInformationByHandle(void *h, int c, void *p, unsigned n)
{
    (void)h; (void)c; (void)p; (void)n;
    abort();
}

unsigned port_file_transfer_at(void *h, void *p, unsigned n, unsigned long long offset, int write, unsigned *done)
{
    CHECK(h == &file && p && n == 8192 && offset == 4096 && !write);
    *done = 6000;
    return 0;
}

void port_map_swap_after_read(void *p, unsigned long requested, unsigned long bytes, unsigned long long offset)
{
    (void)p; (void)requested; (void)bytes; (void)offset;
    abort(); // None of these reads is a map header.
}

port_stream_block *port_stream_host_open(void *handle, unsigned capacity, unsigned *error)
{
    (void)error;
    CHECK(handle == &file && capacity <= PORT_STREAM_BLOCK_SIZE);
    latest = calloc(1, sizeof(*latest) + capacity);
    CHECK(latest);
    latest->block.data = (unsigned char *)(latest + 1);
    latest->capacity = capacity;
    ++live;
    return &latest->block;
}

unsigned port_stream_host_start(port_stream_block *block, unsigned long long offset, unsigned length)
{
    test_read_block *r = (test_read_block *)block;
    CHECK(length <= r->capacity && !r->cancelled);
    r->offset = offset;
    r->length = length;
    r->ready = 0;
    return 0;
}

int port_stream_host_done(port_stream_block *block) { return ((test_read_block *)block)->ready; }
void port_stream_host_cancel(port_stream_block *block)
{
    CHECK(!((test_read_block *)block)->cancelled);
    ((test_read_block *)block)->cancelled = 1;
}
void port_stream_host_stop(void) { ++stops; }

void port_stream_host_close(port_stream_block *block)
{
    CHECK(port_stream_host_done(block) && live);
    --live;
    free(block);
}

static void finish(test_read_block *r, unsigned bytes, unsigned char value)
{
    CHECK(!r->ready && bytes <= r->length);
    memset(r->block.data, value, bytes);
    r->block.done = bytes;
    r->ready = 1;
}

static port_callback_context page;
static void PORT_MS_ABI cancelled(unsigned error, unsigned count, void *context)
{
    CHECK(owner == 1 && error == 995 && !count && context == &page);
    ++callbacks;
}

static unsigned flush_count;
static void PORT_MS_ABI flush_profile(void) { ++flush_count; }
int PORT_MS_ABI SwitchToThread(void) { ++clock_ms; return 1; }

static int use_native, port, closes, immediate, failed;
static unsigned requested, page_count;
static void *queued;
int PORT_MS_ABI port_config_native_streaming(void) { return use_native; }
unsigned PORT_MS_ABI GetLastError(void) { return error_code; }

void *PORT_MS_ABI CreateIoCompletionPort(void *h, void *queue, port_cache_key key, unsigned threads)
{
    CHECK(threads == 1);
    CHECK(queue ? (queue == &port && h == &file && key == 7) : (h == (void *)-1 && !key));
    return &port;
}

int PORT_MS_ABI CloseHandle(void *h) { CHECK(h == &port); ++closes; return 1; }

int PORT_MS_ABI ReadFile(void *h, void *data, unsigned n, unsigned *done, void *marker)
{
    CHECK(!queued && h == &file && data && marker);
    requested = n;
    *done = immediate ? 6000 : 0;
    if (immediate || error_code == 997)
        queued = marker;
    return immediate;
}

int PORT_MS_ABI GetQueuedCompletionStatus(void *q, unsigned *bytes, port_cache_key *key, void **marker, unsigned wait)
{
    CHECK(q == &port && wait == (queued ? ~0u : 0));
    *marker = queued;
    queued = NULL;
    if (!*marker) return 0;
    *key = 7;
    *bytes = failed ? 0 : 6000;
    return !failed;
}

static void PORT_MS_ABI finished(unsigned error, unsigned bytes, void *context)
{
    CHECK(!error && bytes == 6000 && context == &page);
    ++page_count;
}

static void check_backends(void)
{
    int arena, token;
    static unsigned char data[8192];
    struct port_cache_completion out;
    void *queue = port_cache_io_open();
    CHECK(queue == &port && !port_cache_io_poll_delay_ms());
    CHECK(!port_cache_io_bind(NULL, &file, 7) && port_cache_io_bind(queue, &file, 7));
    CHECK(port_cache_io_available(&token) && !port_cache_io_available(NULL));
    error_code = 5;
    CHECK(!port_cache_io_submit(&arena, 7, &file, 0, 6000, 6000, data, &token) && requested == 6000);
    for (int i = 0; i < 3; ++i) {
        immediate = i == 0;
        failed = i == 2;
        error_code = 997;
        CHECK(port_cache_io_submit(&arena, 7, &file, 0, 6000, sizeof(data), data, &token));
        CHECK(requested == 8192);
        CHECK(port_cache_io_next(&arena, queue, 1, &out) == (failed ? -1 : 1));
        CHECK(out.slot == 7 && out.marker == &token && out.bytes == (failed ? 0u : 6000u));
        CHECK(!port_cache_io_next(&arena, queue, 0, &out) && !out.marker && !out.bytes && !out.slot);
    }
    page.offset = 4096;
    CHECK(port_cache_io_read_page(&file, data, 6000, 8192, &page, finished));
    port_cache_io_cancel_page(&page);
    CHECK(!page_count && SleepEx(0, 1) == PORT_WAIT_IO_COMPLETION && page_count == 1);
    page.offset = 0;
    port_cache_io_close(queue);
    CHECK(closes == 1);

    use_native = 1;
    CHECK(!port_cache_io_open() && port_cache_io_bind(NULL, &file, 7) && port_cache_io_poll_delay_ms() == 1);
    CHECK(port_cache_io_submit(&arena, 7, &file, 0, 6000, sizeof(data), data, &token));
    CHECK(!port_cache_io_available(&token));
    finish(latest, 6000, 17);
    CHECK(port_cache_io_next(&arena, NULL, 0, &out) == 1);
    CHECK(out.marker == &token && out.slot == 7 && out.bytes == 6000 && data[5999] == 17);
    CHECK(port_cache_io_available(&token) && !live);
}

int main(void)
{
    check_backends();
    // Startup keeps its immediate exit. The frame loop consumes normal
    // requests once, outside the UI and render callbacks that posted them.
    port_set_exit_flush(flush_profile);
    CHECK(!port_request_game_exit());
    port_game_loop_ready();
    CHECK(!port_begin_game_exit());
    CHECK(port_request_game_exit() && port_request_game_exit() && !flush_count);
    CHECK(port_begin_game_exit() && flush_count == 1);
    CHECK(port_request_game_exit() && !port_begin_game_exit());
    port_exit_flush();
    CHECK(flush_count == 1);

    static unsigned char data[PORT_STREAM_BLOCK_SIZE + 8192];
    int arena, other, token;
    void *marker;
    unsigned slot, bytes;
    const unsigned payload = PORT_STREAM_BLOCK_SIZE + 6000;

    // Hold the callback until the issuing thread enters an alertable wait.
    CHECK(port_cache_io_read_page(&file, data, 6000, 8192, &page, cancelled));
    test_read_block *late = latest;
    port_cache_io_cancel_page(&page);
    port_cache_io_cancel_page(&page);
    CHECK(late->cancelled && callbacks == 0 && !port_stream_check_marker(&page));
    owner = 2;
    CHECK(!SleepEx(0, 1) && !callbacks);
    owner = 1;
    CHECK(!SleepEx(0, 0) && !callbacks);
    CHECK(SleepEx(0, 1) == PORT_WAIT_IO_COMPLETION && callbacks == 1);
    CHECK(late->cancelled && live == 1 && !SleepEx(0, 1));

    // Reuse the destination while a cancelled device read is still in flight.
    CHECK(port_stream_submit(&arena, 7, &file, 4096, payload, sizeof(data), data, &token));
    CHECK(!port_stream_submit(&arena, 7, &file, 4096, payload, sizeof(data), data, &token));
    CHECK(latest->offset == 4096 && latest->length == PORT_STREAM_BLOCK_SIZE);
    finish(latest, PORT_STREAM_BLOCK_SIZE, 42);
    CHECK(!port_stream_next(&other, 0, &slot, &bytes, &marker) && !marker);
    CHECK(!port_stream_next(&arena, 0, &slot, &bytes, &marker) && !marker);
    CHECK(latest->offset == 4096 + PORT_STREAM_BLOCK_SIZE && latest->length == 8192);
    finish(late, 6000, 99);
    finish(latest, 6000, 17); // All logical bytes arrived without the last page's padding.
    CHECK(port_stream_next(&arena, 0, &slot, &bytes, &marker) == 1);
    CHECK(slot == 7 && marker == &token && bytes == payload && !live);
    CHECK(data[0] == 42 && data[payload - 1] == 17 && !data[payload]);
    CHECK(!short_reads && !timeouts);
    CHECK(port_stream_submit(&arena, 3, &file, 0, 6000, 8192, data, &token));
    finish(latest, 5000, 42);
    CHECK(port_stream_next(&arena, 0, &slot, &bytes, &marker) == 1);
    CHECK(bytes == 5000 && short_reads == 1 && !live);

    // A deadline that crosses tick wraparound releases the marker exactly once.
    clock_ms = ~0u - 42;
    CHECK(port_stream_submit(&arena, 3, &file, 0, 4096, 4096, data, &token));
    clock_ms += PORT_STREAM_DEADLINE_MS;
    CHECK(port_stream_next(&arena, 0, &slot, &bytes, &marker) == -1);
    CHECK(error_code == 1460 && slot == 3 && marker == &token && !bytes && latest->cancelled);
    CHECK(timeouts == 1);
    finish(latest, 4096, 33);
    CHECK(port_stream_check_marker(&token) && !live);
    CHECK(!port_stream_next(&arena, 0, &slot, &bytes, &marker) && !marker && !live && data[0] == 42);
    // A device can retain the private block beyond shutdown's wait budget.
    // The exit fallback may collect it only after the device has finished.
    CHECK(port_stream_submit(&arena, 3, &file, 0, 4096, 4096, data, &token));
    unsigned before = clock_ms;
    port_cache_io_close(NULL);
    CHECK(closes == 1 && latest->cancelled && live == 1 && stops == 1);
    CHECK(clock_ms - before == PORT_STREAM_SHUTDOWN_POLLS);
    port_stream_shutdown();
    CHECK(live == 1 && clock_ms - before == PORT_STREAM_SHUTDOWN_POLLS);
    finish(latest, 4096, 9);
    port_stream_shutdown();
    CHECK(!live && stops == 1 && data[0] == 42);
    CHECK(!port_stream_submit(&arena, 3, &file, 0, 1, 1, data, &token));
    puts("Both cache backends, streaming callback ownership, cancellation, split reads, tails, timeout and shutdown passed");
    return 0;
}
