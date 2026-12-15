// CPU-only POSIX queue test. No maps or file reads, and no worker thread.
// clang -std=gnu11 -pthread port/tools/tests/map_stream_queue.c -o /tmp/map_queue
#include "../../sdk/kernel/map_stream_posix.c"
#include <assert.h>

int port_stream_dup_fd(void *handle, unsigned *error)
{
    (void)handle; (void)error;
    abort();
}

unsigned port_stream_pread(int fd, void *buffer, unsigned size, unsigned long long offset, unsigned *done)
{
    (void)fd; (void)buffer; (void)size; (void)offset; (void)done;
    abort();
}

int main(void)
{
    posix_read running = {0}, first = {0}, middle = {0}, last = {0};
    head = &first;
    first.next = &middle;
    middle.next = tail = &last;
    port_stream_host_cancel(&running.block);
    assert(running.cancelled && !port_stream_host_done(&running.block));
    port_stream_host_cancel(&middle.block);
    assert(head == &first && first.next == &last && tail == &last);
    assert(port_stream_host_done(&middle.block) && middle.block.error == 995 && !middle.next);
    port_stream_host_cancel(&last.block);
    assert(head == &first && tail == &first && !first.next && last.ready);
    port_stream_host_cancel(&first.block);
    assert(!head && !tail && first.ready);
    return 0;
}
