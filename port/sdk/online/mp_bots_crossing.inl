// ---- Intended transition lifecycle (entry -> commitment -> exit confirmation) ----
// Keeps jumps, drops, lifts, cannons, teleporters and moving-platform crossings intact
// across routine replans, confirms landing on the intended surface, and invalidates on
// topology, physics-trait or platform-position changes.

enum e_motion_tx_phase {
    _motion_tx_none = 0,
    _motion_tx_entry = 1,
    _motion_tx_commit = 2,
    _motion_tx_exit = 3,
};

enum e_motion_tx_kind {
    _motion_tx_walk = 0,
    _motion_tx_hop = 1,
    _motion_tx_climb = 2,
    _motion_tx_drop = 3,
    _motion_tx_gap = 4,
    _motion_tx_teleporter = 5,
    _motion_tx_lift = 6,
    _motion_tx_cannon = 7,
    _motion_tx_platform = 8,
};

struct s_motion_tx_phys {
    float gravity;       // effective gravity (wu/s^2)
    float jump_velocity; // upward takeoff speed (wu/s)
    float run_speed;     // horizontal run speed (wu/s)
    float tuck_height;   // stand_height - crouch_height (wu)
};

struct s_motion_lane {
    int id;
    float runway, width, min_speed;
    bool tuck;
};

struct s_motion_tx_exec {
    real_point3d aim_target;
    bool want_jump;
    bool committed;
    bool backing_up;
    bool in_takeoff_zone;
    float align_tol;
    float run_fraction;  // stick magnitude to arrive at the measured launch velocity
    bool supported_step; // next grounded step ends on this runway, before the lip
    long crouch_ticks;
    long leap_window_ticks;
};

struct s_motion_tx {
    long scenario;
    long unit_index;
    int nav_count;
    int special_count;
    float trait_speed;
    float trait_gravity;
    short from_node;
    short to_node;
    short src_rect;
    short dst_rect;
    short lane;            // zero for the static graph, otherwise a stable crossing ID
    bool tuck;
    unsigned char kind;
    unsigned char phase;
    real_point3d takeoff;
    real_point3d land;
    real_point3d dst_snapshot;
    real_point3d commit_pos;
    long start_tick;
    long commit_tick;
    long last_tick;
    long yield_start_tick;
    long jump_tick;
    long airborne_tick;
    long progress_tick;
    long max_commit_ticks;
    long crouch_until_tick;
    float best_dist_2d;
    float best_z;
    unsigned char attempts;
    unsigned char reset_ticks;
    bool ever_airborne;
    bool backoff_used;
};

struct s_motion_tx_done {
    long scenario;
    long unit_index;
    short from_node;
    short to_node;
    unsigned char kind;
    real_point3d takeoff;
    real_point3d land;
    real_point3d landed_pos;
    long done_tick;
    bool pending;
};

enum e_motion_tx_consume {
    _motion_tx_consume_none = 0,
    _motion_tx_consume_mid = 1,
    _motion_tx_consume_final_replan = 2,
    _motion_tx_consume_final_dest = 3,
};

enum e_motion_stall_reason {
    _motion_stall_none = 0,
    _motion_stall_false_success = 1,
    _motion_stall_no_disp = 2,
};

struct s_motion_stall_watch {
    long scenario;
    long unit_index;
    long last_tick;
    long active_ticks;
    real_point3d anchor_pos;
    real_point3d anchor_dest;
    real_point3d last_pos;
    short last_land_from;
    short last_land_to;
    real_point3d last_land_pos;
    long last_land_tick;
    int same_leg_lands;
    long churn_window_start;
    real_point3d churn_start_pos;
    int churn_lands;
    bool false_pending;
    short false_from;
    short false_to;
    long false_tick;
    long last_trigger_tick;
};

static s_motion_tx g_motion_tx[16];
static s_motion_tx_done g_motion_tx_done[16];
static s_motion_stall_watch g_motion_stall[16];
static void tele_event(long tick, long player_abs, const char *what, long a, long b);

static inline bool motion_node_on_object(int n)
{
    return n >= 0 && n < g_nav.count && g_nav.nodes[n].kind == 7;
}

// Protect only the final approach while the bot is actually running down
// the launch corridor. A stale entry, sideways drift or a stationary bot
// must still be able to replan normally.
static inline bool motion_tx_runup(const s_motion_tx &tx, long unit, long now, const real_point3d &p,
    float vx, float vy)
{
    if (tx.kind != _motion_tx_gap || tx.phase != _motion_tx_entry || tx.unit_index != unit ||
        now < tx.last_tick || now - tx.last_tick > 2 || tx.yield_start_tick > 0 || tx.reset_ticks ||
        fabsf(p.z-tx.takeoff.z) > .35f)
        return false;
    float x = tx.land.x-tx.takeoff.x, y = tx.land.y-tx.takeoff.y;
    float span = sqrtf(x*x+y*y);
    if (span < .35f)
        return false;
    x /= span;
    y /= span;
    float dx = p.x-tx.takeoff.x, dy = p.y-tx.takeoff.y;
    float ahead = -(x*dx+y*dy);
    return ahead >= -.12f && ahead <= 1.15f && fabsf(x*dy-y*dx) < .32f &&
        vx*x + vy*y > .6f && fabsf(x*vy-y*vx) < .8f;
}

static inline bool motion_tx_is_required_link(int a, int b)
{
    if (a < 0 || b < 0 || a >= g_nav.count || b >= g_nav.count)
        return false;
    return nav_special_find(a, b) != nullptr || motion_node_on_object(a) != motion_node_on_object(b);
}

static void motion_tx_clear(int slot)
{
    memset(&g_motion_tx[slot & 15], 0, sizeof(s_motion_tx));
    g_motion_tx[slot & 15].unit_index = NONE;
    g_motion_tx[slot & 15].from_node = -1;
    g_motion_tx[slot & 15].to_node = -1;
    g_motion_tx[slot & 15].src_rect = -1;
    g_motion_tx[slot & 15].dst_rect = -1;
}

static void motion_tx_done_clear(int slot)
{
    memset(&g_motion_tx_done[slot & 15], 0, sizeof(s_motion_tx_done));
    g_motion_tx_done[slot & 15].unit_index = NONE;
    g_motion_tx_done[slot & 15].from_node = -1;
    g_motion_tx_done[slot & 15].to_node = -1;
}

static void motion_tx_discard_pending(int slot)
{
    g_motion_tx_done[slot & 15].pending = false;
}

static void motion_stall_reset(int slot, long unit_index)
{
    s_motion_stall_watch &w = g_motion_stall[slot & 15];
    memset(&w, 0, sizeof(w));
    w.scenario = g_nav.built_for_scenario;
    w.unit_index = unit_index;
    w.last_land_from = -1;
    w.last_land_to = -1;
    w.false_from = -1;
    w.false_to = -1;
}

static const s_motion_tx *motion_tx_get(int slot)
{
    return &g_motion_tx[slot & 15];
}

static bool motion_tx_committed(int slot, long now_tick)
{
    const s_motion_tx &tx = g_motion_tx[slot & 15];
    return (tx.phase == _motion_tx_commit || tx.phase == _motion_tx_exit) &&
        tx.last_tick > 0 && now_tick >= tx.last_tick && now_tick - tx.last_tick <= 8;
}

