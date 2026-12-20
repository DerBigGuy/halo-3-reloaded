// ---- Combat Micro-Tactics: Grenades, Equipment, Melee Footsies & Peek Helpers ----
// (Included by mp_bots.cpp inside its anonymous namespace; not compiled on its own.)
//
// Everything in this file is 100% tag-driven (zero tag-name string matching):
//   - Grenade types (Frag, Plasma, Spike, Firebomb) are read from global_game_globals->grenades[0..3]
//     projectile tags, and thrown along real ballistic trajectories via projectile_aim_ballistic().
//   - Equipment & powerups (Overshield, Active Camo, Regenerator, Trip Mine, Radar Jammer, Flare,
//     Power Drain, Bubble Shield, Deployable Cover, Grav Lift) are classified from s_equipment_definition
//     equipment_types[0..8], ai_flags, and spawner target definitions.
//   - Melee footsies separate Energy Sword lunge-range discipline from Gravity Hammer bait-and-punish
//     and objective-carrier evasion.

// ============================================================================
// 1. Tag-Driven Grenade Classification & Ballistic Throwing
// ============================================================================

enum e_bot_grenade_kind {
    _bot_nade_unknown = 0,
    _bot_nade_frag,      // bounces off surfaces, fuse -> floor bounce, corner-bank, cover flush
    _bot_nade_plasma,    // sticks to players/vehicles -> direct stick, anti-vehicle
    _bot_nade_spike,     // brute_grenade block -> sticks to walls/players with directional cone
    _bot_nade_firebomb,  // impact detonation -> instant area denial, cluster punish, rush stop
};

struct s_bot_grenade_info {
    bool valid;
    int kind;
    float speed;
    float gravity_scale;
    float radius;
    bool sticky;
    bool impact_detonate;
};

static s_bot_grenade_info bot_grenade_info(short slot)
{
    s_bot_grenade_info info;
    memset(&info, 0, sizeof(info));
    info.kind = _bot_nade_frag;
    info.speed = 8.2f;
    info.gravity_scale = 1.0f;
    info.radius = 2.6f;

    if (slot < 0 || slot >= 4 || !global_game_globals)
        return info;
    if (slot >= global_game_globals->grenades.count())
        return info;
    const s_grenade_definition *gd = &((const s_grenade_definition *)global_game_globals->grenades.address)[slot];
    if (!gd || gd->projectile.index == NONE)
        return info;
    const projectile_definition *pd = (const projectile_definition *)tag_get(0, gd->projectile.index);
    if (!pd)
        return info;

    info.valid = true;
    float spd = (pd->multiplayer_velocity > 0.5f && pd->multiplayer_velocity < 100.0f)
        ? pd->multiplayer_velocity
        : ((pd->initial_velocity > 0.5f && pd->initial_velocity < 100.0f) ? pd->initial_velocity : 8.2f);
    info.speed = clampf(spd, 5.5f, 14.0f);
    info.gravity_scale = (pd->air_gravity_scale > 0.05f && pd->air_gravity_scale < 5.0f) ? pd->air_gravity_scale : 1.0f;

    if (pd->detonation_damage.index != NONE) {
        const s_damage_effect_definition *de = (const s_damage_effect_definition *)tag_get(0, pd->detonation_damage.index);
        if (de && de->radius.upper > 0.5f && de->radius.upper < 15.0f)
            info.radius = de->radius.upper;
    }

    // Inspect material responses (3 = attach/stick, 4/5 = bounce/reflect, 0/1 = impact detonate).
    bool has_attach = false;
    bool has_bounce = false;
    if (pd->responses.count > 0 && pd->responses.address) {
        long rcount = pd->responses.count < 128 ? pd->responses.count : 128;
        const unsigned char *base = (const unsigned char *)pd->responses.address;
        for (long ri = 0; ri < rcount; ri++) {
            const s_projectile_material_response_definition *mr =
                (const s_projectile_material_response_definition *)(base + ri * 64);
            if (mr->response == 3 || mr->potential_response == 3)
                has_attach = true;
            if (mr->response == 4 || mr->response == 5)
                has_bounce = true;
        }
    }

    if (pd->brute_grenade.count > 0) {
        info.kind = _bot_nade_spike;
        info.sticky = true;
    } else if (has_attach) {
        info.kind = _bot_nade_plasma;
        info.sticky = true;
    } else if (!has_bounce || (pd->detonation_timer <= 0.15f && (pd->timer_start == 3 || pd->lifetime_minimum <= 0.15f))) {
        info.kind = _bot_nade_firebomb;
        info.impact_detonate = true;
    } else {
        info.kind = _bot_nade_frag;
    }
    return info;
}

