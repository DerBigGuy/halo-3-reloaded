// Analytic solids shared by the isolated discovery tests and the production route fixture.
#pragma once
struct real_vector3d {
    float i, j, k;
};

struct s_bot_physics {
    bool read;
    float gravity, gravity_scale, jump_velocity, jump_height, stand_height, crouch_height, radius, run_speed;
    float trait_speed, trait_gravity;
    float hop;
    float gap;
    float safe_fall;
    float soft_fall;
    float walk_k;
    float slope_tan;
};

static s_bot_physics g_phys;

struct s_box {
    float x0, y0, z0;
    float x1, y1, z1;
};

static std::vector<s_box> g_solids;
static std::vector<s_box> g_oob_boxes;
static bool ray_box(const real_point3d &from, const real_vector3d &delta, const s_box &b,
    float *out_t, float *out_level)
{
    const float o[3] = { from.x, from.y, from.z };
    const float d[3] = { delta.i, delta.j, delta.k };
    const float lo[3] = { b.x0, b.y0, b.z0 };
    const float hi[3] = { b.x1, b.y1, b.z1 };
    float tmin = 0.0f, tmax = 1.0f;
    int hit_axis = 2;
    for (int a = 0; a < 3; a++) {
        if (fabsf(d[a]) < 1e-7f) {
            if (o[a] < lo[a] || o[a] > hi[a])
                return false;
        } else {
            float inv = 1.0f / d[a];
            float t1 = (lo[a] - o[a]) * inv;
            float t2 = (hi[a] - o[a]) * inv;
            if (t1 > t2) {
                float tmp = t1; t1 = t2; t2 = tmp;
            }
            if (t1 > tmin) {
                tmin = t1;
                hit_axis = a;
            }
            if (t2 < tmax)
                tmax = t2;
            if (tmin > tmax)
                return false;
        }
    }
    *out_t = tmin;
    *out_level = (hit_axis == 2) ? 1.0f : 0.0f;
    return true;
}

static bool scene_ray(const real_point3d &from, const real_vector3d &delta, float *out_t, float *out_level = 0)
{
    bool hit = false;
    float best_t = 1e9f;
    float best_lvl = 1.0f;
    for (const s_box &b : g_solids) {
        float t = 1.0f, lvl = 1.0f;
        if (ray_box(from, delta, b, &t, &lvl) && t < best_t) {
            hit = true;
            best_t = t;
            best_lvl = lvl;
        }
    }
    if (hit) {
        if (out_t) *out_t = best_t;
        if (out_level) *out_level = best_lvl;
    }
    return hit;
}

static bool scene_body(const real_point3d &p, float radius)
{
    const float r2 = radius * radius;
    for (const s_box &b : g_solids) {
        float dx = (p.x < b.x0) ? (b.x0 - p.x) : ((p.x > b.x1) ? (p.x - b.x1) : 0.0f);
        float dy = (p.y < b.y0) ? (b.y0 - p.y) : ((p.y > b.y1) ? (p.y - b.y1) : 0.0f);
        float dz = (p.z < b.z0) ? (b.z0 - p.z) : ((p.z > b.z1) ? (p.z - b.z1) : 0.0f);
        if (dx * dx + dy * dy + dz * dz < r2)
            return true;
    }
    return false;
}

static bool bot_out_of_bounds(const real_point3d &feet, bool vehicle = false)
{
    (void)vehicle;
    real_point3d w = { feet.x, feet.y, feet.z + 0.4f };
    for (const s_box &b : g_oob_boxes) {
        if (w.x >= b.x0 && w.x <= b.x1 && w.y >= b.y0 && w.y <= b.y1 && w.z >= b.z0 && w.z <= b.z1)
            return true;
    }
    return false;
}

static bool bot_line_out_of_bounds(const real_point3d &a, const real_point3d &b, bool vehicle = false)
{
    float dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
    float len = sqrtf(dx * dx + dy * dy + dz * dz);
    int steps = (int)(len / 0.25f) + 1;
    if (steps > 64)
        steps = 64;
    for (int i = 0; i <= steps; i++) {
        float f = (float)i / (float)steps;
        real_point3d p = { a.x + dx * f, a.y + dy * f, a.z + dz * f };
        if (bot_out_of_bounds(p, vehicle))
            return true;
    }
    return false;
}

static void reset_scene(float cell = 0.5f)
{
    g_solids.clear();
    g_oob_boxes.clear();
    memset(&g_nav, 0, sizeof(g_nav));
    memset(&g_surf, 0, sizeof(g_surf));
    memset(&g_phys, 0, sizeof(g_phys));

    // Synthetic short jump physics for tight clearance tests.
    g_phys.read = true;
    g_phys.gravity = 5.08f;
    g_phys.gravity_scale = 1.0f;
    g_phys.jump_velocity = 2.67f;
    g_phys.jump_height = (g_phys.jump_velocity * g_phys.jump_velocity) / (2.0f * g_phys.gravity); // ~0.702 wu
    g_phys.stand_height = 0.70f;
    g_phys.crouch_height = 0.50f;
    g_phys.radius = 0.20f;
    g_phys.run_speed = 2.25f;
    g_phys.trait_speed = 1.0f;
    g_phys.trait_gravity = 1.0f;
    g_phys.hop = 0.80f;
    g_phys.gap = 2.01f;
    g_phys.safe_fall = 4.5f;
    g_phys.soft_fall = 2.0f;
    g_phys.walk_k = 0.72f;
    g_phys.slope_tan = sqrtf(1.0f - g_phys.walk_k * g_phys.walk_k) / g_phys.walk_k;

    g_surf.h.x0 = -10.0f;
    g_surf.h.y0 = -10.0f;
    g_surf.h.cell = cell;
    g_surf.h.w = 80;
    g_surf.h.h = 80;
}

