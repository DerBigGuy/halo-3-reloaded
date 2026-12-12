// Reconcile the walkable surface, the route graph and observed crossings.
// Only navigation memory is changed. Movement still goes through player actions.
struct s_spatial_trace {
    long unit, tick, grounded, airborne;
    real_point3d last, foot, entry;
    bool have_floor, accelerated;
    int node;
};

struct s_spatial_state {
    s_spatial_trace trace[16];
    int cursor, passes, rect_cursor, training_cursor;
    bool changed;
    long refresh, next_walk, next_retry;
    struct s_ride { real_point3d start, finish; long tick; } rides[8];
    int next_ride;
};
static s_spatial_state g_spatial;

static void spatial_reset()
{
    memset(&g_spatial, 0, sizeof(g_spatial));
    // The same scenario can be re-surveyed with completely different waypoint indices.
    g_nav_objs_scenario = g_nav_tmp_scenario = -1;
    g_places.ready = false;
    g_places.nav_count = 0;
    memset(g_route_stamp, 0, sizeof(g_route_stamp));
}

static void spatial_changed(long now)
{
    g_train_use_valid = false;
    g_nav.bottom_count = 0;
    if (!g_spatial.refresh)
        g_spatial.refresh = now + 30;
}

static bool spatial_reciprocal(int from, int to)
{
    const auto &r = g_surf.rects[to];
    for (int i = 0; i < r.portal_count; ++i)
        if (g_surf.portals[r.portal_first + i].to == from)
            return true;
    return false;
}

// The original ownership flood also follows jumps and drops. At a bridge that
// can assign the floor below to a node above. Only borrow a neighbour's owner
// through a two-way walking portal and only on the patch's actual level.
static void spatial_floor_owner(int id)
{
    auto &r = g_surf.rects[id];
    const auto &old = g_nav.nodes[r.owner].pos;
    if (old.z >= r.zlo - 0.65f && old.z <= r.zhi + 0.65f)
        return;
    real_point3d centre = surf_rect_center(id);
    float best = 3.5f * 3.5f;
    for (int i = 0; i < r.portal_count; ++i) {
        int next = g_surf.portals[r.portal_first + i].to;
        int n = g_surf.rects[next].owner;
        const auto &q = g_nav.nodes[n].pos;
        if (q.z < r.zlo - 0.5f || q.z > r.zhi + 0.5f || !surf_rect_alive(next))
            continue;
        float d = vec_dist_sq(q, centre);
        if (d < best && spatial_reciprocal(id, next)) {
            r.owner = (short)n;
            best = d;
        }
    }
}

// Search a small patch of the ORIGINAL survey, including discarded cells.
// No jumping through ceilings, walking back up a drop, or reviving isolated pits.
// Limit the flood to a local corridor and one collision test per candidate node.
static bool spatial_reconnect(int node, long now)
{
    auto &wp = g_nav.nodes[node];
    if (wp.kind != 5 || wp.sight == k_nav_free_object_slot || bot_out_of_bounds(wp.pos))
        return false;
    for (const auto &o : g_nav_objs) {
        if (o.index == NONE)
            continue;
        for (int k = 0; k < o.covered_count; ++k)
            if (o.covered[k] == node)
                return false;
    }
    int start = surf_find(wp.pos, 1, 0.4f, true);
    if (start < 0)
        return false;
    short queue[64];
    int head = 0, tail = 1, best = -1;
    float best_dist = 4.5f * 4.5f;
    queue[0] = (short)start;
    while (head < tail) {
        int id = queue[head++];
        const auto &r = g_surf.rects[id];
        int n = r.owner;
        const auto &other = g_nav.nodes[n];
        if (other.kind != 5 && other.kind != 7 && other.neighbor_count &&
            other.neighbor_count < BOT_MAX_NEIGHBORS && fabsf(other.pos.z - wp.pos.z) <= 1.0f &&
            other.pos.z >= r.zlo - 0.6f && other.pos.z <= r.zhi + 0.6f) {
            float d = vec_dist_sq(wp.pos, other.pos);
            if (d < best_dist) {
                best_dist = d;
                best = n;
            }
        }
        for (int i = 0; i < r.portal_count && tail < 64; ++i) {
            int next = g_surf.portals[r.portal_first + i].to;
            const auto &nr = g_surf.rects[next];
            if (nr.owner != node && !surf_rect_alive(next))
                continue;
            if (vec_dist_sq(surf_rect_center(next), wp.pos) > 25.0f)
                continue;
            int k = 0;
            while (k < tail && queue[k] != next)
                ++k;
            if (k == tail && spatial_reciprocal(id, next))
                queue[tail++] = (short)next;
        }
    }
    if (best < 0 || bot_line_out_of_bounds(wp.pos, g_nav.nodes[best].pos))
        return false;
    // nav_test_edge checks the far end. Check the discarded endpoint as well.
    real_point3d feet = { wp.pos.x, wp.pos.y, wp.pos.z + 0.25f };
    real_vector3d down = { 0.0f, 0.0f, -0.55f };
    float level = 0.0f;
    if (!bot_ray_static(feet, down, 0, &level) || level < k_bot_steep)
        return false;
    bool forward, back;
    g_nav_solid_vehicles = true;
    nav_test_edge(node, best, &forward, &back);
    g_nav_solid_vehicles = false;
    if (!forward || !back)
        return false;
    wp.kind = 4;
    nav_add_edge(node, best);
    nav_add_edge(best, node);
    spatial_changed(now);
    tele_event(now, -1, "floorlink", node, best);
    return true;
}

