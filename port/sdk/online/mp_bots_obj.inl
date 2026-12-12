// ---- Halo 3 Objective Craft (Milestone 3) ----
// (Included by mp_bots.cpp inside its anonymous namespace; not compiled on its own.)
//
// 100% tag/gametype-driven Halo 3 objective intelligence (zero hardcoded map coordinates, zero unfair cheats):
//   1. CTF:
//      - Flag juggling when carrier speed trait < 100% in safe/medium lanes with cliff/drop safety checks.
//      - Own-flag-away discipline: carrier holds a safe defensive pocket near home base when
//        `flag_at_home_to_score` is enabled and friendly flag is away, while teammates prioritize return.
//      - Blocker/runner escort projection ahead of friendly flag carriers.
//   2. Assault / Grifball:
//      - Evasive enemy-density-aware wide-lane routing for the bomb carrier.
//      - Blocker/runner coordination: escorts lead 6.5..10 wu ahead of the carrier to clear the plant site.
//      - Clear-before-arm & defuse coordination (ninja arm/defuse under low clock or uncontested site).
//   3. Oddball:
//      - Smart drop-to-fight: drop skull when caught outside melee range with a loaded firearm & pressured,
//        win the 1v1, then immediately re-grab (never drops inside 1-hit skull melee range or clutch finish).
//      - Defensive backline pocket setup for carrier + outward choke-screening escorts.
//   4. KOTH:
//      - Fair legal pre-rotation ~8-9s before hill move ONLY when `m_moving_hill_order == _area_cycle_in_order`
//        using the legal HUD countdown `ge->king().hill_move_ticks` (never cheats random hills!).
//      - Anti-grenade-pile choke guarding: 1-2 scorers inside, excess teammates hold exterior sightlines.
//   5. Infection:
//      - Zombies hunt nearest reachable survivor with pack spreading & flank lanes (no centroid suicide runs).
//      - Survivors form a cohesive high-ground stronghold (respecting human teammates) instead of solo `shy` fleeing.

// ---- Shared Objective Spatial Helpers ----

// Fairly checks whether our side has seen any living enemy within `radius` of `site_pos` recently (`max_age` ticks).
static bool bot_obj_enemy_near_site(int side, const real_point3d &site_pos, float radius, long now_tick, long max_age = 90)
{
    real_point3d seen;
    return plan_side_threat_near(side, site_pos, radius, now_tick, max_age, &seen);
}

// Counts recent known enemy sightings near a candidate point `p` (within `radius` wu, seen within `max_age` ticks).
static int bot_obj_threat_density(int side, const real_point3d &p, float radius, long now_tick, long max_age = 150)
{
    int slot = plan_side_slot(side);
    if (slot < 0)
        return 0;
    int hits = 0;
    for (int e = 0; e < 16; e++) {
        const s_plan_sighting &s = g_plan_seen[slot][e];
        if (s.tick <= 0 || now_tick < s.tick || now_tick - s.tick > max_age)
            continue;
        if (!plan_player_alive(e))
            continue;
        if (vec_dist_2d(s.pos, p) <= radius)
            hits++;
    }
    return hits;
}