static bool motion_tx_done_valid(const s_motion_tx_done &d, long unit_index, long now_tick)
{
    return d.done_tick > 0 && d.scenario == g_nav.built_for_scenario && d.unit_index == unit_index &&
        now_tick >= d.done_tick && d.from_node >= 0 && d.to_node >= 0 &&
        d.from_node < g_nav.count && d.to_node < g_nav.count;
}

static bool motion_tx_on_landing_side(const s_motion_tx_done &d, const real_point3d &pos)
{
    if (fabsf(pos.z - d.land.z) > 1.0f)
        return false;
    float d_land2 = vec_dist_sq(pos, d.land);
    float d_take2 = vec_dist_sq(pos, d.takeoff);
    float d_pos2 = vec_dist_sq(pos, d.landed_pos);
    if (d_land2 <= 2.4f * 2.4f || d_pos2 <= 2.0f * 2.0f)
        return d_land2 <= d_take2 + 0.35f || fabsf(pos.z - d.takeoff.z) > 0.55f;
    if (g_surf.ready && d.to_node >= 0 && d.to_node < g_nav.count) {
        int here = surf_find_support(pos, 0.28f, 0.45f, 0.65f);
        if (here >= 0 && g_surf.rects[here].owner == d.to_node)
            return true;
    }
    return false;
}

static void motion_tx_note_completed(int slot, long unit_index, long now_tick, int from_node, int to_node,
    unsigned char kind, const real_point3d &takeoff, const real_point3d &land, const real_point3d &pos, bool pending)
{
    if (from_node < 0 || to_node < 0 || from_node >= g_nav.count || to_node >= g_nav.count)
        return;
    s_motion_tx_done &d = g_motion_tx_done[slot & 15];
    d.scenario = g_nav.built_for_scenario;
    d.unit_index = unit_index;
    d.from_node = (short)from_node;
    d.to_node = (short)to_node;
    d.kind = kind;
    d.takeoff = takeoff;
    d.land = land;
    d.landed_pos = pos;
    d.done_tick = now_tick;
    d.pending = pending;
}

static bool motion_tx_recently_completed(int slot, long unit_index, long now_tick, int from_node, int to_node,
    const real_point3d &pos)
{
    const s_motion_tx_done &d = g_motion_tx_done[slot & 15];
    if (!motion_tx_done_valid(d, unit_index, now_tick) || now_tick - d.done_tick > 45)
        return false;
    if (d.from_node != from_node || d.to_node != to_node)
        return false;
    return motion_tx_on_landing_side(d, pos);
}

static int motion_tx_anchor_node(int slot, long unit_index, long now_tick, const real_point3d &pos)
{
    const s_motion_tx_done &d = g_motion_tx_done[slot & 15];
    if (!motion_tx_done_valid(d, unit_index, now_tick) || now_tick - d.done_tick > 45)
        return -1;
    if (!motion_tx_on_landing_side(d, pos))
        return -1;
    if (g_nav.nodes[d.to_node].kind == 5)
        return -1;
    if (fabsf(g_nav.nodes[d.to_node].pos.z - pos.z) >= 1.5f ||
        vec_dist_2d(pos, g_nav.nodes[d.to_node].pos) >= 5.0f)
        return -1;
    return d.to_node;
}

static bool motion_tx_should_anchor_to(int slot, long unit_index, long now_tick, const real_point3d &pos,
    int cur_wp, int *out_anchor)
{
    const s_motion_tx_done &d = g_motion_tx_done[slot & 15];
    int anchor = motion_tx_anchor_node(slot, unit_index, now_tick, pos);
    if (anchor < 0)
        return false;
    if (cur_wp < 0 || cur_wp == d.from_node) {
        if (out_anchor)
            *out_anchor = anchor;
        return true;
    }
    return false;
}

static bool motion_tx_route_reselects_recent(int slot, long unit_index, long now_tick, const real_point3d &pos,
    int start_wp, const int *ahead, int ahead_count, int *out_anchor)
{
    int anchor = motion_tx_anchor_node(slot, unit_index, now_tick, pos);
    if (anchor < 0 || start_wp < 0 || !ahead || ahead_count <= 0)
        return false;
    int prev = start_wp;
    int lim = ahead_count < 3 ? ahead_count : 3;
    for (int k = 0; k < lim; ++k) {
        int cur = ahead[k];
        if (motion_tx_recently_completed(slot, unit_index, now_tick, prev, cur, pos)) {
            if (out_anchor)
                *out_anchor = anchor;
            return true;
        }
        prev = cur;
    }
    return false;
}

static int motion_tx_consume_route(int slot, long unit_index, long now_tick,
    const short *route_nodes, int route_len, int *io_route_idx, int *io_route_from,
    int dst_wp, int *out_from, int *out_to)
{
    if (out_from)
        *out_from = -1;
    if (out_to)
        *out_to = -1;
    s_motion_tx_done &d = g_motion_tx_done[slot & 15];
    if (!d.pending)
        return _motion_tx_consume_none;
    if (!motion_tx_done_valid(d, unit_index, now_tick) || now_tick - d.done_tick > 4) {
        d.pending = false;
        return _motion_tx_consume_none;
    }
    d.pending = false;
    if (out_from)
        *out_from = d.from_node;
    if (out_to)
        *out_to = d.to_node;
    if (!route_nodes || route_len <= 0 || !io_route_idx || !io_route_from)
        return _motion_tx_consume_none;
    int idx = *io_route_idx;
    if (idx < 0 || idx >= route_len || route_nodes[0] < 0)
        return _motion_tx_consume_none;
    bool matches_leg = (route_nodes[idx] == d.to_node &&
        (*io_route_from == d.from_node || (idx > 0 && route_nodes[idx - 1] == d.from_node)));
    if (!matches_leg)
        return _motion_tx_consume_none;
    tele_event(now_tick, slot, "crossadv", d.from_node, d.to_node);
    if (idx < route_len - 1) {
        *io_route_from = d.to_node;
        *io_route_idx = idx + 1;
        return _motion_tx_consume_mid;
    }
    if (d.to_node != dst_wp) {
        *io_route_from = d.to_node;
        *io_route_idx = route_len;
        return _motion_tx_consume_final_replan;
    }
    *io_route_from = -1;
    return _motion_tx_consume_final_dest;
}

static void motion_stall_note_land(int slot, long unit_index, long now_tick, const s_motion_tx &tx,
    const real_point3d &pos)
{
    s_motion_stall_watch &w = g_motion_stall[slot & 15];
    if (w.scenario != g_nav.built_for_scenario || w.unit_index != unit_index || now_tick < w.last_land_tick)
        motion_stall_reset(slot, unit_index);
    bool same_leg = (w.last_land_from == tx.from_node && w.last_land_to == tx.to_node &&
        w.last_land_tick > 0 && now_tick - w.last_land_tick <= 75);
    bool near_prev_land = same_leg && vec_dist(pos, w.last_land_pos) < 0.75f &&
        vec_dist(tx.commit_pos, pos) < 0.35f;
    bool zero_disp_reland = same_leg && now_tick - tx.commit_tick <= 4 &&
        vec_dist(pos, tx.commit_pos) < 0.55f && vec_dist(tx.takeoff, tx.land) > 1.0f;
    if (near_prev_land || zero_disp_reland)
        w.same_leg_lands++;
    else
        w.same_leg_lands = 1;
    if (w.churn_window_start <= 0 || now_tick < w.churn_window_start ||
        now_tick - w.churn_window_start > 75 || vec_dist(pos, w.churn_start_pos) > 1.0f ||
        vec_dist(tx.commit_pos, w.churn_start_pos) > 1.0f) {
        w.churn_window_start = now_tick;
        w.churn_start_pos = pos;
        w.churn_lands = 1;
    } else {
        w.churn_lands++;
    }
    w.last_land_from = tx.from_node;
    w.last_land_to = tx.to_node;
    w.last_land_pos = pos;
    w.last_land_tick = now_tick;
    if ((w.same_leg_lands >= 2 || w.churn_lands >= 3) &&
        (w.last_trigger_tick <= 0 || now_tick - w.last_trigger_tick >= 15)) {
        w.false_pending = true;
        w.false_from = tx.from_node;
        w.false_to = tx.to_node;
        w.false_tick = now_tick;
    }
}

