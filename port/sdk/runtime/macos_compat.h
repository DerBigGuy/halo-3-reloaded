// port/sdk/runtime (macOS host): the Linux-only calls the POSIX host code uses, with their macOS equivalents. Include
// after the system headers. Only host code (never the game's MS-ABI objects) includes this.
#ifndef PORT_MACOS_COMPAT_H
#define PORT_MACOS_COMPAT_H

#ifdef __APPLE__
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <sys/random.h>
#include <mach/mach_time.h>
#include <os/os_sync_wait_on_address.h>

#define O_LARGEFILE 0
#ifndef MAP_NORESERVE
#define MAP_NORESERVE 0
#endif
#ifndef MAP_ANONYMOUS
#define MAP_ANONYMOUS MAP_ANON
#endif
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#define st_atim st_atimespec
#define st_mtim st_mtimespec
#define st_ctim st_ctimespec
#define SOCK_NONBLOCK 0
#define SOCK_CLOEXEC 0

// MAP_FIXED_NOREPLACE: the address is a hint without MAP_FIXED; a result elsewhere means the range was taken.
#define MAP_FIXED_NOREPLACE 0x40000000
static inline void *port_mmap_compat(void *address, size_t size, int prot, int flags, int fd, off_t offset)
{
    if (flags & MAP_FIXED_NOREPLACE) {
        flags &= ~MAP_FIXED_NOREPLACE;
        void *p = mmap(address, size, prot, flags, fd, offset);
        if (p != MAP_FAILED && p != address) {
            munmap(p, size);
            errno = EEXIST;
            return MAP_FAILED;
        }
        return p;
    }
    return mmap(address, size, prot, flags, fd, offset);
}
#define mmap port_mmap_compat

// memfd_create: an unlinked POSIX shared memory object.
#define MFD_CLOEXEC 1
static inline int memfd_create(const char *name, unsigned int flags)
{
    (void)name; (void)flags;
    char path[64];
    static unsigned int counter;
    snprintf(path, sizeof(path), "/halo3.%d.%u", (int)getpid(), __atomic_add_fetch(&counter, 1, __ATOMIC_RELAXED));
    int fd = shm_open(path, O_RDWR | O_CREAT | O_EXCL, 0600);
    if (fd >= 0)
        shm_unlink(path);
    return fd;
}

// The thread id (the Linux kernel's tid).
static inline unsigned int port_gettid(void)
{
    uint64_t id = 0;
    pthread_threadid_np(0, &id);
    return (unsigned int)id;
}

// Futex words (private, 32-bit): the compare-and-sleep / wake primitives of os_sync_wait_on_address.
static inline void port_futex_wait_word(volatile void *word, unsigned int value)
{
    os_sync_wait_on_address((void *)word, value, 4, OS_SYNC_WAIT_ON_ADDRESS_NONE);
}
static inline void port_futex_wake_words(volatile void *word, int count)
{
    if (count == 1)
        os_sync_wake_by_address_any((void *)word, 4, OS_SYNC_WAKE_BY_ADDRESS_NONE);
    else
        os_sync_wake_by_address_all((void *)word, 4, OS_SYNC_WAKE_BY_ADDRESS_NONE);
}

// getrandom: getentropy takes at most 256 bytes per call.
static inline long port_getrandom(void *buffer, size_t size)
{
    unsigned char *out = (unsigned char *)buffer;
    size_t done = 0;
    while (done < size) {
        size_t chunk = size - done > 256 ? 256 : size - done;
        if (getentropy(out + done, chunk) != 0)
            return -1;
        done += chunk;
    }
    return (long)done;
}

// Condition variables wait on CLOCK_REALTIME (pthread_condattr_setclock does not exist).
#define PORT_COND_CLOCK CLOCK_REALTIME
#endif
#endif