// Picks a defensible backline pocket / cover waypoint around `anchor` (distance `min_r..max_r`) that maximizes
// distance from recent known enemies, favors high vantage/well-connected cover, and avoids teammate stacking.
static bool bot_obj_pick_safe_pocket(int self_abs, int side, const real_point3d &anchor, float min_r, float max_r,
    long now_tick, real_point3d *out_pos)
{
    if (g_nav.count <= 0)
        return false;
    int slot = plan_side_slot(side);
    int best = -1;
    float best_score = -1e9f;
    int step = (g_nav.count > 160) ? (g_nav.count / 120) : 1;
    if (step < 1) step = 1;
    for (int i = 0; i < g_nav.count; i += step) {
        const s_bot_waypoint &wp = g_nav.nodes[i];
        if (wp.kind == 5 || wp.neighbor_count < 2)
            continue;
        float d = vec_dist_2d(wp.pos, anchor);
        if (d < min_r || d > max_r || fabsf(wp.pos.z - anchor.z) > 4.5f)
            continue;
        float score = 0.0f;
        // Prefer spots with decent connectivity (not dead-end trap) and slight elevation.
        score += (float)(wp.neighbor_count > 5 ? 5 : wp.neighbor_count) * 0.4f;
        if (g_nav.vantage_ready)
            score += clampf(wp.vantage, -1.0f, 3.0f) * 0.6f;
        // Strongly prefer spots farther away from recently spotted enemies!
        if (slot >= 0) {
            float nearest_e = 40.0f;
            for (int e = 0; e < 16; e++) {
                const s_plan_sighting &s = g_plan_seen[slot][e];
                if (s.tick <= 0 || now_tick - s.tick > 240 || !plan_player_alive(e))
                    continue;
                float de = vec_dist_2d(wp.pos, s.pos);
                if (de < nearest_e)
                    nearest_e = de;
            }
            score += clampf(nearest_e, 0.0f, 28.0f) * 0.45f;
        }
        // Mildly prefer spots close enough to teammates for protection, without standing on top of them.
        score -= 3.5f * bot_spot_claimed(i, self_abs, now_tick, 4.5f);
        if (score > best_score) {
            best_score = score;
            best = i;
        }
    }
    if (best < 0)
        return false;
    *out_pos = g_nav.nodes[best].pos;
    return true;
}

// Computes an enemy-density-aware evasive wide-lane intermediate waypoint for a flag or bomb carrier!
// Evaluates Left wing (-1), Center (0), and Right wing (+1) halfway toward `goal` and picks the clearest lane.
static bool bot_obj_pick_evasive_lane(int self_abs, int side, long now_tick, s_bot_brain &brain,
    const real_point3d &my_pos, const real_point3d &goal, real_point3d *out_pos)
{
    if (g_nav.count <= 0)
        return false;
    float dist = vec_dist_2d(my_pos, goal);
    if (dist < 10.5f) {
        brain.lane_node = -1;
        return false; // close to goal: converge directly!
    }
    // Keep committed evasive wing node briefly until reached or expired (prevents zig-zagging!).
    auto &r = brain.motion.response;
    if (brain.lane_node >= 0 && brain.lane_node < g_nav.count && now_tick < brain.lane_until_tick &&
        g_nav.nodes[brain.lane_node].kind != 5 && !bot_node_unreachable(&brain, brain.lane_node, now_tick)) {
        const real_point3d &lp = g_nav.nodes[brain.lane_node].pos;
        if (vec_dist_2d(my_pos, lp) > 3.8f && vec_dist_2d(lp, goal) < dist + 2.0f &&
            (now_tick < r.lane_check || bot_obj_threat_density(side, lp, 7.5f, now_tick, 90) == 0))
        {
            if (now_tick >= r.lane_check)
                r.lane_check = now_tick + 15;
            *out_pos = lp;
            return true;
        }
        brain.lane_node = -1;
    }

    float gx = goal.x - my_pos.x, gy = goal.y - my_pos.y;
    float gl = sqrtf(gx * gx + gy * gy);
    if (gl < 1.0f)
        return false;
    gx /= gl;
    gy /= gl;
    float lateral = clampf(dist * 0.30f, 5.0f, 11.0f);
    static const int k_lanes[3] = { -1, 1, 0 };
    int best_node = -1;
    float best_score = -1e9f;

    for (int li = 0; li < 3; li++) {
        int lane = k_lanes[li];
        float px = -gy * (float)lane;
        float py = gx * (float)lane;
        real_point3d probe = {
            my_pos.x + gx * (dist * 0.48f) + px * lateral,
            my_pos.y + gy * (dist * 0.48f) + py * lateral,
            my_pos.z + (goal.z - my_pos.z) * 0.48f
        };
        int n = nav_find_nearest(probe);
        if (n < 0 || n >= g_nav.count)
            continue;
        const s_bot_waypoint &wp = g_nav.nodes[n];
        if (wp.kind == 5 || wp.neighbor_count < 2 || bot_node_unreachable(&brain, n, now_tick))
            continue;
        if (vec_dist_2d(wp.pos, probe) > 8.5f || fabsf(wp.pos.z - probe.z) > 4.0f)
            continue;
        if (vec_dist_2d(wp.pos, goal) >= dist - 1.5f)
            continue;
        int threats = bot_obj_threat_density(side, wp.pos, 10.0f, now_tick, 150);
        // Strong penalty for lanes where enemies were recently seen; slight preference for wings over dead-center.
        float score = -6.0f * (float)threats + (lane != 0 ? 1.2f : 0.0f) - vec_dist_2d(wp.pos, probe) * 0.25f;
        // Also price the approach to the lane. A clear midpoint alone
        // can hide an exposed crossing between the carrier and that point.
        real_point3d mid = { (wp.pos.x + my_pos.x) * 0.5f, (wp.pos.y + my_pos.y) * 0.5f,
            (wp.pos.z + my_pos.z) * 0.5f };
        score -= 3.0f * bot_obj_threat_density(side, mid, 7.0f, now_tick, 90);
        if (now_tick < r.exposed_until) {
            score += clampf(vec_dist_2d(mid, r.danger) * 0.35f, 0.0f, 4.0f);
            if (r.supported && r.ahead)
                score -= clampf(vec_dist_2d(mid, r.support) * 0.20f, 0.0f, 3.0f);
        }
        if (lane == (((self_abs + g_bot_lives[self_abs]) & 1) ? 1 : -1))
            score += 0.35f;
        if (score > best_score) {
            best_score = score;
            best_node = n;
        }
    }
    if (best_node < 0)
        return false;
    brain.lane_node = (short)best_node;
    brain.lane_until_tick = now_tick + 120;
    r.lane_check = now_tick + 30;
    *out_pos = g_nav.nodes[best_node].pos;
    return true;
}

