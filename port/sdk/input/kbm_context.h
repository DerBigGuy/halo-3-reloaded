// The engine chooses a layout for the keyboard owner's current screen, director and unit.
// Gameplay's weapon/seat mask (kbm_bindings.h) further qualifies the customizable actions.
#ifndef PORT_INPUT_KBM_CONTEXT_H
#define PORT_INPUT_KBM_CONTEXT_H

#include "kbm_bindings.h"

enum e_kbm_context {
    k_kbm_menu, k_kbm_gameplay, k_kbm_vehicle, k_kbm_forge_player, k_kbm_monitor,
    k_kbm_editor_camera, k_kbm_theater, k_kbm_scoreboard, k_kbm_guide, k_kbm_main_menu,
    k_kbm_guide_text, k_kbm_context_count
};

enum {
    // Low 16 bits are XInput buttons. Higher bits belong to the KBM translator only.
    k_kbm_lt = 1u << 16, k_kbm_rt = 1u << 17,
    k_kbm_forward = 1u << 18, k_kbm_back = 1u << 19,
    k_kbm_left = 1u << 20, k_kbm_right = 1u << 21, k_kbm_precision = 1u << 22,
    k_kbm_repeat_placement = 1u << 23, k_kbm_boost = 1u << 24, k_kbm_rotation_lock = 1u << 25
};

typedef struct port_kbm_mapping {
    unsigned controls, actions, hold;
    unsigned bindings; // active PORT_KBM_* actions after fixed-key overrides
} port_kbm_mapping;

static inline int port_kbm_menu_context(enum e_kbm_context context)
{
    return context == k_kbm_menu || context == k_kbm_main_menu;
}

static inline int port_kbm_guide_context(enum e_kbm_context context)
{
    return context == k_kbm_guide || context == k_kbm_guide_text;
}

// The main menu remains visible under nested Settings and Guide pages.
// Remember only its displayed key. Escape must still act as Back in the overlay.
static inline int port_kbm_start_prompt(enum e_kbm_context context, int key, int *main_key)
{
    if (context == k_kbm_main_menu)
        *main_key = key;
    else if (!port_kbm_menu_context(context) && !port_kbm_guide_context(context))
        *main_key = 0;
    return *main_key ? *main_key : key;
}

static inline int port_kbm_has_camera(enum e_kbm_context context)
{
    return !port_kbm_menu_context(context) && context != k_kbm_scoreboard && !port_kbm_guide_context(context);
}

static inline int port_kbm_uses_bindings(enum e_kbm_context context)
{
    return context == k_kbm_gameplay || context == k_kbm_vehicle || context == k_kbm_forge_player;
}

#ifdef __cplusplus
extern "C" {
#endif
int port_kbm_context_button_key(enum e_kbm_context context, unsigned control,
    const port_kbm_bindings *bindings, const port_kbm_mapping *layout);
int port_kbm_context_action_key(int action, const port_kbm_bindings *bindings, const port_kbm_mapping *layout);
// The Guide takes host key events directly, including before the first gamepad poll.
unsigned port_kbm_guide_button(enum e_kbm_context context, int code);
int port_kbm_guide_key(enum e_kbm_context context, unsigned button);
void port_kbm_build_layout(enum e_kbm_context context, unsigned weapon_context,
    const port_kbm_bindings *bindings, port_kbm_mapping layout[PORT_KBM_CODE_COUNT]);
#ifdef __cplusplus
}
#endif

#endif