// Pick the best grenade slot the unit currently carries for the situation.
// sit: 0 = open duel / direct, 1 = cover flush / corner bounce, 2 = anti-vehicle, 3 = cluster / retreat denial.
static short bot_pick_grenade_slot(const unit_datum *my_unit, int sit, s_bot_grenade_info *out_info)
{
    static const int k_pref[4][4] = {
        { _bot_nade_plasma,   _bot_nade_spike,    _bot_nade_firebomb, _bot_nade_frag     }, // 0: direct stick/duel
        { _bot_nade_frag,     _bot_nade_firebomb, _bot_nade_spike,    _bot_nade_plasma   }, // 1: cover flush / bounce
        { _bot_nade_plasma,   _bot_nade_spike,    _bot_nade_firebomb, _bot_nade_frag     }, // 2: anti-vehicle
        { _bot_nade_firebomb, _bot_nade_frag,     _bot_nade_spike,    _bot_nade_plasma   }, // 3: cluster / retreat
    };
    if (sit < 0 || sit > 3)
        sit = 0;

    short best_slot = -1;
    int best_rank = 99;
    s_bot_grenade_info best_info;
    memset(&best_info, 0, sizeof(best_info));

    for (short s = 0; s < 4; s++) {
        if (my_unit->unit.grenade_counts[s] <= 0)
            continue;
        s_bot_grenade_info gi = bot_grenade_info(s);
        int rank = 4;
        for (int r = 0; r < 4; r++) {
            if (gi.kind == k_pref[sit][r]) {
                rank = r;
                break;
            }
        }
        if (rank < best_rank) {
            best_rank = rank;
            best_slot = s;
            best_info = gi;
        }
    }
    if (out_info)
        *out_info = best_info;
    return best_slot;
}

// Solve a real ballistic throw arc from `origin` to `target` using Halo 3's own projectile_aim_ballistic().
static bool bot_solve_grenade_arc(const s_bot_grenade_info &gi, const real_point3d &origin, const real_point3d &target,
    float *out_yaw, float *out_pitch, float *out_time)
{
    real_vector3d aim_vec = { 1.0f, 0.0f, 0.0f };
    float min_speed = 0.0f;
    float res_speed = 0.0f;
    float res_time = 0.0f;
    bool ok = projectile_aim_ballistic(gi.speed, gi.gravity_scale, &origin, &target, &min_speed, 0, 0, false,
        &aim_vec, &res_speed, &res_time, 0, 0, 0);
    if (!ok) {
        // Slightly out of low-arc speed: try a tiny speed margin (still realistic pitch) only if within 15%.
        if (min_speed > 0.5f && min_speed <= gi.speed * 1.12f) {
            ok = projectile_aim_ballistic(min_speed + 0.05f, gi.gravity_scale, &origin, &target, 0, 0, 0, false,
                &aim_vec, &res_speed, &res_time, 0, 0, 0);
        }
    }
    if (!ok)
        return false;
    float hlen = sqrtf(aim_vec.i * aim_vec.i + aim_vec.j * aim_vec.j);
    if (hlen < 0.001f)
        return false;
    float pitch = atan2f(aim_vec.k, hlen);
    if (pitch < -1.15f || pitch > 1.15f)
        return false;
    *out_yaw = wrap_yaw(atan2f(aim_vec.j, aim_vec.i));
    *out_pitch = pitch;
    if (out_time)
        *out_time = clampf(res_time, 0.1f, 3.0f);
    return true;
}

