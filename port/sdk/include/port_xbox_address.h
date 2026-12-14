#ifndef PORT_XBOX_ADDRESS_H
#define PORT_XBOX_ADDRESS_H

#ifdef PORT_MACOS_ARM64
// Guest allocations and fixed Xbox windows have the same low 32 bits in the host arena.
#define PORT_XBOX_IMAGE_ADDRESS 0x10000000u
#define PORT_XBOX_ADDRESS_MIN 0x20000000u
#define PORT_XBOX_ADDRESS_END 0xf8000000u

#ifdef __cplusplus
extern "C" {
#endif
extern __UINTPTR_TYPE__ port_xbox_memory_base;
extern __UINTPTR_TYPE__ port_xbox_image_base;
extern __UINTPTR_TYPE__ port_xbox_image_size;
#ifdef __cplusplus
}
#endif

static inline void *port_xbox_pointer(__UINT32_TYPE__ address)
{
    if (address >= PORT_XBOX_ADDRESS_MIN && address < PORT_XBOX_ADDRESS_END)
        return (void *)(port_xbox_memory_base + address);
    const __UINT32_TYPE__ image_offset = address - PORT_XBOX_IMAGE_ADDRESS;
    if (image_offset < port_xbox_image_size)
        return (void *)(port_xbox_image_base + image_offset);
    return (void *)(__UINTPTR_TYPE__)address; // Null, small opaque values and the -1 sentinel.
}

static inline __UINT32_TYPE__ port_xbox_address(__UINTPTR_TYPE__ pointer)
{
    const __UINTPTR_TYPE__ image_offset = pointer - port_xbox_image_base;
    if (image_offset < port_xbox_image_size)
        return PORT_XBOX_IMAGE_ADDRESS + (__UINT32_TYPE__)image_offset;
    return (__UINT32_TYPE__)pointer;
}

static inline int port_xbox_pointer_in_arena(__UINTPTR_TYPE__ pointer)
{
    const __UINTPTR_TYPE__ offset = pointer - port_xbox_memory_base;
    return offset >= PORT_XBOX_ADDRESS_MIN && offset < PORT_XBOX_ADDRESS_END;
}
#endif

#endif