// Bind a sample to the surface it stands on. The owner is a hint, never proof
// of a deck change. The fallback is used for narrow walkways and moving decks.
static int spatial_node(const real_point3d &p)
{
    int r = surf_find(p, 0, 0.45f, true);
    int owner = r >= 0 ? g_surf.rects[r].owner : -1;
    if (owner >= 0 && fabsf(g_nav.nodes[owner].pos.z - p.z) < 0.55f &&
        vec_dist_sq(g_nav.nodes[owner].pos, p) < 2.25f)
        return owner;
    int best = -1;
    float score = 2.25f;
    for (int i = 0; i < g_nav.count; ++i) {
        const auto &w = g_nav.nodes[i];
        float dz = w.pos.z - p.z;
        if (fabsf(dz) > 0.55f || w.sight == k_nav_free_object_slot)
            continue;
        float d = vec_dist_sq(w.pos, p) + 3.0f * dz * dz;
        if (d < score) {
            score = d;
            best = i;
        }
    }
    return best;
}

// A recording can nominate a shortcut but cannot override a wall, a one-way
// drop, temporary obstacle, previously failed crossing or occupied vehicle.
static bool spatial_walk(int a, int b, long now)
{
    if (a < 0 || b < 0 || a == b || a >= g_nav.count || b >= g_nav.count)
        return false;
    auto &from = g_nav.nodes[a];
    auto &to = g_nav.nodes[b];
    if (from.kind == 5 || to.kind == 5 || from.kind == 7 || to.kind == 7 ||
        from.neighbor_count >= BOT_MAX_NEIGHBORS || bot_map_has_link(from, b) || nav_special_find(a, b))
        return false;
    for (const auto &cut : g_nav_tmp_cuts)
        if (cut.a == a + 1 && cut.b == b + 1)
            return false;
    float len = vec_dist(from.pos, to.pos);
    if (len > 4.5f || fabsf(to.pos.z - from.pos.z) > 1.0f)
        return false;
    int way[3];
    if (nav_short_way(a, b, 1.35f * len, way))
        return false;
    const auto *shown = bot_train_find_link(a, b);
    if (shown && (shown->flags & _bot_train_link_bots_cannot))
        return false;
    bool forward, back;
    g_nav_solid_vehicles = true;
    nav_test_edge(a, b, &forward, &back);
    g_nav_solid_vehicles = false;
    if (!forward || !back || !bot_ground_between(from.pos, to.pos, NONE, 0.55f))
        return false;
    nav_add_edge(a, b);
    spatial_changed(now);
    tele_event(now, -1, "walklink", a, b);
    return true;
}

