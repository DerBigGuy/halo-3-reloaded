// Deciding what to do between fights, and sticking to it. (Part of mp_bots.cpp, which includes this file. It is not
// compiled on its own.)
//
// A player sizes things up, makes up his mind, does it, and thinks again when it is done, when it is plainly not
// working, or when something new comes up. Before this, a bot worked out where to go afresh every tick from whatever
// it heard, saw on its tracker or remembered at that moment, so it set off one way, turned back the next second,
// and between fights got nothing done. Now, out of a fight, it has a plan:
//   hunt        after an enemy who got away: where he was last seen, by the bot or by a teammate, and on the way he
//               was going. Kept up for a good while (longer if he was nearly dead).
//   support     to a teammate's fight: not to stand beside him, but to a spot off to one side of his enemy, so the
//               enemy is caught between the two.
//   push        to where the side last saw an enemy.
//   investigate to gunfire it heard.
//   relocate    away from an enemy vehicle it can do nothing to: somewhere out of its sight.
// Each is weighed against the others (and against carrying on as it is) when it has none, every four seconds while
// it has one, at once when it loses sight of the enemy it was fighting, and when the plan ends: got there, gave up
// (no nearer in six seconds), or no longer makes sense (the enemy dead, the teammate's fight over). The plan in hand
// counts for more than a new one that is about as good, so it does not swap back and forth between two.
//
// What it goes by is what its side knows: where each enemy was last seen by anyone on the side, and who on the side
// is shooting at whom (anyone firing at an enemy in front of them, people included). That is what players call out
// to each other; nothing here tells a bot where an enemy is that nobody on its side has seen.

enum {
    _plan_none = 0,
    _plan_hunt,
    _plan_support,
    _plan_push,
    _plan_investigate,
    _plan_relocate,
    _plan_control, // rotate to contest / grab a power weapon, powerup (OS/Camo), or strong equipment pad
};

// ---- What the side knows ----
struct s_plan_sighting {
    real_point3d pos;
    long tick; // 0: never
    bool weak;
};
struct s_plan_fight {
    int enemy;            // who this player is shooting at (-1 none)
    real_point3d enemy_pos;
    long tick;
};
static s_plan_sighting g_plan_seen[18][16]; // [side slot][enemy]
static s_plan_fight g_plan_fights[16];      // [player]
static long g_plan_tick = -1, g_plan_scan_tick = -1;

// Sides that share what they see: teams (0..15), and the two sides of Infection or Juggernaut. -1: a free-for-all,
// where nobody shares anything.
static int plan_side_slot(int side)
{
    if (side >= 0 && side < 16)
        return side;
    if (side == 100 || side == 101)
        return 16 + (side - 100);
    return -1;
}

static void plan_note_sighting(int side, int enemy, const real_point3d &pos, long now_tick, bool weak)
{
    int slot = plan_side_slot(side);
    if (slot < 0 || enemy < 0 || enemy >= 16)
        return;
    s_plan_sighting &s = g_plan_seen[slot][enemy];
    s.pos = pos;
    s.tick = now_tick > 0 ? now_tick : 1;
    s.weak = weak;
}

// True only when player slot `p` is present, has a live (non-hidden, non-dead) unit.
// (In Halo 3, player_datum::unit_index can stay attached to a dying/ragdolling corpse for ~10-15 ticks.)
static bool plan_player_alive(int p)
{
    if (p < 0 || p >= 16 || !g_obj_players[p].present || !g_obj_players[p].alive || g_obj_players[p].unit == NONE)
        return false;
    const object_datum *o = (const object_datum *)object_try_and_get_unsafe_and_verify_type(
        g_obj_players[p].unit, _object_mask_unit);
    if (!o || (o->flags & 1) != 0 || (o->damage_flags & (1 << 2)) != 0)
        return false;
    return true;
}

// The freshest the side knows of an enemy near a place: someone a teammate saw within `range` of it in the last
// `max_age` ticks. (What a defender goes by: the attack is coming from there.)
static bool plan_side_threat_near(int side, const real_point3d &place, float range, long now_tick, long max_age,
    real_point3d *out)
{
    int slot = plan_side_slot(side);
    if (slot < 0)
        return false;
    long best_tick = 0;
    for (int e = 0; e < 16; e++) {
        const s_plan_sighting &s = g_plan_seen[slot][e];
        if (s.tick <= 0 || now_tick - s.tick > max_age || s.tick <= best_tick)
            continue;
        if (!plan_player_alive(e))
            continue;
        if (vec_dist_2d(s.pos, place) > range)
            continue;
        best_tick = s.tick;
        *out = s.pos;
    }
    return best_tick > 0;
}

