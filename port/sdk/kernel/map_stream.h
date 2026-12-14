// Private host interface. One outstanding OS operation per block. Only the
// host may touch the buffer until port_stream_host_done reports retirement.
#ifndef PORT_MAP_STREAM_H
#define PORT_MAP_STREAM_H

#include "../runtime/port_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

// The engine serializes use of each marker. Check before resetting its
// fields, even when the new submission would itself be invalid.
int PORT_MS_ABI port_stream_check_marker(void *marker);
// The arena owns the marker and the pending counts. The host only returns the
// original pointer. A zero result from next means that no marker was retired.
int PORT_MS_ABI port_stream_submit(void *arena, unsigned slot, void *file, unsigned offset,
    unsigned logical, unsigned capacity, void *destination, void *marker);
int PORT_MS_ABI port_stream_next(void *arena, int wait, unsigned *slot, unsigned *bytes, void **marker);
// Page reads use the issuing thread's alertable queue and a narrow context.
int PORT_MS_ABI port_stream_read_page(void *file, void *destination, unsigned logical, unsigned bytes,
    void *context, void *routine);
void PORT_MS_ABI port_stream_cancel_page(void *context);
void PORT_MS_ABI port_stream_shutdown(void);

#define PORT_STREAM_BLOCK_SIZE 65536u
#define PORT_STREAM_SLOTS 128u
#define PORT_STREAM_DEADLINE_MS 30000u
#define PORT_STREAM_SHUTDOWN_POLLS 100u

typedef struct port_stream_block {
    unsigned char *data;
    unsigned done, error;
} port_stream_block;

// Keep a private handle and aligned buffer until the last OS operation
// finishes, even when an engine-side cancellation has already been delivered.
port_stream_block *port_stream_host_open(void *file, unsigned capacity, unsigned *error);
unsigned port_stream_host_start(port_stream_block *block, unsigned long long offset, unsigned size);
int port_stream_host_done(port_stream_block *block);
void port_stream_host_cancel(port_stream_block *block);
void port_stream_host_close(port_stream_block *block);
void port_stream_host_stop(void);

#if defined(__linux__) || defined(__APPLE__)
int port_stream_dup_fd(void *handle, unsigned *error);
unsigned port_stream_pread(int fd, void *buffer, unsigned size, unsigned long long offset, unsigned *done);
#endif

#ifdef __cplusplus
}
#endif
#endif
