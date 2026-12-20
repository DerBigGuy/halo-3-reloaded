#pragma once

enum { BLAM_CATEGORIES = 0x74001000, BLAM_FILES, BLAM_ACTIONS };

inline bool port_blam_is_pane(long name)
{
    return name >= BLAM_CATEGORIES && name <= BLAM_ACTIONS;
}

class c_gui_screen_widget;
c_gui_screen_widget *port_allocate_blam_pane(long name);