// The lift is directional. Keep its endpoints in training, but install the
// actual crossing as a temporary portal so the saved static graph stays clean.
static bool spatial_lift(int a, int b, const real_point3d &entry, const real_point3d &exit, long now)
{
    if (!g_portals_injected || a < 0 || b < 0 || a >= g_nav.count || b >= g_nav.count || a == b ||
        g_portal_edge_count >= BOT_MAX_PORTAL_LINKS || g_nav_special_count >= BOT_MAX_SPECIAL)
        return false;
    const auto &from = g_nav.nodes[a];
    const auto &to = g_nav.nodes[b];
    if (from.kind == 5 || to.kind == 5 || from.kind == 7 || to.kind == 7 ||
        !from.neighbor_count || !to.neighbor_count || from.neighbor_count >= BOT_MAX_NEIGHBORS ||
        bot_map_has_link(from, b) || nav_special_find(a, b) || bot_portal_is_banned(a, b) ||
        exit.z - entry.z < 1.8f || vec_dist_2d(entry, exit) > 5.0f ||
        bot_out_of_bounds(entry) || bot_out_of_bounds(exit))
        return false;
    nav_add_edge(a, b);
    auto &edge = g_portal_edges[g_portal_edge_count++];
    edge.a = (short)a;
    edge.b = (short)b;
    auto &sp = g_nav_special[g_nav_special_count++];
    sp = {};
    sp.from = (short)a;
    sp.to = (short)b;
    sp.kind = _nav_special_lift;
    sp.pad[0] = 1; // measured entrance, already inside the column (runtime only)
    sp.takeoff = entry;
    sp.land = exit;
    spatial_changed(now);
    tele_event(now, -1, "liftlink", a, b);
    return true;
}

// Some levels do not advertise their acceleration volume. Accept an
// otherwise implausible ascent only after two independent complete rides.
static bool spatial_confirm_ride(const s_spatial_trace &t, const real_point3d &p, long now)
{
    if (t.accelerated)
        return true;
    float rise = p.z - t.foot.z;
    if (!g_phys.read || rise < 3.0f || rise < g_phys.hop + 1.0f || now - t.airborne < 30)
        return false;
    for (const auto &ride : g_spatial.rides) {
        if (ride.tick > 0 && now > ride.tick && vec_dist_sq(t.foot, ride.start) < 2.25f &&
            vec_dist_sq(p, ride.finish) < 2.25f)
            return true;
    }
    auto &sample = g_spatial.rides[g_spatial.next_ride];
    g_spatial.next_ride = (g_spatial.next_ride + 1) % 8;
    sample = { t.foot, p, now };
    return false;
}

static void spatial_observe(int player, long now)
{
    const auto &p = g_obj_players[player];
    auto &t = g_spatial.trace[player];
    const auto *u = p.present && p.alive ?
        (const unit_datum *)object_try_and_get_unsafe_and_verify_type(p.unit, _object_mask_unit) : 0;
    if (!u || u->object.parent_object_index != NONE) {
        t = {};
        return;
    }
    const real_point3d &pos = u->object.position;
    if (t.unit != p.unit || now <= t.tick || now - t.tick > 6 || vec_dist_sq(t.last, pos) > 4.0f)
        t = {};
    t.unit = p.unit;
    t.tick = now;
    t.last = pos;
    long phantom = u->unit.last_in_phantom_volume_time;
    bool accelerated = phantom != NONE && now >= phantom && now - phantom <= 6;
    real_point3d feet = { pos.x, pos.y, pos.z + 0.24f };
    real_vector3d down = { 0.0f, 0.0f, -0.45f };
    float level = 0.0f;
    if (!bot_ray_static(feet, down, 0, &level) || level < k_bot_steep) {
        if (!t.have_floor || now - t.grounded > 150) {
            t.have_floor = false;
            return;
        }
        if (!t.airborne) {
            t.airborne = now;
            t.entry = pos;
            t.entry.z = t.foot.z;
        }
        // Aim into the column, not at the deck that can be back above the approach.
        if (pos.z - t.foot.z < 1.4f && vec_dist_2d(t.foot, pos) < 2.0f) {
            t.entry.x = pos.x;
            t.entry.y = pos.y;
        }
        t.accelerated |= accelerated;
        return;
    }

    int n = spatial_node(pos);
    if (n >= 0 && g_nav.nodes[n].kind == 7)
        n = -1;
    if (n >= 0 && g_nav.nodes[n].kind == 5) {
        // A grounded observation can retry a patch that lacked a way out at map load.
        if (g_surf.ready && now >= g_spatial.next_retry && spatial_reconnect(n, now))
            g_spatial.changed = true;
        if (now >= g_spatial.next_retry)
            g_spatial.next_retry = now + 15;
    }
    if (t.have_floor && n >= 0 && t.node >= 0 && t.node != n && g_nav.nodes[n].kind != 5) {
        if (t.airborne && now - t.airborne >= 12 && now - t.grounded <= 150 &&
            pos.z - t.foot.z > 1.8f && vec_dist_2d(t.foot, pos) < 5.0f && spatial_confirm_ride(t, pos, now)) {
            if (spatial_lift(t.node, n, t.entry, pos, now)) {
                auto *link = bot_train_count_link(t.node, n, 1, _bot_train_link_lift);
                if (link)
                    link->lift_offset = bot_lift_offset(g_nav.nodes[t.node].pos, t.entry);
                g_map_memory.dirty = true;
            }
        } else if (!t.airborne && now - t.grounded <= 6 && now >= g_spatial.next_walk &&
            !bot_map_has_link(g_nav.nodes[t.node], n)) {
            g_spatial.next_walk = now + 3;
            if (spatial_walk(t.node, n, now)) {
                bot_train_count_link(t.node, n, 1, _bot_train_link_added);
                g_map_memory.dirty = true;
            }
        }
    }
    t.have_floor = n >= 0 && g_nav.nodes[n].kind != 5;
    t.grounded = now;
    t.foot = pos;
    t.node = n;
    t.airborne = 0;
    t.accelerated = accelerated;
}

