// ---- Big vehicles as ground (included by mp_bots.cpp, after mp_bots_vehicles.inl) ----
//
// The bots' map of a level is built from the level itself and leaves vehicles out: they drive away, and a Warthog
// parked across a path at the start of a match must not close it for good. A vehicle too big to be anyone's to drive
// about (an Elephant) is another matter: maps use one as a base, with a game type's flag, bomb or goal on its deck,
// and the bots' map runs straight through it. So each one that stands still is put on the map for as long as it
// stays where it is, the way a player sizes it up when he first sees it:
//  - the waypoints it stands on (under its hull, inside it) are closed;
//  - the links it stands across are tested again with it in the way, and those it blocks are closed (so routes go
//    round it);
//  - its decks and floors are walked over for places to stand, and those are linked to each other and to the ground
//    round it wherever a player could walk or jump between them (up its ramp, off its side).
// When it moves, all of that is undone, and done again once it has stopped. Nothing of it goes into the map the bots
// remember between matches (nav_objects_strip): next match it may be somewhere else.

#define NAV_OBJ_MAX 12
#define NAV_OBJ_NODES 200
#define NAV_OBJ_COVERED 64
#define NAV_OBJ_CUTS 512
static const unsigned char k_nav_kind_on_object = 7;
static const short k_nav_free_object_slot = -7; // (sight of a dead waypoint left by an object: free to use again)

struct s_nav_object {
    long index;          // the vehicle, NONE for an unused slot
    real_point3d pos;    // where it was when it was put on the map
    float radius;
    bool big;            // big enough to stand on and go into (an Elephant): its floors go on the map too
    int stage;           // 0 waiting to be still, 1 closing what it stands on, 2 its floors, 3 linking them, 4 done
    long still_since;
    int link_cursor, sample_cursor, apron_cursor, deck_count;
    short nodes[NAV_OBJ_NODES];
    int node_count;
    short covered[NAV_OBJ_COVERED];
    unsigned char covered_kind[NAV_OBJ_COVERED];
    int covered_count;
    short cut_from[NAV_OBJ_CUTS], cut_to[NAV_OBJ_CUTS]; // links of the map taken out while it is there
    int cut_count;
};
static s_nav_object g_nav_objs[NAV_OBJ_MAX];
static int g_nav_obj_why[4]; // floors turned down: 0 too steep, 1 no headroom, 2 no room to stand, 3 too close to another
static long g_nav_objs_scenario = -1;

static void nav_obj_cut(s_nav_object &o, int a, int b)
{
    if (!bot_map_has_link(g_nav.nodes[a], b))
        return;
    // Never delete an edge unless we have room to record and restore it in nav_obj_undo!
    if (o.cut_count >= NAV_OBJ_CUTS)
        return;
    nav_remove_edge(a, b);
    o.cut_from[o.cut_count] = (short)a;
    o.cut_to[o.cut_count] = (short)b;
    o.cut_count++;
}

// Something over this spot at head height or below (it is under a hull, or inside one).
static bool nav_obj_spot_covered(const real_point3d &p)
{
    real_point3d from = { p.x, p.y, p.z + 1.5f };
    real_vector3d down = { 0.0f, 0.0f, -1.3f };
    real_point3d waist = { p.x, p.y, p.z + 0.15f };
    real_vector3d up = { 0.0f, 0.0f, 1.3f };
    return bot_ray_static(from, down, 0) || bot_ray_static(waist, up, 0);
}

static int nav_obj_new_node(const real_point3d &pos)
{
    int idx = -1;
    for (int i = 0; i < g_nav.count; i++) {
        if (g_nav.nodes[i].kind == 5 && g_nav.nodes[i].sight == k_nav_free_object_slot && g_nav.nodes[i].neighbor_count == 0) {
            idx = i;
            break;
        }
    }
    if (idx < 0) {
        if (g_nav.count >= BOT_MAX_WAYPOINTS - 8)
            return -1;
        idx = g_nav.count++;
        // The moving object's survey owns these nodes. Otherwise the static flood
        // grows from them and prunes them before the first ramp link is tested.
        if (g_nav.flood_cursor == idx) ++g_nav.flood_cursor;
        if (g_nav.vantage_cursor == idx) ++g_nav.vantage_cursor;
        if (g_nav.pruned_count == idx) ++g_nav.pruned_count;
    }
    s_bot_waypoint &wp = g_nav.nodes[idx];
    memset(&wp, 0, sizeof(wp));
    wp.pos = pos;
    wp.kind = k_nav_kind_on_object;
    return idx;
}

