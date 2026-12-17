// ---- The survey: the bots' map worked out from the level itself ----
//
// Multiplayer maps carry no navigation data (the campaign AI's sectors and hints were never built for them: every
// stock map reports none), so the bots' map is worked out here, from the level the way a player's body meets it,
// and from the player's own physics as the game defines them:
//
//  1. The physics (bot_physics_read): the jump speed, gravity, standing and crouching height, body radius and run
//     speed of the biped players actually use, and the steepest ground it can walk. From those: how high a jump
//     gets (and how much higher by crouching in the air), how wide a gap a running jump clears, how far a drop is
//     survived. Nothing here is a number picked by hand for a map.
//  2. The ground (sv_scan_col): the level is sampled on a fine grid. Down each column every floor is found, at every
//     storey, with room above it to stand.
//  3. The moves (sv_work_moves): from each floor to the floors of the columns around it: a walk, a hop over something
//     low, a jump up onto a ledge, a drop, or a running jump across a gap, each tested against the level (room at
//     knee and waist, over the top of a ledge, along the arc of a jump). One-way moves stay one-way.
//  4. The reach: starting from where players spawn and where weapons lie, only what a player can actually get to is
//     kept (roofs, the outsides of walls and the scenery round the map are left out by themselves).
//  5. The bots' map (sv_make_map): waypoints are put where there is the most room, a little apart, and linked to the
//     waypoints next to them when the way between is nearly straight. A link that takes a jump or a drop says so,
//     with where to take off and where it comes down (g_nav_special), so a bot jumps there on purpose instead of
//     finding the ledge in its face.
//
// It is the same on every machine (the same level and the same physics give the same map), it is written to the
// map memory (bot_maps/) like before, and it can ship with the game so nothing is worked out in play at all.
// It is spread over a few ticks at a time; how long it took is in the log ("botsim SV").

#define SV_MAX_COLS (640 * 640)
#define SV_MAX_LAYERS 300000
#define SV_MAX_MOVES 2400000
#define SV_MAX_PER_COL 8
#define SV_MAX_SEEDS 320

enum { _sv_walk = 0, _sv_hop = 1, _sv_climb = 2, _sv_drop = 3, _sv_gap = 4, k_sv_kinds = 5 };

struct s_bot_physics {
    bool read;            // from the game's own data (otherwise the fallbacks)
    float gravity, gravity_scale, jump_velocity, jump_height, stand_height, crouch_height, radius, run_speed;
    float trait_speed, trait_gravity;
    float hop;            // the highest ledge a jump gets onto, crouching in the air
    float gap;            // the widest gap a running jump clears, level to level
    float safe_fall;      // the furthest drop that does not kill
    float soft_fall;      // the furthest drop landed without a hard landing
    float walk_k;         // the steepest ground that can be walked up, as the up part of its normal
    float slope_tan;      // ... as rise over run
};
static s_bot_physics g_phys;

struct s_sv_layer {
    float z;
    int col;
    int move_first;
    unsigned char move_count;
    unsigned char state;   // 0 found, 1 reached (queued), 2 its moves worked out
    unsigned char clear;   // steps to the nearest edge or wall
    unsigned char pad;
};

struct s_sv_seed {
    real_point3d pos;
    unsigned char kind;
    int layer;
};

struct s_survey {
    int phase;             // 0 nothing, 1 waiting for a player to read the physics from, 2 spreading, 3 making the map, 4 done, 5 failed
    long start_tick, ticks, wait_ticks;
    float cell, x0, y0, ztop, zbot;
    int w, h;
    int layer_count, move_count, cols_scanned;
    int queue_head, queue_tail;
    long rays_before, rays;
    double ms;
    int seed_count;
    s_sv_seed seeds[SV_MAX_SEEDS];
    bool overflow;
    int moves_by_kind[k_sv_kinds];
    long ray_budget;        // collision rays a tick, set from what they cost on this machine (about 5 ms a tick)
    double window_ms;       // when the current measuring window began, and the rays at that point
    long window_rays, window_ticks;
    float us_per_ray;
    // making the map
    int make_step, make_cursor;
    float spacing;
    int wp_count;
    int links, specials_by_kind[k_sv_kinds];
};
static s_survey g_sv;
static int g_sv_col_first[SV_MAX_COLS];      // -2 not looked at, -1 no floor, else the first of its floors
static unsigned char g_sv_col_count[SV_MAX_COLS];
static s_sv_layer g_sv_layers[SV_MAX_LAYERS];
static unsigned int g_sv_moves[SV_MAX_MOVES]; // target floor | kind << 28
static int g_sv_queue[SV_MAX_LAYERS];
static int g_sv_owner[SV_MAX_LAYERS];         // the waypoint whose ground a floor is (making the map)
static int g_sv_wp_layer[BOT_MAX_WAYPOINTS];
static float g_sv_dist[SV_MAX_LAYERS];
static int g_sv_parent[SV_MAX_LAYERS];
static unsigned char g_sv_parent_kind[SV_MAX_LAYERS];

static const int k_sv_dx[8] = { 1, 0, -1, 0, 1, -1, -1, 1 };
static const int k_sv_dy[8] = { 0, 1, 0, -1, 1, 1, -1, -1 };

static double sv_now_ms(void)
{
    return (double)GetTickCount();
}

// The physics of the biped players use, from the game's data. False while there is no player to read it from.
static bool bot_physics_read(void)
{
    const biped_definition *def = 0;
    // The map is shared and may be cached across game types. Use the
    // biped definition for shape and launch velocity, never the current
    // speed or gravity of the first player (carrier, Infected, etc.).
    s_data_array *players = tls_player_data();
    if (players && players->data) {
        c_data_iterator<player_datum> it;
        it.begin(players);
        while (it.next() && !def) {
            player_datum *pl = it.get_datum();
            if (!pl || pl->unit_index == NONE)
                continue;
            object_datum *obj = (object_datum *)object_try_and_get_unsafe_and_verify_type(pl->unit_index, _object_mask_biped);
            if (!obj || obj->definition_index == NONE)
                continue;
            def = (const biped_definition *)tag_get(0, obj->definition_index);
        }
    }
    if (!def)
        return false;
    s_bot_physics &p = g_phys;
    memset(&p, 0, sizeof(p));
    const s_physics_constants *pc = global_physics_constants_get();
    p.trait_speed = p.trait_gravity = 1.0f;
    p.gravity = pc ? pc->gravity : 0.0f;
    p.gravity_scale = def->physics.ground.gravity_scale;
    p.jump_velocity = def->jump_velocity;
    p.stand_height = def->physics.height_standing;
    p.crouch_height = def->physics.height_crouching;
    p.radius = def->physics.radius;
    const s_player_information_definition *info = (global_game_globals && global_game_globals->player_information.address)
        ? (const s_player_information_definition *)global_game_globals->player_information.address : 0;
    p.run_speed = info ? info->run_forward : 2.25f;
    float g = p.gravity * ((p.gravity_scale > 0.05f && p.gravity_scale < 5.0f) ? p.gravity_scale : 1.0f);
    bool sane = (g > 0.25f && g < 60.0f && p.jump_velocity > 0.5f && p.jump_velocity < 20.0f);
    p.jump_height = sane ? p.jump_velocity * p.jump_velocity / (2.0f * g) : 0.0f;
    if (p.jump_height < 0.25f || p.jump_height > 5.0f)
        sane = false;
    if (p.stand_height < 0.3f || p.stand_height > 3.0f)
        p.stand_height = 0.7f;
    if (p.crouch_height < 0.2f || p.crouch_height > p.stand_height)
        p.crouch_height = p.stand_height * 0.7f;
    if (p.radius < 0.05f || p.radius > 1.0f)
        p.radius = 0.2f;
    if (p.run_speed < 0.5f || p.run_speed > 12.0f)
        p.run_speed = 2.25f;
    p.read = sane;
    if (!sane)
        p.jump_height = 0.7f;
    float tuck = p.stand_height - p.crouch_height;
    p.hop = sane ? clampf(p.jump_height + tuck * 0.8f - 0.08f, 0.5f, 3.6f) : 0.86f;
    if (p.hop < 0.8f)
        p.hop = 0.8f;
    p.gap = sane ? clampf(p.run_speed * (2.0f * p.jump_velocity / g) * 0.85f, 1.0f, 9.0f) : 2.0f;
    // Drops: survived below the speed that kills on landing; landed easily below a hard landing.
    float v_death = def->death_hard_landing_velocity, v_hard = def->minimum_hard_landing_velocity;
    p.safe_fall = (sane && v_death > 1.0f && v_death < 60.0f) ? clampf(0.8f * v_death * v_death / (2.0f * g), 2.0f, 12.0f) : 4.0f;
    p.soft_fall = (sane && v_hard > 0.5f && v_hard < 60.0f) ? clampf(v_hard * v_hard / (2.0f * g), 0.8f, p.safe_fall) : 2.0f;
    // The steepest walkable ground (the tag holds an angle; radians, or degrees in older data).
    float slope = def->physics.ground.maximum_slope_angle;
    if (slope > 3.2f && slope < 90.0f)
        slope *= k_pi / 180.0f;
    p.walk_k = (slope > 0.1f && slope < 1.5f) ? cosf(slope) : k_bot_steep;
    if (p.walk_k < 0.5f)
        p.walk_k = 0.5f;
    p.slope_tan = sqrtf(1.0f - p.walk_k * p.walk_k) / p.walk_k;
    if (bot_tele_on() || bot_log_enabled()) {
        char line[320];
        csnzprintf(line, sizeof(line), "botsim PH read=%d gravity=%d gscale=%d jumpv=%d jumph=%d stand=%d crouch=%d radius=%d run=%d "
            "hop=%d gap=%d safefall=%d softfall=%d walkk=%d vdeath=%d vhard=%d slope=%d\n", p.read ? 1 : 0,
            (int)(p.gravity * 100.0f), (int)(p.gravity_scale * 100.0f), (int)(p.jump_velocity * 100.0f),
            (int)(p.jump_height * 100.0f), (int)(p.stand_height * 100.0f), (int)(p.crouch_height * 100.0f),
            (int)(p.radius * 100.0f), (int)(p.run_speed * 100.0f), (int)(p.hop * 100.0f), (int)(p.gap * 100.0f),
            (int)(p.safe_fall * 100.0f), (int)(p.soft_fall * 100.0f), (int)(p.walk_k * 100.0f), (int)(v_death * 100.0f),
            (int)(v_hard * 100.0f), (int)(slope * 5730.0f));
        if (bot_tele_on())
            bot_tele_out(line);
        else
            bot_log(line);
    }
    return true;
}