static void spatial_tick(long now)
{
    if (!g_nav.surveyed || !g_nav.flood_done || !g_bounds_checked || !g_portals_injected ||
        bot_nav_bake_enabled() || g_nav.count < 8)
        return;
    auto &s = g_spatial;
    if (g_surf.ready) {
        for (int i = 0; i < 64 && s.rect_cursor < g_surf.h.rect_count * 2; ++i)
            spatial_floor_owner(s.rect_cursor++ % g_surf.h.rect_count);
        // Scan a bounded number of slots, testing at most one pruned waypoint per tick.
        for (int i = 0; i < 48 && s.passes < 4; ++i) {
            if (s.cursor >= g_nav.seeded_count) {
                s.cursor = 0;
                if (s.rect_cursor >= g_surf.h.rect_count * 2)
                    s.passes = s.changed ? s.passes + 1 : 4;
                s.changed = false;
                break;
            }
            int n = s.cursor++;
            if (n < g_nav.count && g_nav.nodes[n].kind == 5) {
                s.changed |= spatial_reconnect(n, now);
                break;
            }
        }
    }
    // Recheck historical training under the current geometry, one candidate per tick.
    if (g_nav.vantage_ready) {
        for (int i = 0; i < 32 && s.training_cursor < g_training.link_count; ++i) {
            const auto &l = g_training.links[s.training_cursor++];
            if (l.from < 0 || l.to < 0 || l.from >= g_nav.count || l.to >= g_nav.count ||
                (l.flags & _bot_train_link_bots_cannot) || bot_map_has_link(g_nav.nodes[l.from], l.to))
                continue;
            if (l.flags & _bot_train_link_lift)
                spatial_lift(l.from, l.to, bot_lift_entry(g_nav.nodes[l.from].pos, l.lift_offset),
                    g_nav.nodes[l.to].pos, now);
            else if (!(l.flags & _bot_train_link_jumped) && (l.uses >= 2 || (l.flags & _bot_train_link_added)))
                spatial_walk(l.from, l.to, now);
            break;
        }
    }
    for (int p = (int)(now & 3); p < 16; p += 4)
        spatial_observe(p, now);
    // Fold initial repairs into the first build. Never interrupt a gather
    // already in progress or repeatedly postpone it while players explore.
    if (s.refresh && now >= s.refresh && g_places.phase == 0) {
        s.refresh = 0;
    } else if (s.refresh && now >= s.refresh && g_places.phase == 3 &&
        now - g_places.stable_since >= 360) {
        s.refresh = 0;
        g_places.phase = 0;
        g_places.stable_since = now;
    }
}