// Takes it off the map again: its waypoints go, what it closed opens.
static void nav_obj_undo(s_nav_object &o)
{
    for (int k = 0; k < o.node_count; k++) {
        int n = o.nodes[k];
        if (n < 0 || n >= g_nav.count)
            continue;
        for (int i = 0; i < g_nav.count; i++)
            nav_remove_edge(i, n);
        g_nav.nodes[n].neighbor_count = 0;
        g_nav.nodes[n].kind = 5;
        g_nav.nodes[n].sight = k_nav_free_object_slot;
    }
    for (int k = 0; k < o.covered_count; k++) {
        int n = o.covered[k];
        if (n >= 0 && n < g_nav.count && g_nav.nodes[n].kind == 5)
            g_nav.nodes[n].kind = o.covered_kind[k];
    }
    for (int k = 0; k < o.cut_count; k++)
        nav_add_edge(o.cut_from[k], o.cut_to[k]);
    if (bot_tele_on())
        tele_event(g_shared_tick, -1, "objoff", o.node_count, o.cut_count);
    o.node_count = 0;
    o.covered_count = 0;
    o.cut_count = 0;
    o.stage = 0;
    o.link_cursor = o.sample_cursor = o.apron_cursor = o.deck_count = 0;
    if (o.big) g_places.nav_count = 0;
}

// Footing all along a line onto or across it: a vehicle's hull slopes, and a slope too steep to stand on (its sides,
// its nose) is one a player slides back down, however gently it rises step by step.
static bool nav_obj_line_footing(const real_point3d &a, const real_point3d &b)
{
    float dx = b.x - a.x, dy = b.y - a.y;
    float hlen = sqrtf(dx * dx + dy * dy);
    int steps = (int)(hlen / 0.4f) + 1;
    if (steps > 16)
        steps = 16;
    float z = a.z;
    for (int i = 1; i < steps; i++) {
        float t = (float)i / (float)steps;
        real_point3d from = { a.x + dx * t, a.y + dy * t, z + 0.8f };
        real_vector3d down = { 0.0f, 0.0f, -4.4f };
        float hit_t = 1.0f, level = 1.0f;
        if (!bot_ray_static(from, down, &hit_t, &level))
            return false;
        z = from.z - 4.4f * hit_t;
        if (level < k_bot_steep)
            return false;
    }
    return true;
}

// The line from one waypoint to another, at knee and at chest height, meets the vehicle before anything of the level
// (or where the level leaves it clear). Leaves vehicles solid, as nav_obj_work has them.
static bool nav_obj_blocks_line(const real_point3d &a, const real_point3d &b)
{
    static const float k_heights[2] = { 0.5f, 1.2f };
    bool blocked = false;
    for (int h = 0; h < 2 && !blocked; h++) {
        real_point3d from = { a.x, a.y, a.z + k_heights[h] };
        real_vector3d delta = { b.x - a.x, b.y - a.y, b.z - a.z };
        float t_level = 1.0f, t_all = 1.0f;
        g_nav_solid_vehicles = false;
        bool hit_level = bot_ray_static(from, delta, &t_level);
        g_nav_solid_vehicles = true;
        bool hit_all = bot_ray_static(from, delta, &t_all);
        if (hit_all && (!hit_level || t_all < t_level - 0.02f))
            blocked = true;
    }
    g_nav_solid_vehicles = true;
    return blocked;
}