static int motion_stall_check(int slot, long unit_index, long now_tick, bool travel_expected,
    const real_point3d &pos, const real_point3d &destination, int from_node, int step_node,
    int *out_delay_from, int *out_delay_to)
{
    if (out_delay_from)
        *out_delay_from = -1;
    if (out_delay_to)
        *out_delay_to = -1;
    s_motion_stall_watch &w = g_motion_stall[slot & 15];
    if (w.scenario != g_nav.built_for_scenario || w.unit_index != unit_index || now_tick < w.last_tick)
        motion_stall_reset(slot, unit_index);
    if (!travel_expected) {
        w.active_ticks = 0;
        w.last_tick = 0;
        w.false_pending = false;
        return _motion_stall_none;
    }
    if (w.false_pending && now_tick >= w.false_tick && now_tick - w.false_tick <= 8) {
        w.false_pending = false;
        if (out_delay_from)
            *out_delay_from = w.false_from;
        if (out_delay_to)
            *out_delay_to = w.false_to;
        w.same_leg_lands = 0;
        w.churn_lands = 0;
        w.active_ticks = 0;
        w.last_tick = 0;
        w.last_trigger_tick = now_tick;
        return _motion_stall_false_success;
    }
    w.false_pending = false;
    if (w.last_tick <= 0 || now_tick - w.last_tick > 15 ||
        vec_dist_sq(pos, w.last_pos) > 3.5f * 3.5f || fabsf(pos.z - w.last_pos.z) > 2.0f ||
        vec_dist_sq(destination, w.anchor_dest) > 4.0f * 4.0f ||
        vec_dist(pos, w.anchor_pos) > 2.2f ||
        vec_dist(pos, destination) < vec_dist(w.anchor_pos, destination) - 1.5f) {
        w.anchor_pos = w.last_pos = pos;
        w.anchor_dest = destination;
        w.last_tick = now_tick;
        w.active_ticks = 0;
        return _motion_stall_none;
    }
    if (now_tick == w.last_tick)
        return _motion_stall_none;
    w.last_tick = now_tick;
    w.last_pos = pos;
    w.active_ticks++;
    if (w.active_ticks < 75)
        return _motion_stall_none;
    float net = vec_dist(pos, w.anchor_pos);
    float closing = vec_dist(w.anchor_pos, destination) - vec_dist(pos, destination);
    if (net < 1.25f && closing < 0.85f &&
        (w.last_trigger_tick <= 0 || now_tick - w.last_trigger_tick >= 45)) {
        int df = from_node, dt = step_node;
        if (df < 0 || dt < 0) {
            const s_motion_tx &tx = g_motion_tx[slot & 15];
            if (tx.phase != _motion_tx_none && tx.from_node >= 0 && tx.to_node >= 0) {
                df = tx.from_node;
                dt = tx.to_node;
            } else {
                const s_motion_tx_done &d = g_motion_tx_done[slot & 15];
                if (motion_tx_done_valid(d, unit_index, now_tick) && now_tick - d.done_tick <= 120) {
                    df = d.from_node;
                    dt = d.to_node;
                }
            }
        }
        if (out_delay_from)
            *out_delay_from = df;
        if (out_delay_to)
            *out_delay_to = dt;
        w.active_ticks = 0;
        w.last_tick = 0;
        w.last_trigger_tick = now_tick;
        return _motion_stall_no_disp;
    }
    w.anchor_pos = pos;
    w.anchor_dest = destination;
    w.active_ticks = 0;
    return _motion_stall_none;
}

static bool motion_tx_surface_confirmed(const s_motion_tx &tx, const real_point3d &pos, bool on_ground)
{
    if (!on_ground)
        return false;
    if (tx.lane) {
        // An owner may cover both sides of a rail. Demand actual flight and
        // a grounded foot on the far side, even for short or stacked jumps.
        const float dx = tx.land.x - tx.takeoff.x, dy = tx.land.y - tx.takeoff.y;
        const float along = (pos.x - tx.takeoff.x)*dx + (pos.y - tx.takeoff.y)*dy;
        if (!tx.ever_airborne || along < .70f*(dx*dx + dy*dy) || fabsf(pos.z - tx.land.z) > .32f)
            return false;
        float d = vec_dist_2d(pos, tx.land);
        if (d > 1.25f)
            return false;
        if (!g_surf.ready || tx.dst_rect < 0)
            return d < .50f;
        int here = surf_find_support(pos, .12f, .22f, .34f);
        if (here < 0)
            return false;
        return here == tx.dst_rect || g_surf.rects[here].owner == tx.to_node ||
            (d < .40f && here != tx.src_rect);
    }
    // A short step can put both decks inside the landing tolerance.
    if (vec_dist_sq(pos, tx.takeoff) + 0.04f < vec_dist_sq(pos, tx.land) &&
        vec_dist_sq(pos, tx.takeoff) < 0.45f * 0.45f)
        return false;
    if ((vec_dist_2d(tx.takeoff, tx.land) > 1.2f || fabsf(tx.takeoff.z - tx.land.z) > 0.65f) &&
        vec_dist_2d(pos, tx.takeoff) < 0.45f && fabsf(pos.z - tx.takeoff.z) < 0.45f)
        return false;
    if (g_surf.ready && tx.dst_rect >= 0 && tx.kind != _motion_tx_platform) {
        int here = surf_find_support(pos, 0.28f, 0.45f, 0.65f);
        if (here >= 0 && fabsf(pos.z - tx.land.z) < 0.85f &&
            (here == tx.dst_rect || g_surf.rects[here].owner == tx.to_node))
            return true;
        return vec_dist_2d(pos, tx.land) < 0.75f && fabsf(pos.z - tx.land.z) < 0.65f;
    }
    return vec_dist_2d(pos, tx.land) < 1.35f && fabsf(pos.z - tx.land.z) < 0.80f;
}

static inline float motion_tx_clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline s_motion_tx_phys motion_tx_default_phys(float speed_trait = 1.0f, float gravity_trait = 1.0f)
{
    float st = motion_tx_clampf(speed_trait, 0.25f, 3.0f);
    float gt = motion_tx_clampf(gravity_trait, 0.25f, 3.0f);
    s_motion_tx_phys p = { 4.17f * gt, 3.08f, 2.25f * st, 0.20f };
    return p;
}

