// The mixer owns these buffers. No game-visible 32-bit pointer refers to them.
#include "port_audio.h"

extern void *calloc(__SIZE_TYPE__ count, __SIZE_TYPE__ size);
extern void free(void *memory);

void *PORT_MS_ABI port_audio_private_alloc(__SIZE_TYPE__ bytes)
{
    return bytes && bytes <= __PTRDIFF_MAX__ ? calloc(1, bytes) : 0;
}

void PORT_MS_ABI port_audio_private_free(void *data)
{
    free(data);
}