// One piece of the work on one object (each a few hundred rays at most, so no tick stalls).
static void nav_obj_work(s_nav_object &o)
{
    g_nav_solid_vehicles = true;
    const float reach = o.radius + 1.0f;
    if (o.stage == 1) {
        // What it stands on, and what it stands across. (Under something the size of a Warthog there is no waypoint
        // to close worth the name: the links past it are what matter.)
        for (int i = 0; o.big && i < g_nav.count && o.covered_count < NAV_OBJ_COVERED; i++) {
            s_bot_waypoint &wp = g_nav.nodes[i];
            if (wp.kind == 5 || wp.kind == k_nav_kind_on_object || vec_dist_2d(wp.pos, o.pos) > reach ||
                wp.pos.z < o.pos.z - 4.0f || wp.pos.z > o.pos.z + 8.0f)
            {
                continue;
            }
            if (!nav_obj_spot_covered(wp.pos))
                continue;
            // Leave a node intact if there is no room to undo the operation.
            int required = wp.neighbor_count;
            for (int j = 0; j < g_nav.count; ++j)
                required += bot_map_has_link(g_nav.nodes[j], i);
            if (o.cut_count + required > NAV_OBJ_CUTS)
                continue;
            for (int j = 0; j < g_nav.count; j++) {
                if (j != i) {
                    nav_obj_cut(o, j, i);
                }
            }
            while (wp.neighbor_count > 0)
                nav_obj_cut(o, i, wp.neighbors[wp.neighbor_count - 1]);
            o.covered[o.covered_count] = (short)i;
            o.covered_kind[o.covered_count] = wp.kind;
            o.covered_count++;
            wp.kind = 5; // (closed while it is there; nav_objects_strip puts it back in what is saved)
        }
        // Links that pass through it: tested again with it in the way.
        for (int i = 0; i < g_nav.count; i++) {
            s_bot_waypoint &wp = g_nav.nodes[i];
            if (wp.kind == 5 || vec_dist_2d(wp.pos, o.pos) > reach + 6.0f)
                continue;
            for (int k = wp.neighbor_count - 1; k >= 0; k--) {
                int j = wp.neighbors[k];
                const real_point3d &a = wp.pos, &b = g_nav.nodes[j].pos;
                // (Only a line that comes within its reach.)
                float ax = b.x - a.x, ay = b.y - a.y, len2 = ax * ax + ay * ay;
                float u = len2 > 0.01f ? ((o.pos.x - a.x) * ax + (o.pos.y - a.y) * ay) / len2 : 0.0f;
                u = clampf(u, 0.0f, 1.0f);
                float px = a.x + ax * u - o.pos.x, py = a.y + ay * u - o.pos.y;
                if (px * px + py * py > reach * reach)
                    continue;
                // Closed only when it is the vehicle that is in the way. (Not the link's own rules tested again: a
                // surveyed hop, climb, drop or gap fails the old walking test whether a vehicle is there or not.)
                if (nav_obj_blocks_line(a, b))
                    nav_obj_cut(o, i, j);
            }
        }
        o.stage = o.big ? 2 : 4;
        if (!o.big && bot_tele_on())
            tele_event(g_shared_tick, -1, "objcut", (long)(o.radius * 100.0f), o.cut_count);
    } else if (o.stage == 2) {
        // Its floors: down through it a column at a time, every surface with room to stand on it that is not the
        // ground under it.
        const float step = 0.6f; // resolve narrow ramps and the lip where they meet the ground
        int cols = (int)(o.radius / step);
        const int width = cols * 2 + 1;
        int stop = o.sample_cursor + 48;
        while (o.sample_cursor < width * width && o.sample_cursor < stop && o.node_count < NAV_OBJ_NODES) {
            int gx = o.sample_cursor / width - cols;
            int gy = o.sample_cursor % width - cols;
            ++o.sample_cursor;
            float x = o.pos.x + (float)gx * step, y = o.pos.y + (float)gy * step;
            if ((x - o.pos.x) * (x - o.pos.x) + (y - o.pos.y) * (y - o.pos.y) > o.radius * o.radius)
                continue;
            // The ground there, without it.
            g_nav_solid_vehicles = false;
            real_point3d high = { x, y, o.pos.z + o.radius + 2.0f };
            real_vector3d deep = { 0.0f, 0.0f, -(o.radius * 2.0f + 8.0f) };
            float gt = 1.0f;
            float ground_z = bot_ray_static(high, deep, &gt) ? high.z + deep.k * gt : high.z + deep.k;
            g_nav_solid_vehicles = true;
            real_point3d from = high;
            for (int floor = 0; floor < 4 && o.node_count < NAV_OBJ_NODES; floor++) {
                float t = 1.0f, level = 1.0f;
                real_vector3d down = { 0.0f, 0.0f, ground_z - 0.5f - from.z };
                if (down.k > -0.3f || !bot_ray_static(from, down, &t, &level))
                    break;
                real_point3d hit = { x, y, from.z + down.k * t };
                if (hit.z < ground_z + 0.08f)
                    break; // the ground itself
                from.z = hit.z - 0.25f;
                if (level < k_bot_steep) {
                    g_nav_obj_why[0]++;
                    continue;
                }
                // Room to stand: nothing over it to head height.
                real_point3d feet = { x, y, hit.z + 0.1f };
                real_vector3d up = { 0.0f, 0.0f, g_phys.read ? g_phys.stand_height : 0.75f };
                if (bot_ray_static(feet, up, 0)) {
                    g_nav_obj_why[1]++;
                    continue;
                }
                real_point3d spot = hit;
                if (!nav_stand_clear(&spot) || bot_out_of_bounds(spot)) {
                    g_nav_obj_why[2]++;
                    continue;
                }
                bool close = false;
                for (int k = 0; k < o.node_count && !close; k++)
                    close = vec_dist_sq(g_nav.nodes[o.nodes[k]].pos, spot) < 0.6f * 0.6f;
                if (close) {
                    g_nav_obj_why[3]++;
                    continue;
                }
                int n = nav_obj_new_node(spot);
                if (n < 0)
                    break;
                o.nodes[o.node_count++] = (short)n;
            }
        }
        if (o.sample_cursor >= width * width || o.node_count >= NAV_OBJ_NODES) {
            o.stage = 3;
            o.deck_count = o.node_count;
            o.link_cursor = 0;
        }
    } else if (o.stage == 3 && o.apron_cursor < o.deck_count) {
        // Sample the approach to low deck edges. A sparse ground waypoint on
        // either side of a ramp gives no straight line up its middle. These
        // temporary feet of ramps disappear with the object like its decks.
        for (int budget = 3; budget && o.apron_cursor < o.deck_count; --budget) {
            const auto &p = g_nav.nodes[o.nodes[o.apron_cursor++]].pos;
            if (o.node_count >= NAV_OBJ_NODES || o.node_count >= o.deck_count + 32)
                continue;
            for (int d = 0; d < 8; ++d) {
                float yaw = (float)d * k_two_pi / 8.0f;
                real_point3d probe = { p.x + cosf(yaw) * 1.05f, p.y + sinf(yaw) * 1.05f, p.z + 0.28f };
                real_vector3d down = { 0.0f, 0.0f, -1.0f };
                float base = 1.0f, top = 1.0f, level = 0.0f;
                g_nav_solid_vehicles = false;
                bool ground = bot_ray_static(probe, down, &base, &level);
                g_nav_solid_vehicles = true;
                if (!ground || level < k_bot_steep || !bot_ray_static(probe, down, &top) || fabsf(top - base) > 0.05f)
                    continue;
                probe.z -= base;
                int nearest = nav_find_nearest(probe);
                if ((nearest >= 0 && vec_dist_sq(probe, g_nav.nodes[nearest].pos) < 0.49f) ||
                    bot_out_of_bounds(probe) || !nav_stand_clear(&probe) || !nav_obj_line_footing(p, probe))
                    continue;
                int n = nav_obj_new_node(probe);
                if (n >= 0)
                    o.nodes[o.node_count++] = (short)n;
                break;
            }
        }
    } else if (o.stage == 3) {
        // Linked a few at a time: to each other and to the ground round it.
        int done = 0;
        while (o.link_cursor < o.node_count && done < 3) {
            int n = o.nodes[o.link_cursor++];
            done++;
            for (int j = 0; j < g_nav.count; j++) {
                if (j == n || g_nav.nodes[j].kind == 5)
                    continue;
                float d2 = vec_dist_sq(g_nav.nodes[n].pos, g_nav.nodes[j].pos);
                bool mine = (g_nav.nodes[j].kind == k_nav_kind_on_object);
                if (d2 > (mine ? 2.6f * 2.6f : 4.5f * 4.5f))
                    continue;
                // Slots can be reused out of order. A pair inside this object
                // needs testing once, even when some slots came from a prior deck.
                if (mine && j < n)
                    continue;
                bool fwd = false, back = false;
                nav_test_edge(n, j, &fwd, &back);
                if ((fwd || back) && !nav_obj_line_footing(g_nav.nodes[n].pos, g_nav.nodes[j].pos))
                    fwd = back = false;
                if (fwd && g_nav.nodes[n].neighbor_count < BOT_MAX_NEIGHBORS)
                    nav_add_edge(n, j);
                if (back && g_nav.nodes[j].neighbor_count < BOT_MAX_NEIGHBORS)
                    nav_add_edge(j, n);
            }
        }
        if (o.link_cursor >= o.node_count) {
            o.stage = 4;
            g_places.nav_count = 0;
            // Floors nobody can get onto, or off: no use to anyone.
            int linked = 0;
            for (int k = 0; k < o.node_count; k++)
                if (g_nav.nodes[o.nodes[k]].neighbor_count > 0)
                    linked++;
            if (bot_tele_on()) {
                tele_event(g_shared_tick, -1, "objon", o.node_count * 1000 + linked, o.covered_count * 1000 + o.cut_count);
                tele_event(g_shared_tick, -1, "objwhy", g_nav_obj_why[0] * 1000 + g_nav_obj_why[1], g_nav_obj_why[2] * 1000 + g_nav_obj_why[3]);
                for (int k = 0; k < o.node_count; k++) {
                    const s_bot_waypoint &wp = g_nav.nodes[o.nodes[k]];
                    char line[160];
                    csnzprintf(line, sizeof(line), "botsim N obj=%d n=%d x=%ld y=%ld z=%ld links=%d\n", (int)(&o - g_nav_objs),
                        (int)o.nodes[k], (long)(wp.pos.x * 100.0f), (long)(wp.pos.y * 100.0f), (long)(wp.pos.z * 100.0f),
                        (int)wp.neighbor_count);
                    bot_tele_out(line);
                    // (and where its links go, with the height of the far end)
                    for (int e = 0; e < wp.neighbor_count; e++) {
                        const s_bot_waypoint &to = g_nav.nodes[wp.neighbors[e]];
                        csnzprintf(line, sizeof(line), "botsim NL from=%d to=%d x=%ld y=%ld z=%ld kind=%d\n", (int)o.nodes[k],
                            (int)wp.neighbors[e], (long)(to.pos.x * 100.0f), (long)(to.pos.y * 100.0f), (long)(to.pos.z * 100.0f),
                            (int)to.kind);
                        bot_tele_out(line);
                    }
                }
                // Links onto it from the ground.
                for (int j = 0; j < g_nav.count; j++) {
                    const s_bot_waypoint &wp = g_nav.nodes[j];
                    if (wp.kind == k_nav_kind_on_object)
                        continue;
                    for (int e = 0; e < wp.neighbor_count; e++) {
                        if (g_nav.nodes[wp.neighbors[e]].kind != k_nav_kind_on_object)
                            continue;
                        char line[200];
                        csnzprintf(line, sizeof(line), "botsim NI from=%d to=%d x=%ld y=%ld z=%ld\n", j, (int)wp.neighbors[e],
                            (long)(wp.pos.x * 100.0f), (long)(wp.pos.y * 100.0f), (long)(wp.pos.z * 100.0f));
                        bot_tele_out(line);
                    }
                }
            }
        }
    }
    g_nav_solid_vehicles = false;
}

