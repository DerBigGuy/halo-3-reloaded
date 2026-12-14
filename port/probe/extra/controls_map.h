// port/probe/extra: Game Controls' two views, Controller (Halo 3's own page) and Keyboard & Mouse (the PC settings
// card with the bindings, start_menu_pc_settings.cpp), and the Keyboard & Mouse view's keyboard map. PC-only game
// code; the console build has no such unit.
//
// start_menu_pc_settings.cpp, on the main thread once per UI update (controls_map_update, from port_ui_mouse_tick),
// finds Game Controls on top of the Start Menu and publishes what the views show: where the page's title is (the
// header's view switch and the map are placed from it, so they move and fade with the page), the bindings, the row in
// focus's hint and a capture in progress. guide_ingame_ui.cpp draws them over the frame (guide_ingame_ui_render, before the
// Guide) with the Guide's own drawing, and publishes where it drew the keys and the switch's arrows; the mouse
// (ui_mouse.cpp) asks controls_map_pointer about those first: hovering a key shows what it does, clicking one records
// the next key or button pressed and moves the key's actions onto it, the arrows switch the view. The bindings have
// no rows of their own: the map is how they change (an action left with no input shows as a "Not bound" chip in the
// footer, which takes the next key pressed). Unused inputs open an action picker. Conflicts show a preview first.
#ifndef PORT_PROBE_EXTRA_CONTROLS_MAP_H
#define PORT_PROBE_EXTRA_CONTROLS_MAP_H

#include "../../sdk/include/port_binding_edit.h"

enum { k_controls_map_actions = PORT_KBM_ACTION_COUNT, k_controls_map_hits = 160 };
enum e_controls_view { k_controls_view_none, k_controls_view_controller, k_controls_view_kbm };
// What a place on the map is: an input (port/sdk/input/kbm_bindings.h's port_kbm_code), the header's arrows, or an
// action no input presses (the footer's "Not bound" chips: k_controls_target_action + its port_kbm_action).
enum { k_controls_target_previous = -1, k_controls_target_next = -2, k_controls_target_action = 1000 };

enum { k_bind_none, k_bind_pick, k_bind_review };
enum { k_bind_rows = 9, k_bind_cancel = 2000, k_bind_apply, k_bind_assign, k_bind_prev, k_bind_next, k_bind_cell = 2100 };

struct controls_binding_dialog
{
    int mode, code, cursor, slot, count;
    int entries[k_controls_map_actions * PORT_KBM_BINDS]; // action in picker, flattened slot in review
    port_binding_edit edit;

    int first() const { return cursor / k_bind_rows * k_bind_rows; }
    int last() const { return first() + k_bind_rows < count ? first() + k_bind_rows : count; }
    bool step(int delta)
    {
        if (!mode || !count) return false;
        cursor = (cursor + count + delta) % count;
        if (mode == k_bind_pick) {
            const auto *slots = edit.before.codes[entries[cursor]];
            slot = slots[0] && !slots[1] ? 1 : 0;
        }
        return true;
    }
    void page(int direction)
    {
        int start = first() + direction * k_bind_rows;
        if (start < 0) start = (count - 1) / k_bind_rows * k_bind_rows;
        if (start >= count) start = 0;
        step(start - cursor);
    }
    // Each row has three targets: the action (prefer an empty slot), primary and alternate.
    bool select(int target)
    {
        if (mode != k_bind_pick) return false;
        if (target == k_bind_assign) return true;
        if (target < k_bind_cell) return false;
        const int index = (target - k_bind_cell) / 3, column = (target - k_bind_cell) % 3;
        if (index < first() || index >= last()) return false;
        step(index - cursor);
        if (column) slot = column - 1;
        return true;
    }
    void review()
    {
        mode = k_bind_review;
        cursor = count = 0;
        for (int a = 0; a < k_controls_map_actions; ++a)
            for (int i = 0; i < PORT_KBM_BINDS; ++i)
                if (edit.before.codes[a][i] != edit.after.codes[a][i])
                    entries[count++] = a * PORT_KBM_BINDS + i;
    }
};

struct controls_map_view
{
    controls_binding_dialog dialog;
    int view;              // e_controls_view
    float x, y;            // the page's title text, its top left, in the frame's pixels
    float alpha;           // the title's
    int focused_action;    // the row in focus is this action's binding (-1: not a binding)
    int capture_code;      // the input the map is moving to the next key pressed (0: none)
    int capture_action;    // the action without an input that the next key pressed is for (-1: none)
    unsigned char codes[k_controls_map_actions][2];
    char hint[256];        // what the row in focus does, or what the page says now (the list's own hint is hidden)
    int button_preset;     // the Controller view: the profile's Button Layout (e_button_presets), for its labels
};

struct controls_map_hit
{
    float x0, y0, x1, y1;  // the frame's pixels
    int target;
};

// The main thread, once per UI update.
void controls_map_update();
// The main thread: the mouse at (x, y) in the frame's pixels (negative: outside it); `choose`: clicked. True when it is
// on the map or the switch (the page does not see it).
bool controls_map_pointer(float x, float y, bool choose);
bool controls_map_scroll(int delta);
// The render thread: the view to draw (false: none) and the target under the mouse (0: none); then where it drew.
bool controls_map_snapshot(controls_map_view *view, int *hover);
void controls_map_set_hits(const controls_map_hit *hits, int count);

#endif