static inline long motion_tx_flight_ticks(unsigned char kind, const real_point3d &takeoff,
    const real_point3d &land, const s_motion_tx_phys &phys)
{
    if (kind == _motion_tx_platform)
        return 50;
    if (kind == _motion_tx_lift || kind == _motion_tx_cannon || kind == _motion_tx_teleporter)
        return 75;
    float g = motion_tx_clampf(phys.gravity, 0.5f, 30.0f);
    float v = motion_tx_clampf(phys.jump_velocity, 1.0f, 15.0f);
    float run = motion_tx_clampf(phys.run_speed, 0.5f, 12.0f);
    float dz = land.z - takeoff.z;
    float dist_2d = vec_dist_2d(takeoff, land);
    if (kind == _motion_tx_drop) {
        float drop_h = dz < -0.15f ? -dz : 0.15f;
        float t = sqrtf(2.0f * drop_h / g) + dist_2d / run;
        long ticks = (long)ceilf(t * 30.0f);
        return ticks < 12 ? 12 : (ticks > 75 ? 75 : ticks);
    }
    float t_apex = v / g;
    float disc = v * v - 2.0f * g * dz;
    // Near-peak crouch-climbs land right around or just past apex.
    float t_flight = (disc >= 0.0f) ? ((v + sqrtf(disc)) / g) : (t_apex + 0.18f);
    long ticks = (long)ceilf(t_flight * 30.0f);
    return ticks < 16 ? 16 : (ticks > 95 ? 95 : ticks);
}

static inline long motion_tx_crouch_ticks(unsigned char kind, const real_point3d &takeoff,
    const real_point3d &land, const s_motion_tx_phys &phys)
{
    if (kind != _motion_tx_hop && kind != _motion_tx_climb && kind != _motion_tx_gap)
        return 0;
    float g = motion_tx_clampf(phys.gravity, 0.5f, 30.0f);
    float v = motion_tx_clampf(phys.jump_velocity, 1.0f, 15.0f);
    long apex_ticks = (long)ceilf((v / g) * 30.0f);
    long flight = motion_tx_flight_ticks(kind, takeoff, land, phys);
    long need = (kind == _motion_tx_gap) ? (flight + 4) : (apex_ticks + 10);
    if (flight + 4 > need)
        need = flight + 4;
    return need < 20 ? 20 : (need > 60 ? 60 : need);
}

static inline long motion_tx_commit_deadline(unsigned char kind, const real_point3d &takeoff,
    const real_point3d &land, float trait_gravity, const s_motion_tx_phys &phys)
{
    if (kind == _motion_tx_lift || kind == _motion_tx_cannon || kind == _motion_tx_teleporter) {
        float gt = motion_tx_clampf(trait_gravity, 0.25f, 3.0f);
        long lim = (gt < 0.95f) ? (long)ceilf(90.0f / sqrtf(gt)) : 90;
        return lim > 130 ? 130 : lim;
    }
    if (kind == _motion_tx_platform)
        return 65;
    long fl = motion_tx_flight_ticks(kind, takeoff, land, phys);
    if (kind == _motion_tx_drop) {
        long lim = fl + 20;
        return lim < 50 ? 50 : (lim > 85 ? 85 : lim);
    }
    if (kind == _motion_tx_gap) {
        long lim = fl + 16;
        return lim < 50 ? 50 : (lim > 105 ? 105 : lim);
    }
    // Hop / climb: single physics arc plus bounded landing/recovery margin (extended once on retry).
    long lim = fl + 24;
    return lim < 52 ? 52 : (lim > 85 ? 85 : lim);
}

static bool motion_tx_validate(int slot, long unit_index, long now_tick, bool in_vehicle, float speed_trait,
    float gravity_trait, const real_point3d &pos, bool on_ground, s_bot_motion &motion, bool *out_aborted,
    bool *out_landed = nullptr, const s_motion_tx_phys *phys = nullptr, bool lane_valid = false)
{
    if (out_aborted)
        *out_aborted = false;
    if (out_landed)
        *out_landed = false;
    s_motion_tx_done &done = g_motion_tx_done[slot & 15];
    if (done.done_tick > 0 && (done.scenario != g_nav.built_for_scenario || done.unit_index != unit_index ||
        now_tick < done.done_tick)) {
        motion_tx_done_clear(slot);
        motion_stall_reset(slot, unit_index);
    } else if (done.pending && (in_vehicle || now_tick - done.done_tick > 4)) {
        done.pending = false;
    }
    s_motion_tx &tx = g_motion_tx[slot & 15];
    if (tx.phase == _motion_tx_none)
        return false;
    if (in_vehicle || tx.scenario != g_nav.built_for_scenario || tx.unit_index != unit_index) {
        motion_tx_clear(slot);
        return false;
    }
    bool topo_bad = ((!tx.lane && (tx.nav_count != g_nav.count || tx.special_count != g_nav_special_count)) ||
        tx.from_node < 0 || tx.to_node < 0 || tx.from_node >= g_nav.count || tx.to_node >= g_nav.count ||
        g_nav.nodes[tx.from_node].kind == 5 || g_nav.nodes[tx.to_node].kind == 5 ||
        (tx.lane ? !lane_valid : !bot_map_has_link(g_nav.nodes[tx.from_node], tx.to_node)) ||
        (tx.dst_rect >= 0 && (!g_surf.ready || tx.dst_rect >= g_surf.h.rect_count || !surf_rect_alive(tx.dst_rect))));
    bool phys_bad = (fabsf(tx.trait_speed - speed_trait) > 0.05f || fabsf(tx.trait_gravity - gravity_trait) > 0.05f);
    bool plat_bad = ((tx.kind == _motion_tx_platform || motion_node_on_object(tx.from_node) ||
        motion_node_on_object(tx.to_node)) && tx.to_node >= 0 && tx.to_node < g_nav.count &&
        vec_dist_sq(g_nav.nodes[tx.to_node].pos, tx.dst_snapshot) > 1.5f * 1.5f);
    if (topo_bad || phys_bad || plat_bad) {
        motion_tx_clear(slot);
        if (out_aborted)
            *out_aborted = true;
        return false;
    }
    if ((tx.phase == _motion_tx_commit || tx.phase == _motion_tx_exit) &&
        motion_tx_surface_confirmed(tx, pos, on_ground)) {
        motion_tx_note_completed(slot, unit_index, now_tick, tx.from_node, tx.to_node, tx.kind,
            tx.takeoff, tx.land, pos, true);
        motion_stall_note_land(slot, unit_index, now_tick, tx, pos);
        leg_result(slot,tx.from_node,tx.to_node,now_tick,true,tx.lane);
        tele_event(now_tick, slot, "crossland", tx.kind, now_tick - tx.commit_tick);
        motion_tx_clear(slot);
        if (out_landed)
            *out_landed = true;
        return false;
    }
    const s_motion_tx_phys p = phys ? *phys : motion_tx_default_phys(speed_trait, gravity_trait);
    bool committed = (tx.phase == _motion_tx_commit || tx.phase == _motion_tx_exit);
    bool phys_kind = (tx.kind >= _motion_tx_hop && tx.kind <= _motion_tx_gap);
    if (committed) {
        if (tx.max_commit_ticks <= 0)
            tx.max_commit_ticks = motion_tx_commit_deadline(tx.kind, tx.takeoff, tx.land, gravity_trait, p);
        if (tx.progress_tick <= 0) {
            tx.progress_tick = tx.commit_tick;
            tx.best_dist_2d = vec_dist_2d(pos, tx.land);
            tx.best_z = pos.z;
        }
        float d2d = vec_dist_2d(pos, tx.land);
        if (d2d < tx.best_dist_2d - 0.12f) {
            tx.best_dist_2d = d2d;
            tx.progress_tick = now_tick;
        }
        if (tx.land.z > tx.takeoff.z + 0.25f && pos.z > tx.best_z + 0.12f) {
            tx.best_z = pos.z;
            tx.progress_tick = now_tick;
        }
        if (!on_ground && !tx.ever_airborne) {
            tx.ever_airborne = true;
            tx.airborne_tick = now_tick;
        }
    }
    long max_commit = tx.max_commit_ticks > 0
        ? tx.max_commit_ticks : motion_tx_commit_deadline(tx.kind, tx.takeoff, tx.land, gravity_trait, p);
    bool hard_timeout = (committed && now_tick - tx.commit_tick > max_commit);
    bool grounded_stall = (committed && phys_kind && on_ground && tx.reset_ticks == 0 &&
        now_tick - tx.progress_tick > 26);
    bool retry_exhausted = (committed && (tx.kind == _motion_tx_hop || tx.kind == _motion_tx_climb || tx.kind == _motion_tx_gap) &&
        on_ground && tx.attempts >= 2 && tx.ever_airborne && tx.airborne_tick > 0 &&
        now_tick - tx.airborne_tick >= 8);
    bool timed_out = hard_timeout || grounded_stall || retry_exhausted;
    bool fell_below = (committed && tx.kind != _motion_tx_teleporter &&
        tx.kind != _motion_tx_lift && pos.z < tx.land.z - 1.6f && pos.z < tx.takeoff.z - 1.6f);
    bool entry_stalled = (!committed && tx.phase == _motion_tx_entry && tx.yield_start_tick <= 0 &&
        tx.start_tick > 0 && now_tick - tx.start_tick > 90);
    bool stale = (now_tick < tx.last_tick || now_tick - tx.last_tick > 30);
    if (timed_out || fell_below || entry_stalled || stale) {
        if (timed_out || fell_below) {
            leg_result(slot,tx.from_node,tx.to_node,now_tick,false,tx.lane);
            tele_event(now_tick, slot, "crossfail", tx.kind,
                fell_below ? 1 : retry_exhausted ? 4 : grounded_stall ? 3 : 2);
            if (!tx.lane)
                motion_delay_leg(motion, tx.from_node, tx.to_node, now_tick);
        } else if (entry_stalled) {
            tele_event(now_tick,slot,"crossentry",tx.from_node,tx.to_node);
            if (tx.lane)
                leg_result(slot,tx.from_node,tx.to_node,now_tick,false,tx.lane);
            if (!tx.lane)
                motion_delay_leg(motion, tx.from_node, tx.to_node, now_tick);
        }
        motion_tx_clear(slot);
        if (out_aborted)
            *out_aborted = true;
        return false;
    }
    return true;
}

