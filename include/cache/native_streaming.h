#ifndef CACHE_NATIVE_STREAMING_H
#define CACHE_NATIVE_STREAMING_H

#if !defined(_XBOX) || defined(__clang__)
#include "../platform/abi.h"

#ifdef __cplusplus
extern "C" {
#endif

// The engine owns request markers, slots and the pending counts. The host
// owns the queue, scheduling and any private buffers. A queue may be null
// for a backend that requires no completion port. Always check bind.
struct port_cache_completion {
    void *marker;
    unsigned slot;
    unsigned bytes;
};

void *PORT_ENGINE_CALL port_cache_io_open(void);
int PORT_ENGINE_CALL port_cache_io_bind(void *queue, void *file, unsigned slot);
void PORT_ENGINE_CALL port_cache_io_close(void *queue);

// Check ownership before changing any field of the marker or page context.
int PORT_ENGINE_CALL port_cache_io_available(void *marker);
int PORT_ENGINE_CALL port_cache_io_submit(void *arena, unsigned slot, void *file, unsigned offset,
    unsigned logical, unsigned capacity, void *destination, void *marker);
// Zero retires nothing. +1 and -1 retire exactly one successful or failed read.
int PORT_ENGINE_CALL port_cache_io_next(void *arena, void *queue, int wait, struct port_cache_completion *out);

// Page reads use the issuing thread's callback queue. The callback context
// is independent of an arena marker and has its own fixed field offsets.
int PORT_ENGINE_CALL port_cache_io_read_page(void *file, void *destination, unsigned logical, unsigned physical,
    void *context, void *routine);
void PORT_ENGINE_CALL port_cache_io_cancel_page(void *context);
unsigned PORT_ENGINE_CALL port_cache_io_poll_delay_ms(void);

#ifdef __cplusplus
}
#endif
#endif
#endif