// When flushing an enemy who ducked behind a corner, find a visible bank point (floor/wall opening) that has
// clear sight to both the bot and the hiding enemy so a Frag bounces cleanly around the corner.
static bool bot_find_frag_bank_point(const real_point3d &my_eye, const real_point3d &hidden_pos, long ignore_unit,
    real_point3d *out_bank)
{
    real_point3d target_mid = { hidden_pos.x, hidden_pos.y, hidden_pos.z + 0.40f };
    real_vector3d direct = { target_mid.x - my_eye.x, target_mid.y - my_eye.y, target_mid.z - my_eye.z };
    // If direct line is already clear, throw straight at feet!
    if (!bot_ray_solid(my_eye, direct, ignore_unit, 0)) {
        *out_bank = hidden_pos;
        out_bank->z += 0.08f;
        return true;
    }

    float dx = hidden_pos.x - my_eye.x, dy = hidden_pos.y - my_eye.y;
    float dlen = sqrtf(dx * dx + dy * dy);
    if (dlen < 1.0f)
        return false;
    float rx = -dy / dlen, ry = dx / dlen; // perpendicular to line of sight

    static const float k_side_offs[6] = { 1.3f, -1.3f, 2.3f, -2.3f, 3.3f, -3.3f };
    static const float k_back_offs[2] = { 0.0f, -1.0f };
    float fx = dx / dlen, fy = dy / dlen;

    for (int bi = 0; bi < 2; bi++) {
        for (int si = 0; si < 6; si++) {
            real_point3d cand = {
                hidden_pos.x + rx * k_side_offs[si] + fx * k_back_offs[bi],
                hidden_pos.y + ry * k_side_offs[si] + fy * k_back_offs[bi],
                hidden_pos.z + 0.45f
            };
            real_vector3d from_me = { cand.x - my_eye.x, cand.y - my_eye.y, cand.z - my_eye.z };
            if (bot_ray_solid(my_eye, from_me, ignore_unit, 0))
                continue;
            real_vector3d to_foe = { target_mid.x - cand.x, target_mid.y - cand.y, target_mid.z - cand.z };
            if (bot_ray_solid(cand, to_foe, ignore_unit, 0))
                continue;
            // Drop candidate down to floor height so the frag bounces off the floor/wall cleanly.
            real_vector3d down = { 0.0f, 0.0f, -1.8f };
            float ft = 1.0f;
            if (bot_ray_solid(cand, down, ignore_unit, &ft))
                cand.z = cand.z - ft * 1.8f + 0.12f;
            *out_bank = cand;
            return true;
        }
    }
    return false;
}

// ============================================================================
// 2. Tag-Driven Equipment Classification, Intentional Use & Pickup Seeking
// ============================================================================

#include "bot_equipment.inl"