// Who is shooting at whom, a few times a second: anyone holding the trigger with an enemy in front of them and in
// plain view. (Bots and people alike: a person on the side is a teammate like any other.)
static void plan_scan_fights(long now_tick)
{
    if (now_tick < g_plan_tick) {
        memset(g_plan_seen, 0, sizeof(g_plan_seen));
        memset(g_plan_fights, 0, sizeof(g_plan_fights));
        g_plan_scan_tick = -1;
    }
    g_plan_tick = now_tick;
    if (g_plan_scan_tick >= 0 && now_tick - g_plan_scan_tick < 6 && now_tick >= g_plan_scan_tick)
        return;
    g_plan_scan_tick = now_tick;
    for (int p = 0; p < 16; p++) {
        if (g_plan_fights[p].tick != 0 &&
            (now_tick < g_plan_fights[p].tick || now_tick - g_plan_fights[p].tick > 150 ||
             !plan_player_alive(g_plan_fights[p].enemy)))
        {
            g_plan_fights[p].tick = 0;
            g_plan_fights[p].enemy = -1;
        }
        const s_obj_player &o = g_obj_players[p];
        if (!plan_player_alive(p))
            continue;
        const unit_datum *u = (const unit_datum *)object_try_and_get_unsafe_and_verify_type(o.unit, _object_mask_unit);
        if (!u || u->unit.primary_trigger < 0.15f)
            continue;
        real_point3d eye = o.pos;
        eye.z += 0.6f;
        const real_vector3d &aim = u->unit.aiming_vector;
        long my_ignore = (u->object.parent_object_index != NONE) ? object_get_ultimate_parent(o.unit) : o.unit;
        int best = -1;
        float best_off = 1e30f;
        real_point3d best_pos = o.pos;
        for (int e = 0; e < 16; e++) {
            const s_obj_player &t = g_obj_players[e];
            if (e == p || !plan_player_alive(e) || t.side == o.side)
                continue;
            float dx = t.pos.x - eye.x, dy = t.pos.y - eye.y, dz = t.pos.z + 0.4f - eye.z;
            float along = dx * aim.i + dy * aim.j + dz * aim.k;
            if (along < 1.0f || along > 90.0f)
                continue;
            float ox = dx - aim.i * along, oy = dy - aim.j * along, oz = dz - aim.k * along;
            float off = sqrtf(ox * ox + oy * oy + oz * oz);
            float allowed = along * 0.08f > 2.5f ? along * 0.08f : 2.5f;
            if (off > allowed || off / along >= best_off)
                continue;
            best_off = off / along;
            best = e;
            best_pos = t.pos;
        }
        if (best < 0)
            continue;
        const s_obj_player &t = g_obj_players[best];
        const unit_datum *tu = (const unit_datum *)object_try_and_get_unsafe_and_verify_type(t.unit, _object_mask_unit);
        long their_ignore = (tu && tu->object.parent_object_index != NONE) ? object_get_ultimate_parent(t.unit) : t.unit;
        real_point3d chest = best_pos;
        chest.z += 0.44f;
        if (!bot_has_los(eye, chest, my_ignore, their_ignore))
            continue;
        g_plan_fights[p].enemy = best;
        g_plan_fights[p].enemy_pos = best_pos;
        g_plan_fights[p].tick = now_tick > 0 ? now_tick : 1;
        plan_note_sighting(o.side, best, best_pos, now_tick, tu && tu->object.shield_vitality <= 0.30f);
    }
}

// The fight a teammate is in, if any: a bot's own target while it can see it, otherwise who it was seen shooting at.
static bool plan_fight_of(int mate, long now_tick, int *enemy, real_point3d *enemy_pos, long *tick)
{
    if (!plan_player_alive(mate))
        return false;
    const s_bot_brain &b = g_brains[mate];
    int bt = (b.target_player_index != NONE) ? (int)(b.target_player_index & 0xFFFF) : -1;
    if (g_obj_players[mate].bot && b.alive && bt >= 0 && bt < 16 && plan_player_alive(bt) &&
        g_obj_players[bt].side != g_obj_players[mate].side &&
        now_tick >= b.target_lost_tick && now_tick - b.target_lost_tick <= 2)
    {
        *enemy = bt;
        *enemy_pos = b.last_known_enemy_pos;
        *tick = now_tick;
        return true;
    }
    const s_plan_fight &f = g_plan_fights[mate];
    if (f.tick != 0 && now_tick >= f.tick && now_tick - f.tick <= 60 && f.enemy >= 0 && f.enemy < 16 &&
        plan_player_alive(f.enemy) && g_obj_players[f.enemy].side != g_obj_players[mate].side &&
        vec_dist_2d(f.enemy_pos, g_obj_players[f.enemy].pos) < 18.0f)
    {
        *enemy = f.enemy;
        *enemy_pos = f.enemy_pos;
        *tick = f.tick;
        return true;
    }
    return false;
}

// How many others on the side are shooting at this enemy right now, bots and people alike. (Anyone can see that:
// it is who the tracers are going to.) Nobody in a free-for-all has a side.
static int plan_mates_shooting(int self, int side, int enemy, long now_tick)
{
    if (plan_side_slot(side) < 0)
        return 0;
    int n = 0;
    for (int m = 0; m < 16; m++) {
        if (m == self || g_obj_players[m].side != side)
            continue;
        int e = -1;
        real_point3d pos;
        long tick = 0;
        if (plan_fight_of(m, now_tick, &e, &pos, &tick) && e == enemy && now_tick >= tick && now_tick - tick <= 45)
            n++;
    }
    return n;
}

// Is this bot still getting on with its plan? A claim lapses when its owner dies, or has got no nearer for five
// seconds: nobody else should be put off by it then. (A fight on the way keeps it alive: see bot_plan_tick.)
static bool plan_claim_live(int b)
{
    const s_bot_brain &o = g_brains[b];
    return o.alive && o.plan_kind != _plan_none && plan_player_alive(b) && o.last_unit_index == g_obj_players[b].unit &&
        g_plan_tick - o.plan_progress_tick <= 150;
}

