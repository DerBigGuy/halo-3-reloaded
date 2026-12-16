#pragma once
#include "../input/port_input.h"
#include "../runtime/port_config.h"

// One Guide press per chord. Neither button can leak through on staggered release.
static inline unsigned short guide_shortcut_buttons(unsigned short buttons, int *held)
{
    const unsigned chord = PORT_XINPUT_BACK | PORT_XINPUT_START;
    if (!(buttons & chord))
        *held = 0;
    else if (*held || ((buttons & chord) == chord && port_config_guide_shortcut())) {
        if (!*held) buttons |= PORT_XINPUT_GUIDE;
        *held = 1;
        buttons &= (unsigned short)~chord;
    }
    return buttons;
}
