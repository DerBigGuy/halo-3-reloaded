// One game-facing contract for the native reader and the Xbox-style file API.
// The choice is frozen at startup. No engine structure is interpreted here.
#include "map_stream.h"
#include "../../../include/cache/native_streaming.h"
#include "../runtime/port_config.h"

typedef __SIZE_TYPE__ port_cache_key;
extern void *PORT_MS_ABI CreateIoCompletionPort(void *, void *, port_cache_key, unsigned);
extern int PORT_MS_ABI GetQueuedCompletionStatus(void *, unsigned *, port_cache_key *, void **, unsigned);
extern int PORT_MS_ABI CloseHandle(void *);
extern int PORT_MS_ABI ReadFile(void *, void *, unsigned, unsigned *, void *);
extern int PORT_MS_ABI ReadFileEx(void *, void *, unsigned, void *, void *);
extern unsigned PORT_MS_ABI GetLastError(void);

void *PORT_MS_ABI port_cache_io_open(void)
{
    return port_config_native_streaming() ? 0 : CreateIoCompletionPort((void *)-1, 0, 0, 1);
}

int PORT_MS_ABI port_cache_io_bind(void *queue, void *file, unsigned slot)
{
    // Native requests own private events. A second completion on the shared
    // port would refer to a marker the engine does not own.
    return port_config_native_streaming() || (queue && CreateIoCompletionPort(file, queue, slot, 1) == queue);
}

void PORT_MS_ABI port_cache_io_close(void *queue)
{
    if (port_config_native_streaming())
        port_stream_shutdown();
    else if (queue)
        CloseHandle(queue);
}

int PORT_MS_ABI port_cache_io_available(void *marker)
{
    return marker && (!port_config_native_streaming() || port_stream_check_marker(marker));
}

int PORT_MS_ABI port_cache_io_submit(void *arena, unsigned slot, void *file, unsigned offset,
    unsigned logical, unsigned capacity, void *destination, void *marker)
{
    if (port_config_native_streaming())
        return port_stream_submit(arena, slot, file, offset, logical, capacity, destination, marker);

    // An immediate success also queues one packet. Only the consumer retires it.
    unsigned long long padded = ((unsigned long long)logical + 4095) & ~4095ull;
    unsigned count = padded < capacity ? (unsigned)padded : capacity;
    unsigned transferred;
    return ReadFile(file, destination, count, &transferred, marker) || GetLastError() == 997;
}

int PORT_MS_ABI port_cache_io_next(void *arena, void *queue, int wait, struct port_cache_completion *out)
{
    out->marker = 0;
    out->slot = out->bytes = 0;
    if (port_config_native_streaming())
        return port_stream_next(arena, wait, &out->slot, &out->bytes, &out->marker);

    port_cache_key key = 0;
    int success = GetQueuedCompletionStatus(queue, &out->bytes, &key, &out->marker, wait ? ~0u : 0);
    if (!out->marker) return 0;
    out->slot = (unsigned)key;
    return success ? 1 : -1;
}

int PORT_MS_ABI port_cache_io_read_page(void *file, void *destination, unsigned logical, unsigned physical,
    void *context, void *routine)
{
    if (port_config_native_streaming())
        return port_stream_read_page(file, destination, logical, physical, context, routine);
    return ReadFileEx(file, destination, physical, context, routine);
}

void PORT_MS_ABI port_cache_io_cancel_page(void *context)
{
    // Compatibility callbacks complete on the original thread and must drain.
    if (port_config_native_streaming())
        port_stream_cancel_page(context);
}

unsigned PORT_MS_ABI port_cache_io_poll_delay_ms(void)
{
    return port_config_native_streaming() ? 1u : 0u;
}
