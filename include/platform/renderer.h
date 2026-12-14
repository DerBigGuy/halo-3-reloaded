#ifndef PLATFORM_RENDERER_H
#define PLATFORM_RENDERER_H

#include "abi.h"

#ifdef __cplusplus
extern "C" {
#endif

// Only display policy and resource lifetime cross this interface. Device
// objects, command recording and backend selection remain on the host.
unsigned PORT_ENGINE_CALL port_renderer_frame_rate(void);
unsigned PORT_ENGINE_CALL port_renderer_resolution_scale(void);
unsigned PORT_ENGINE_CALL port_renderer_config_revision(void);
void PORT_ENGINE_CALL port_renderer_apply_antialiasing(int x0, int y0, int x1, int y1);
void PORT_ENGINE_CALL port_renderer_memory_streamed(const void *base, unsigned bytes);
void PORT_ENGINE_CALL port_renderer_shutdown(void);

#ifdef __cplusplus
}
#endif
#endif
