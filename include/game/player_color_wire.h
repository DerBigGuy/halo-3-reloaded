#pragma once

#if !defined(_XBOX) || defined(__clang__)
#include "game/extended_player_colors.h"
#include "game/player_configuration.h"

// Full membership and unit updates carry four 5-bit choices for each model.
// Only the selected model is rendered. Use the inactive row of the packet
// copy for a marker and six flags (armour then emblem). Older builds see
// ordinary colours and valid choices. Never modify the saved loadout.
static inline signed char *player_color_slot(s_player_appearance &a, int i)
{
    if (i < 3) return &a.change_colors[i];
    if (i == 3) return &a.emblem_primary_color;
    if (i == 4) return &a.emblem_secondary_color;
    return &a.emblem_background_color;
}

static inline void player_colors_to_wire(s_player_appearance &a, bool full)
{
    unsigned mask = 0;
    for (int i = 0; i < 6; ++i) {
        signed char &color = *player_color_slot(a, i);
        if (color == k_mode_black || color == k_zombie)
            mask |= 1u << i;
        color = (signed char)compatible_color(color);
    }
    if (!full || !mask || (unsigned)a.player_model_choice > 1) return;
    unsigned char *row = a.model_permutations[1 - a.player_model_choice];
    row[0] = 31;
    row[1] = 29;
    row[2] = (unsigned char)(24 | (mask >> 3));
    row[3] = (unsigned char)(16 | (mask & 7));
}

static inline void player_colors_from_wire(s_player_appearance &a)
{
    if ((unsigned)a.player_model_choice > 1) return;
    unsigned char *row = a.model_permutations[1 - a.player_model_choice];
    if (row[0] != 31 || row[1] != 29 || (row[2] & ~7) != 24 || (row[3] & ~7) != 16)
        return;
    unsigned mask = ((row[2] & 7) << 3) | (row[3] & 7);
    if (!mask) return;
    for (int i = 0; i < 6; ++i) {
        signed char color = *player_color_slot(a, i);
        if ((mask & (1u << i)) && color != k_player_black && color != 2)
            return;
    }
    for (int i = 0; i < 6; ++i) {
        signed char &color = *player_color_slot(a, i);
        if (mask & (1u << i))
            color = color == k_player_black ? k_mode_black : k_zombie;
    }
    memset(row, 0, sizeof(a.model_permutations[0]));
}
#endif