// Find a worthwhile powerup (Overshield/Camo) or deployable equipment on the map, including multi-floor
// routes for powerups and high-value equipment (Bubble Shield, Regenerator, Power Drain).
static bool find_equipment_worth_taking(int self_abs, int side, const real_point3d &my_pos, float max_dist,
    bool has_held_equipment, const real_point3d *ignore_pos, real_point3d *out_pos, float *out_value,
    bool *out_is_powerup)
{
    s_data_array *objs = tls_object_header_data();
    if (!objs || !objs->data)
        return false;
    float best_score = 0.0f;
    bool found = false;
    long limit = objs->first_unallocated;
    if (limit > 2048) limit = 2048;
    for (long i = 0; i < limit; i++) {
        const s_object_header *hdr = (const s_object_header *)((const unsigned char *)objs->data + i * objs->size);
        if (!hdr || hdr->identifier == 0 || !hdr->datum || hdr->object_type != _object_type_equipment)
            continue;
        const equipment_datum *eq = (const equipment_datum *)hdr->datum;
        if (eq->item.object.parent_object_index != NONE)
            continue;
        if (eq->item.object.m_damage_flags.test(_object_damage_body_depleted_bit))
            continue;
        long eq_index = ((long)(unsigned short)hdr->identifier << 16) | (i & 0xFFFF);
        // Skip already deployed/active equipment on the ground (e.g. live trip mine or active regenerator!).
        if (eq->activation_time != -1 || eq->charges_used > 0)
            continue;
        if (equipment_active_fraction(eq_index) > 0.001f)
            continue;

        s_bot_equip_info ei = bot_classify_equipment(eq->item.object.definition_index);
        if (!ei.valid || ei.is_grenade || ei.kind == _bot_equip_unknown)
            continue;
        // Powerups auto-pickup even if already holding an equipment; deployables only if slot is empty.
        if (!ei.is_powerup && has_held_equipment)
            continue;

        const real_point3d &p = eq->item.object.position;
        float d2d = vec_dist_2d(my_pos, p);
        float dz = fabsf(p.z - my_pos.z);
        float eff_d = d2d + dz * 1.35f;
        bool strong_eq = (ei.kind == _bot_equip_bubble_shield || ei.kind == _bot_equip_regenerator ||
            ei.kind == _bot_equip_power_drain);
        float max_dz = ei.is_powerup ? 8.5f : (strong_eq ? 4.8f : 1.8f);
        if (eff_d > max_dist || dz > max_dz)
            continue;
        if (ignore_pos && vec_dist_sq(*ignore_pos, p) < 1.0f)
            continue;
        // Multi-floor items must sit near a valid nav node so bots don't route toward an unreachable drop.
        if (dz > 1.5f && g_nav.count > 0) {
            int nn = nav_find_nearest(p);
            if (nn < 0 || vec_dist(p, g_nav.nodes[nn].pos) > 4.5f)
                continue;
        }
        // Don't send a second teammate racing across floors for the exact same pickup!
        bool mate_claimed = false;
        for (int b = 0; b < 16; b++) {
            if (b == self_abs || !g_brains[b].alive || g_brains[b].side != side)
                continue;
            if (g_brains[b].pickup_wanted && vec_dist_sq(g_brains[b].pickup_spot, p) < 4.0f) {
                mate_claimed = true;
                break;
            }
        }
        if (mate_claimed && !ei.is_powerup)
            continue;

        // Powerups are worth crossing floors/rooms for; strong deployables worth a mid detour.
        float reach_cap = ei.is_powerup ? 34.0f : (strong_eq ? 18.0f : (5.0f + 7.5f * clampf(ei.pickup_value, 0.0f, 1.0f)));
        if (eff_d > reach_cap)
            continue;
        float score = ei.pickup_value / (eff_d + 2.0f);
        if (mate_claimed)
            score *= 0.45f;
        if (score > best_score) {
            best_score = score;
            *out_pos = p;
            if (out_value)
                *out_value = ei.pickup_value;
            if (out_is_powerup)
                *out_is_powerup = ei.is_powerup;
            found = true;
        }
    }
    return found;
}

// Per-type intentional equipment deployment. Returns true when the bot should activate equipment this tick,
// and optionally adjusts yaw/pitch for thrown equipment (Power Drain, Flare, Deployable Cover).
struct s_bot_equip_ctx {
    long now_tick;
    real_point3d my_pos;
    real_point3d my_eye;
    float cur_shield;
    float cur_body;
    bool has_enemy;
    real_point3d enemy_pos;
    float enemy_dist;
    float enemy_shield;
    bool enemy_in_vehicle;
    bool enemy_melee_only;
    bool enemy_explosive;
    int enemies_visible;
    int enemies_clustered;
    bool dodging_hazard;
    bool retreating;
    bool recently_hit;
    bool in_objective_area;
    bool carrying_objective;
    bool has_radar_contact;
    float radar_dist;
    bool has_nav_target;
    real_point3d nav_target;
    long ignore_unit;
};