// How much reported enemy there is round a place, not counting the one the bot is going for. Only what the side has
// called out in the last few seconds; nothing in a free-for-all.
static float plan_reported_near(int side, const real_point3d &pos, int except, long now_tick)
{
    const int slot = plan_side_slot(side);
    if (slot < 0)
        return 0.0f;
    float sum = 0.0f;
    for (int e = 0; e < 16; e++) {
        const s_plan_sighting &s = g_plan_seen[slot][e];
        if (e == except || s.tick <= 0 || now_tick < s.tick || now_tick - s.tick > 120 ||
            fabsf(s.pos.z - pos.z) > 4.0f || !plan_player_alive(e))
            continue;
        float d = vec_dist_2d(s.pos, pos);
        if (d < 8.0f)
            sum += (1.0f - d / 8.0f) * (1.0f - (float)(now_tick - s.tick) / 120.0f);
    }
    return sum > 2.0f ? 2.0f : sum;
}

// How many of the side's bots are already on their way to deal with this enemy (or to this spot).
static int plan_others_on(int self, int side, int kind, int enemy, const real_point3d &pos)
{
    int n = 0;
    for (int b = 0; b < 16; b++) {
        const s_bot_brain &o = g_brains[b];
        if (b == self || o.side != side || !plan_claim_live(b))
            continue;
        if ((enemy >= 0 && o.plan_player == enemy) || (o.plan_kind == kind && vec_dist_2d(o.plan_pos, pos) < 8.0f))
            n++;
    }
    return n;
}

// ---- Where to go for it ----

// A waypoint to take on an enemy from: between `min_r` and `max_r` from him, off to the side of the teammate already
// at him (`mate`, if any) rather than beside the teammate, near the bot, a little raised if possible, and with a clear
// view of him. -1 when nothing will do (then the bot simply goes at him). `enemy_abs` (-1: nobody in particular) is
// who it is about: the ways in that others on the side already have on him are left to them.
static int plan_pick_flank(const real_point3d &my_pos, const real_point3d &enemy, const real_point3d *mate,
    float min_r, float max_r, long self_abs, long now_tick, int side, int enemy_abs, const s_bot_temper &tp)
{
    float taken[16];
    int taken_count = 0;
    if (enemy_abs >= 0 && plan_side_slot(side) >= 0) {
        for (int m = 0; m < 16; m++) {
            if (m == self_abs || g_obj_players[m].side != side || !plan_player_alive(m))
                continue;
            int e = -1;
            real_point3d at;
            long tick = 0;
            if (plan_fight_of(m, now_tick, &e, &at, &tick) && e == enemy_abs)
                at = g_obj_players[m].pos; // where he is shooting from
            else if (g_obj_players[m].bot && plan_claim_live(m) && g_brains[m].plan_kind == _plan_support &&
                g_brains[m].plan_player == enemy_abs)
                at = g_brains[m].plan_pos; // where he is going to
            else
                continue;
            if (vec_dist_2d(at, enemy) > 1.0f)
                taken[taken_count++] = atan2f(at.y - enemy.y, at.x - enemy.x);
        }
    }
    // Its own taste: how far off it likes to fight, how far round it will go for a better angle, and how much a
    // place near other enemies puts it off.
    min_r *= 1.0f + 0.25f * tp.reach;
    max_r *= 1.0f + 0.20f * tp.reach;
    const float walk_cost = 0.06f * (1.0f - 0.35f * tp.flank);
    const float angle_worth = 2.5f * (1.0f + 0.40f * tp.flank);
    const float risk_cost = 1.1f - 0.7f * tp.bold;
    struct s_cand { short node; float score; };
    s_cand top[8];
    int top_count = 0;
    float mate_yaw = mate ? atan2f(mate->y - enemy.y, mate->x - enemy.x) : 0.0f;
    float my_d = vec_dist_2d(my_pos, enemy);
    for (int i = 0; i < g_nav.count; i++) {
        const s_bot_waypoint &wp = g_nav.nodes[i];
        if (wp.kind == 5 || wp.neighbor_count == 0)
            continue;
        float dz = wp.pos.z - enemy.z;
        if (dz < -3.0f || dz > 6.0f)
            continue;
        float d = vec_dist_2d(wp.pos, enemy);
        if (d < min_r || d > max_r)
            continue;
        float from_me = vec_dist_2d(wp.pos, my_pos);
        if (from_me > my_d + 6.0f)
            continue; // (the far side of him: through him to get there)
        float score = -from_me * walk_cost + clampf(dz, -1.0f, 3.0f) * 0.4f;
        if (mate || taken_count > 0) {
            const float yaw = atan2f(wp.pos.y - enemy.y, wp.pos.x - enemy.x);
            if (mate) {
                float off = fabsf(angle_diff(mate_yaw, yaw));
                score += angle_worth * sinf(off > 1.57f ? 1.57f : off) - (off < 0.5f ? 2.0f : 0.0f);
            }
            float nearest = 4.0f;
            for (int k = 0; k < taken_count; k++) {
                float off = fabsf(angle_diff(taken[k], yaw));
                if (off < nearest)
                    nearest = off;
            }
            if (nearest < 0.7f)
                score -= 1.8f * (1.0f - nearest / 0.7f);
        }
        score -= 4.0f * bot_spot_claimed(i, self_abs, now_tick, 5.0f);
        int k = top_count < 8 ? top_count : 7;
        if (top_count == 8 && score <= top[7].score)
            continue;
        while (k > 0 && top[k - 1].score < score) {
            top[k] = top[k - 1];
            k--;
        }
        top[k].node = (short)i;
        top[k].score = score;
        if (top_count < 8)
            top_count++;
    }
    int best = -1;
    float best_score = -1e30f;
    for (int k = 0; k < top_count; k++) {
        const real_point3d &np = g_nav.nodes[top[k].node].pos;
        real_point3d eye = { np.x, np.y, np.z + 0.55f };
        real_vector3d to = { enemy.x - eye.x, enemy.y - eye.y, enemy.z + 0.5f - eye.z };
        float s = top[k].score + (bot_ray_static(eye, to, 0) ? 0.0f : 3.0f) -
            risk_cost * plan_reported_near(side, np, enemy_abs, now_tick);
        if (s > best_score) {
            best_score = s;
            best = top[k].node;
        }
    }
    return best;
}

