#pragma once
#include "../runtime/port_abi.h"

// First PC category, shown in the native Screen Settings slot when present.
enum { PORT_DISPLAY_CATEGORY = 0 };

// These two rows use the game's preferences file. Keep them outside the
// nonnegative port_setting range used for halo3.ini and Reset PC Defaults.
enum { PORT_DISPLAY_BRIGHTNESS = -1, PORT_DISPLAY_SUBTITLES = -2 };

#ifdef __cplusplus
extern "C" {
#endif
PORT_MS_ABI int port_display_preference_get(int setting);
PORT_MS_ABI void port_display_preference_set(int setting, int value);
#ifdef __cplusplus
}
#endif