static bool bot_eval_equipment_use(const s_bot_equip_info &ei, const s_bot_equip_ctx &c,
    float *io_yaw, float *io_pitch, bool *out_adjust_aim)
{
    if (out_adjust_aim)
        *out_adjust_aim = false;
    if (!ei.valid)
        return false;

    auto wall_ahead = [&](float yaw, float dist) -> bool {
        real_vector3d ray = { cosf(yaw) * dist, sinf(yaw) * dist, 0.0f };
        return bot_ray_solid(c.my_eye, ray, c.ignore_unit, 0);
    };

    switch (ei.kind) {
    case _bot_equip_bubble_shield: {
        // Life-saving dome: shields broken/low under fire (not point-blank where enemy just walks in),
        // or dodging an imminent grenade/rocket, or holding/carrying an objective under heavy fire.
        if (c.dodging_hazard && c.cur_shield <= 0.65f)
            return true;
        if (c.has_enemy && c.enemy_explosive && c.enemy_dist < 12.0f && c.cur_shield <= 0.55f)
            return true;
        if ((c.in_objective_area || c.carrying_objective) && c.cur_shield <= 0.42f && (c.has_enemy || c.recently_hit))
            return true;
        if (c.cur_shield <= 0.25f && (c.recently_hit || c.enemies_visible >= 1)) {
            if (!c.has_enemy || c.enemy_dist >= 2.2f)
                return true;
        }
        return false;
    }

    case _bot_equip_deploy_cover: {
        // Place shield wall facing a ranged shooter when shields drop.
        if (!c.has_enemy || c.enemy_dist < 3.5f || c.enemy_dist > 22.0f)
            return false;
        if (c.cur_shield > 0.45f && !c.in_objective_area)
            return false;
        if (c.cur_shield > 0.65f)
            return false;
        float yaw = wrap_yaw(atan2f(c.enemy_pos.y - c.my_pos.y, c.enemy_pos.x - c.my_pos.x));
        if (wall_ahead(yaw, 1.8f))
            return false;
        *io_yaw = yaw;
        *io_pitch = -0.10f;
        if (out_adjust_aim)
            *out_adjust_aim = true;
        return true;
    }

    case _bot_equip_regenerator: {
        // Drop shield-healing field when hurt in cover, holding an objective, or in a mid-range duel —
        // never right next to a point-blank enemy who would get healed by it too!
        if (c.has_enemy && c.enemy_dist < 2.4f)
            return false;
        if (c.cur_shield <= 0.38f && (c.retreating || c.in_objective_area || (c.has_enemy && c.enemy_dist < 14.0f)))
            return true;
        if (c.in_objective_area && c.cur_shield <= 0.60f && c.recently_hit)
            return true;
        return false;
    }

    case _bot_equip_power_drain: {
        // Throw toward enemy vehicles, clusters, or full-shield foes at safe throw distance (don't drain self!).
        if (!c.has_enemy)
            return false;
        float min_d = clampf(ei.radius * 0.85f, 2.6f, 4.0f);
        float max_d = (ei.throw_dist > 2.0f) ? clampf(ei.throw_dist, 7.0f, 11.5f) : 9.5f;
        if (c.enemy_dist < min_d || c.enemy_dist > max_d)
            return false;
        bool good_target = c.enemy_in_vehicle || c.enemies_clustered >= 2 ||
            (c.enemy_shield >= 0.55f && c.cur_shield <= 0.65f);
        if (!good_target)
            return false;
        float yaw = wrap_yaw(atan2f(c.enemy_pos.y - c.my_pos.y, c.enemy_pos.x - c.my_pos.x));
        if (wall_ahead(yaw, 1.8f))
            return false;
        *io_yaw = yaw;
        *io_pitch = clampf(atan2f((c.enemy_pos.z + 0.35f) - c.my_eye.z, c.enemy_dist) + c.enemy_dist * 0.032f, -0.5f, 0.85f);
        if (out_adjust_aim)
            *out_adjust_aim = true;
        return true;
    }

    case _bot_equip_trip_mine: {
        // Drop defensively against oncoming vehicles, pursuers while retreating, or while guarding an objective.
        if (c.has_enemy && c.enemy_in_vehicle && c.enemy_dist > 3.0f && c.enemy_dist < 11.0f)
            return true;
        if (c.retreating && c.has_enemy && c.enemy_dist > 2.8f && c.enemy_dist < 8.5f)
            return true;
        if (c.in_objective_area && (!c.has_enemy || c.enemy_dist > 4.5f) && c.has_radar_contact && c.radar_dist < 10.0f)
            return true;
        return false;
    }

    case _bot_equip_radar_jammer: {
        // Deploy when flanking / pushing into radar range or breaking pursuit while retreating.
        if (c.retreating && c.has_enemy && c.enemy_dist < 11.0f)
            return true;
        if ((c.in_objective_area || c.carrying_objective) && (c.has_enemy || (c.has_radar_contact && c.radar_dist < 11.0f)))
            return true;
        if (!c.has_enemy && c.has_radar_contact && c.radar_dist > 3.5f && c.radar_dist < 11.0f)
            return true;
        return false;
    }

    case _bot_equip_flare: {
        // Throw toward enemies when outnumbered or shields low to blind pushers.
        if (!c.has_enemy || c.enemy_dist < 2.8f || c.enemy_dist > 9.5f)
            return false;
        if (c.enemies_visible < 2 && c.cur_shield > 0.35f)
            return false;
        float yaw = wrap_yaw(atan2f(c.enemy_pos.y - c.my_pos.y, c.enemy_pos.x - c.my_pos.x));
        if (wall_ahead(yaw, 1.8f))
            return false;
        *io_yaw = yaw;
        *io_pitch = clampf(atan2f((c.enemy_pos.z + 0.4f) - c.my_eye.z, c.enemy_dist) + c.enemy_dist * 0.025f, -0.4f, 0.7f);
        if (out_adjust_aim)
            *out_adjust_aim = true;
        return true;
    }

    case _bot_equip_grav_lift: {
        // Use defensively to launch/disrupt a rushing Sword/Hammer attacker, or to reach elevated ground.
        if (c.has_enemy && c.enemy_melee_only && c.enemy_dist > 1.8f && c.enemy_dist < 5.0f)
            return true;
        if (c.has_nav_target && !c.has_enemy) {
            float hdist = vec_dist_2d(c.my_pos, c.nav_target);
            float dz = c.nav_target.z - c.my_pos.z;
            if (dz > 1.6f && dz < 4.5f && hdist > 1.5f && hdist < 6.0f && !wall_ahead(*io_yaw, 2.0f))
                return true;
        }
        return false;
    }

    case _bot_equip_powerup_os:
    case _bot_equip_powerup_camo:
    case _bot_equip_powerup_other:
        // If a powerup is ever held in slot rather than instant-activated, use it when entering combat or hurt.
        return (c.has_enemy && c.enemy_dist < 16.0f) || c.cur_shield <= 0.55f;

    default:
        // Unknown custom equipment: safe defensive fallback.
        return (c.cur_shield <= 0.18f && c.has_enemy && c.enemy_dist < 10.0f);
    }
}

