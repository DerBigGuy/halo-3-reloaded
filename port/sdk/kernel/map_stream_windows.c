// Private overlapped reads. Native arena files are opened without an IOCP
// association. Each operation has its own event and one result consumer.
#include "map_stream.h"
#include "win32_host.h"
#include "xapi_io.h"

PORT_HOST_IMPORT(int, DuplicateHandle, 28, (void *, void *, void *, void **, unsigned, int, unsigned));
PORT_HOST_IMPORT(void *, CreateEventA, 16, (void *, int, int, const char *));
PORT_HOST_IMPORT(int, ReadFile, 20, (void *, void *, unsigned, unsigned *, void *));
PORT_HOST_IMPORT(int, GetOverlappedResult, 16, (void *, void *, unsigned *, int));
PORT_HOST_IMPORT(int, CancelIoEx, 8, (void *, void *));
PORT_HOST_IMPORT(unsigned, GetLastError, 0, (void));
PORT_HOST_IMPORT(int, CloseHandle, 4, (void *));
extern void *malloc(__SIZE_TYPE__ bytes);
extern void free(void *memory);

typedef struct {
    port_stream_block block;
    void *file;
    struct {
        __SIZE_TYPE__ internal, high;
        unsigned offset, offset_high;
        void *event;
    } operation;
    int pending;
} windows_read;

port_stream_block *port_stream_host_open(void *file, unsigned capacity, unsigned *error)
{
    windows_read *r = malloc(sizeof(*r) + 4095 + capacity);
    if (!r) {
        *error = 8;
        return 0;
    }
    // The arena file may be unbuffered. Keep the allocation outside the
    // game's low-address heaps and align the transfer to a full page.
    r->block.data = (unsigned char *)(((__SIZE_TYPE__)(r + 1) + 4095) & ~(__SIZE_TYPE__)4095);
    if (!host_DuplicateHandle((void *)-1, file, (void *)-1, &r->file, 0, 0, 2 /* SAME_ACCESS */)) {
        *error = host_GetLastError();
        free(r);
        return 0;
    }
    r->operation.event = host_CreateEventA(0, 1, 0, 0);
    if (!r->operation.event) {
        *error = host_GetLastError();
        host_CloseHandle(r->file);
        free(r);
        return 0;
    }
    return &r->block;
}

unsigned port_stream_host_start(port_stream_block *block, unsigned long long offset, unsigned size)
{
    windows_read *r = (windows_read *)block;
    r->operation.internal = r->operation.high = 0;
    r->operation.offset = (unsigned)offset;
    r->operation.offset_high = (unsigned)(offset >> 32);
    r->pending = 0;
    block->done = block->error = 0;
    if (!size) return 0;
    if (host_ReadFile(r->file, block->data, size, &block->done, &r->operation))
        return block->done ? 0 : PORT_ERROR_HANDLE_EOF;
    unsigned error = host_GetLastError();
    if (error != 997 /* ERROR_IO_PENDING */) return error;
    r->pending = 1;
    return 0;
}

int port_stream_host_done(port_stream_block *block)
{
    windows_read *r = (windows_read *)block;
    if (!r->pending) return 1;
    if (!host_GetOverlappedResult(r->file, &r->operation, &block->done, 0)) {
        unsigned error = host_GetLastError();
        if (error == 996 /* ERROR_IO_INCOMPLETE */) return 0;
        block->error = error;
        block->done = 0;
    } else if (!block->done) block->error = PORT_ERROR_HANDLE_EOF;
    r->pending = 0;
    return 1;
}

void port_stream_host_cancel(port_stream_block *block)
{
    windows_read *r = (windows_read *)block;
    if (r->pending) host_CancelIoEx(r->file, &r->operation);
}

void port_stream_host_close(port_stream_block *block)
{
    windows_read *r = (windows_read *)block;
    host_CloseHandle(r->operation.event);
    host_CloseHandle(r->file);
    free(r);
}

void port_stream_host_stop(void) {}