static void nav_objects_tick(long now_tick)
{
    if (g_nav_objs_scenario != g_nav.built_for_scenario) {
        for (int i = 0; i < NAV_OBJ_MAX; i++)
            g_nav_objs[i].index = NONE;
        g_nav_objs_scenario = g_nav.built_for_scenario;
    }
    if (!g_nav.flood_done || !g_bounds_checked || !g_nav.vantage_ready || g_nav.count <= 0)
        return;
    // The big ones in play, and whether each one is where it was.
    for (int s = 0; s < NAV_OBJ_MAX; s++) {
        s_nav_object &o = g_nav_objs[s];
        if (o.index == NONE)
            continue;
        const s_bot_vehicle *v = veh_find(o.index);
        bool gone = (!v || v->flipped);
        bool moved = (!gone && (vec_dist(v->pos, o.pos) > 1.0f || v->speed > 0.5f));
        if (gone || moved) {
            if (o.stage > 0)
                nav_obj_undo(o);
            if (gone || !o.big) {
                o.index = NONE; // (a small one that drives off gives its place up: it is taken again once it stops)
                continue;
            }
            o.pos = v->pos;
            o.still_since = now_tick;
        }
    }
    for (int pass = 0; pass < 2; pass++)
    for (int i = 0; i < g_vehicle_count; i++) {
        const s_bot_vehicle &v = g_vehicles[i];
        // Every vehicle standing still is in the way of whoever walks past it: the links past it close while it is
        // there. The big ones are also ground to climb onto and go into (and are seen to first).
        if (v.radius < 0.9f || v.flipped || (pass == 0) != (v.radius > 4.5f))
            continue;
        if (pass == 1 && v.speed > 0.5f)
            continue; // (a small one on the move is nothing to map yet)
        int free_slot = -1;
        bool known = false;
        for (int s = 0; s < NAV_OBJ_MAX; s++) {
            if (g_nav_objs[s].index == v.index)
                known = true;
            else if (g_nav_objs[s].index == NONE && free_slot < 0)
                free_slot = s;
        }
        if (known || free_slot < 0)
            continue;
        s_nav_object &o = g_nav_objs[free_slot];
        memset(&o, 0, sizeof(o));
        o.index = v.index;
        o.pos = v.pos;
        o.radius = v.radius > 9.0f ? 9.0f : v.radius;
        o.big = (v.radius > 4.5f);
        o.still_since = now_tick;
        o.stage = 0;
    }
    // One piece of work a tick, on the first object that has some.
    for (int s = 0; s < NAV_OBJ_MAX; s++) {
        s_nav_object &o = g_nav_objs[s];
        if (o.index == NONE || o.stage >= 4)
            continue;
        if (o.stage == 0) {
            if (now_tick - o.still_since < 90)
                continue; // (still for three seconds first)
            o.stage = 1;
        }
        nav_obj_work(o);
        break;
    }
}