// Somewhere out of the sight of a vehicle at `threat`: well away from it, further than the bot is now, nearer the
// bot's teammates than not, and with something solid between it and the vehicle.
static int plan_pick_relocate(const real_point3d &my_pos, const real_point3d &threat, int side, long self_abs,
    long now_tick)
{
    struct s_cand { short node; float score; };
    s_cand top[10];
    int top_count = 0;
    float my_d = vec_dist_2d(my_pos, threat);
    for (int i = 0; i < g_nav.count; i++) {
        const s_bot_waypoint &wp = g_nav.nodes[i];
        if (wp.kind == 5 || wp.neighbor_count == 0)
            continue;
        float d = vec_dist_2d(wp.pos, threat);
        float from_me = vec_dist_2d(wp.pos, my_pos);
        if (d < my_d + 6.0f || d < 25.0f || from_me > 40.0f || from_me < 6.0f)
            continue;
        float score = d * 0.04f - from_me * 0.05f;
        for (int p = 0; p < 16; p++) {
            const s_obj_player &o = g_obj_players[p];
            if (p != self_abs && o.present && o.alive && o.side == side && vec_dist_2d(o.pos, wp.pos) < 15.0f) {
                score += 0.8f;
                break;
            }
        }
        score -= 3.0f * bot_spot_claimed(i, self_abs, now_tick, 5.0f);
        int k = top_count < 10 ? top_count : 9;
        if (top_count == 10 && score <= top[9].score)
            continue;
        while (k > 0 && top[k - 1].score < score) {
            top[k] = top[k - 1];
            k--;
        }
        top[k].node = (short)i;
        top[k].score = score;
        if (top_count < 10)
            top_count++;
    }
    int best = -1;
    float best_score = -1e30f;
    for (int k = 0; k < top_count; k++) {
        const real_point3d &np = g_nav.nodes[top[k].node].pos;
        real_point3d eye = { np.x, np.y, np.z + 0.6f };
        real_vector3d to = { threat.x - eye.x, threat.y - eye.y, threat.z + 1.0f - eye.z };
        float s = top[k].score + (bot_ray_static(eye, to, 0) ? 4.0f : 0.0f);
        if (s > best_score) {
            best_score = s;
            best = top[k].node;
        }
    }
    return best;
}

// ---- The plan itself ----
struct s_plan_ctx {
    int preferred; // strategic preference, valid options still compete
    long now_tick;
    int abs, side;
    real_point3d my_pos;
    float cur_shield;
    const s_bot_task *task;
    bool task_roam;           // a place or a teammate to stay around (guard, escort)
    bool objective_first;     // a job that will not wait (carrying, or going for the flag): no plans
    bool fighting;            // an enemy in view this tick
    bool retreating;
    bool holding_spot;        // on the way to or holding a position it chose
    bool lost_target_now;     // the enemy it was fighting went out of sight this tick
    bool action_heard;        // gunfire to go and look at
    real_point3d action_pos;
    long primary_def;         // held primary weapon def (for power-pad control decisions)
    long other_def;           // held secondary weapon def
    float held_value;
    float other_value;
    bool has_equipment;
    bool game_obj_first;      // game type weights objectives over kills
};

static bool plan_task_allows(const s_plan_ctx &c, const real_point3d &where)
{
    if (c.task->kind == _bot_task_none)
        return true;
    if (c.task->shy)
        return false;
    return !c.task_roam || game_post_allows(*c.task, where);
}

static const char *const k_plan_names[] = { "none", "hunt", "support", "push", "investigate", "relocate", "control" };

static void plan_end(s_bot_brain &brain, const s_plan_ctx &c, int why)
{
    if (brain.plan_kind != _plan_none) {
        tele_event(c.now_tick, c.abs, "planend", brain.plan_kind, why);
        // If a support plan collapsed almost immediately because the target died, cool down that area briefly
        // so we don't thrash between distant fights that end seconds later.
        if (brain.plan_kind == _plan_support && why == 33 && c.now_tick - brain.plan_since <= 45) {
            brain.plan_failed_kind = _plan_support;
            brain.plan_failed_pos = brain.plan_pos;
            brain.plan_failed_until = c.now_tick + 120;
        }
    }
    brain.plan_kind = _plan_none;
    brain.plan_player = -1;
    brain.plan_mate = -1;
    brain.plan_node = -1;
    brain.control_pad_idx = -1;
    brain.plan_think_tick = c.now_tick + ((why == 31 || why == 33) ? 30 : 10);
}

static void plan_start(s_bot_brain &brain, const s_plan_ctx &c, int kind, int player, int mate,
    const real_point3d &pos, long pos_tick, int node)
{
    bool same = (kind == brain.plan_kind && player == brain.plan_player &&
        vec_dist_2d(pos, brain.plan_pos) < 6.0f);
    brain.plan_review_tick = c.now_tick + 120;
    if (same)
        return; // (thought again, and it stands)
    brain.plan_kind = kind;
    brain.plan_player = player;
    brain.plan_mate = mate;
    brain.control_pad_idx = (kind == _plan_control) ? (short)player : (short)-1;
    brain.plan_pos = (node >= 0 && kind != _plan_control) ? g_nav.nodes[node].pos : pos;
    brain.plan_pos_tick = pos_tick;
    brain.plan_node = node;
    brain.plan_since = c.now_tick;
    brain.plan_stage = 0;
    brain.plan_best_dist = vec_dist(c.my_pos, brain.plan_pos);
    brain.plan_progress_tick = c.now_tick;
    brain.route_tick = 0;
    brain.hold_until_tick = 0;
    brain.hold_on_arrival = false;
    brain.fight_spot_node = -1;
    tele_event(c.now_tick, c.abs, "plan", kind, (long)(brain.plan_best_dist * 100.0f));
}

