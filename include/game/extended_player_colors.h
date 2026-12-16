#ifndef GAME_EXTENDED_PLAYER_COLORS_H
#define GAME_EXTENDED_PLAYER_COLORS_H

#if !defined(_XBOX) || defined(__clang__)
extern "C" int __cdecl port_config_extended_colors(void);

// Profile ID 31 belonged to Pure White. Keep it out of the picker so an old
// save cannot silently turn into another colour.
enum { k_player_black = 30, k_old_white = 31, k_mode_black = 32, k_zombie = 33,
       k_profile_color_limit = 34, k_swatch_count = 33 };

static inline long profile_swatch(long index)
{
    if (index == k_old_white || (index >= k_player_black && !port_config_extended_colors()))
        return 2;
    return index >= k_mode_black ? index - 1 : index;
}

static inline long swatch_color(long swatch)
{
    return swatch >= k_old_white && swatch < k_swatch_count ? swatch + 1 : swatch;
}

// Older peers validate every appearance component against the 32-entry limit.
static inline long compatible_color(long index)
{
    return index == k_mode_black ? k_player_black : index == k_zombie || index == k_old_white ? 2 : index;
}

// The authored palette contains ten rows of three. Keep the original panel height.
enum {
    k_swatch_columns = 3,
    k_retail_swatch_rows = 10,
    k_retail_swatch_pitch = 37,
    k_extended_swatch_pitch = 33
};

// Received colours are independent of the local picker preference.
static inline bool player_color_needs_custom_tint(long index)
{
    return index == k_mode_black || index == k_zombie ||
           (index == k_player_black && port_config_extended_colors());
}

static inline bool extended_player_color(long index)
{
    return (index == k_player_black || index == k_mode_black || index == k_zombie) && port_config_extended_colors();
}
#else
enum { k_profile_color_limit = 32 };
#endif

#endif