static bool motion_tx_track(int slot, long unit_index, long now_tick, float speed_trait, float gravity_trait,
    int from_node, int to_node, unsigned char kind, const real_point3d &takeoff, const real_point3d &land,
    bool committed, const real_point3d &pos, bool on_ground, const s_motion_tx_phys *phys = nullptr,
    const s_motion_lane *corridor = nullptr)
{
    if (motion_tx_recently_completed(slot, unit_index, now_tick, from_node, to_node, pos)) {
        motion_tx_clear(slot);
        return false;
    }
    s_motion_tx &tx = g_motion_tx[slot & 15];
    const int lane = corridor ? corridor->id : 0;
    if (tx.phase == _motion_tx_none || tx.from_node != from_node || tx.to_node != to_node ||
        tx.kind != kind || tx.lane != lane) {
        motion_tx_clear(slot);
        tx.lane = (short)lane;
        tx.tuck = corridor && corridor->tuck;
        if (lane)
            tele_event(now_tick, slot, "laneentry", lane, to_node);
        tx.scenario = g_nav.built_for_scenario;
        tx.unit_index = unit_index;
        tx.nav_count = g_nav.count;
        tx.special_count = g_nav_special_count;
        tx.trait_speed = speed_trait;
        tx.trait_gravity = gravity_trait;
        tx.from_node = (short)from_node;
        tx.to_node = (short)to_node;
        tx.kind = kind;
        tx.phase = _motion_tx_entry;
        tx.takeoff = takeoff;
        tx.land = land;
        tx.dst_snapshot = (to_node >= 0 && to_node < g_nav.count) ? g_nav.nodes[to_node].pos : land;
        tx.src_rect = (g_surf.ready && kind != _motion_tx_platform)
            ? (short)surf_find_support(takeoff, 0.40f, 0.45f, 0.85f) : -1;
        tx.dst_rect = (g_surf.ready && kind != _motion_tx_platform)
            ? (short)surf_find_support(land, 0.40f, 0.45f, 0.85f) : -1;
        tx.start_tick = now_tick;
    }
    tx.takeoff = takeoff;
    tx.land = land;
    tx.last_tick = now_tick;
    if (tx.phase == _motion_tx_entry && committed) {
        const s_motion_tx_phys p = phys ? *phys : motion_tx_default_phys(speed_trait, gravity_trait);
        tele_event(now_tick, slot, "crossstart", from_node, to_node);
        tele_event(now_tick, slot, "crossfloor", tx.src_rect, tx.dst_rect);
        tx.phase = _motion_tx_commit;
        tx.commit_tick = now_tick;
        tx.commit_pos = pos;
        tx.yield_start_tick = 0;
        tx.progress_tick = now_tick;
        tx.best_dist_2d = vec_dist_2d(pos, land);
        tx.best_z = pos.z;
        tx.max_commit_ticks = motion_tx_commit_deadline(kind, takeoff, land, gravity_trait, p);
        tx.ever_airborne = !on_ground;
        tx.airborne_tick = !on_ground ? now_tick : 0;
    }
    if (tx.phase == _motion_tx_commit && on_ground && vec_dist_2d(pos, land) < 1.6f &&
        fabsf(pos.z - land.z) < 0.9f)
        tx.phase = _motion_tx_exit;
    return true;
}