// ============================================================================
// 3. Melee & Grifball Footsies Movement
// ============================================================================

// Computes tactical combat movement (move_fwd, move_left, and optional jump trigger) when holding a
// melee-only weapon (Energy Sword, Gravity Hammer, or Flag/Bomb/Oddball), replacing mindless W-keying.
static void bot_melee_footsies_move(long now_tick, s_bot_brain &brain, const s_bot_skill_profile &skill,
    const s_bot_weapon_use &my_use, const s_bot_weapon_use &enemy_use,
    float enemy_dist, float enemy_facing, float cur_shield, bool under_fire, bool blade,
    float *out_fwd, float *out_left, bool *out_want_jump)
{
    *out_want_jump = false;
    bool on_cooldown = (now_tick < brain.melee_cooldown_tick);
    // (`blade`: a sword, played by the game's lunge rule. The lunge wants the target close to the crosshair, so the
    // last few steps are straight at them, not round them.)
    bool enemy_hammer = (enemy_use.valid && enemy_use.melee_class == _bot_melee_hammer);
    bool enemy_sword = (enemy_use.valid && enemy_use.melee_class == _bot_melee_sword);
    bool enemy_looking = (enemy_facing > 0.30f);

    // Objective weapon (Flag, Bomb, Oddball): evade wide rather than W-keying into guns; only step in at arm's reach.
    if (my_use.melee_class == _bot_melee_objective) {
        if (enemy_dist < 1.6f) {
            *out_fwd = 0.75f;
            *out_left = (float)brain.strafe_dir * 0.70f;
        } else {
            *out_fwd = (cur_shield < 0.35f) ? -0.55f : 0.25f;
            *out_left = (float)brain.strafe_dir * 1.0f;
            if (under_fire && enemy_dist < 7.0f && bot_rand_float() < 0.08f * skill.jump_combat_chance)
                *out_want_jump = true;
        }
        return;
    }

    // Back-smack / unaware enemy: close cleanly and fast without wasting time on lateral feints!
    if (enemy_facing < -0.35f && !on_cooldown) {
        *out_fwd = 1.0f;
        *out_left = (float)brain.strafe_dir * 0.15f;
        return;
    }

    // Post-swing recovery cooldown: step sideways/back out of counter-swing range instead of face-tanking!
    if (blade && on_cooldown && enemy_sword && enemy_dist < 3.6f) {
        // Sword against sword: stepping back does not get out of a lunge, and turning side-on gives up the answer
        // to it. Stay facing them and keep at it.
        *out_fwd = 0.55f;
        *out_left = (float)brain.strafe_dir * 0.20f;
        return;
    }
    if (on_cooldown && enemy_dist < 3.6f) {
        *out_fwd = (enemy_hammer || enemy_sword) ? -0.55f : -0.25f;
        *out_left = (float)brain.strafe_dir * 1.0f;
        if (enemy_hammer && enemy_dist < 2.8f && bot_rand_float() < 0.18f * skill.jump_combat_chance)
            *out_want_jump = true;
        return;
    }

    // Enemy holding Gravity Hammer (Grifball & Hammer duels): bait-and-punish + lateral arc + jump-evade!
    if (enemy_hammer && enemy_looking && enemy_dist >= 1.7f && enemy_dist <= 4.3f) {
        if (now_tick >= brain.melee_bait_until_tick) {
            // Alternate brief bait-step-in (0.35..0.55s) with crisp sidestep/back-angle feint (0.30..0.50s).
            brain.melee_bait_phase = (brain.melee_bait_phase == 0) ? 1 : 0;
            if (brain.melee_bait_phase == 1) {
                brain.strafe_dir = -brain.strafe_dir;
                brain.melee_bait_until_tick = now_tick + 9 + (long)(bot_rand() % 7u);
            } else {
                brain.melee_bait_until_tick = now_tick + 11 + (long)(bot_rand() % 7u);
            }
        }
        if (brain.melee_bait_phase == 1 && enemy_dist < 3.4f) {
            // Feint / sidestep just outside Hammer lethal shockwave to bait a whiffed swing!
            *out_fwd = (enemy_dist < 2.6f) ? -0.55f : -0.15f;
            *out_left = (float)brain.strafe_dir * 1.0f;
            if (enemy_dist < 2.7f && bot_rand_float() < 0.12f * skill.jump_combat_chance)
                *out_want_jump = true;
            return;
        }
        // Punish / closing phase: curved lateral approach (harder for Hammer to center) + occasional hop-over.
        *out_fwd = (my_use.melee_class == _bot_melee_sword) ? 0.78f : 0.72f;
        *out_left = (float)brain.strafe_dir * 0.85f;
        if (enemy_dist > 1.8f && enemy_dist < 3.0f && bot_rand_float() < 0.09f * skill.jump_combat_chance)
            *out_want_jump = true;
        return;
    }

    // Sword lunge-range discipline or Hammer vs ranged/Sword:
    // Close along an evasive diagonal (weaving to dodge shots) and tighten into strike distance cleanly.
    float strike_edge = (my_use.melee_lunge > 1.2f) ? my_use.melee_lunge : 2.0f;
    if (blade && enemy_dist <= strike_edge + 1.6f) {
        *out_fwd = 1.0f;
        *out_left = (float)brain.strafe_dir * (enemy_dist > strike_edge + 0.6f ? 0.30f : 0.12f);
    } else if (enemy_dist > strike_edge + 0.6f) {
        *out_fwd = 0.88f;
        *out_left = (float)brain.strafe_dir * (under_fire ? 0.88f : 0.68f);
        if (under_fire && enemy_dist < 8.0f && bot_rand_float() < 0.07f * skill.jump_combat_chance)
            *out_want_jump = true;
    } else if (my_use.melee_class == _bot_melee_hammer && enemy_dist < 1.35f) {
        // Hammer optimal shockwave zone is ~1.5..2.0 wu; don't walk inside the enemy's chest!
        *out_fwd = -0.25f;
        *out_left = (float)brain.strafe_dir * 0.90f;
    } else {
        // Inside strike window: crisp diagonal angle into the swing/lunge.
        *out_fwd = 0.75f;
        *out_left = (float)brain.strafe_dir * 0.65f;
    }
}
