#include "guest_memory_macos.h"

#ifdef PORT_MACOS_ARM64
#include <errno.h>
#include <mach-o/dyld.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define PORT_GUEST_SPAN (UINT64_C(1) << 32)
#define PORT_GUEST_PHYSICAL_START 0xa0000000u
#define PORT_GUEST_PHYSICAL_END 0xe0000000u

typedef struct port_guest_mapping {
    uint32_t offset;
    size_t size;
    struct port_guest_mapping *next;
} port_guest_mapping;

uintptr_t port_xbox_memory_base;
uintptr_t port_xbox_image_base;
uintptr_t port_xbox_image_size;
static size_t port_guest_page_size;
static port_guest_mapping *port_guest_mappings;
static pthread_mutex_t port_guest_memory_lock = PTHREAD_MUTEX_INITIALIZER;

static size_t port_align_up(size_t value, size_t alignment)
{
    return (value + alignment - 1) & ~(alignment - 1);
}

int port_guest_memory_init(void)
{
    // Static resources embedded in the executable also appear in 32-bit game fields.
    // Give the loaded image its own guest range, independent of the executable's ASLR slide.
    const struct mach_header_64 *image = (const struct mach_header_64 *)_dyld_get_image_header(0);
    const intptr_t slide = _dyld_get_image_vmaddr_slide(0);
    uintptr_t image_end = (uintptr_t)image;
    const char *command = (const char *)(image + 1);
    for (uint32_t i = 0; i < image->ncmds; ++i) {
        const struct load_command *load = (const struct load_command *)command;
        if (load->cmd == LC_SEGMENT_64) {
            const struct segment_command_64 *segment = (const struct segment_command_64 *)load;
            const uintptr_t end = segment->vmaddr + segment->vmsize + slide;
            if (segment->initprot != 0 && strcmp(segment->segname, SEG_LINKEDIT) != 0 && end > image_end)
                image_end = end;
        }
        command += load->cmdsize;
    }
    const uintptr_t image_size = image_end - (uintptr_t)image;
    if (image_size == 0 || image_size > PORT_XBOX_ADDRESS_MIN - PORT_XBOX_IMAGE_ADDRESS)
        return 0;

    // Reserve before game constructors run. Align to 4 GiB so truncating an arena pointer
    // yields the original Xbox address, including its low alignment and GPU address bits.
    void *reservation = mmap(NULL, 2 * PORT_GUEST_SPAN, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (reservation == MAP_FAILED)
        return 0;
    uintptr_t start = (uintptr_t)reservation;
    uintptr_t base = port_align_up(start, PORT_GUEST_SPAN);
    if (base > start)
        munmap((void *)start, base - start);
    if (base < start + PORT_GUEST_SPAN)
        munmap((void *)(base + PORT_GUEST_SPAN), start + PORT_GUEST_SPAN - base);
    port_guest_page_size = (size_t)getpagesize();
    port_xbox_memory_base = base;
    port_xbox_image_base = (uintptr_t)image;
    port_xbox_image_size = image_size;
    return 1;
}

// The list is ordered by offset. Find a space for the mapping and its insertion point under the lock.
static port_guest_mapping **port_guest_gap(size_t begin, size_t end, size_t size, size_t alignment, uint32_t *offset)
{
    size_t candidate = port_align_up(begin, alignment);
    port_guest_mapping **slot = &port_guest_mappings;
    while (*slot && candidate + size > (*slot)->offset) {
        size_t next = (*slot)->offset + (*slot)->size;
        if (candidate < next)
            candidate = port_align_up(next, alignment);
        slot = &(*slot)->next;
    }
    if (candidate + size > end)
        return NULL;
    *offset = (uint32_t)candidate;
    return slot;
}

void *port_guest_map(uint32_t address, size_t size, size_t alignment, int prot, int flags, int fd)
{
    if (port_xbox_memory_base == 0 || size == 0 || size > PORT_GUEST_SPAN ||
        alignment > PORT_GUEST_SPAN || (alignment & (alignment - 1)) != 0 ||
        (address != 0 && (address < PORT_XBOX_ADDRESS_MIN || address >= PORT_XBOX_ADDRESS_END ||
                         (address & (port_guest_page_size - 1)) != 0))) {
        errno = EINVAL;
        return MAP_FAILED;
    }
    size = port_align_up(size, port_guest_page_size);
    if (alignment < 0x10000)
        alignment = 0x10000;
    port_guest_mapping *mapping = malloc(sizeof(*mapping));
    if (!mapping)
        return MAP_FAILED;

    pthread_mutex_lock(&port_guest_memory_lock);
    uint32_t offset;
    port_guest_mapping **slot;
    if (address != 0) {
        const size_t end = (size_t)address + size;
        slot = end <= PORT_XBOX_ADDRESS_END
            ? port_guest_gap(address, end, size, port_guest_page_size, &offset) : NULL;
    } else {
        slot = port_guest_gap(PORT_XBOX_ADDRESS_MIN, PORT_GUEST_PHYSICAL_START, size, alignment, &offset);
        if (!slot)
            slot = port_guest_gap(PORT_GUEST_PHYSICAL_END, PORT_XBOX_ADDRESS_END, size, alignment, &offset);
    }
    void *memory = MAP_FAILED;
    if (slot) {
        // This range is part of our reservation and has no live allocation.
        memory = mmap(port_xbox_pointer(offset), size, prot, flags | MAP_FIXED, fd, 0);
        if (memory != MAP_FAILED) {
            *mapping = (port_guest_mapping){offset, size, *slot};
            *slot = mapping;
        }
    } else {
        errno = address == 0 ? ENOMEM : EEXIST;
    }
    pthread_mutex_unlock(&port_guest_memory_lock);
    if (memory == MAP_FAILED)
        free(mapping);
    return memory;
}

int port_guest_unmap(void *address, size_t size)
{
    const uintptr_t offset = (uintptr_t)address - port_xbox_memory_base;
    pthread_mutex_lock(&port_guest_memory_lock);
    port_guest_mapping **slot = &port_guest_mappings;
    while (*slot && (*slot)->offset < offset)
        slot = &(*slot)->next;
    port_guest_mapping *mapping = *slot;
    if (!mapping || mapping->offset != offset || mapping->size != size) {
        pthread_mutex_unlock(&port_guest_memory_lock);
        errno = EINVAL;
        return -1;
    }
    // Keep the address range reserved for reuse and drop any physical backing.
    void *reservation = mmap(address, size, PROT_NONE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0);
    if (reservation != MAP_FAILED)
        *slot = mapping->next;
    pthread_mutex_unlock(&port_guest_memory_lock);
    if (reservation == MAP_FAILED)
        return -1;
    free(mapping);
    return 0;
}
#endif