// What is saved of the map is the map without them (see above).
static void nav_objects_strip(s_bot_waypoint *out, int count)
{
    for (int i = 0; i < count; i++) {
        s_bot_waypoint &wp = out[i];
        if (wp.kind == k_nav_kind_on_object) {
            wp.kind = 5;
            wp.neighbor_count = 0;
            wp.sight = k_nav_free_object_slot;
        }
    }
    for (int i = 0; i < count; i++) {
        s_bot_waypoint &wp = out[i];
        for (int k = wp.neighbor_count - 1; k >= 0; k--) {
            int j = wp.neighbors[k];
            if (j >= 0 && j < count && out[j].kind == 5 && out[j].sight == k_nav_free_object_slot)
                wp.neighbors[k] = wp.neighbors[--wp.neighbor_count];
        }
    }
    for (int s = 0; s < NAV_OBJ_MAX; s++) {
        const s_nav_object &o = g_nav_objs[s];
        if (o.index == NONE)
            continue;
        for (int k = 0; k < o.covered_count; k++) {
            int n = o.covered[k];
            if (n >= 0 && n < count && out[n].kind == 5 && out[n].sight != k_nav_free_object_slot)
                out[n].kind = o.covered_kind[k];
        }
        for (int k = 0; k < o.cut_count; k++) {
            int a = o.cut_from[k], b = o.cut_to[k];
            if (a < 0 || a >= count || b < 0 || b >= count)
                continue;
            s_bot_waypoint &wp = out[a];
            if (!bot_map_has_link(wp, b) && wp.neighbor_count < BOT_MAX_NEIGHBORS)
                wp.neighbors[wp.neighbor_count++] = (short)b;
        }
    }
}