// Record an actual takeoff jump for the active physical crossing: commits on attempt #1,
// sets physics-scaled crouch-tuck duration, and grants at most one bounded retry extension.
static inline void motion_tx_note_jump(int slot, long unit_index, long now_tick, const real_point3d &pos,
    const s_motion_tx_phys *phys = nullptr)
{
    s_motion_tx &tx = g_motion_tx[slot & 15];
    if (tx.phase == _motion_tx_none || tx.unit_index != unit_index)
        return;
    const s_motion_tx_phys p = phys ? *phys : motion_tx_default_phys(tx.trait_speed, tx.trait_gravity);
    if (tx.phase == _motion_tx_entry) {
        tele_event(now_tick, slot, "crossstart", tx.from_node, tx.to_node);
        tele_event(now_tick, slot, "crossfloor", tx.src_rect, tx.dst_rect);
        tx.phase = _motion_tx_commit;
        tx.commit_tick = now_tick;
        tx.commit_pos = pos;
        tx.yield_start_tick = 0;
        tx.best_dist_2d = vec_dist_2d(pos, tx.land);
        tx.best_z = pos.z;
        tx.max_commit_ticks = motion_tx_commit_deadline(tx.kind, tx.takeoff, tx.land, tx.trait_gravity, p);
    }
    if (tx.attempts < 250)
        tx.attempts++;
    if (tx.attempts == 1 && tx.kind == _motion_tx_drop) {
        // A curb hop has a rising arc too. Keep the original drop cap.
        long needed = now_tick - tx.commit_tick + motion_tx_flight_ticks(_motion_tx_hop, pos, tx.land, p) + 8;
        if (needed > 85) needed = 85;
        if (needed > tx.max_commit_ticks) tx.max_commit_ticks = needed;
    }
    if (tx.attempts == 2 && (tx.kind == _motion_tx_hop || tx.kind == _motion_tx_climb || tx.kind == _motion_tx_gap)) {
        long fl = motion_tx_flight_ticks(tx.kind, tx.takeoff, tx.land, p);
        long needed = (now_tick - tx.commit_tick) + fl + 8;
        long cap = fl * 2 + 28;
        if (cap > 105)
            cap = 105;
        if (needed > cap)
            needed = cap;
        if (needed > tx.max_commit_ticks)
            tx.max_commit_ticks = needed;
    }
    tx.jump_tick = now_tick;
    tx.ever_airborne = false;
    tx.airborne_tick = 0;
    tx.progress_tick = now_tick;
    tx.reset_ticks = 0;
    tx.last_tick = now_tick;
    long ct = motion_tx_crouch_ticks(tx.kind, tx.takeoff, tx.land, p);
    if (tx.lane && !tx.tuck)
        ct = 0; // Keep the body profile used to validate the selected arc.
    else if (tx.tuck) {
        real_point3d feet=tx.land;
        feet.z-=.8f*p.tuck_height;
        ct = motion_tx_flight_ticks(tx.kind,tx.takeoff,feet,p) + 3;
    }
    tx.crouch_until_tick = ct > 0 ? (now_tick + ct) : 0;
}

static inline bool motion_tx_want_crouch(int slot, long now_tick, bool on_ground)
{
    const s_motion_tx &tx = g_motion_tx[slot & 15];
    if (on_ground || (tx.phase != _motion_tx_commit && tx.phase != _motion_tx_exit))
        return false;
    return tx.crouch_until_tick > 0 && now_tick > tx.jump_tick && now_tick < tx.crouch_until_tick;
}