// Per-player live physics helper reading active `player_datum::traits` (for Infection zombies, Juggernaut,
// Grifball carriers, low-grav / high-speed custom gametypes).
static float bot_player_effective_hop(const player_datum *pl)
{
    float base_hop = (g_phys.hop > 0.4f) ? g_phys.hop : 0.86f;
    if (!pl)
        return base_hop;
    float tg = pl->traits.get_movement_traits()->get_gravity();
    if (tg < 0.25f || tg > 3.0f)
        return base_hop;
    // Scale the shared biped measurement for this player, including role changes.
    const float scale = (g_phys.gravity_scale > 0.05f && g_phys.gravity_scale < 5.0f) ? g_phys.gravity_scale : 1.f;
    const float base_g = g_phys.gravity * scale;
    if (g_phys.read && base_g > 0.25f && g_phys.jump_velocity > 0.5f) {
        float g_now = base_g * tg / g_phys.trait_gravity;
        float jh = g_phys.jump_velocity * g_phys.jump_velocity / (2.0f * g_now);
        float tuck = g_phys.stand_height - g_phys.crouch_height;
        return clampf(jh + tuck * 0.8f - 0.08f, 0.5f, 3.6f);
    }
    return clampf(base_hop / tg, 0.5f, 3.6f);
}

// How far a running jump carries before coming down `rise` higher (negative: lower) than it left.
static float sv_jump_reach(float rise)
{
    float g = g_phys.gravity * ((g_phys.gravity_scale > 0.05f && g_phys.gravity_scale < 5.0f) ? g_phys.gravity_scale : 1.0f);
    float v = g_phys.jump_velocity;
    if (!g_phys.read || g <= 0.0f || v <= 0.0f)
        return (rise <= 0.0f) ? g_phys.gap + 0.4f * clampf(-rise, 0.0f, 3.0f) : g_phys.gap * 0.6f;
    float disc = v * v - 2.0f * g * rise;
    if (disc < 0.0f)
        return 0.0f;
    float t = (v + sqrtf(disc)) / g;
    return g_phys.run_speed * t * 0.85f;
}

static inline float sv_col_x(int col) { return g_sv.x0 + ((float)(col % g_sv.w) + 0.5f) * g_sv.cell; }
static inline float sv_col_y(int col) { return g_sv.y0 + ((float)(col / g_sv.w) + 0.5f) * g_sv.cell; }

static inline real_point3d sv_layer_pos(int l)
{
    real_point3d p = { sv_col_x(g_sv_layers[l].col), sv_col_y(g_sv_layers[l].col), g_sv_layers[l].z };
    return p;
}

// Headroom is asked with rays that see surfaces from both sides: a floor is made as one sheet facing up, so a ray
// from under it went straight through, and the space under a floor (Cold Storage) looked like room to stand in.
// (Floors and the way between them are still found with the ordinary rays: seeing the back of every surface there
// shut off open ground on Snowbound.)
static const s_collision_test_flags k_sv_ray_flags = { 0x1809u, 0x2981u };
static bool sv_ray(const real_point3d &from, const real_vector3d &delta, float *out_t, float *out_level = 0)
{
    g_static_rays++;
    collision_result hit;
    memset(&hit, 0, sizeof(hit));
    if (!collision_test_vector(k_sv_ray_flags, false, &from, &delta, NONE, NONE, NONE, &hit))
        return false;
    if (out_t)
        *out_t = hit.t;
    if (out_level)
        *out_level = bot_hit_levelness(hit);
    return true;
}

