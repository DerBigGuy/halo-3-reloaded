#pragma once
#include "port_start_menu_settings.h"

// Options embedded in existing game screens rather than PC settings pages.
enum port_context_setting {
    PORT_CONTEXT_AIMING,
    PORT_CONTEXT_VIBRATION,
    PORT_CONTEXT_GUIDE_SHORTCUT,
    PORT_CONTEXT_COOP,
    PORT_CONTEXT_BACKFILL,
    PORT_CONTEXT_COUNT
};

#ifdef __cplusplus
extern "C" {
#endif
// row.arg is the choice index for the text widget's string cache.
PORT_MS_ABI int port_context_read(int option, port_settings_row *row);
PORT_MS_ABI int port_context_change(int option, int step);
#ifdef __cplusplus
}
#endif