// Projects a blocker/escort lead point `lead_dist` wu AHEAD of a friendly carrier along `(carrier -> goal)`,
// offset laterally so multiple escorts clear left/right ahead of the carrier instead of trailing behind.
static real_point3d bot_obj_lead_point(int self_abs, const real_point3d &carrier_pos, const real_point3d &goal_pos,
    float lead_dist)
{
    float gx = goal_pos.x - carrier_pos.x, gy = goal_pos.y - carrier_pos.y;
    float gl = sqrtf(gx * gx + gy * gy);
    if (gl < 2.5f)
        return goal_pos;
    float step = (gl < lead_dist) ? gl : lead_dist;
    gx /= gl;
    gy /= gl;
    // Alternating teams often occupy all odd or all even player slots.
    // Assign flanks by rank within this side, independent of slot parity.
    int rank = 0;
    for (int i = 0; i < self_abs; ++i)
        if (g_obj_players[i].present && g_obj_players[i].side == g_obj_players[self_abs].side)
            ++rank;
    float side_off = ((rank & 1) ? 1.0f : -1.0f) * ((rank & 2) ? 1.35f : 2.65f);
    if (gl < 5.5f)
        side_off *= 0.55f;
    real_point3d lead = {
        carrier_pos.x + gx * step - gy * side_off,
        carrier_pos.y + gy * step + gx * side_off,
        carrier_pos.z + (goal_pos.z - carrier_pos.z) * (step / gl)
    };
    if (g_nav.count > 0) {
        int n = nav_find_nearest(lead, true);
        if (n >= 0 && g_nav.nodes[n].neighbor_count && vec_dist_2d(g_nav.nodes[n].pos, lead) < 3.5f &&
            fabsf(g_nav.nodes[n].pos.z - lead.z) < 1.3f)
            return g_nav.nodes[n].pos;
    }
    return lead;
}

// ---- 1. CTF Craft: Variant Rules & Safe Flag Juggling ----