static void add_solid(float x0, float y0, float z0, float x1, float y1, float z1)
{
    s_box b = { x0, y0, z0, x1, y1, z1 };
    g_solids.push_back(b);
}

static void add_oob(float x0, float y0, float z0, float x1, float y1, float z1)
{
    s_box b = { x0, y0, z0, x1, y1, z1 };
    g_oob_boxes.push_back(b);
}

static int add_node(float x, float y, float z, unsigned char kind = 4)
{
    int id = g_nav.count++;
    memset(&g_nav.nodes[id], 0, sizeof(g_nav.nodes[id]));
    g_nav.nodes[id].pos = { x, y, z };
    g_nav.nodes[id].kind = kind;
    return id;
}

static int add_rect_world(float wx0, float wy0, float wx1, float wy1, float zlo, float zhi, int owner)
{
    const float cell = g_surf.h.cell;
    int r = (int)g_surf.h.rect_count++;
    s_surf_rect &R = g_surf.rects[r];
    memset(&R, 0, sizeof(R));
    R.x0 = (short)floorf((wx0 - g_surf.h.x0) / cell + 0.01f);
    R.y0 = (short)floorf((wy0 - g_surf.h.y0) / cell + 0.01f);
    R.x1 = (short)floorf((wx1 - g_surf.h.x0) / cell - 0.01f);
    R.y1 = (short)floorf((wy1 - g_surf.h.y0) / cell - 0.01f);
    R.zlo = zlo;
    R.zhi = zhi;
    R.owner = (short)owner;
    return r;
}

// Build Blackout-like center opening scene:
// - Deck A at x in [-3.0, 0.0], y in [-2.0, 2.0], z = 2.0 (owner 0)
// - Angled opposing doorway/room B at x in [1.55, 4.55], y in [-0.2, 2.4], z = 2.0 (owner 1),
//   with side walls framing an open doorway at y in [0.1, 1.5] and a doorway lintel at z = 3.25..4.0
// - Shallow lower floor C under the opening at z = 0.7 (shallower than soft_fall = 2.0!) (owner 2)
// - Thin isolated post D at x in [0.02, 0.24], y in [-1.4, -1.18], z = 2.45 (owner 3)
static void build_blackout_opening(bool add_low_beam)
{
    reset_scene(0.5f);
    // Deck A floor slab
    add_solid(-3.0f, -2.0f, 1.5f, 0.0f, 2.0f, 2.0f);
    // Room B floor slab
    add_solid(1.55f, -0.5f, 1.5f, 4.55f, 2.5f, 2.0f);
    // Doorframe side walls on room B leaving opening y in [0.1, 1.5]
    add_solid(1.55f, -0.5f, 2.0f, 1.85f, 0.1f, 4.0f);
    add_solid(1.55f, 1.5f, 2.0f, 1.85f, 2.5f, 4.0f);
    // Doorway lintel above y in [0.1, 1.5]
    add_solid(1.55f, 0.1f, 3.25f, 1.85f, 1.5f, 4.0f);
    // Shallow lower floor C directly beneath the opening
    add_solid(-0.5f, -2.0f, 0.2f, 2.5f, 2.5f, 0.7f);
    // Narrow 0.22 x 0.22 post centered on cell (0.25, -1.25) beside the opening on Deck A's edge
    add_solid(0.14f, -1.36f, 2.0f, 0.36f, -1.14f, 2.45f);
    if (add_low_beam) {
        // Solid beam blocking jump apex across the entire opening
        add_solid(0.65f, -2.0f, 2.85f, 0.95f, 2.5f, 3.35f);
    }

    int n_deck = add_node(-1.5f, 0.0f, 2.0f);
    int n_door = add_node(3.0f, 0.8f, 2.0f);
    int n_low  = add_node(0.8f, 0.0f, 0.7f);
    int n_post = add_node(0.25f, -1.25f, 2.45f);

    add_rect_world(-3.0f, -2.0f, 0.0f, 2.0f, 2.0f, 2.0f, n_deck);
    add_rect_world(1.5f, 0.0f, 4.5f, 2.0f, 2.0f, 2.0f, n_door);
    add_rect_world(-0.5f, -2.0f, 2.5f, 2.5f, 0.7f, 0.7f, n_low);
    add_rect_world(0.0f, -1.5f, 0.5f, -1.0f, 2.45f, 2.45f, n_post);
    surf_index();
}