// ---- Thing or level: what stopped a bot on a link ----
//
// A bot that keeps getting stuck on a link of its map takes the link out, and remembers between matches that it does
// not work. That is right when the level is in the way (a lip the graph thought could be stepped up, a gap). It is
// wrong when a thing was: a Warthog parked across it, a crate knocked into a doorway, a teammate standing in it.
// Those come and go, and a link closed for good over one of them is a way round the map lost for no reason. So
// before a link is blamed, what is in the way along it is looked at: the level (the map's own test, which leaves
// vehicles and players out, sees it too) or a thing (only the full test does, or a player stands on it). A thing
// closes the link for as long as it is there, and the link is never held against the map.

#define NAV_TMP_CUTS 32
struct s_nav_tmp_cut {
    short a, b;          // the link, +1 (0: unused)
    long object;         // what is in the way (a vehicle, a crate, a player's body)
    real_point3d pos;    // where it was
    long until;          // given up on by then whatever happens
};
static s_nav_tmp_cut g_nav_tmp_cuts[NAV_TMP_CUTS];
static long g_nav_tmp_scenario = -1;

// True when a thing, not the level, is in the way along the link a -> b at body height; which thing in *object, and
// whether it is a player.
static bool nav_link_blocked_by_thing(int a, int b, long ignore_unit, long self_abs, long *object, bool *player)
{
    *object = NONE;
    *player = false;
    if (a < 0 || b < 0 || a >= g_nav.count || b >= g_nav.count)
        return false;
    const real_point3d &pa = g_nav.nodes[a].pos, &pb = g_nav.nodes[b].pos;
    // Someone standing on it.
    float lx = pb.x - pa.x, ly = pb.y - pa.y, len2 = lx * lx + ly * ly;
    for (int p = 0; p < 16; p++) {
        const s_obj_player &o = g_obj_players[p];
        if (p == (int)(self_abs & 15) || !o.present || !o.alive)
            continue;
        float u = len2 > 0.01f ? clampf(((o.pos.x - pa.x) * lx + (o.pos.y - pa.y) * ly) / len2, 0.0f, 1.0f) : 0.0f;
        float px = pa.x + lx * u - o.pos.x, py = pa.y + ly * u - o.pos.y;
        float pz = pa.z + (pb.z - pa.z) * u - o.pos.z;
        if (px * px + py * py < 0.9f * 0.9f && fabsf(pz) < 1.6f) {
            *object = o.unit;
            *player = true;
            return true;
        }
    }
    // A thing in the way at knee or chest height that the level's own test does not see.
    static const float k_heights[2] = { 0.35f, 0.7f };
    for (int h = 0; h < 2; h++) {
        real_point3d from = { pa.x, pa.y, pa.z + k_heights[h] };
        real_vector3d along = { pb.x - pa.x, pb.y - pa.y, pb.z - pa.z };
        collision_result hit;
        memset(&hit, 0, sizeof(hit));
        if (!collision_test_vector(k_bot_world_solid_flags, false, &from, &along, ignore_unit, NONE, NONE, &hit))
            continue;
        if (hit.type != _collision_result_object || hit.object_index == NONE)
            return false; // the level
        if (bot_ray_static(from, along, 0))
            return false; // (the level is in the way too)
        *object = hit.object_index;
        return true;
    }
    return false;
}