static bool bot_ctf_flag_at_home_to_score(void)
{
    const c_game_variant *gv = current_game_variant();
    const c_game_engine_base_variant *base = gv ? gv->get_active_variant() : 0;
    const c_game_engine_ctf_variant *v = 0;
    if (base && base->can_be_cast_to(_game_engine_ctf, (const void **)&v) && v)
        return (((unsigned char)v->m_flags.m_storage) & 1) != 0;
    return true; // standard Halo 3 CTF requires own flag at home
}

// Returns true when CTF carrier speed is slower than normal (standard Halo 3 CTF), so flag juggling is faster.
// Returns false for Fast Flag variants (>= 100% carrier speed) where holding the flag is already full speed.
static bool bot_ctf_carrier_slower_than_normal(void)
{
    const c_game_variant *gv = current_game_variant();
    const c_game_engine_base_variant *base = gv ? gv->get_active_variant() : 0;
    const c_game_engine_ctf_variant *v = 0;
    if (base && base->can_be_cast_to(_game_engine_ctf, (const void **)&v) && v) {
        e_player_speed_setting sp = v->get_carrier_traits()->get_movement_traits()->m_speed;
        if (sp >= _e_player_speed_setting_default) // 100% or faster: don't juggle!
            return false;
    }
    return true;
}

// Safety ray check: verifies solid floor exists at +1.8 wu and +3.4 wu ahead along (dir_x, dir_y) so a
// juggled flag is NEVER tossed off a cliff, bridge edge, or into a pit!
static bool bot_ctf_juggle_lane_safe(const real_point3d &my_pos, float dir_x, float dir_y, long my_unit_index)
{
    const float probes[2] = { 1.8f, 3.4f };
    for (int i = 0; i < 2; i++) {
        real_point3d from = { my_pos.x + dir_x * probes[i], my_pos.y + dir_y * probes[i], my_pos.z + 0.55f };
        real_vector3d down = { 0.0f, 0.0f, -1.65f };
        collision_result hit;
        memset(&hit, 0, sizeof(hit));
        if (!collision_test_vector(k_bot_world_solid_flags, false, &from, &down, my_unit_index, NONE, NONE, &hit))
            return false;
        if (hit.type == _collision_result_none)
            return false;
    }
    return true;
}

// Evaluates Halo 3 CTF flag juggling cadence on a carrying bot:
//   Jump forward -> 2 ticks later drop flag (bit 18) -> sprint forward -> immediate Action re-grab!
// Only juggles on open straightaways (> 10 wu from home, no enemies within 14 wu, verified flat floor ahead).
static void bot_ctf_juggle_tick(s_bot_brain &brain, long player_abs, long now_tick, long my_unit_index,
    const real_point3d &my_pos, const real_point3d &goal_pos, bool on_ground, bool in_vehicle,
    bool enemy_close, bool recently_hit, bool *out_jump, bool *out_drop)
{
    *out_jump = false;
    *out_drop = false;
    if (in_vehicle || !bot_ctf_carrier_slower_than_normal()) {
        brain.juggle_drop_tick = 0;
        return;
    }

    // Pending mid-air toss from a juggle jump started 2 ticks ago!
    // (Jump acceptance was already verified by `do_jump` + `(flags & 1)` on tick T.)
    if (brain.juggle_drop_tick > 0 && now_tick >= brain.juggle_drop_tick) {
        brain.juggle_drop_tick = 0;
        if (!enemy_close && vec_dist_2d(my_pos, goal_pos) > 7.0f) {
            *out_drop = true;
            brain.juggle_regrab_until = now_tick + 75; // 2.5s super-urgent self-regrab
            tele_event(now_tick, player_abs, "juggle", (long)(vec_dist_2d(my_pos, goal_pos) * 100.0f), 0);
        }
        return;
    }

    if (!on_ground || enemy_close || recently_hit || now_tick < brain.juggle_next_tick)
        return;
    float d_goal = vec_dist_2d(my_pos, goal_pos);
    if (d_goal < 10.5f || fabsf(goal_pos.z - my_pos.z) > 2.0f)
        return; // near cap plate or climbing stairs/ramps: carry cleanly
    if (brain.leap_kind != 0 || now_tick < brain.leap_until_tick)
        return;

    float gx = goal_pos.x - my_pos.x, gy = goal_pos.y - my_pos.y;
    float gl = sqrtf(gx * gx + gy * gy);
    if (gl < 1.0f)
        return;
    gx /= gl;
    gy /= gl;
    if (!bot_ctf_juggle_lane_safe(my_pos, gx, gy, my_unit_index))
        return;

    // Initiate jump-throw juggle: commit cooldown immediately (every ~3.0s) so we never spam evade jumps!
    *out_jump = true;
    brain.juggle_drop_tick = now_tick + 2;
    brain.juggle_next_tick = now_tick + 90;
}