// A fight on the way puts a plan on hold. When it is over the plan is looked at once, before anything else.
struct s_plan_pause {
    long unit, plan_since;
    long from;     // when the fight began
    long extended; // how much longer fights have already given this plan
    int kind;
    bool paused;
};
static s_plan_pause g_plan_pause[16];

// Does it still make sense to go on with the plan now? 0: yes. Otherwise the reason it ends for ("planend"): 34 what
// it rested on is too old, 35 too hurt to go looking for more, 36 not enough of the match left to get there.
static int plan_recheck(const s_bot_brain &brain, const s_plan_ctx &c, const s_bot_temper &tp)
{
    const int kind = brain.plan_kind;
    const long left = world_time_left_ticks();
    if (left > 0 && bot_trip_ticks(c.my_pos, brain.plan_pos) > (float)left)
        return 36;
    const bool to_enemy = (kind == _plan_hunt || kind == _plan_support || kind == _plan_push || kind == _plan_investigate);
    if (!to_enemy)
        return 0; // (a pad has its own tests; getting away from a vehicle is not over until it is done)
    const bool finishing = (kind == _plan_hunt && brain.last_known_enemy_weak &&
        brain.plan_player == (int)(brain.recent_target_player_index & 0xFFFF));
    if (!finishing && c.cur_shield < 0.35f - 0.12f * tp.bold)
        return 35;
    const long age = c.now_tick - brain.plan_pos_tick;
    if (age > (kind == _plan_hunt ? 450 : 300) + (long)(60.0f * tp.patient))
        return 34;
    return 0;
}

static void plan_after_fight(s_bot_brain &brain, const s_plan_ctx &c)
{
    s_plan_pause &z = g_plan_pause[c.abs & 15];
    const long unit = g_obj_players[c.abs & 15].unit;
    if (z.unit != unit || z.kind != brain.plan_kind || z.plan_since != brain.plan_since || c.now_tick < z.from) {
        memset(&z, 0, sizeof(z));
        z.unit = unit;
        z.kind = brain.plan_kind;
        z.plan_since = brain.plan_since;
    }
    if (brain.plan_kind == _plan_none)
        return;
    if (c.fighting || c.retreating) {
        if (!z.paused) {
            z.paused = true;
            z.from = c.now_tick;
        }
        return;
    }
    if (!z.paused)
        return;
    z.paused = false;
    const long lost = c.now_tick - z.from;
    if (lost < 12)
        return; // (a glimpse of somebody, not a fight)
    s_bot_temper tp;
    bot_char_temper(c.abs, &tp);
    const int why = plan_recheck(brain, c, tp);
    if (why != 0) {
        // (And not the same thing again the next moment.)
        brain.plan_failed_kind = brain.plan_kind;
        brain.plan_failed_pos = brain.plan_pos;
        brain.plan_failed_until = c.now_tick + 90;
        plan_end(brain, c, why);
        return;
    }
    // On with it. The fight does not count against the time it has, up to eight seconds in all.
    if (brain.plan_kind != _plan_relocate) {
        long extra = lost < 240 - z.extended ? lost : 240 - z.extended;
        brain.plan_since += extra;
        z.extended += extra;
        z.plan_since = brain.plan_since;
    }
    brain.plan_best_dist = vec_dist(c.my_pos, brain.plan_pos);
    brain.plan_progress_tick = c.now_tick;
}