// Closes a link while a thing is in the way of it.
static void nav_tmp_cut(int a, int b, long object, long now_tick, long hold)
{
    if (!bot_map_has_link(g_nav.nodes[a], b))
        return;
    int slot = -1;
    for (int i = 0; i < NAV_TMP_CUTS; i++) {
        if (g_nav_tmp_cuts[i].a == 0) {
            slot = i;
            break;
        }
    }
    if (slot < 0)
        return; // (full: the bot goes round this time and tries again next)
    s_nav_tmp_cut &c = g_nav_tmp_cuts[slot];
    c.a = (short)(a + 1);
    c.b = (short)(b + 1);
    c.object = object;
    c.until = now_tick + hold;
    c.pos = g_nav.nodes[a].pos;
    if (object != NONE)
        object_get_origin(object, &c.pos);
    nav_remove_edge(a, b);
}

// Opens again the links whose thing has moved off, gone, or been there long enough to try again.
static void nav_tmp_cuts_tick(long now_tick)
{
    if (g_nav_tmp_scenario != g_nav.built_for_scenario) {
        memset(g_nav_tmp_cuts, 0, sizeof(g_nav_tmp_cuts));
        g_nav_tmp_scenario = g_nav.built_for_scenario;
        return;
    }
    if ((now_tick % 15) != 0)
        return;
    for (int i = 0; i < NAV_TMP_CUTS; i++) {
        s_nav_tmp_cut &c = g_nav_tmp_cuts[i];
        if (c.a == 0)
            continue;
        bool open = (now_tick >= c.until);
        if (!open && c.object != NONE) {
            if (!object_try_and_get_unsafe_and_verify_type(c.object, _object_mask_all)) {
                open = true;
            } else {
                real_point3d p;
                object_get_origin(c.object, &p);
                open = (vec_dist(p, c.pos) > 1.2f);
            }
        }
        if (open) {
            int a = c.a - 1, b = c.b - 1;
            if (a < g_nav.count && b < g_nav.count)
                nav_add_edge(a, b);
            c.a = c.b = 0;
        }
    }
}

