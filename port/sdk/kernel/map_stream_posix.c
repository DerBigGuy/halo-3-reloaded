#if defined(__linux__) || defined(__APPLE__)
// A single lazy host worker performs positioned map reads. Each request
// queues at most one 64 KiB block, so large transfers yield to smaller ones.
#include "map_stream.h"
#include <pthread.h>
#include <stdlib.h>
#include <unistd.h>

typedef struct posix_read {
    port_stream_block block;
    int fd, ready, cancelled;
    unsigned size;
    unsigned long long offset;
    struct posix_read *next;
} posix_read;

static pthread_mutex_t queue_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t available = PTHREAD_COND_INITIALIZER;
static pthread_t worker;
static posix_read *head, *tail;
static int started, stopping, reading;

static void *run_reads(void *unused)
{
    (void)unused;
    pthread_mutex_lock(&queue_lock);
    for (;;) {
        while (!head && !stopping) pthread_cond_wait(&available, &queue_lock);
        if (!head) break;
        posix_read *r = head;
        head = r->next;
        if (!head) tail = 0;
        reading = 1;
        pthread_mutex_unlock(&queue_lock);
        if (__atomic_load_n(&r->cancelled, __ATOMIC_ACQUIRE)) r->block.error = 995;
        else r->block.error = port_stream_pread(r->fd, r->block.data, r->size, r->offset, &r->block.done);
        pthread_mutex_lock(&queue_lock);
        reading = 0;
        // No more access to r after publication. A consumer can free it now.
        __atomic_store_n(&r->ready, 1, __ATOMIC_RELEASE);
    }
    pthread_mutex_unlock(&queue_lock);
    return 0;
}

port_stream_block *port_stream_host_open(void *file, unsigned capacity, unsigned *error)
{
    posix_read *r = calloc(1, sizeof(*r) + capacity);
    if (!r) {
        *error = 8;
        return 0;
    }
    r->fd = port_stream_dup_fd(file, error);
    if (r->fd < 0) {
        free(r);
        return 0;
    }
    r->block.data = (unsigned char *)(r + 1);
    return &r->block;
}

unsigned port_stream_host_start(port_stream_block *block, unsigned long long offset, unsigned size)
{
    posix_read *r = (posix_read *)block;
    r->size = size;
    r->offset = offset;
    r->next = 0;
    block->done = block->error = 0;
    __atomic_store_n(&r->ready, 0, __ATOMIC_RELAXED);
    pthread_mutex_lock(&queue_lock);
    if (stopping || (!started && pthread_create(&worker, 0, run_reads, 0) != 0)) {
        pthread_mutex_unlock(&queue_lock);
        return 8;
    }
    started = 1;
    if (tail) tail->next = r;
    else head = r;
    tail = r;
    pthread_cond_signal(&available);
    pthread_mutex_unlock(&queue_lock);
    return 0;
}

int port_stream_host_done(port_stream_block *block)
{
    return __atomic_load_n(&((posix_read *)block)->ready, __ATOMIC_ACQUIRE);
}

void port_stream_host_cancel(port_stream_block *block)
{
    // A pread already in progress may still return. Its private storage
    // remains reserved until the worker publishes ready.
    posix_read *r = (posix_read *)block;
    __atomic_store_n(&r->cancelled, 1, __ATOMIC_RELEASE);
    // A queued read must not wait behind a stalled pread on an unrelated map.
    // Only the worker owns an already dequeued request.
    pthread_mutex_lock(&queue_lock);
    posix_read *previous = 0;
    for (posix_read *p = head; p; previous = p, p = p->next) {
        if (p != r) continue;
        if (previous) previous->next = r->next;
        else head = r->next;
        if (tail == r) tail = previous;
        r->next = 0;
        r->block.error = 995;
        __atomic_store_n(&r->ready, 1, __ATOMIC_RELEASE);
        break;
    }
    pthread_mutex_unlock(&queue_lock);
}

void port_stream_host_close(port_stream_block *block)
{
    posix_read *r = (posix_read *)block;
    close(r->fd);
    free(r);
}

void port_stream_host_stop(void)
{
    pthread_mutex_lock(&queue_lock);
    stopping = 1;
    int join = started && !reading && !head;
    if (started && !join) pthread_detach(worker);
    started = 0;
    pthread_cond_signal(&available);
    pthread_mutex_unlock(&queue_lock);
    // Never hold up process exit on an unresponsive device.
    if (join) pthread_join(worker, 0);
}
#endif
