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
void PORT_ENGINE_CALL port_renderer_arm_pcss_shadow(const float *params, unsigned int float_count);
void PORT_ENGINE_CALL port_renderer_draw_ao_shadow(const float *params, unsigned int float_count);
// Reflections: a stored cube texture (D3DBaseTexture) the player asked to have sharper is retaken one side at a time.
// begin: its id if it waits to be taken, else -1; position: the place it is taken from. side: the resolved texture of side
// 0..5, its depth buffer bound; depth_to_inverse: 1 / distance = depth * [0] + [1]. ready: the last side was read.
int PORT_ENGINE_CALL port_renderer_reflection_begin(void *texture, const float *position);
int PORT_ENGINE_CALL port_renderer_reflection_ready(void);
void PORT_ENGINE_CALL port_renderer_reflection_side(int id, unsigned side, void *texture, const float *depth_to_inverse);
void PORT_ENGINE_CALL port_renderer_reflection_abort(int id);
// apart != 0: what is drawn from here on uses a picture taken somewhere else, so no ray is followed through it
void PORT_ENGINE_CALL port_renderer_reflection_apart(int apart);
void PORT_ENGINE_CALL port_renderer_memory_streamed(const void *base, unsigned bytes);
void PORT_ENGINE_CALL port_renderer_shutdown(void);

#ifdef __cplusplus
}
#endif
#endif
