// CPU-only example. The independent samples contain no game assets or network data.
#include <cassert>
#include "main/port_world_diagnostics.h"

struct object_sample {
    int definition_index;
    struct point { float x, y, z; } position;
    struct vector { float i, j, k; } linear_velocity, forward;
    float body_vitality, shield_vitality;
};

int main()
{
    const object_sample a{3, {0, 4, 2}, {1, 0, 0}, {1, 0, 0}, 1, .5f};
    const object_sample b{2, {3, -1, 0}, {0, 1, 0}, {0, 1, 0}, .8f, 1};
    s_port_diag_world host, client, damaged, moving, displaced, added;
    host.observe(a); host.observe(b);
    client.observe(b); client.observe(a);
    assert(host.count == 2 && host.motion == client.motion && host.vitality == client.vitality);
    auto copy = a;
    copy.shield_vitality -= .25f;
    damaged.observe(copy); damaged.observe(b);
    assert(host.motion == damaged.motion && host.vitality != damaged.vitality);
    copy = a;
    copy.linear_velocity.k = -.5f;
    moving.observe(copy); moving.observe(b);
    assert(host.motion != moving.motion && host.vitality == moving.vitality);
    copy = b;
    copy.position.x += .005f;
    displaced.observe(a); displaced.observe(copy);
    assert(host.motion != displaced.motion && host.vitality != displaced.vitality);
    added.observe(a); added.observe(a); added.observe(b);
    assert(added.count == 3 && host.motion != added.motion);
    return 0;
}
