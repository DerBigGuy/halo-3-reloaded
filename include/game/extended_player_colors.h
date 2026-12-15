#ifndef GAME_EXTENDED_PLAYER_COLORS_H
#define GAME_EXTENDED_PLAYER_COLORS_H

#if !defined(_XBOX) || defined(__clang__)
extern "C" int __cdecl port_config_extended_colors(void);

enum { k_player_black = 30, k_player_white = 31 };

// The authored palette contains ten rows of three. Keep the original panel height.
enum {
    k_swatch_columns = 3,
    k_retail_swatch_rows = 10,
    k_retail_swatch_pitch = 37,
    k_extended_swatch_pitch = 33
};

static inline bool extended_player_color(long index)
{
    return (index == k_player_black || index == k_player_white) && port_config_extended_colors();
}
#endif

#endif