// What is saved of the map has these links in it.
static void nav_tmp_cuts_strip(s_bot_waypoint *out, int count)
{
    for (int i = 0; i < NAV_TMP_CUTS; i++) {
        const s_nav_tmp_cut &c = g_nav_tmp_cuts[i];
        int a = c.a - 1, b = c.b - 1;
        if (c.a == 0 || a >= count || b >= count)
            continue;
        s_bot_waypoint &wp = out[a];
        if (!bot_map_has_link(wp, b) && wp.neighbor_count < BOT_MAX_NEIGHBORS)
            wp.neighbors[wp.neighbor_count++] = (short)b;
    }
}

// Every vehicle and what the bots make of it, every five seconds: "botsim W" (what it is, where, whether it is
// moving, who is in it, and how far it has been put on their map: stage 4 done; nodes on it and how many are linked).
static void nav_objects_log(long now_tick)
{
    if (!bot_tele_on() || (now_tick % 150) != 0)
        return;
    for (int i = 0; i < g_vehicle_count; i++) {
        const s_bot_vehicle &v = g_vehicles[i];
        int stage = -1, nodes = 0, linked = 0, cuts = 0;
        for (int s = 0; s < NAV_OBJ_MAX; s++) {
            const s_nav_object &o = g_nav_objs[s];
            if (o.index != v.index)
                continue;
            stage = o.stage;
            nodes = o.node_count;
            cuts = o.cut_count;
            for (int k = 0; k < o.node_count; k++)
                if (o.nodes[k] >= 0 && o.nodes[k] < g_nav.count && g_nav.nodes[o.nodes[k]].neighbor_count > 0)
                    linked++;
        }
        char line[256];
        csnzprintf(line, sizeof(line), "botsim W t=%ld v=%ld type=%d x=%ld y=%ld z=%ld r=%ld spd=%ld side=%d flip=%d stage=%d nodes=%d linked=%d cuts=%d\n",
            now_tick, (long)(v.index & 0xFFFF), v.type, (long)(v.pos.x * 100.0f), (long)(v.pos.y * 100.0f),
            (long)(v.pos.z * 100.0f), (long)(v.radius * 100.0f), (long)(v.speed * 100.0f), v.side, v.flipped ? 1 : 0,
            stage, nodes, linked, cuts);
        bot_tele_out(line);
    }
}

// Waypoints put on the map for an object, which the map remembered between matches knows nothing of.
static bool nav_node_on_object(int n)
{
    return n >= 0 && n < g_nav.count && g_nav.nodes[n].kind == k_nav_kind_on_object;
}
