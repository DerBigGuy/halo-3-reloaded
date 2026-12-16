#include "game/player_color_wire.h"
#include <assert.h>

extern "C" int __cdecl port_config_extended_colors(void) { return 0; }

// Exercise the appearance handoff across a legacy relay, a newly promoted
// host and a returning peer. A new selection must replace the previous mask.
static void check_relay()
{
    s_player_appearance player = {};
    player.primary_color = k_mode_black;
    player.secondary_color = k_zombie;
    player.model_permutations[0][2] = 7;
    s_player_appearance legacy_host = player;
    player_colors_to_wire(legacy_host, true);
    assert(legacy_host.primary_color == k_player_black && legacy_host.secondary_color == 2);

    s_player_appearance new_host = legacy_host;
    player_colors_from_wire(new_host);
    assert(new_host.primary_color == k_mode_black && new_host.secondary_color == k_zombie);
    s_player_appearance rejoin = new_host;
    player_colors_to_wire(rejoin, true);
    assert(!memcmp(&legacy_host, &rejoin, sizeof(rejoin)));
    player_colors_from_wire(rejoin);
    assert(rejoin.model_permutations[0][2] == 7 && rejoin.secondary_color == k_zombie);

    rejoin.primary_color = k_player_black;
    rejoin.secondary_color = 2;
    player_colors_to_wire(rejoin, true);
    player_colors_from_wire(rejoin);
    assert(rejoin.primary_color == k_player_black && rejoin.secondary_color == 2);
}

int main()
{
    check_relay();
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