// ---- 2. Oddball Craft: Smart Drop-to-Fight ----

// Returns true when an Oddball carrier should intentionally drop the skull to win a gunfight and re-grab after.
// Only drops when genuinely pressured (`cur_shield < 0.55` & taking fire) outside 1-hit skull melee range,
// with a loaded firearm and cooldown so carriers don't hot-potato the skull on full shields.
static bool bot_oddball_should_drop(s_bot_brain &brain, long player_abs, long now_tick, int side,
    bool has_enemy, float enemy_dist, bool has_loaded_gun, float cur_shield, bool recently_hit,
    bool teammate_closer_to_enemy)
{
    if (!has_enemy || !has_loaded_gun)
        return false;
    if (now_tick < brain.oddball_drop_until + 180)
        return false; // cooldown (~9s between intentional drops)
    if (enemy_dist < 4.5f || enemy_dist > 13.5f)
        return false; // < 4.5 wu: bash with the 1-hit skull! > 13.5 wu: break LOS behind cover instead
    if (teammate_closer_to_enemy && cur_shield > 0.45f)
        return false; // let our escort handle them while we keep ticking points!
    // Clutch hold: if our side is within 5 seconds of winning, keep holding the skull!
    int ws = world_side_slot(side);
    if (ws >= 0 && g_world.score_to_win > 0 && (g_world.score_to_win - g_world.side_score[ws]) <= 5)
        return false;
    if (cur_shield < 0.55f && recently_hit) {
        brain.oddball_drop_until = now_tick + 90; // 3.0s crisp duel window before re-grabbing
        tele_event(now_tick, player_abs, "obdrop", (long)(enemy_dist * 100.0f), (long)(cur_shield * 100.0f));
        return true;
    }
    return false;
}

// ---- 3. KOTH Craft: Legal Ordered Pre-Rotation & Choke Guarding ----

// Checks whether the hill is about to move (`hill_move_ticks <= 270` = 9s) and, ONLY when the variant uses
// sequential ordered hills (`_area_cycle_in_order`), returns the next ordered hill area.
// NEVER reads or cheats random next hills (`_area_cycle_random`)!
static const c_area *bot_king_next_ordered_hill(long *out_ticks_left, bool *out_is_random)
{
    if (out_ticks_left) *out_ticks_left = -1;
    if (out_is_random) *out_is_random = false;
    s_game_engine_globals *ge = game_engine_globals;
    if (!ge || ge->game_engine_index != _game_engine_king)
        return 0;
    const c_game_variant *gv = current_game_variant();
    const c_game_engine_base_variant *base = gv ? gv->get_active_variant() : 0;
    const c_game_engine_king_variant *kv = 0;
    if (!base || !base->can_be_cast_to(_game_engine_king, (const void **)&kv) || !kv)
        return 0;
    if (kv->m_moving_hill == 0)
        return 0; // stationary hill
    long ticks_left = ge->king().hill_move_ticks;
    if (out_ticks_left) *out_ticks_left = ticks_left;
    if (kv->m_moving_hill_order != _area_cycle_in_order) {
        if (out_is_random) *out_is_random = true;
        return 0; // random hill order: NEVER cheat RNG!
    }
    c_area_set<c_area, 10> &set = ge->king().areas;
    long n = set.m_area_count;
    if (n <= 1 || n > 10)
        return 0;
    long cur_idx = -1;
    for (long i = 0; i < n; i++) {
        if (set.m_areas[i].m_object_index != NONE && set.m_areas[i].is_selected()) {
            cur_idx = i;
            break;
        }
    }
    if (cur_idx < 0)
        return 0;
    const c_area &next_a = set.m_areas[(cur_idx + 1) % n];
    return (next_a.m_object_index != NONE) ? &next_a : 0;
}

