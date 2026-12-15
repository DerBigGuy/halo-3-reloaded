#include "game/extended_player_colors.h"

static int enabled;
extern "C" int __cdecl port_config_extended_colors(void) { return enabled; }

int main()
{
    for (long i = 0; i < 30; ++i)
        if (profile_swatch(i) != i || swatch_color(i) != i || compatible_color(i) != i)
            return 1;
    for (long i = 30; i < k_profile_color_limit; ++i)
        if (profile_swatch(i) != 2 || extended_player_color(i))
            return 2;
    enabled = 1;
    if (profile_swatch(k_old_white) != 2 || extended_player_color(k_old_white))
        return 3;
    if (swatch_color(30) != k_player_black || swatch_color(31) != k_mode_black ||
        swatch_color(32) != k_zombie || k_swatch_count != 33)
        return 4;
    for (long i = 30; i < k_swatch_count; ++i) {
        long id = swatch_color(i);
        if (!extended_player_color(id) || profile_swatch(id) != i ||
            compatible_color(id) < 0 || compatible_color(id) >= 31)
            return 5;
    }
    return 0;
}
