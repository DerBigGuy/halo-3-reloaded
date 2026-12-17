// Windows x64, no game or map required. See beta-regression.yml for the compile command.
// Exercise the real contact selection and eligibility code with two simple, translated
// player nodes. Only the per-node geometry queries and presentation setting are fixtures.
#include "physics/projectile_contact.h"
#include "math/real_math_normalize_inline.h"
#include "camera/camera_motion_setting.h"
#include <assert.h>
#include <stdio.h>

static int current;
extern "C" int __cdecl port_config_current_multiplayer_motion(void) { return current; }

struct slab
{
    float depth;
    unsigned short material;
};
static slab parts[] = {{0.12f, 11}, {0.15f, 22}};

void collision_model_bsp_iterator_new(collision_model_bsp_iterator *it, const s_model_definition *,
    const collision_model_definition *, const char *)
{
    it->index = 0;
}
bool collision_model_bsp_iterator_next(collision_model_bsp_iterator *it)
{
    const unsigned long i = it->index & 255;
    if (i == 2)
        return false;
    it->index = ((i + 3) << 24) | (i + 1);
    it->bsp = &parts[i];
    return true;
}

real_point3d *matrix4x3_inverse_transform_point(const real_matrix4x3 *m, const real_point3d *p, real_point3d *out)
{
    out->x = p->x - m->position.x;
    out->y = p->y - m->position.y;
    out->z = p->z - m->position.z;
    return out;
}
long bsp3d_test_point(const bsp3d *bsp, long, const real_point3d *p)
{
    const slab *part = (const slab *)bsp;
    return p->x >= 0 && p->x < part->depth && fabsf(p->y) < 0.1f && fabsf(p->z) < 0.1f ? -1 : 0;
}
bool collision_bsp_test_vector(unsigned long flags, const collision_bsp *bsp, const s_collision_materials_extant_flags *,
    short, const s_breakable_surface_set *, const real_point3d *p, const real_vector3d *v, float limit,
    collision_bsp_test_vector_result *out)
{
    assert(flags == 9);
    const slab *part = (const slab *)bsp;
    if (!v->i)
        return false;
    const float t = ((v->i > 0 ? 0.0f : part->depth) - p->x) / v->i;
    if (t < 0 || t >= limit || fabsf(p->y + t * v->j) >= 0.1f || fabsf(p->z + t * v->k) >= 0.1f)
        return false;
    out->material = part->material;
    out->fraction = t;
    return true;
}

static void contacts()
{
    real_matrix4x3 poses[3] = {};
    collision_model_instance player = {};
    player.node_matrices = poses;
    real_point3d tip = {};
    real_vector3d step = {};
    step.i = 6.0f;
    collision_model_test_vector_result hit = {};
    auto check = [&]() { return hit_registration::embedded_contact(&player, 9, &tip, &step, &hit); };

    // A BR step ends 0.04 short. The target moves 0.075 toward the shooter.
    poses[1].position.x = 0.04f;
    poses[2].position.x = 0.55f;
    assert(!check());
    poses[1].position.x -= 0.075f;
    assert(check() && hit.node_index == 1 && hit.region_index == 3);
    assert(hit.bsp_result.fraction == 0 && hit.bsp_result.material == 11);
    // A solid endpoint counts, even with the BSP's strict t < limit. A surface
    // just outside the tip never counts, even if the internal probe crosses it.
    poses[1].position.x = 0;
    assert(check());
    poses[1].position.x = 0.000001f;
    assert(!check());

    // Only the second node contains the tip. The first is now wholly behind it.
    poses[1].position.x = -0.16f;
    assert(!check());
    poses[2].position.x = -0.02f;
    assert(check() && hit.node_index == 2 && hit.bsp_result.material == 22);
    // Overlapping pieces report the first entry, regardless of iteration order.
    poses[1].position.x = -0.05f;
    assert(check() && hit.node_index == 1);
    poses[2].position.x = -0.10f;
    assert(check() && hit.node_index == 2);
    step.i = -40.0f;
    assert(check() && hit.node_index == 1);
    step.i = 0;
    assert(!check());
    step.i = 40.0f;
    tip.y = 0.101f;
    assert(!check());
    tip.y = 0;
    tip.z = -0.101f;
    assert(!check());
    tip.z = 0;
    parts[0].depth = 0.5f;
    poses[1].position.x = -0.3f;
    poses[2].position.x = 0.2f;
    assert(!check()); // no proven entry within the bounded segment
}

int main()
{
    using namespace hit_registration;
    for (int report = 0; report < 256; ++report)
    {
        const bool burst_error = report == 11 || report == 12;
        assert(barrel_already_updated(2, _game_simulation_distributed_server, true, 2, report) == burst_error);
        assert(!barrel_already_updated(2, _game_simulation_distributed_client, true, 2, report));
        assert(!barrel_already_updated(2, _game_simulation_local, true, 2, report));
        assert(!barrel_already_updated(1, _game_simulation_distributed_server, true, 2, report));
        assert(!barrel_already_updated(2, _game_simulation_distributed_server, false, 2, report));
        assert(!barrel_already_updated(2, _game_simulation_distributed_server, true, 1, report));
        assert(can_check_entry(report, 6, false, true, 0, 0) == (burst_error || report == 14 || report == 15));
    }
    assert(!can_check_entry(11, 0, false, true, 0, 0));
    assert(!can_check_entry(11, 6, true, true, 0, 0));
    assert(!can_check_entry(14, 40, false, false, 0, 0));
    assert(!can_check_entry(14, 40, false, true, 0.1f, 0));
    assert(!can_check_entry(14, 40, false, true, 0, 1));
    assert(continuous_target(4, 4, 1, 0));
    assert(!continuous_target(4, 5, 1, 0));
    assert(!continuous_target(4, 4, 0, 0));
    assert(!continuous_target(4, 4, 1, 1UL << 9));
    assert(!camera_show_current_multiplayer_tick(2, 0));
    current = 1;
    assert(camera_show_current_multiplayer_tick(2, 0));
    assert(!camera_show_current_multiplayer_tick(1, 0));
    assert(!camera_show_current_multiplayer_tick(2, 1));
    contacts();
    puts("Hit registration checks passed");
}
