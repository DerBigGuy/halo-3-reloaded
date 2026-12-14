// The common rendering frontend drives both graphics backends. Keep its
// private device interface out of the game and cache code.
#include "vulkan_device.h"
#include "platform/renderer.h"

extern "C" unsigned PORT_MS_ABI port_renderer_frame_rate(void)
{
    return port_vk_frame_rate();
}

extern "C" unsigned PORT_MS_ABI port_renderer_resolution_scale(void)
{
    return port_vk_render_resolution_scale();
}

extern "C" unsigned PORT_MS_ABI port_renderer_config_revision(void)
{
    return port_vk_config_revision();
}

extern "C" void PORT_MS_ABI port_renderer_apply_antialiasing(int x0, int y0, int x1, int y1)
{
    port_vk_apply_antialiasing(x0, y0, x1, y1);
}

extern "C" void PORT_MS_ABI port_renderer_memory_streamed(const void *base, unsigned bytes)
{
    port_vk_memory_streamed(base, bytes);
}

extern "C" void PORT_MS_ABI port_renderer_shutdown(void)
{
    port_vulkan_device_shutdown();
}
