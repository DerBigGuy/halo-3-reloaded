#include "game/player_color_wire.h"
#include <assert.h>

extern "C" int __cdecl port_config_extended_colors(void) { return 0; }

int main()
{
    assert(player_color_needs_custom_tint(k_mode_black));
    assert(player_color_needs_custom_tint(k_zombie));
    const signed char palette[] = { 2, k_player_black, k_mode_black, k_zombie };
    for (int model = 0; model < 2; ++model) {
        for (int code = 0; code < 4096; ++code) {
            s_player_appearance original = {};
            original.player_model_choice = (signed char)model;
            for (int i = 0; i < 4; ++i) {
                original.model_permutations[model][i] = (unsigned char)(8 + i);
                original.model_permutations[1 - model][i] = (unsigned char)(3 + i);
            }
            for (int i = 0; i < 6; ++i)
                *player_color_slot(original, i) = palette[(code >> (2 * i)) & 3];

            s_player_appearance wire = original;
            player_colors_to_wire(wire, true);
            assert(!memcmp(wire.model_permutations[model], original.model_permutations[model], 4));
            for (int i = 0; i < 4; ++i)
                assert(wire.model_permutations[1 - model][i] < 32);
            for (int i = 0; i < 6; ++i)
                assert(*player_color_slot(wire, i) == compatible_color(*player_color_slot(original, i)));

            s_player_appearance received = wire;
            player_colors_from_wire(received);
            for (int i = 0; i < 6; ++i)
                assert(*player_color_slot(received, i) == *player_color_slot(original, i));
            // Host relay and delta membership checksums must see identical bytes.
            player_colors_to_wire(received, true);
            assert(!memcmp(&received, &wire, sizeof(wire)));

            s_player_appearance compact = original;
            player_colors_to_wire(compact, false);
            assert(!memcmp(compact.model_permutations, original.model_permutations, 8));
            for (int i = 0; i < 6; ++i)
                assert(*player_color_slot(compact, i) == *player_color_slot(wire, i));
        }
    }
    s_player_appearance invalid = {};
    invalid.primary_color = k_zombie;
    invalid.secondary_color = k_mode_black;
    player_colors_to_wire(invalid, true);
    invalid.secondary_color = 8;
    player_colors_from_wire(invalid);
    assert(invalid.primary_color == 2 && invalid.secondary_color == 8);
}