// Plan alignment, bounded run-up/backoff, jump readiness and commit state for physical crossings
// (hop, climb, drop, gap). Keeps all geometry/physics decisions centralized and unit-testable.
static inline void motion_tx_plan_exec(int slot, long now_tick, unsigned char kind,
    const real_point3d &takeoff, const real_point3d &land, const real_point3d &pos,
    float vel_x, float vel_y, bool on_ground, long leap_tick, long leap_until_tick,
    const s_motion_tx_phys &phys, s_motion_tx_exec *out, const s_motion_lane *corridor = nullptr)
{
    memset(out, 0, sizeof(*out));
    out->aim_target = land;
    out->align_tol = 0.50f;
    long flight = motion_tx_flight_ticks(kind, takeoff, land, phys);
    out->crouch_ticks = motion_tx_crouch_ticks(kind, takeoff, land, phys);
    long lw = flight + 4;
    out->leap_window_ticks = lw < 22 ? 22 : (lw > 75 ? 75 : lw);

    s_motion_tx &tx = g_motion_tx[slot & 15];
    bool tx_same = (tx.phase != _motion_tx_none && tx.kind == kind && tx.lane == (corridor ? corridor->id : 0) &&
        vec_dist_sq(tx.takeoff, takeoff) < 0.25f && vec_dist_sq(tx.land, land) < 0.25f);
    bool already_committed = tx_same && (tx.phase == _motion_tx_commit || tx.phase == _motion_tx_exit);

    float dx = land.x - takeoff.x;
    float dy = land.y - takeoff.y;
    float span = sqrtf(dx*dx + dy*dy);
    float ux = 0.0f, uy = 0.0f;
    if (span > 0.05f) {
        ux = dx / span;
        uy = dy / span;
    } else {
        float fx = land.x - pos.x, fy = land.y - pos.y;
        float fl = sqrtf(fx*fx + fy*fy);
        if (fl > 0.01f) {
            ux = fx / fl;
            uy = fy / fl;
        } else {
            ux = 1.0f;
        }
    }
    float dz = land.z - takeoff.z;
    float rx = pos.x - takeoff.x;
    float ry = pos.y - takeoff.y;
    float along = rx * ux + ry * uy;
    float lateral = fabsf(-rx * uy + ry * ux);
    float to_take = vec_dist_2d(pos, takeoff);
    float to_land = vec_dist_2d(pos, land);
    float vel_along = vel_x * ux + vel_y * uy;
    bool on_takeoff_level = fabsf(pos.z - takeoff.z) < 0.60f;
    bool still_below = (dz > 0.28f) && (pos.z < land.z - 0.28f);
    bool near_crossing = (to_take < 1.35f || to_land < 1.35f ||
        (along >= -0.65f && along <= span + 0.75f && lateral <= 0.85f));
    // Only stay in mid-launch while grounded during the 3-tick liftoff lag immediately after
    // this crossing's jump. Never keep grounded hops/gaps locked in mid-leap for the whole
    // leap_until_tick window, and never let a stale leap_until_tick commit a fresh crossing.
    bool launching = already_committed && now_tick < leap_until_tick &&
        leap_tick > 0 && now_tick >= leap_tick && now_tick - leap_tick <= 3;
    // Already on the landing elevation (or past the obstacle on the landing side of a flat
    // hop/gap): finish smoothly onto `land` without committing from an unrelated ramp/deck.
    bool on_landing_level = !on_takeoff_level && fabsf(pos.z - land.z) < 0.65f &&
        (already_committed ? (to_land < 2.5f) : (to_land < 1.35f && to_land + 0.25f < to_take));
    bool past_on_landing_side = already_committed && on_ground &&
        (kind == _motion_tx_hop || kind == _motion_tx_gap) &&
        fabsf(pos.z - land.z) < 0.55f && along > span * 0.65f &&
        to_land + 0.15f < to_take && to_land < 1.6f;

    // A hop onto the adjacent post can end within one stride of a gap.
    // While above the runway, only inherit that hop when moving through
    // the launch lane. Once off the lip or over halfway across, keep the
    // existing recovery towards the landing even at low speed.
    if (kind == _motion_tx_gap && !on_ground && !already_committed &&
        pos.z > takeoff.z + 0.25f && along < 0.50f * span &&
        (lateral > 0.48f || along < -0.48f || vel_along < 0.40f * phys.run_speed)) {
        out->aim_target = takeoff;
        return;
    }
    if ((!on_ground && (already_committed || near_crossing)) ||
        launching || on_landing_level || past_on_landing_side) {
        out->aim_target = land;
        if ((kind == _motion_tx_climb || kind == _motion_tx_hop) &&
            pos.z < land.z - 0.10f && to_land < 0.55f) {
            out->aim_target.x += ux * 0.22f;
            out->aim_target.y += uy * 0.22f;
        }
        out->committed = true;
        out->in_takeoff_zone = true;
        return;
    }

    // Still on another elevation (e.g. approaching takeoff via a ramp or stairs): navigate to
    // takeoff via normal surface pathfinding without prematurely committing.
    if (!on_takeoff_level) {
        out->aim_target = takeoff;
        out->in_takeoff_zone = false;
        out->committed = already_committed;
        return;
    }

    if (kind == _motion_tx_drop) {
        bool above_land = (pos.z > land.z + 0.35f);
        bool near_corridor = (lateral <= 0.60f && along >= -0.85f && along <= span + 0.75f);
        bool aligned = near_corridor || to_take <= 0.85f;
        if (aligned) {
            if (above_land) {
                out->aim_target.x = land.x + ux * 0.65f;
                out->aim_target.y = land.y + uy * 0.65f;
                out->aim_target.z = land.z;
            } else {
                out->aim_target = land;
            }
        } else {
            out->aim_target = takeoff;
        }
        out->in_takeoff_zone = (to_take < 1.25f ||
            (lateral <= 0.60f && along >= -0.45f && along <= span + 0.75f));
        out->committed = already_committed || (aligned && (along > 0.05f || to_take < 0.50f));
        // Surveyed drops only verify waist clearance (z+0.5), so a knee-high curb or lip at the
        // edge can block walking off once obstacle vaulting is suppressed. Allow one bounded hop.
        if (tx_same && already_committed && above_land && aligned && tx.attempts == 0 &&
            tx.progress_tick > 0 && now_tick - tx.progress_tick >= 8 &&
            vel_along < phys.run_speed * 0.25f) {
            out->want_jump = true;
            out->align_tol = 0.65f;
        }
        return;
    }

    if (kind == _motion_tx_gap) {
        float runup_dist = corridor ? motion_tx_clampf(corridor->runway, .20f, 1.45f)
                                    : motion_tx_clampf(span * 0.30f, 0.45f, 0.85f);
        real_point3d runup_pt = { takeoff.x - ux * runup_dist, takeoff.y - uy * runup_dist, takeoff.z };
        // A measured runway was already swept at foot and shoulder height.
        // A coarse rectangle can miss its back edge on a narrow ramp.
        bool runup_floor = corridor || !g_surf.ready || surf_find_support(runup_pt, 0.24f, 0.45f, 0.65f) >= 0;
        if (corridor && !already_committed && on_ground) {
            // Rejoin at the BACK of the validated runway when approaching
            // sideways. Never take off from the adjacent fence or from rest.
            const float half = motion_tx_clampf(corridor->width * .5f - .12f, .105f, .30f);
            const float side_speed = fabsf(vel_y*ux - vel_x*uy);
            const float wanted = motion_tx_clampf(.89f * corridor->min_speed, .40f, .96f * phys.run_speed);
            // On short crossings, including untucked climbs, full speed
            // can bring the biped to the wall before the arc rises above
            // it. Use the measured speed. Keep momentum across long gaps.
            const float spare = motion_tx_clampf((float)flight / 30.f * phys.run_speed - span, 0.f, 1.f);
            const bool precision = corridor->min_speed < .80f * phys.run_speed;
            const float speed = precision ? motion_tx_clampf(corridor->min_speed, .65f, phys.run_speed) : phys.run_speed;
            // Issue a standing jump with two simulation ticks of
            // supported runway left. A tucked arc under a lintel has
            // a shorter window centred on the surveyed takeoff.
            const float window = !precision ? motion_tx_clampf(.55f * spare,.08f,.29f) :
                corridor->tuck ? motion_tx_clampf(speed*.040f,.04f,.09f) :
                                 motion_tx_clampf(2.f*speed/30.f,.04f,.13f);
            bool braking = tx_same && tx.reset_ticks > 0;
            if (braking && along <= -.68f * runup_dist && lateral <= half + .12f) {
                tx.reset_ticks = 0;
                braking = false;
            }
            const bool skewed = lateral > half || (side_speed > .70f && along > -.38f);
            const bool stopped = (vel_along < wanted && along > -.12f) ||
                (precision && vel_along > speed + .45f && along > -window);
            if (braking || skewed || stopped || along > .15f) {
                if (tx_same && !braking && (stopped || along > .15f))
                    tx.reset_ticks = 1;
                out->aim_target = runup_floor ? runup_pt : takeoff;
                out->backing_up = braking || stopped || along > .15f;
                out->in_takeoff_zone = to_take < runup_dist + .25f;
                // A full-speed sideways approach can coast over a thin
                // platform before the stick has turned towards takeoff.
                // Ease into the staging point and leave room to turn.
                const float turn_in = vec_dist_2d(pos,out->aim_target);
                if (out->in_takeoff_zone && phys.run_speed > .01f)
                    out->run_fraction = motion_tx_clampf(turn_in/(.30f*phys.run_speed),.25f,1.f);
                return;
            }
            out->aim_target = along < -runup_dist - .15f ? runup_pt : land;
            out->in_takeoff_zone = along >= -runup_dist - .15f;
            out->align_tol = .28f;
            if (out->in_takeoff_zone) {
                out->run_fraction = speed / (phys.run_speed > .01f ? phys.run_speed : 1.f);
                // Steer to the middle of the opening before crossing its
                // boundary. A distant landing gives too little side correction.
                if (lateral > .025f && along < -.14f)
                    out->aim_target = {takeoff.x + ux*.20f, takeoff.y + uy*.20f, takeoff.z};
                out->supported_step = along < -window && lateral <= half && side_speed < .65f &&
                    along + (vel_along > speed ? vel_along : speed) / 30.f < 0.f;
            }
            out->want_jump = along >= -window && vel_along >= wanted && side_speed < .65f;
            return;
        }
        if (tx_same && tx.reset_ticks > 0) {
            if (along <= -0.35f && lateral <= 0.35f) {
                tx.reset_ticks = 0;
                if (already_committed) {
                    tx.progress_tick = now_tick;
                    tx.best_dist_2d = to_land;
                    tx.best_z = pos.z;
                }
            } else {
                // Landing courtesy suppresses the requested movement. A tick
                // spent waiting cannot count as a step back for the run-up.
                if (tx.yield_start_tick <= 0)
                    tx.reset_ticks--;
                if (tx.reset_ticks == 0 && already_committed) {
                    tx.progress_tick = now_tick;
                    tx.best_dist_2d = to_land;
                    tx.best_z = pos.z;
                }
                out->aim_target = runup_floor ? runup_pt : takeoff;
                out->backing_up = true;
                out->in_takeoff_zone = true;
                out->committed = already_committed;
                return;
            }
        }
        if (lateral > 0.35f && along > -0.55f && along < 0.40f && runup_floor && to_take > 0.30f) {
            out->aim_target = runup_pt;
            out->in_takeoff_zone = (to_take < 1.25f);
            out->committed = already_committed;
            return;
        }
        if (along < -0.45f || lateral > 0.48f) {
            if (lateral <= 0.35f && along >= -1.15f)
                out->aim_target = land;
            else
                out->aim_target = (runup_floor && lateral > 0.30f) ? runup_pt : takeoff;
            out->in_takeoff_zone = (to_take < 1.25f);
            out->committed = already_committed;
            return;
        }
        // A short uphill gap can still need a running start. Compare projected
        // forward travel with the remaining distance, allowing some air control.
        // Check the entire jump window, including the first frame at the lip.
        float min_launch = motion_tx_clampf((span - along) * 0.75f * 30.0f / (float)flight,
            0.0f, phys.run_speed * 0.80f);
        bool gap_need_runup = (vel_along < min_launch && along >= -0.45f && along < 0.15f &&
            runup_floor && tx_same && !tx.backoff_used &&
            ((tx.attempts == 0 && now_tick - tx.start_tick < 25) ||
             (tx.attempts == 1 && tx.ever_airborne && now_tick - leap_tick >= 12)));
        if (gap_need_runup) {
            tx.reset_ticks = 8;
            tx.backoff_used = true;
            out->aim_target = runup_pt;
            out->backing_up = true;
            out->in_takeoff_zone = true;
            out->committed = already_committed;
            return;
        }
        out->aim_target = land;
        out->in_takeoff_zone = true;
        out->align_tol = 0.38f;
        // During the turn out of a backoff the stick points forward before
        // velocity does. Use the runway instead of jumping backwards.
        bool accelerating = tx_same && tx.backoff_used && along < -0.12f && vel_along < min_launch;
        out->want_jump = !accelerating && (!tx_same || tx.attempts < 2) && (along >= -0.35f || to_take <= 0.48f);
        out->committed = already_committed;
        return;
    }

    // Climb / hop on takeoff level (never trapped by `past` while still below landing height).
    bool high_climb = (kind == _motion_tx_climb || dz >= 0.65f);
    float max_lat = high_climb ? 0.45f : 0.55f;
    float max_back = high_climb ? 0.58f : 0.72f;
    float runup_dist = high_climb ? 0.40f : 0.30f;
    real_point3d runup_pt = { takeoff.x - ux * runup_dist, takeoff.y - uy * runup_dist, takeoff.z };
    bool runup_floor = !g_surf.ready || surf_find_support(runup_pt, 0.24f, 0.45f, 0.65f) >= 0;

    if (tx_same && tx.ever_airborne && tx.attempts == 1 && !tx.backoff_used &&
        (still_below || (kind == _motion_tx_hop && !past_on_landing_side)) &&
        now_tick - leap_tick >= 12 && tx.reset_ticks == 0 &&
        (along > span - 0.25f || to_land < 0.45f || lateral > 0.35f)) {
        tx.reset_ticks = 7;
        tx.backoff_used = true;
    }
    if (tx_same && tx.reset_ticks > 0) {
        if (along <= 0.05f && lateral <= 0.35f) {
            tx.reset_ticks = 0;
            if (already_committed) {
                tx.progress_tick = now_tick;
                tx.best_dist_2d = to_land;
                tx.best_z = pos.z;
            }
        } else {
            tx.reset_ticks--;
            if (tx.reset_ticks == 0 && already_committed) {
                tx.progress_tick = now_tick;
                tx.best_dist_2d = to_land;
                tx.best_z = pos.z;
            }
            out->aim_target = runup_floor ? runup_pt : takeoff;
            out->backing_up = true;
            out->in_takeoff_zone = true;
            out->committed = already_committed;
            return;
        }
    }

    if (along < -max_back || lateral > max_lat || along > span + 0.20f) {
        if ((lateral > max_lat && along > -0.35f && runup_floor) || (along > span + 0.20f && runup_floor))
            out->aim_target = runup_pt;
        else if (lateral <= 0.35f && along >= -max_back - 0.30f && along <= span + 0.20f)
            out->aim_target = land;
        else
            out->aim_target = takeoff;
        out->in_takeoff_zone = (to_take < 1.25f);
        out->committed = already_committed;
        return;
    }

    out->aim_target = land;
    if (to_land < 0.55f) {
        out->aim_target.x += ux * 0.35f;
        out->aim_target.y += uy * 0.35f;
    }
    out->in_takeoff_zone = true;
    out->want_jump = true;
    out->align_tol = high_climb ? 0.42f : 0.52f;
    out->committed = already_committed;
}

