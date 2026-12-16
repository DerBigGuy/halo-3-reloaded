#pragma once

// Keep renderer failures separate from shader ABI requests (86/87).
#define H3_EXIT_RENDERER_INIT 88
#define H3_EXIT_DEVICE_LOST 89
#define H3_REQUEST_DIRECT_PACKS 90

static inline int h3_requires_display(const char *window, const char *headless)
{
    return window && window[0] == '1' && !window[1] &&
           !(headless && headless[0] == '1' && !headless[1]);
}
