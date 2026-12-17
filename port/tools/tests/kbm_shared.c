// Exercise layout and prompt paths without opening a game window.
#include <stdio.h>
#include "../../sdk/input/kbm_context.h"
#include "../../sdk/runtime/port_config.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); return 1; } } while (0)

void port_config_kbm_bindings(port_kbm_bindings *out)
{
    port_kbm_preset_bindings(PORT_KBM_PRESET_MODERN, out);
}

static int maps_to(const port_kbm_mapping *map, int action)
{
    return map->bindings == (1u << action) && map->actions == port_kbm_action_halo(action) &&
           map->hold == map->actions;
}

int main(void)
{
    port_kbm_mapping layout[PORT_KBM_CODE_COUNT];
    port_kbm_bindings b;
    port_kbm_assign_result edit;
    const int right = PORT_KBM_MOUSE(k_port_mouse_right);
    port_config_kbm_bindings(&b);
    CHECK(port_kbm_compatible(PORT_KBM_ZOOM, PORT_KBM_VEHICLE_BOOST));
    CHECK(port_kbm_compatible(PORT_KBM_VEHICLE_BOOST, PORT_KBM_ZOOM));
    CHECK(!port_kbm_compatible(PORT_KBM_FIRE, PORT_KBM_ZOOM));
    CHECK(!port_kbm_compatible(PORT_KBM_ZOOM, PORT_KBM_ZOOM));

    // The default controls stay independent. Opt in by assigning the second Boost slot.
    port_kbm_build_layout(k_kbm_vehicle, PORT_KBM_CONTEXT_SEAT, &b, layout);
    CHECK(maps_to(&layout[right], PORT_KBM_ZOOM));
    CHECK(maps_to(&layout[k_port_key_lshift], PORT_KBM_VEHICLE_BOOST));
    CHECK(port_kbm_assign(&b, PORT_KBM_VEHICLE_BOOST, 1, right, &edit));
    CHECK(edit.changed && edit.other == -1 && b.codes[PORT_KBM_ZOOM][0] == right);
    port_kbm_build_layout(k_kbm_gameplay, PORT_KBM_CONTEXT_FOOT, &b, layout);
    CHECK(maps_to(&layout[right], PORT_KBM_ZOOM));
    port_kbm_build_layout(k_kbm_gameplay, PORT_KBM_CONTEXT_DUAL, &b, layout);
    CHECK(maps_to(&layout[right], PORT_KBM_FIRE_LEFT));
    port_kbm_build_layout(k_kbm_vehicle, PORT_KBM_CONTEXT_SEAT, &b, layout);
    CHECK(maps_to(&layout[right], PORT_KBM_VEHICLE_BOOST));
    CHECK(port_kbm_context_action_key(PORT_KBM_ZOOM, &b, layout) == PORT_KBM_NONE);
    port_kbm_build_layout(k_kbm_vehicle, PORT_KBM_CONTEXT_SEAT_ARMED, &b, layout);
    CHECK(maps_to(&layout[right], PORT_KBM_ZOOM));
    CHECK(maps_to(&layout[k_port_key_lshift], PORT_KBM_VEHICLE_BOOST));
    CHECK(port_kbm_context_action_key(PORT_KBM_ZOOM, &b, layout) == right);

    // Assign in the other order. Only the shared direction belongs to Boost when driving.
    b = (port_kbm_bindings){0};
    CHECK(port_kbm_assign(&b, PORT_KBM_VEHICLE_BOOST, 0, PORT_KBM_WHEEL_UP, &edit));
    CHECK(port_kbm_assign(&b, PORT_KBM_ZOOM, 1, PORT_KBM_WHEEL, &edit) && edit.other == -1);
    port_kbm_build_layout(k_kbm_vehicle, PORT_KBM_CONTEXT_SEAT, &b, layout);
    CHECK(maps_to(&layout[PORT_KBM_WHEEL_UP], PORT_KBM_VEHICLE_BOOST));
    CHECK(maps_to(&layout[PORT_KBM_WHEEL_DOWN], PORT_KBM_ZOOM));
    port_kbm_build_layout(k_kbm_vehicle, PORT_KBM_CONTEXT_SEAT_ARMED, &b, layout);
    CHECK(maps_to(&layout[PORT_KBM_WHEEL_UP], PORT_KBM_ZOOM));
    CHECK(maps_to(&layout[PORT_KBM_WHEEL_DOWN], PORT_KBM_ZOOM));
    CHECK(port_kbm_assign(&b, PORT_KBM_FIRE, 0, PORT_KBM_WHEEL_UP, &edit));
    CHECK(!b.codes[PORT_KBM_ZOOM][1] && !b.codes[PORT_KBM_VEHICLE_BOOST][0]);
    return 0;
}
