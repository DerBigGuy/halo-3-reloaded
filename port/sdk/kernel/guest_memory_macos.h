#ifndef PORT_GUEST_MEMORY_MACOS_H
#define PORT_GUEST_MEMORY_MACOS_H

#ifdef PORT_MACOS_ARM64
#include "../include/port_xbox_address.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
int port_guest_memory_init(void);
// An address of zero requests any free guest range. An explicit address maps exactly there.
void *port_guest_map(uint32_t address, size_t size, size_t alignment, int prot, int flags, int fd);
int port_guest_unmap(void *address, size_t size);
#ifdef __cplusplus
}
#endif
#endif

#endif