// ---- 4. Infection Craft: Cohesive Survivor Stronghold & Smart Zombie Targets ----

static real_point3d g_inf_stronghold_pos = { 0.0f, 0.0f, 0.0f };
static long g_inf_stronghold_tick = -1000;
static bool g_inf_stronghold_valid = false;

// Picks one shared high-ground / defensible stronghold for Infection survivors (respecting any live human
// survivor's chosen hold area!) so survivors hold crossfire together instead of fleeing solo into corners.
static bool bot_infection_stronghold(const game_engine_infection_state &inf, long now_tick, real_point3d *out_pos)
{
    if (g_inf_stronghold_valid && now_tick >= g_inf_stronghold_tick && now_tick - g_inf_stronghold_tick < 300) {
        *out_pos = g_inf_stronghold_pos;
        return true;
    }
    g_inf_stronghold_tick = now_tick;
    g_inf_stronghold_valid = false;

    // Anchor around live human survivor if present; otherwise survivor centroid.
    real_point3d anchor = { 0.0f, 0.0f, 0.0f };
    int surv_n = 0;
    bool has_human = false;
    for (int p = 0; p < 16; p++) {
        const s_obj_player &o = g_obj_players[p];
        if (!o.present || !o.alive || (inf.zombies & (1 << p)) != 0)
            continue;
        if (!o.bot && !has_human) {
            anchor = o.pos;
            has_human = true;
            surv_n = 1;
            break;
        }
        anchor.x += o.pos.x;
        anchor.y += o.pos.y;
        anchor.z += o.pos.z;
        surv_n++;
    }
    if (surv_n <= 0)
        return false;
    if (!has_human) {
        anchor.x /= (float)surv_n;
        anchor.y /= (float)surv_n;
        anchor.z /= (float)surv_n;
    }

    if (g_nav.count <= 0) {
        g_inf_stronghold_pos = anchor;
        g_inf_stronghold_valid = true;
        *out_pos = anchor;
        return true;
    }

    int best = -1;
    float best_score = -1e9f;
    int step = (g_nav.count > 180) ? (g_nav.count / 140) : 1;
    if (step < 1) step = 1;
    for (int i = 0; i < g_nav.count; i += step) {
        const s_bot_waypoint &wp = g_nav.nodes[i];
        if (wp.kind == 5 || wp.neighbor_count < 2)
            continue;
        float d = vec_dist_2d(wp.pos, anchor);
        if (d > (has_human ? 12.0f : 26.0f))
            continue;
        // High vantage + modest chokepoint connectivity (2..5 exits, not wide-open middle) + elevation!
        float score = -d * 0.18f + wp.pos.z * 0.65f;
        if (g_nav.vantage_ready)
            score += clampf(wp.vantage, -1.0f, 4.0f) * 2.2f;
        if (wp.neighbor_count >= 2 && wp.neighbor_count <= 5)
            score += 2.0f; // defensible choke rather than 8-way exposed plaza
        if (score > best_score) {
            best_score = score;
            best = i;
        }
    }
    if (best >= 0) {
        g_inf_stronghold_pos = g_nav.nodes[best].pos;
        g_inf_stronghold_valid = true;
        *out_pos = g_inf_stronghold_pos;
        return true;
    }
    return false;
}