// Every floor down one column of the grid that a player has room to stand on, highest first. Returns the column.
static int sv_scan_col(int cx, int cy)
{
    int ci = cy * g_sv.w + cx;
    if (g_sv_col_first[ci] != -2)
        return ci;
    g_sv.cols_scanned++;
    g_sv_col_first[ci] = g_sv.layer_count;
    g_sv_col_count[ci] = 0;
    float x = g_sv.x0 + ((float)cx + 0.5f) * g_sv.cell, y = g_sv.y0 + ((float)cy + 0.5f) * g_sv.cell;
    float z = g_sv.ztop;
    int rock = 0;
    float r_foot = clampf(g_phys.radius * 0.65f, 0.10f, 0.14f);
    if (r_foot > g_sv.cell * 0.42f)
        r_foot = g_sv.cell * 0.42f;
    const float max_foot_dz = r_foot * g_phys.slope_tan + 0.10f;
    const float r_body = clampf(g_phys.radius * 0.55f, 0.09f, 0.13f);
    static const float k_foot_dx[4] = { 1.0f, -1.0f, 0.0f, 0.0f };
    static const float k_foot_dy[4] = { 0.0f, 0.0f, 1.0f, -1.0f };
    for (int guard = 0; guard < 18 && z > g_sv.zbot && g_sv_col_count[ci] < SV_MAX_PER_COL; guard++) {
        real_point3d from = { x, y, z };
        real_vector3d down = { 0.0f, 0.0f, g_sv.zbot - z };
        float t = 1.0f, level = 1.0f;
        if (!sv_ray(from, down, &t, &level))
            break;
        float zh = z + down.k * t;
        // Started inside solid ground (the rock between Sandbox's desert and the crypt under it): on down through it
        // a little at a time, not counted against the surfaces the column may have, to whatever is underneath.
        if (z - zh < 0.02f) {
            if (++rock > 100)
                break;
            z -= 0.6f;
            guard--;
            continue;
        }
        bool dup_floor = (g_sv_col_count[ci] > 0 &&
            (g_sv_layers[g_sv.layer_count - 1].z - zh) < 0.16f);
        if (!dup_floor && level >= g_phys.walk_k) {
            real_point3d feet = { x, y, zh + 0.05f };
            real_vector3d up = { 0.0f, 0.0f, g_phys.stand_height };
            real_point3d at = { x, y, zh };
            if (!sv_ray(feet, up, 0) && !bot_out_of_bounds(at)) {
                // Multi-point footprint check: rejects single-ray posts/needles while retaining ramps and narrow
                // bridges (>= 2 consistent walkable offsets around the cell center), and smooths tiny 1-ray spikes
                // using unbiased opposite pairs.
                int support = 0;
                bool ok_off[4] = { false, false, false, false };
                float z_off[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                float sx = 0.0f, sy = 0.0f;
                const float probe_top = zh + max_foot_dz + 0.08f;
                const float probe_span = 2.0f * max_foot_dz + 0.22f;
                for (int o = 0; o < 4; o++) {
                    real_point3d pf = { x + k_foot_dx[o] * r_foot, y + k_foot_dy[o] * r_foot, probe_top };
                    real_vector3d pd = { 0.0f, 0.0f, -probe_span };
                    float pt = 1.0f, plvl = 0.0f;
                    if (sv_ray(pf, pd, &pt, &plvl) && plvl >= g_phys.walk_k) {
                        float pz = probe_top - probe_span * pt;
                        if (fabsf(pz - zh) <= max_foot_dz) {
                            ok_off[o] = true;
                            z_off[o] = pz;
                            sx += k_foot_dx[o];
                            sy += k_foot_dy[o];
                            support++;
                        }
                    }
                }
                if (support >= 2) {
                    // Opposite-pair spike smoothing: only snap down when BOTH sides of an opposite pair sit cleanly
                    // below a tiny center bump/trim (never pulls convex ramp crests into the floor).
                    float pair_sum = 0.0f;
                    int pair_n = 0;
                    if (ok_off[0] && ok_off[1] && zh - z_off[0] >= 0.04f && zh - z_off[1] >= 0.04f &&
                        fabsf(z_off[0] - z_off[1]) <= 0.10f)
                    {
                        pair_sum += 0.5f * (z_off[0] + z_off[1]);
                        pair_n++;
                    }
                    if (ok_off[2] && ok_off[3] && zh - z_off[2] >= 0.04f && zh - z_off[3] >= 0.04f &&
                        fabsf(z_off[2] - z_off[3]) <= 0.10f)
                    {
                        pair_sum += 0.5f * (z_off[2] + z_off[3]);
                        pair_n++;
                    }
                    float z_use = zh;
                    if (pair_n > 0) {
                        float avg = pair_sum / (float)pair_n;
                        if (zh - avg <= 0.18f)
                            z_use = avg;
                    }
                    // Body clearance at waist: if blocked at the grid center (e.g. close to a doorframe), allow one
                    // nudge toward the supported side so tight doorways and narrow bridges stay passable.
                    real_point3d waist = { x, y, z_use + g_phys.stand_height * 0.58f };
                    bool body_ok = !nav_body_blocked(waist, r_body);
                    if (!body_ok && (sx != 0.0f || sy != 0.0f)) {
                        float slen = sqrtf(sx * sx + sy * sy);
                        real_point3d nudged = { x + (sx / slen) * 0.14f, y + (sy / slen) * 0.14f, waist.z };
                        body_ok = !nav_body_blocked(nudged, r_body);
                    }
                    if (body_ok) {
                        if (g_sv.layer_count >= SV_MAX_LAYERS) {
                            g_sv.overflow = true;
                            break;
                        }
                        s_sv_layer &l = g_sv_layers[g_sv.layer_count++];
                        memset(&l, 0, sizeof(l));
                        l.z = z_use;
                        l.col = ci;
                        g_sv_col_count[ci]++;
                    }
                }
            }
        }
        // On down through the floor for the storeys under it (small enough not to skip a deck under a low curb/rail).
        z = zh - 0.18f;
    }
    if (g_sv_col_count[ci] == 0)
        g_sv_col_first[ci] = -1;
    return ci;
}

static void sv_reach(int l)
{
    if (g_sv_layers[l].state == 0) {
        g_sv_layers[l].state = 1;
        g_sv_queue[g_sv.queue_tail++] = l;
    }
}

static void sv_add_move(int to, int kind)
{
    if (g_sv.move_count >= SV_MAX_MOVES) {
        g_sv.overflow = true;
        return;
    }
    g_sv_moves[g_sv.move_count++] = (unsigned int)to | ((unsigned int)kind << 28);
    g_sv.moves_by_kind[kind]++;
    sv_reach(to);
}

// Is the straight line between two points clear of the level?
static inline bool sv_clear(const real_point3d &a, const real_point3d &b)
{
    real_vector3d d = { b.x - a.x, b.y - a.y, b.z - a.z };
    return !bot_ray_static(a, d, 0);
}

// Every move from one floor to the floors of the eight columns round it, and running jumps across gaps.
static void sv_work_moves(int a)
{
    s_sv_layer &la = g_sv_layers[a];
    la.move_first = g_sv.move_count;
    int before = g_sv.move_count;
    int cx = la.col % g_sv.w, cy = la.col / g_sv.w;
    const float az = la.z;
    const real_point3d ap = sv_layer_pos(a);
    for (int d = 0; d < 8; d++) {
        int nx = cx + k_sv_dx[d], ny = cy + k_sv_dy[d];
        if (nx < 0 || ny < 0 || nx >= g_sv.w || ny >= g_sv.h)
            continue;
        int qi = sv_scan_col(nx, ny);
        float len = g_sv.cell * (d >= 4 ? 1.4142f : 1.0f);
        float walk_rise = len * g_phys.slope_tan + 0.12f;
        int best_up = -1, best_drop = -1;
        float up_dz = 0.0f, drop_dz = 0.0f;
        int first = g_sv_col_first[qi];
        for (int k = 0; first >= 0 && k < g_sv_col_count[qi]; k++) {
            int b = first + k;
            float dz = g_sv_layers[b].z - az;
            if (dz <= g_phys.hop && dz >= -walk_rise) {
                if (best_up < 0 || fabsf(dz) < fabsf(up_dz)) {
                    best_up = b;
                    up_dz = dz;
                }
            } else if (dz < -walk_rise && dz >= -g_phys.safe_fall) {
                if (best_drop < 0 || dz > drop_dz) {
                    best_drop = b;
                    drop_dz = dz;
                }
            }
        }
        const float bx = sv_col_x(qi), by = sv_col_y(qi);
        const float body_r = clampf(g_phys.radius * 0.62f, 0.10f, 0.15f);
        if (best_up >= 0) {
            float bz = g_sv_layers[best_up].z;
            bool ramp_ok = (up_dz <= walk_rise);
            // Discriminate continuous walkable ramps/stairs from sheer vertical steps/curbs/railings (> 0.22 wu)
            // so vertical lips stay _sv_climb instead of merging with decks in surf_build.
            if (ramp_ok && up_dz > 0.22f) {
                float mx = (ap.x + bx) * 0.5f, my = (ap.y + by) * 0.5f;
                real_point3d mfrom = { mx, my, bz + 0.25f };
                real_vector3d mdown = { 0.0f, 0.0f, (az - 0.25f) - (bz + 0.25f) };
                float mt = 1.0f, mlvl = 0.0f;
                float half_walk = len * 0.5f * g_phys.slope_tan + 0.09f;
                if (!sv_ray(mfrom, mdown, &mt, &mlvl) || mlvl < g_phys.walk_k) {
                    ramp_ok = false;
                } else {
                    float mz = mfrom.z + mdown.k * mt;
                    if (mz - az > half_walk || bz - mz > half_walk ||
                        fabsf(mz - .5f*(az+bz)) > .105f)
                        ramp_ok = false;
                }
            }
            if (ramp_ok) {
                // Walked: clear at the knee, at the waist, and for the player's body width at midpoint.
                real_point3d k0 = { ap.x, ap.y, az + 0.35f }, k1 = { bx, by, bz + 0.35f };
                real_point3d w0 = { ap.x, ap.y, az + 0.62f }, w1 = { bx, by, bz + 0.62f };
                real_point3d mid_body = { (ap.x + bx) * 0.5f, (ap.y + by) * 0.5f,
                    (az + bz) * 0.5f + g_phys.stand_height * 0.58f };
                bool waist = sv_clear(w0, w1);
                if (waist && sv_clear(k0, k1) && !nav_body_blocked(mid_body, body_r)) {
                    sv_add_move(best_up, _sv_walk);
                } else if (waist) {
                    // Something low between (a kerb, a railing): jumped over if it is clear a jump higher.
                    real_point3d o0 = { ap.x, ap.y, az + g_phys.hop + 0.1f }, o1 = { bx, by, bz + g_phys.hop + 0.1f };
                    real_point3d mid_hop = { mid_body.x, mid_body.y, (az > bz ? az : bz) + g_phys.hop * 0.75f };
                    if (sv_clear(o0, o1) && !nav_body_blocked(mid_hop, body_r))
                        sv_add_move(best_up, _sv_hop);
                }
            } else {
                // Up onto a ledge: clear over its top edge, room overhead for the jump, and body fits over lip.
                real_point3d o0 = { ap.x, ap.y, bz + 0.45f }, o1 = { bx, by, bz + 0.45f };
                real_point3d head = { ap.x, ap.y, az + 0.05f };
                real_vector3d up = { 0.0f, 0.0f, up_dz + g_phys.stand_height };
                real_point3d lip_body = { (ap.x + bx) * 0.5f, (ap.y + by) * 0.5f, bz + g_phys.stand_height * 0.55f };
                if (sv_clear(o0, o1) && !sv_ray(head, up, 0) && !nav_body_blocked(lip_body, body_r))
                    sv_add_move(best_up, _sv_climb);
            }
        }
        if (best_up < 0 && best_drop >= 0) {
            // Off an edge onto the floor below: clear to step off at body width.
            // (Nor through the edge of the map on the way down: the floors are tested one by one, and an invisible
            // barrier is only felt close behind it, so a fall or a jump could pass it where a step cannot.)
            real_point3d w0 = { ap.x, ap.y, az + 0.5f }, w1 = { bx, by, az + 0.5f };
            real_point3d step_body = { (ap.x + bx) * 0.5f, (ap.y + by) * 0.5f, az + g_phys.stand_height * 0.58f };
            if (sv_clear(w0, w1) && !nav_body_blocked(step_body, body_r) && !bot_line_out_of_bounds(ap, sv_layer_pos(best_drop)))
                sv_add_move(best_drop, _sv_drop);
        }
        // A gap (no floor this side of it near this height, or a drop below): a running jump across it within reach,
        // along a full-body ballistic arc, requiring run-up support behind longer jumps and not breaking on the first
        // intermediate obstruction/floor.
        if (best_up < 0 && (best_drop < 0 || drop_dz < -0.65f)) {
            int kmax = (int)(g_phys.gap * 1.5f / len) + 1;
            if (kmax > 16)
                kmax = 16;
            bool runup_checked = false, has_runup = false;
            float g_eff = g_phys.gravity * ((g_phys.gravity_scale > 0.05f && g_phys.gravity_scale < 5.0f) ? g_phys.gravity_scale : 1.0f);
            float v0 = g_phys.jump_velocity;
            float arc_r = clampf(g_phys.radius * 0.72f, 0.12f, 0.17f);
            int misses = 0;
            for (int k = 2; k <= kmax; k++) {
                int gx = cx + k_sv_dx[d] * k, gy = cy + k_sv_dy[d] * k;
                if (gx < 0 || gy < 0 || gx >= g_sv.w || gy >= g_sv.h)
                    break;
                int gi = sv_scan_col(gx, gy);
                int gfirst = g_sv_col_first[gi];
                int land = -1;
                float land_dz = 0.0f;
                float max_gap_rise = g_phys.hop - 0.10f;
                if (max_gap_rise < g_phys.jump_height * 0.6f)
                    max_gap_rise = g_phys.jump_height * 0.6f;
                float max_gap_drop = g_phys.safe_fall * 0.75f;
                if (max_gap_drop > 3.2f)
                    max_gap_drop = 3.2f;
                for (int j = 0; gfirst >= 0 && j < g_sv_col_count[gi]; j++) {
                    float dz = g_sv_layers[gfirst + j].z - az;
                    if (dz <= max_gap_rise && dz >= -max_gap_drop && (land < 0 || fabsf(dz) < fabsf(land_dz))) {
                        land = gfirst + j;
                        land_dz = dz;
                    }
                }
                if (land < 0)
                    continue;
                float dist = len * (float)k;
                if (dist > g_phys.gap * 0.45f) {
                    if (!runup_checked) {
                        runup_checked = true;
                        int rx = cx - k_sv_dx[d], ry = cy - k_sv_dy[d];
                        if (rx >= 0 && ry >= 0 && rx < g_sv.w && ry < g_sv.h) {
                            int ri = sv_scan_col(rx, ry);
                            int rfirst = g_sv_col_first[ri];
                            for (int rj = 0; rfirst >= 0 && rj < g_sv_col_count[ri]; rj++) {
                                if (fabsf(g_sv_layers[rfirst + rj].z - az) <= walk_rise) {
                                    has_runup = true;
                                    break;
                                }
                            }
                        }
                    }
                    if (!has_runup)
                        break;
                }
                float tuck = g_phys.stand_height - g_phys.crouch_height;
                bool need_crouch = (land_dz > g_phys.jump_height - 0.06f);
                float dz_eff = need_crouch ? (land_dz - tuck * 0.75f) : land_dz;
                if (sv_jump_reach(dz_eff) >= dist + 0.25f) {
                    real_point3d lp = sv_layer_pos(land);
                    real_point3d t0 = { ap.x, ap.y, az + 0.5f };
                    float peak_z = (az > lp.z ? az : lp.z) + g_phys.jump_height * 0.7f;
                    real_point3d apex = { (ap.x + lp.x) * 0.5f, (ap.y + lp.y) * 0.5f, peak_z + 0.5f };
                    real_point3d t1 = { lp.x, lp.y, lp.z + 0.5f };
                    bool arc_ok = sv_clear(t0, apex) && sv_clear(apex, t1) && !bot_line_out_of_bounds(ap, lp);
                    if (arc_ok && g_phys.read && g_eff > 0.25f && v0 > 0.5f) {
                        float disc = v0 * v0 - 2.0f * g_eff * dz_eff;
                        if (disc < 0.0f) {
                            arc_ok = false;
                        } else {
                            float t_air = (v0 + sqrtf(disc)) / g_eff;
                            for (int s = 1; s <= 3 && arc_ok; s++) {
                                float f = (float)s * 0.25f;
                                float ts = t_air * f;
                                float zf = az + v0 * ts - 0.5f * g_eff * ts * ts;
                                float lift = (need_crouch && s >= 2) ? (tuck * 0.75f) : 0.0f;
                                real_point3d lo = { ap.x + (lp.x - ap.x) * f, ap.y + (lp.y - ap.y) * f, zf + lift + arc_r + 0.05f };
                                real_point3d hi = { lo.x, lo.y, zf + g_phys.stand_height - arc_r };
                                if (nav_body_blocked(lo, arc_r) || nav_body_blocked(hi, arc_r))
                                    arc_ok = false;
                            }
                        }
                    }
                    if (arc_ok) {
                        sv_add_move(land, _sv_gap);
                        break;
                    }
                }
                if (++misses >= 2)
                    break;
            }
        }
    }
    int n = g_sv.move_count - before;
    la.move_count = (unsigned char)(n > 255 ? 255 : n);
    la.state = 2;
}

static void sv_add_seed(const real_point3d &pos, unsigned char kind)
{
    if (g_sv.seed_count >= SV_MAX_SEEDS)
        return;
    s_sv_seed &s = g_sv.seeds[g_sv.seed_count++];
    s.pos = pos;
    s.kind = kind;
    s.layer = -1;
}

// Starts the survey of the map being played: where to look and where players start.
static void sv_begin(long now_tick)
{
    memset(&g_sv, 0, sizeof(g_sv));
    g_sv.phase = 1;
    g_sv.start_tick = now_tick;
    if (global_scenario && global_scenario->player_starting_locations.address &&
        global_scenario->player_starting_locations.count > 0)
    {
        const s_scenario_player_starting_location *locs =
            (const s_scenario_player_starting_location *)global_scenario->player_starting_locations.address;
        for (long i = 0; i < global_scenario->player_starting_locations.count; i++)
            sv_add_seed(locs[i].position, 0);
    }
    s_data_array *objs = tls_object_header_data();
    if (objs && objs->data) {
        long limit = objs->first_unallocated;
        if (limit > 2048)
            limit = 2048;
        for (long i = 0; i < limit; i++) {
            const s_object_header *hdr = (const s_object_header *)((const unsigned char *)objs->data + i * objs->size);
            if (!hdr || hdr->identifier == 0 || !hdr->datum)
                continue;
            const object_datum *obj = (const object_datum *)hdr->datum;
            if (hdr->object_type == _object_type_weapon || hdr->object_type == _object_type_equipment) {
                if (obj->parent_object_index == NONE)
                    sv_add_seed(obj->position, 1);
                continue;
            }
            // Where this game's players really are and start: the players themselves, and the game type's and the
            // map variant's own markers (Forge spawn points, respawn zones, flags, bombs, hills, territories). A
            // Forge map can be built anywhere over the level - a court up in the sky, a floor far under it - and the
            // level's own start points say nothing about it. (Kind 2: may be up in the air over where they land.)
            if (hdr->object_type == _object_type_biped)
                continue; // (players come in once there are some: sv_add_player_seeds)
            const s_multiplayer_object_properties *mp = (obj->multiplayer_data_offset != NONE) ?
                (const s_multiplayer_object_properties *)((const char *)obj + obj->multiplayer_properties.offset) : 0;
            if (mp && mp->object_type >= _multiplayer_object_type_spawn_point &&
                mp->object_type <= _multiplayer_object_type_juggernaut_destination)
            {
                sv_add_seed(obj->position, 2);
            }
        }
    }
}

// The players themselves, wherever they are (on foot, not in a vehicle): there is at least one by the time the
// physics has been read from one.
static void sv_add_player_seeds(void)
{
    s_data_array *objs = tls_object_header_data();
    if (!objs || !objs->data)
        return;
    long limit = objs->first_unallocated;
    if (limit > 2048)
        limit = 2048;
    for (long i = 0; i < limit; i++) {
        const s_object_header *hdr = (const s_object_header *)((const unsigned char *)objs->data + i * objs->size);
        if (!hdr || hdr->identifier == 0 || !hdr->datum || hdr->object_type != _object_type_biped)
            continue;
        const object_datum *obj = (const object_datum *)hdr->datum;
        if (obj->parent_object_index == NONE)
            sv_add_seed(obj->position, 3);
    }
}

// Once the physics is known: the grid over the playable space, and the seeds put on it.
static bool sv_start_spreading(void)
{
    sv_add_player_seeds();
    // Where this game is known to be played (its players, its own markers), the level's start points are left out:
    // a Forge map built in the sky over Sandbox has nothing to do with the desert floor the level starts players on,
    // and surveying that too spent the time and the waypoints on it. (The survey spreads from any start over all the
    // floor joined to it, so a map played where the level starts players loses nothing. Not when baking a map to
    // ship: that is the level as it comes.)
    // And with the players known, nothing far below or more than a storey or two above where they are: a court dug far under Sandbox's
    // desert (or hung far over it) is played there, and the weapons and markers the variant left on the desert are
    // not part of it. (Kind 3: players, 2: markers, 1: weapons, 0: the level's start points.)
    bool own = false, players = false;
    float pmin = 1e30f, pmax = -1e30f;
    for (int i = 0; i < g_sv.seed_count; i++) {
        const s_sv_seed &s = g_sv.seeds[i];
        own = own || s.kind >= 2;
        if (s.kind == 3) {
            players = true;
            if (s.pos.z < pmin) pmin = s.pos.z;
            if (s.pos.z > pmax) pmax = s.pos.z;
        }
    }
    if (own && !bot_nav_bake_enabled()) {
        int kept = 0;
        for (int i = 0; i < g_sv.seed_count; i++) {
            const s_sv_seed &s = g_sv.seeds[i];
            if (s.kind == 0)
                continue;
            if (players && (s.pos.z < pmin - 45.0f || s.pos.z > pmax + 15.0f))
                continue;
            g_sv.seeds[kept++] = s;
        }
        g_sv.seed_count = kept;
    }
    if (g_sv.seed_count == 0)
        return false;
    float min_x = 1e30f, max_x = -1e30f, min_y = 1e30f, max_y = -1e30f, min_z = 1e30f, max_z = -1e30f;
    for (int i = 0; i < g_sv.seed_count; i++) {
        const real_point3d &p = g_sv.seeds[i].pos;
        if (p.x < min_x) min_x = p.x;
        if (p.x > max_x) max_x = p.x;
        if (p.y < min_y) min_y = p.y;
        if (p.y > max_y) max_y = p.y;
        if (p.z < min_z) min_z = p.z;
        if (p.z > max_z) max_z = p.z;
    }
    // Room round the places players start for the parts of the map they get to from there.
    min_x -= 40.0f; max_x += 40.0f;
    min_y -= 40.0f; max_y += 40.0f;
    float extent = (max_x - min_x > max_y - min_y) ? max_x - min_x : max_y - min_y;
    g_sv.cell = clampf(extent / 640.0f, 0.4f, 1.0f);
    g_sv.w = (int)((max_x - min_x) / g_sv.cell) + 1;
    g_sv.h = (int)((max_y - min_y) / g_sv.cell) + 1;
    if (g_sv.w > 640) g_sv.w = 640;
    if (g_sv.h > 640) g_sv.h = 640;
    g_sv.x0 = min_x;
    g_sv.y0 = min_y;
    // (Further down when something starts up in the air: players dropped in over a floor far below.)
    bool sky = false;
    for (int i = 0; i < g_sv.seed_count; i++)
        sky = sky || g_sv.seeds[i].kind >= 2;
    g_sv.ztop = max_z + 20.0f;
    g_sv.zbot = min_z - (sky ? 45.0f : 25.0f);
    for (int i = 0; i < g_sv.w * g_sv.h; i++)
        g_sv_col_first[i] = -2;
    // Each seed onto the floor it stands on.
    for (int i = 0; i < g_sv.seed_count; i++) {
        s_sv_seed &s = g_sv.seeds[i];
        int cx = (int)((s.pos.x - g_sv.x0) / g_sv.cell), cy = (int)((s.pos.y - g_sv.y0) / g_sv.cell);
        if (cx < 0 || cy < 0 || cx >= g_sv.w || cy >= g_sv.h)
            continue;
        int ci = sv_scan_col(cx, cy);
        int first = g_sv_col_first[ci];
        for (int k = 0; first >= 0 && k < g_sv_col_count[ci]; k++) {
            if (g_sv_layers[first + k].z <= s.pos.z + 0.6f) {
                s.layer = first + k;
                // (In the air over a floor a long way down: not somewhere to start from. Except a player, or a spawn
                // point dropped in from the sky: the floor it falls to is where the game is.)
                if (g_sv_layers[s.layer].z < s.pos.z - (s.kind >= 2 ? 40.0f : 1.6f))
                    s.layer = -1;
                break;
            }
        }
        if (s.layer >= 0)
            sv_reach(s.layer);
    }
    return g_sv.queue_tail > 0;
}

// ---- Making the bots' map from the survey ----

// Steps to the nearest edge or wall, for each floor reached (from the floors that cannot walk all eight ways).
static void sv_clearance(void)
{
    g_sv.queue_head = g_sv.queue_tail = 0;
    for (int l = 0; l < g_sv.layer_count; l++) {
        s_sv_layer &L = g_sv_layers[l];
        if (L.state != 2)
            continue;
        int walks = 0;
        for (int m = 0; m < L.move_count; m++)
            walks += ((g_sv_moves[L.move_first + m] >> 28) == _sv_walk) ? 1 : 0;
        if (walks < 8) {
            L.clear = 0;
            g_sv_queue[g_sv.queue_tail++] = l;
        } else {
            L.clear = 255;
        }
    }
    while (g_sv.queue_head < g_sv.queue_tail) {
        int l = g_sv_queue[g_sv.queue_head++];
        const s_sv_layer &L = g_sv_layers[l];
        for (int m = 0; m < L.move_count; m++) {
            unsigned int mv = g_sv_moves[L.move_first + m];
            if ((mv >> 28) != _sv_walk)
                continue;
            int to = (int)(mv & 0x0FFFFFFF);
            if (g_sv_layers[to].state == 2 && g_sv_layers[to].clear == 255) {
                g_sv_layers[to].clear = (unsigned char)(L.clear < 40 ? L.clear + 1 : 40);
                g_sv_queue[g_sv.queue_tail++] = to;
            }
        }
    }
}

// Waypoints, where there is most room first, `spacing` apart on each level; the places players start and weapons lie
// first of all.
static void sv_place_waypoints(void)
{
    int reached = 0;
    for (int l = 0; l < g_sv.layer_count; l++)
        reached += (g_sv_layers[l].state == 2) ? 1 : 0;
    float area = (float)reached * g_sv.cell * g_sv.cell;
    g_sv.spacing = clampf(sqrtf(area / 900.0f), 1.5f, 3.2f);
    const float s = g_sv.spacing;
    // A coarse grid of the waypoints placed, for "is there one near".
    static short bucket[160 * 160][6];
    static unsigned char bucket_n[160 * 160];
    float bsize = s;
    int bw = (int)((float)g_sv.w * g_sv.cell / bsize) + 1, bh = (int)((float)g_sv.h * g_sv.cell / bsize) + 1;
    if (bw > 160 || bh > 160) {
        bsize = ((float)(g_sv.w > g_sv.h ? g_sv.w : g_sv.h) * g_sv.cell) / 159.0f;
        bw = (int)((float)g_sv.w * g_sv.cell / bsize) + 1;
        bh = (int)((float)g_sv.h * g_sv.cell / bsize) + 1;
    }
    memset(bucket_n, 0, sizeof(bucket_n));
    g_nav.count = 0;
    auto near_one = [&](const real_point3d &p, float r) -> bool {
        int bx = (int)((p.x - g_sv.x0) / bsize), by = (int)((p.y - g_sv.y0) / bsize);
        int span = (int)(r / bsize) + 1;
        for (int y = by - span; y <= by + span; y++) {
            for (int x = bx - span; x <= bx + span; x++) {
                if (x < 0 || y < 0 || x >= bw || y >= bh)
                    continue;
                int bi = y * bw + x;
                for (int k = 0; k < bucket_n[bi]; k++) {
                    const real_point3d &q = g_nav.nodes[bucket[bi][k]].pos;
                    float dx = q.x - p.x, dy = q.y - p.y;
                    if (dx * dx + dy * dy < r * r && fabsf(q.z - p.z) < 1.2f)
                        return true;
                }
            }
        }
        return false;
    };
    auto place = [&](const real_point3d &p, int layer, unsigned char kind) {
        if (g_nav.count >= BOT_MAX_WAYPOINTS - 64)
            return;
        int i = g_nav.count++;
        s_bot_waypoint &wp = g_nav.nodes[i];
        memset(&wp, 0, sizeof(wp));
        wp.pos = p;
        wp.kind = kind;
        g_sv_wp_layer[i] = layer;
        int bx = (int)((p.x - g_sv.x0) / bsize), by = (int)((p.y - g_sv.y0) / bsize);
        if (bx >= 0 && by >= 0 && bx < bw && by < bh && bucket_n[by * bw + bx] < 6)
            bucket[by * bw + bx][bucket_n[by * bw + bx]++] = (short)i;
    };
    for (int i = 0; i < g_sv.seed_count; i++) {
        const s_sv_seed &sd = g_sv.seeds[i];
        if (sd.layer < 0 || g_sv_layers[sd.layer].state != 2)
            continue;
        real_point3d p = sd.pos;
        p.z = g_sv_layers[sd.layer].z;
        if (!near_one(p, s * 0.5f))
            place(p, sd.layer, sd.kind);
    }
    // (Most room first: the floors ordered by clearance, in the survey's own order within each.)
    int start[42];
    memset(start, 0, sizeof(start));
    for (int l = 0; l < g_sv.layer_count; l++) {
        if (g_sv_layers[l].state == 2)
            start[(g_sv_layers[l].clear > 40 ? 40 : g_sv_layers[l].clear) + 1]++;
    }
    for (int c = 1; c < 42; c++)
        start[c] += start[c - 1];
    int total = start[41];
    for (int l = 0; l < g_sv.layer_count; l++) {
        if (g_sv_layers[l].state == 2)
            g_sv_queue[start[g_sv_layers[l].clear > 40 ? 40 : g_sv_layers[l].clear]++] = l;
    }
    for (int k = total - 1; k >= 0; k--) {
        int l = g_sv_queue[k];
        real_point3d p = sv_layer_pos(l);
        if (!near_one(p, s))
            place(p, l, 4);
    }
    g_sv.wp_count = g_nav.count;
}

// Which waypoint's ground each floor is: the nearest by the moves (spread from all of them at once).
static void sv_owners(void)
{
    for (int l = 0; l < g_sv.layer_count; l++)
        g_sv_owner[l] = -1;
    g_sv.queue_head = g_sv.queue_tail = 0;
    for (int i = 0; i < g_nav.count; i++) {
        int l = g_sv_wp_layer[i];
        if (l >= 0 && g_sv_owner[l] < 0) {
            g_sv_owner[l] = i;
            g_sv_queue[g_sv.queue_tail++] = l;
        }
    }
    // First assign the whole walkable floor. A gap move can span six
    // cells in a single step, so an unweighted flood across all moves
    // gave a deck to a waypoint on the other side of a jump. Leave
    // isolated perches reachable via specials on the second pass.
    for (int pass = 0; pass < 2; ++pass) {
        g_sv.queue_head = 0;
        while (g_sv.queue_head < g_sv.queue_tail) {
            int l = g_sv_queue[g_sv.queue_head++];
            const s_sv_layer &L = g_sv_layers[l];
            for (int m = 0; m < L.move_count; m++) {
                unsigned int move = g_sv_moves[L.move_first+m];
                if (pass == 0 && (move >> 28) != _sv_walk)
                    continue;
                int to = (int)(move & 0x0FFFFFFF);
                if (g_sv_owner[to] < 0) {
                    g_sv_owner[to] = g_sv_owner[l];
                    g_sv_queue[g_sv.queue_tail++] = to;
                }
            }
        }
    }
    // A start can share an existing waypoint with an item. Preserve evidence of
    // the actual floor even when near_one() avoided placing a duplicate node.
    for (int i = 0; i < g_sv.seed_count; ++i) {
        const s_sv_seed &seed = g_sv.seeds[i];
        if (seed.layer < 0 || seed.kind == 1)
            continue;
        int owner = g_sv_owner[seed.layer];
        if (owner >= 0 && !nav_play_anchor(g_nav.nodes[owner]) &&
            fabsf(g_nav.nodes[owner].pos.z - g_sv_layers[seed.layer].z) < 0.85f)
            g_nav.nodes[owner].kind = seed.kind;
    }
}

// Links from waypoint `a` to the waypoints whose ground borders its own, the way a player goes (Dijkstra over the
// moves, through a's ground and then only the other waypoint's), kept when that way is nearly straight.
static void sv_link_from(int a)
{
    static int touched[60000];
    static int heap_l[60000];
    static float heap_d[60000];
    int touched_n = 0, heap_n = 0;
    const int la = g_sv_wp_layer[a];
    if (la < 0)
        return;
    const float limit = g_sv.spacing * 3.0f;
    auto push = [&](int l, float d) {
        if (heap_n >= 60000)
            return;
        int slot = heap_n++;
        while (slot > 0) {
            int up = (slot - 1) / 2;
            if (heap_d[up] <= d)
                break;
            heap_d[slot] = heap_d[up];
            heap_l[slot] = heap_l[up];
            slot = up;
        }
        heap_d[slot] = d;
        heap_l[slot] = l;
    };
    g_sv_dist[la] = 0.0f;
    g_sv_parent[la] = -1;
    g_sv_parent_kind[la] = 0x80;
    touched[touched_n++] = la;
    push(la, 0.0f);
    int found[48];
    float found_d[48];
    int found_n = 0;
    static const float k_penalty[k_sv_kinds] = { 0.0f, 0.4f, 0.6f, 0.3f, 1.0f };
    while (heap_n > 0) {
        int l = heap_l[0];
        float d = heap_d[0];
        // Pop.
        int last_l = heap_l[--heap_n];
        float last_d = heap_d[heap_n];
        int at = 0;
        for (;;) {
            int child = at * 2 + 1;
            if (child >= heap_n)
                break;
            if (child + 1 < heap_n && heap_d[child + 1] < heap_d[child])
                child++;
            if (last_d <= heap_d[child])
                break;
            heap_d[at] = heap_d[child];
            heap_l[at] = heap_l[child];
            at = child;
        }
        heap_d[at] = last_d;
        heap_l[at] = last_l;
        if (d > g_sv_dist[l])
            continue;
        int ol = g_sv_owner[l];
        if (ol != a && ol >= 0 && g_sv_wp_layer[ol] == l) {
            if (found_n < 48) {
                found[found_n] = ol;
                found_d[found_n] = d;
                found_n++;
            }
            continue; // (not on past another waypoint)
        }
        const s_sv_layer &L = g_sv_layers[l];
        for (int m = 0; m < L.move_count; m++) {
            unsigned int mv = g_sv_moves[L.move_first + m];
            int to = (int)(mv & 0x0FFFFFFF);
            int kind = (int)(mv >> 28);
            int ot = g_sv_owner[to];
            // Through a's own ground to the edge of another's, then only on within that other one's.
            if (ol != a && ot != ol)
                continue;
            float dx = sv_col_x(g_sv_layers[to].col) - sv_col_x(L.col), dy = sv_col_y(g_sv_layers[to].col) - sv_col_y(L.col);
            float dz = g_sv_layers[to].z - L.z;
            float nd = d + sqrtf(dx * dx + dy * dy + dz * dz * 0.25f) + k_penalty[kind];
            if (nd > limit)
                continue;
            // (Only floors touched in this search hold a distance: the 0x80 mark says which.)
            float cur = (g_sv_parent_kind[to] & 0x80) ? g_sv_dist[to] : 1e30f;
            if (nd < cur) {
                if (!(g_sv_parent_kind[to] & 0x80)) {
                    if (touched_n >= 60000)
                        continue;
                    touched[touched_n++] = to;
                }
                g_sv_dist[to] = nd;
                g_sv_parent[to] = l;
                g_sv_parent_kind[to] = (unsigned char)(0x80 | kind);
                push(to, nd);
            }
        }
    }
    // Keep the nearly straight ones, nearest first, as many as a waypoint holds.
    s_bot_waypoint &wa = g_nav.nodes[a];
    for (int pass = 0; pass < found_n; pass++) {
        int best = -1;
        for (int k = 0; k < found_n; k++) {
            if (found[k] >= 0 && (best < 0 || found_d[k] < found_d[best]))
                best = k;
        }
        if (best < 0)
            break;
        int b = found[best];
        float d = found_d[best];
        found[best] = -1;
        const real_point3d &pb = g_nav.nodes[b].pos;
        float straight = vec_dist(wa.pos, pb);
        // Which special move the way takes (the first from a), and where.
        int lb = g_sv_wp_layer[b];
        int special = -1, take = -1, land = -1;
        for (int l = lb, guard = 0; l != la && l >= 0 && guard < 4000; guard++) {
            int kind = g_sv_parent_kind[l] & 0x7F;
            int p = g_sv_parent[l];
            if (kind != _sv_walk) {
                special = kind;
                take = p;
                land = l;
            }
            l = p;
        }
        float extra = (special >= 0) ? k_penalty[special] : 0.0f;
        if (d > straight * 1.35f + 0.6f + extra)
            continue;
        if (wa.neighbor_count >= BOT_MAX_NEIGHBORS)
            break;
        // A full special table must not turn a jump into a walk through
        // a railing. The independent boundary pass can still add a lane.
        if (special >= 0 && (take < 0 || land < 0 || g_nav_special_count >= BOT_MAX_SPECIAL))
            continue;
        wa.neighbors[wa.neighbor_count++] = (short)b;
        g_sv.links++;
        if (special >= 0) {
            s_nav_special &sp = g_nav_special[g_nav_special_count++];
            sp.from = (short)a;
            sp.to = (short)b;
            sp.kind = (unsigned char)special;
            sp.takeoff = sv_layer_pos(take);
            sp.land = sv_layer_pos(land);
            g_sv.specials_by_kind[special]++;
        }
    }
    for (int k = 0; k < touched_n; k++)
        g_sv_parent_kind[touched[k]] = 0;
}

// One tick of the survey. True when it is over (done or failed: g_sv.phase says which).
static bool sv_step(long now_tick)
{
    double t0 = sv_now_ms();
    long rays0 = g_static_rays;
    // (A tick's share: so many collision rays while spreading, so many waypoints while linking. The rays a tick are
    // set every second from how long they took: about 5 ms a tick of the game's time.)
    if (g_sv.ray_budget <= 0) {
        g_sv.ray_budget = 1500;
        g_sv.window_ms = t0;
        g_sv.window_rays = g_static_rays;
        g_sv.window_ticks = 0;
    }
    if (++g_sv.window_ticks >= 30) {
        long rays = g_static_rays - g_sv.window_rays;
        double ms = t0 - g_sv.window_ms;
        if (rays > 5000 && ms > 0.0) {
            g_sv.us_per_ray = (float)(ms * 1000.0 / (double)rays);
            long fit = (long)(5000.0f / (g_sv.us_per_ray > 0.05f ? g_sv.us_per_ray : 0.05f));
            g_sv.ray_budget = fit < 800 ? 800 : (fit > 20000 ? 20000 : fit);
        }
        g_sv.window_ms = t0;
        g_sv.window_rays = g_static_rays;
        g_sv.window_ticks = 0;
    }
    const long ray_budget = g_sv.ray_budget;
    g_sv.ticks++;
    if (g_sv.phase == 1) {
        // The physics comes from a player's biped: wait for one (a few seconds at most, then the fallbacks).
        if (!bot_physics_read()) {
            if (++g_sv.wait_ticks < 150)
                return false;
            memset(&g_phys, 0, sizeof(g_phys));
            g_phys.stand_height = 0.7f;
            g_phys.crouch_height = 0.5f;
            g_phys.radius = 0.2f;
            g_phys.run_speed = 2.25f;
            g_phys.hop = 0.86f;
            g_phys.gap = 2.0f;
            g_phys.safe_fall = 4.0f;
            g_phys.soft_fall = 2.0f;
            g_phys.jump_height = 0.7f;
            g_phys.walk_k = k_bot_steep;
            g_phys.slope_tan = sqrtf(1.0f - g_phys.walk_k * g_phys.walk_k) / g_phys.walk_k;
        }
        if (!sv_start_spreading()) {
            g_sv.phase = 5;
            return true;
        }
        g_sv.phase = 2;
        g_sv.rays_before = g_static_rays;
    }
    if (g_sv.phase == 2) {
        while (g_sv.queue_head < g_sv.queue_tail && !g_sv.overflow) {
            sv_work_moves(g_sv_queue[g_sv.queue_head++]);
            if (g_static_rays - rays0 > ray_budget)
                break;
        }
        if (g_sv.queue_head < g_sv.queue_tail && !g_sv.overflow) {
            g_sv.ms += sv_now_ms() - t0;
            return false;
        }
        g_sv.rays = g_static_rays - g_sv.rays_before;
        g_sv.phase = 3;
        g_sv.make_step = 0;
        g_sv.make_cursor = 0;
        g_sv.ms += sv_now_ms() - t0;
        return false;
    }
    if (g_sv.phase == 3) {
        if (g_sv.make_step == 0) {
            sv_clearance();
            g_nav_special_count = 0;
            sv_place_waypoints();
            sv_owners();
            for (int l = 0; l < g_sv.layer_count; l++)
                g_sv_parent_kind[l] = 0;
            g_sv.make_step = 1;
            g_sv.make_cursor = 0;
        }
        while (g_sv.make_cursor < g_nav.count) {
            sv_link_from(g_sv.make_cursor++);
            if ((g_sv.make_cursor & 63) == 0)
                break;
        }
        g_sv.ms += sv_now_ms() - t0;
        if (g_sv.make_cursor < g_nav.count)
            return false;
        g_sv.phase = (g_nav.count >= 8) ? 4 : 5;
        if (bot_tele_on() || bot_log_enabled()) {
            int reached = 0;
            for (int l = 0; l < g_sv.layer_count; l++)
                reached += (g_sv_layers[l].state == 2) ? 1 : 0;
            char line[400];
            csnzprintf(line, sizeof(line), "botsim SV t=%ld ok=%d cell=%d cols=%d floors=%d reached=%d moves=%d walk=%d hop=%d climb=%d "
                "drop=%d gap=%d rays=%ld ms=%d ticks=%ld spacing=%d waypoints=%d links=%d sp_hop=%d sp_climb=%d sp_drop=%d "
                "sp_gap=%d seeds=%d overflow=%d usray=%d budget=%ld\n", now_tick, g_sv.phase == 4 ? 1 : 0, (int)(g_sv.cell * 100.0f), g_sv.cols_scanned,
                g_sv.layer_count, reached, g_sv.move_count, g_sv.moves_by_kind[0], g_sv.moves_by_kind[1], g_sv.moves_by_kind[2],
                g_sv.moves_by_kind[3], g_sv.moves_by_kind[4], g_sv.rays, (int)g_sv.ms, g_sv.ticks, (int)(g_sv.spacing * 100.0f),
                g_nav.count, g_sv.links, g_sv.specials_by_kind[1], g_sv.specials_by_kind[2], g_sv.specials_by_kind[3],
                g_sv.specials_by_kind[4], g_sv.seed_count, g_sv.overflow ? 1 : 0, (int)(g_sv.us_per_ray * 100.0f),
                g_sv.ray_budget);
            if (bot_tele_on())
                bot_tele_out(line);
            else
                bot_log(line);
        }
        return true;
    }
    return true;
}

// ---- The floor kept for walking on (mp_bots_surface.inl) ----

// The floor a walk from floor `l` reaches in the next column that way: -1 when there is none.
static int sv_walk_to(int l, int dx, int dy)
{
    const s_sv_layer &L = g_sv_layers[l];
    int cx = L.col % g_sv.w, cy = L.col / g_sv.w;
    int nx = cx + dx, ny = cy + dy;
    if (nx < 0 || ny < 0 || nx >= g_sv.w || ny >= g_sv.h)
        return -1;
    int want = ny * g_sv.w + nx;
    for (int m = 0; m < L.move_count; m++) {
        unsigned int mv = g_sv_moves[L.move_first + m];
        if ((mv >> 28) != _sv_walk)
            continue;
        int to = (int)(mv & 0x0FFFFFFF);
        if (g_sv_layers[to].col == want)
            return to;
    }
    return -1;
}

// The floors players get to, merged into rectangles each of one waypoint's ground, every cell of one walked to its
// neighbours both ways; then the edges walked over from each to the next. (Run once the waypoints are placed and
// each floor's waypoint is known: sv_owners.)
static void surf_build(void)
{
    static int rect_of[SV_MAX_LAYERS];
    surf_reset();
    if (g_sv.layer_count <= 0 || g_sv.w <= 0 || g_sv.h <= 0)
        return;
    for (int l = 0; l < g_sv.layer_count; l++)
        rect_of[l] = -1;
    s_surf_header &H = g_surf.h;
    H.magic = k_surf_magic;
    H.version = k_surf_version;
    H.x0 = g_sv.x0;
    H.y0 = g_sv.y0;
    H.cell = g_sv.cell;
    H.w = g_sv.w;
    H.h = g_sv.h;
    H.rect_count = 0;
    H.portal_count = 0;
    bool overflow = false;
    auto usable = [&](int l, int owner) -> bool {
        return l >= 0 && g_sv_layers[l].state == 2 && rect_of[l] < 0 && g_sv_owner[l] == owner;
    };
    auto both_ways = [&](int a, int dx, int dy) -> int {
        int b = sv_walk_to(a, dx, dy);
        return (b >= 0 && sv_walk_to(b, -dx, -dy) == a) ? b : -1;
    };
    static int cells[SURF_MAX_SIDE * SURF_MAX_SIDE];
    static int next[SURF_MAX_SIDE];
    const int ncols = g_sv.w * g_sv.h;
    for (int ci = 0; ci < ncols && !overflow; ci++) {
        int first = g_sv_col_first[ci];
        if (first < 0)
            continue;
        for (int k = 0; k < g_sv_col_count[ci] && !overflow; k++) {
            int l = first + k;
            if (g_sv_layers[l].state != 2 || rect_of[l] >= 0)
                continue;
            int owner = g_sv_owner[l];
            if (owner < 0 || owner >= g_nav.count || g_nav.nodes[owner].kind == 5)
                continue;
            if (H.rect_count >= SURF_MAX_RECTS) {
                overflow = true;
                break;
            }
            // Keep each merged surface rectangle vertically tight so flat decks never merge with raised rails/curbs
            // and ramps split into compact elevation strips instead of multi-storey Z spans.
            const float k_surf_max_span = 0.60f;
            float r_zlo = g_sv_layers[l].z, r_zhi = g_sv_layers[l].z;
            auto height_fits = [&](int prev_c, int next_c, float zlo, float zhi) -> bool {
                float zn = g_sv_layers[next_c].z;
                float nlo = zn < zlo ? zn : zlo;
                float nhi = zn > zhi ? zn : zhi;
                if (nhi - nlo > k_surf_max_span)
                    return false;
                // Do not absorb a sudden raised lip/curb (> 0.22 wu) into an already-flat deck strip.
                if (zhi - zlo < 0.08f && fabsf(zn - g_sv_layers[prev_c].z) > 0.22f)
                    return false;
                return true;
            };
            int width = 1;
            cells[0] = l;
            while (width < SURF_MAX_SIDE) {
                int prev_c = cells[width - 1];
                int b = both_ways(prev_c, 1, 0);
                if (!usable(b, owner) || !height_fits(prev_c, b, r_zlo, r_zhi))
                    break;
                float zb = g_sv_layers[b].z;
                if (zb < r_zlo) r_zlo = zb;
                if (zb > r_zhi) r_zhi = zb;
                cells[width++] = b;
            }
            int height = 1;
            while (height < SURF_MAX_SIDE) {
                bool good = true;
                float row_lo = r_zlo, row_hi = r_zhi;
                for (int i = 0; i < width && good; i++) {
                    int prev_c = cells[(height - 1) * width + i];
                    int b = both_ways(prev_c, 0, 1);
                    if (!usable(b, owner) || (i > 0 && both_ways(next[i - 1], 1, 0) != b) ||
                        !height_fits(prev_c, b, row_lo, row_hi))
                    {
                        good = false;
                    } else {
                        float zb = g_sv_layers[b].z;
                        if (zb < row_lo) row_lo = zb;
                        if (zb > row_hi) row_hi = zb;
                        next[i] = b;
                    }
                }
                if (!good)
                    break;
                r_zlo = row_lo;
                r_zhi = row_hi;
                for (int i = 0; i < width; i++)
                    cells[height * width + i] = next[i];
                height++;
            }
            int r = (int)H.rect_count++;
            s_surf_rect &R = g_surf.rects[r];
            memset(&R, 0, sizeof(R));
            R.x0 = (short)(g_sv_layers[l].col % g_sv.w);
            R.y0 = (short)(g_sv_layers[l].col / g_sv.w);
            R.x1 = (short)(R.x0 + width - 1);
            R.y1 = (short)(R.y0 + height - 1);
            R.owner = (short)owner;
            R.zlo = 1e9f;
            R.zhi = -1e9f;
            for (int i = 0; i < width * height; i++) {
                int c = cells[i];
                rect_of[c] = r;
                if (g_sv_layers[c].z < R.zlo)
                    R.zlo = g_sv_layers[c].z;
                if (g_sv_layers[c].z > R.zhi)
                    R.zhi = g_sv_layers[c].z;
            }
        }
    }
    // The edges between them that are walked over: along each side of each rectangle, the runs of cells that walk
    // into the same rectangle next door.
    auto layer_in = [&](int r, int x, int y) -> int {
        int ci = y * g_sv.w + x;
        int first = g_sv_col_first[ci];
        for (int k = 0; first >= 0 && k < g_sv_col_count[ci]; k++) {
            if (rect_of[first + k] == r)
                return first + k;
        }
        return -1;
    };
    static const int k_side_dx[4] = { 1, -1, 0, 0 };
    static const int k_side_dy[4] = { 0, 0, 1, -1 };
    for (int r = 0; r < H.rect_count && !overflow; r++) {
        s_surf_rect &R = g_surf.rects[r];
        R.portal_first = (int)H.portal_count;
        for (int side = 0; side < 4 && !overflow; side++) {
            int dx = k_side_dx[side], dy = k_side_dy[side];
            bool along_y = (dx != 0);
            int fixed = (dx > 0) ? R.x1 : (dx < 0) ? R.x0 : (dy > 0) ? R.y1 : R.y0;
            int lo = along_y ? R.y0 : R.x0, hi = along_y ? R.y1 : R.x1;
            int run_to = -1, run_lo = 0;
            for (int v = lo; v <= hi + 1; v++) {
                int to = -1;
                if (v <= hi) {
                    int x = along_y ? fixed : v, y = along_y ? v : fixed;
                    int a = layer_in(r, x, y);
                    int b = (a >= 0) ? sv_walk_to(a, dx, dy) : -1;
                    to = (b >= 0) ? rect_of[b] : -1;
                    if (to == r)
                        to = -1;
                }
                if (to == run_to)
                    continue;
                if (run_to >= 0) {
                    if (H.portal_count >= SURF_MAX_PORTALS) {
                        overflow = true;
                        break;
                    }
                    s_surf_portal &P = g_surf.portals[H.portal_count++];
                    memset(&P, 0, sizeof(P));
                    P.to = (short)run_to;
                    int edge = (dx > 0 || dy > 0) ? 2 * (fixed + 1) : 2 * fixed;
                    if (along_y) {
                        P.ax = P.bx = (short)edge;
                        P.ay = (short)(2 * run_lo + 1);
                        P.by = (short)(2 * (v - 1) + 1);
                    } else {
                        P.ay = P.by = (short)edge;
                        P.ax = (short)(2 * run_lo + 1);
                        P.bx = (short)(2 * (v - 1) + 1);
                    }
                    R.portal_count++;
                }
                run_to = to;
                run_lo = v;
            }
        }
    }
    if (overflow) {
        surf_reset();
        surf_log("survey-overflow");
        return;
    }
    surf_index();
    surf_log("survey");
}