// Closed-loop horizontal steering toward the landing point while airborne on a physical crossing.
static inline bool motion_tx_air_steer(const s_motion_tx &tx, const real_point3d &pos,
    float vel_x, float vel_y, float run_speed, float *out_wx, float *out_wy)
{
    if (tx.phase != _motion_tx_commit && tx.phase != _motion_tx_exit)
        return false;
    if (tx.kind < _motion_tx_hop || tx.kind > _motion_tx_gap)
        return false;
    float dx = tx.land.x - tx.takeoff.x;
    float dy = tx.land.y - tx.takeoff.y;
    float span = sqrtf(dx*dx + dy*dy);
    float ux = 0.0f, uy = 0.0f;
    if (span > 0.05f) {
        ux = dx / span;
        uy = dy / span;
    }
    real_point3d aim = tx.land;
    float to_land = vec_dist_2d(pos, tx.land);
    if ((tx.kind == _motion_tx_climb || tx.kind == _motion_tx_hop) &&
        pos.z < tx.land.z - 0.10f && span > 0.05f && to_land < 0.55f) {
        aim.x += ux * 0.22f;
        aim.y += uy * 0.22f;
    }
    float ex = aim.x - pos.x;
    float ey = aim.y - pos.y;
    float ed = sqrtf(ex*ex + ey*ey);
    float rs = run_speed > 0.5f ? run_speed : 2.25f;
    bool settle = (pos.z >= tx.land.z - 0.15f && (tx.kind == _motion_tx_drop || ed < 0.85f));
    float sx, sy;
    if (settle) {
        float damp = (ed < 0.40f) ? 0.32f : 0.18f;
        sx = ex - vel_x * damp;
        sy = ey - vel_y * damp;
    } else {
        float dir_x = ed > 0.02f ? ex / ed : ux;
        float dir_y = ed > 0.02f ? ey / ed : uy;
        float v_lat = -vel_x * dir_y + vel_y * dir_x;
        float lat_corr = motion_tx_clampf(-v_lat / rs * 0.45f, -0.55f, 0.55f);
        sx = dir_x - dir_y * lat_corr;
        sy = dir_y + dir_x * lat_corr;
    }
    float sl = sqrtf(sx*sx + sy*sy);
    if (sl < 0.04f) {
        *out_wx = 0.0f;
        *out_wy = 0.0f;
        return true;
    }
    float mag = (settle && ed < 0.35f) ? motion_tx_clampf(sl / 0.35f, 0.0f, 1.0f) : 1.0f;
    *out_wx = (sx / sl) * mag;
    *out_wy = (sy / sl) * mag;
    return true;
}

// Brief courtesy yield at takeoff when a teammate occupies the landing; if it stays blocked,
// return 2 so the caller applies a soft directional delay and chooses another way.
static int motion_tx_landing_yield(int slot, long now_tick, bool landing_occupied, bool can_yield)
{
    s_motion_tx &tx = g_motion_tx[slot & 15];
    if (tx.phase != _motion_tx_entry || !landing_occupied || !can_yield) {
        tx.yield_start_tick = 0;
        return 0;
    }
    if (tx.yield_start_tick <= 0 || now_tick < tx.yield_start_tick)
        tx.yield_start_tick = now_tick;
    if (now_tick - tx.yield_start_tick >= 40) {
        tx.yield_start_tick = 0;
        return 2;
    }
    return 1;
}