// Keeps the plan up to date, thinks again when it is time, and says where it leads (false: no plan, the bot goes by
// what it did before plans: the tracker, gunfire, roaming).
static bool bot_plan_tick(s_bot_brain &brain, const s_plan_ctx &c, real_point3d *out_target, int *out_mode)
{
    const long now = c.now_tick;
    const int slot = plan_side_slot(c.side);

    if (c.objective_first || brain.plan_kind != _plan_none && !plan_task_allows(c, brain.plan_pos)) {
        plan_end(brain, c, 3);
        return false;
    }

    plan_after_fight(brain, c);

    // ---- Is the plan in hand still on? ----
    if (brain.plan_kind != _plan_none) {
        long age = now - brain.plan_since;
        bool off = false;
        int off_why = 0;
        switch (brain.plan_kind) {
        case _plan_hunt: {
            int e = brain.plan_player;
            off = (!plan_player_alive(e) || age > (now - brain.plan_pos_tick <= 150 ? 900 : 540));
            // Seen since by someone on the side: that is where he is now.
            if (!off && slot >= 0) {
                const s_plan_sighting &s = g_plan_seen[slot][e];
                if (s.tick > brain.plan_pos_tick && now >= s.tick && vec_dist_2d(s.pos, brain.plan_pos) > 3.0f) {
                    brain.plan_pos = s.pos;
                    brain.plan_pos_tick = s.tick;
                    brain.plan_node = -1;
                    brain.plan_stage = 0;
                    brain.plan_best_dist = vec_dist(c.my_pos, s.pos);
                    brain.plan_progress_tick = now;
                }
            }
            break;
        }
        case _plan_support: {
            int enemy = -1;
            real_point3d epos;
            long tick = 0;
            bool on = plan_fight_of(brain.plan_mate, now, &enemy, &epos, &tick) && enemy == brain.plan_player;
            if (on)
                brain.plan_pos_tick = tick;
            off_why = (!on && now - brain.plan_pos_tick > 150) ? 31 : (age > 600) ? 32 :
                (brain.plan_player >= 0 && brain.plan_player < 16 && !plan_player_alive(brain.plan_player)) ? 33 : 0;
            off = (off_why != 0);
            break;
        }
        case _plan_push:
        case _plan_investigate:
            off = (age > 600);
            break;
        case _plan_relocate:
            off = (age > 450);
            break;
        case _plan_control: {
            int pi = brain.plan_player;
            if (pi < 0 || pi >= g_pad_count || !g_pads[pi].valid || age > 750) {
                off = true;
            } else {
                const s_bot_power_pad &pad = g_pads[pi];
                if (pad.kind == _bot_pad_weapon && (pad.def_index == c.primary_def || pad.def_index == c.other_def))
                    off = true;
                else if (pad.kind == _bot_pad_equip && c.has_equipment)
                    off = true;
                else if (slot >= 0 && pad.side[slot].known_empty && pad.side[slot].next_spawn_tick - now > 390)
                    off = true; // observed empty and > 13s until respawn
            }
            break;
        }
        }
        if (off) {
            plan_end(brain, c, off_why ? off_why : 3);
        } else if (vec_dist_2d(c.my_pos, brain.plan_pos) < 2.2f && fabsf(c.my_pos.z - brain.plan_pos.z) < 1.8f) {
            // Got there.
            if (brain.plan_kind == _plan_control) {
                // At the power pad: fairly check live presence right here so we never end early before picking it up
                // and never loop back onto an already-empty pad.
                int pi = brain.plan_player;
                bool present = (pi >= 0 && pi < g_pad_count) ? bot_pad_item_present(g_pads[pi]) : false;
                if (!present && pi >= 0 && pi < g_pad_count && slot >= 0 && !g_pads[pi].side[slot].known_empty) {
                    s_bot_pad_side_mem &mem = g_pads[pi].side[slot];
                    long interval = (mem.learned_interval > 0) ? mem.learned_interval : g_pads[pi].nominal_interval;
                    bool fresh_take = (mem.last_seen_present > 0 && now - mem.last_seen_present <= 180);
                    mem.known_empty = true;
                    mem.empty_since_tick = now;
                    mem.next_spawn_tick = now + (fresh_take ? interval : (interval * 65L) / 100L);
                }
                if (present) {
                    // Item is sitting right here: keep _plan_control active for up to 2.5s so weapon swap + Action grab completes!
                    if (brain.plan_stage == 0) {
                        brain.plan_stage = 1;
                        brain.plan_progress_tick = now;
                    } else if (now - brain.plan_progress_tick > 75) {
                        brain.plan_failed_kind = _plan_control;
                        brain.plan_failed_pos = brain.plan_pos;
                        brain.plan_failed_until = now + 450;
                        plan_end(brain, c, 2);
                    }
                } else {
                    bool waiting_spawn = (pi >= 0 && pi < g_pad_count && slot >= 0 &&
                        g_pads[pi].side[slot].known_empty &&
                        g_pads[pi].side[slot].next_spawn_tick - now <= 300 &&
                        g_pads[pi].side[slot].next_spawn_tick >= now - 60);
                    if (waiting_spawn && age < 600) {
                        if (brain.plan_node >= 0 && brain.plan_node < g_nav.count) {
                            brain.hold_node = brain.plan_node;
                            brain.hold_until_tick = now + 45;
                            brain.hold_spot = g_nav.nodes[brain.plan_node].pos;
                        }
                        brain.plan_progress_tick = now;
                    } else {
                        plan_end(brain, c, 1);
                        brain.plan_think_tick = now + 45;
                    }
                }
            } else if (brain.plan_kind == _plan_hunt && brain.plan_stage == 0 && brain.plan_player == (int)(brain.recent_target_player_index & 0xFFFF)) {
                // Nobody here: on the way he was going, once.
                float vx = brain.last_known_enemy_vel.i, vy = brain.last_known_enemy_vel.j;
                float vl = sqrtf(vx * vx + vy * vy);
                int n = (vl > 0.6f && g_nav.count > 0) ? nav_find_nearest({ brain.plan_pos.x + vx / vl * 7.0f,
                    brain.plan_pos.y + vy / vl * 7.0f, brain.plan_pos.z }) : -1;
                if (n >= 0 && vec_dist_2d(g_nav.nodes[n].pos, brain.plan_pos) > 3.0f) {
                    brain.plan_stage = 1;
                    brain.plan_node = n;
                    brain.plan_pos = g_nav.nodes[n].pos;
                    brain.plan_best_dist = vec_dist(c.my_pos, brain.plan_pos);
                    brain.plan_progress_tick = now;
                } else {
                    plan_end(brain, c, 1);
                }
            } else {
                // A spot to take on an enemy from, or where they were: stay and watch a few seconds.
                if (brain.plan_kind != _plan_hunt && brain.plan_node >= 0 && brain.plan_node < g_nav.count) {
                    brain.hold_node = brain.plan_node;
                    brain.hold_until_tick = now + 120 + (long)(bot_rand() % 120u);
                    brain.hold_spot = g_nav.nodes[brain.plan_node].pos;
                    brain.hold_shift_tick = now + 45;
                    brain.watch_next_tick = 0;
                }
                if (brain.plan_kind == _plan_investigate) {
                    brain.answered_pos = brain.plan_pos;
                    brain.answered_until_tick = now + 450;
                }
                plan_end(brain, c, 1);
                brain.plan_think_tick = now + 90; // (watching, not thinking)
            }
        } else if (c.fighting || c.retreating) {
            brain.plan_progress_tick = now; // (a fight on the way is not a plan failing)
        } else {
            float d = vec_dist(c.my_pos, brain.plan_pos);
            if (d < brain.plan_best_dist - 1.5f) {
                brain.plan_best_dist = d;
                brain.plan_progress_tick = now;
            } else if (now - brain.plan_progress_tick > 180) {
                // Six seconds and no nearer: this is not working. Not this way, not for a while.
                brain.plan_failed_kind = brain.plan_kind;
                brain.plan_failed_pos = brain.plan_pos;
                brain.plan_failed_until = now + 450;
                plan_end(brain, c, 2);
            }
        }
    }

    // ---- Time to think again? ----
    bool think = !c.fighting && !c.retreating &&
        (c.lost_target_now || (brain.plan_kind == _plan_none ? now >= brain.plan_think_tick : now >= brain.plan_review_tick));
    if (think) {
        brain.plan_think_tick = now + 30;
        int best_kind = _plan_none, best_player = -1, best_mate = -1, best_node = -1;
        real_point3d best_pos = c.my_pos;
        long best_pos_tick = now;
        // (What the bot's own leanings add to each: mp_bots_character.inl.)
        s_bot_temper tp;
        bot_char_temper(c.abs, &tp);
        float best = 1.0f + (c.holding_spot ? 0.6f + 0.7f * (tp.patient > 0.0f ? tp.patient : 0.0f) +
            (brain.settle_recharge ? 1.2f : 0.0f) : 0.0f) + (brain.plan_kind == _plan_none ? 0.3f : 0.0f);
        bool current_still_on = false; // (the plan in hand came up again as an option, and not a hopeless one)
        auto consider = [&](int kind, float score, int player, int mate, const real_point3d &pos, long pos_tick) {
            if (!plan_task_allows(c, pos))
                return;
            if (kind==c.preferred && score>0.f) score+=0.65f;
            if (kind == brain.plan_failed_kind && now < brain.plan_failed_until &&
                vec_dist_2d(pos, brain.plan_failed_pos) < 8.0f)
            {
                score -= 2.0f;
            }
            if (kind == brain.plan_kind && player == brain.plan_player) {
                score += 0.8f + 0.2f * tp.patient; // (the plan in hand)
                if (score > 0.6f)
                    current_still_on = true;
            }
            if (score > best) {
                best = score;
                best_kind = kind;
                best_player = player;
                best_mate = mate;
                best_pos = pos;
                best_pos_tick = pos_tick;
            }
        };

        // After the one who got away: for ten seconds after losing sight of him, and for as long after that as
        // someone on the side keeps seeing him.
        bool hunting_still = (brain.plan_kind == _plan_hunt && brain.recent_target_player_index != NONE &&
            brain.plan_player == (int)(brain.recent_target_player_index & 0xFFFF) && now - brain.plan_pos_tick <= 300);
        if (brain.recent_target_player_index != NONE && (now - brain.target_lost_tick <= 300 || hunting_still)) {
            int e = (int)(brain.recent_target_player_index & 0xFFFF);
            if (plan_player_alive(e)) {
                real_point3d pos = brain.last_known_enemy_pos;
                long pos_tick = brain.target_lost_tick;
                bool weak = brain.last_known_enemy_weak;
                if (slot >= 0 && g_plan_seen[slot][e].tick > pos_tick) {
                    pos = g_plan_seen[slot][e].pos;
                    pos_tick = g_plan_seen[slot][e].tick;
                    weak = g_plan_seen[slot][e].weak;
                }
                float d = vec_dist(c.my_pos, pos);
                if (brain.plan_kind == _plan_hunt && brain.plan_player == e)
                    pos = brain.plan_pos; // (keeps the stage it has got to)
                // (One or two go after a man who got away. The whole side on his heels leaves everyone else of
                // theirs a free hand, so each one already after him makes it less worth joining in.)
                float crowd = (slot >= 0 && !bot_ab_off(c.abs, _bot_ab_spread))
                    ? 0.7f * (float)plan_others_on(c.abs, c.side, _plan_hunt, e, pos) : 0.0f;
                consider(_plan_hunt, 3.0f + 0.8f * tp.bold - 1.2f * bot_char_wary_of(c.abs, e) + (weak ? 1.5f : 0.0f) -
                    (c.cur_shield < 0.4f - 0.1f * tp.bold ? 1.5f : 0.0f) - d * 0.02f - crowd,
                    e, -1, pos, pos_tick);
            }
        }
        // To a teammate's fight.
        if (slot >= 0) {
            for (int m = 0; m < 16; m++) {
                const s_obj_player &mo = g_obj_players[m];
                if (m == c.abs || !plan_player_alive(m) || mo.side != c.side)
                    continue;
                int enemy = -1;
                real_point3d epos;
                long tick = 0;
                if (!plan_fight_of(m, now, &enemy, &epos, &tick))
                    continue;
                if (!plan_player_alive(enemy) || now < tick || now - tick > 150)
                    continue;
                float d = vec_dist(c.my_pos, epos);
                if (d > 42.0f || d < 6.0f)
                    continue;
                // (Someone with no shield left is one more to be rescued, not help.)
                float s = 2.2f + 0.7f * tp.team - d * 0.03f - (c.cur_shield < 0.35f - 0.12f * tp.bold ? 1.4f : 0.0f) -
                    0.7f * (float)plan_others_on(c.abs, c.side, _plan_support, enemy, epos) - brain.positional * 0.6f;
                if (g_plan_seen[slot][enemy].weak)
                    s += 0.7f;
                if (!mo.bot)
                    s += 0.5f; // (a person on the side: worth backing up)
                else if (now - g_brains[m].last_damage_tick <= 60)
                    s += 0.5f; // (and one taking hits)
                if (brain.plan_kind == _plan_support && brain.plan_player == enemy)
                    epos = brain.plan_pos;
                consider(_plan_support, s, enemy, m, epos, tick);
            }
            // To where the side last saw an enemy.
            int seen_e = -1;
            long seen_tick = 0;
            for (int e = 0; e < 16; e++) {
                const s_plan_sighting &s = g_plan_seen[slot][e];
                if (s.tick != 0 && now >= s.tick && now - s.tick <= 300 && plan_player_alive(e) && s.tick > seen_tick &&
                    vec_dist(c.my_pos, s.pos) > 8.0f && vec_dist(c.my_pos, s.pos) < 70.0f)
                {
                    seen_tick = s.tick;
                    seen_e = e;
                }
            }
            if (seen_e >= 0) {
                const real_point3d &sp = g_plan_seen[slot][seen_e].pos;
                float d = vec_dist(c.my_pos, sp);
                consider(_plan_push, 1.4f + 0.5f * tp.bold - d * 0.012f - 0.4f * (float)plan_others_on(c.abs, c.side, _plan_push, -1, sp) -
                    brain.positional * 0.5f, -1, -1, brain.plan_kind == _plan_push ? brain.plan_pos : sp, seen_tick);
            }
        }
        // To gunfire.
        if (c.action_heard) {
            float d = vec_dist(c.my_pos, c.action_pos);
            consider(_plan_investigate, 1.5f + 0.45f * tp.bold - 0.25f * tp.patient - d * 0.02f, -1, -1,
                brain.plan_kind == _plan_investigate ? brain.plan_pos : c.action_pos, now);
        }
        // Rotate to contest / time a power weapon, powerup (Overshield / Active Camo), or strong equipment pad!
        {
            float pad_score = 0.0f;
            real_point3d pad_pos = c.my_pos;
            int pad_node = -1;
            int pad_idx = bot_control_best_pad(c.abs, c.side, c.my_pos, now, c.primary_def, c.other_def,
                c.held_value, c.other_value, c.has_equipment, c.game_obj_first, &pad_score, &pad_pos, &pad_node);
            if (pad_idx >= 0) {
                consider(_plan_control, pad_score + 0.25f * tp.reach, pad_idx, -1, pad_pos, now);
                if (best_kind == _plan_control && best_player == pad_idx)
                    best_node = pad_node;
            }
        }
        // Away from a vehicle it cannot hurt.
        if (brain.big_vehicle != NONE && now - brain.big_tick <= 240 && brain.big_danger >= 2.0f &&
            now - brain.rush_tick > 30)
        {
            consider(_plan_relocate, 3.6f, -1, -1, brain.plan_kind == _plan_relocate ? brain.plan_pos : brain.big_pos, brain.big_tick);
        }

        if (best_kind == _plan_none) {
            // Nothing better to do than nothing much: a plan still on is seen through, not dropped for that.
            if (brain.plan_kind != _plan_none && current_still_on)
                brain.plan_review_tick = now + 120;
            else if (brain.plan_kind != _plan_none && now >= brain.plan_review_tick)
                plan_end(brain, c, 4);
        } else {
            bool same = (best_kind == brain.plan_kind && best_player == brain.plan_player);
            if (!same) {
                // Where exactly: off to the side of a teammate's enemy, near where the side saw one, out of a
                // vehicle's sight.
                if (best_kind == _plan_support) {
                    const real_point3d *mp = (best_mate >= 0) ? &g_obj_players[best_mate].pos : 0;
                    best_node = plan_pick_flank(c.my_pos, best_pos, mp, 6.0f, 16.0f, c.abs, now,
                        c.side, best_player, tp);
                } else if (best_kind == _plan_push) {
                    best_node = plan_pick_flank(c.my_pos, best_pos, 0, 4.0f, 12.0f, c.abs, now, c.side, -1, tp);
                } else if (best_kind == _plan_relocate) {
                    best_node = plan_pick_relocate(c.my_pos, brain.big_pos, c.side, c.abs, now);
                    if (best_node < 0)
                        best_kind = _plan_none; // (nowhere to go: stay in cover)
                }
                if (best_kind != _plan_none && brain.plan_kind != _plan_none)
                    plan_end(brain, c, 4);
            }
            if (best_kind != _plan_none)
                plan_start(brain, c, best_kind, best_player, best_mate, same ? brain.plan_pos : best_pos, best_pos_tick,
                    same ? brain.plan_node : best_node);
        }
    }

    if (brain.plan_kind == _plan_none)
        return false;
    *out_target = brain.plan_pos;
    *out_mode = (brain.plan_kind == _plan_hunt || brain.plan_kind == _plan_support) ? _bot_mode_chase : _bot_mode_roam;
    return true;
}

// ---- Waypoints it could not get to ----
// One right under the bot (or over it), or one it has got stuck on twice running: not to be tried again from here
// for twenty seconds. (The graph says it can be walked to; from where this bot is, it cannot.)
static void bot_unreach_note(s_bot_brain &brain, int node, long now_tick)
{
    if (node < 0 || node >= g_nav.count)
        return;
    int slot = brain.unreach_next++ & 7;
    brain.unreach_node[slot] = (short)node;
    brain.unreach_until[slot] = now_tick + 600;
}
