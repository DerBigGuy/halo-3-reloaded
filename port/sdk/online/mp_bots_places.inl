// ---- The map as places (included by mp_bots.cpp; not compiled on its own) ----
//
// The waypoints say where a player can walk. They do not say what a player means by "the room at the top of the
// ramp" or "the bridge": a piece of the map that is one place because everyone in it can see everyone else in it,
// with ways out of it to other places, and a view of some of those and not of others. Without that a bot cannot
// think about a map at all: it can go to a point, but not hold a room, watch a way in, come at someone round the
// side they are not looking at, or tell that the stretch ahead is in plain view of where the enemy probably is.
//
// So the waypoints are gathered into places, once the graph has settled:
//   - a place is grown from one waypoint, along the links, over every waypoint within a few steps that can be seen
//     from it. A wall or a corner ends it, and so does a floor above or below.
//   - places are joined where a link crosses from one to the other (the ways in and out), and how far it is to
//     walk from any place to any other is worked out from that.
//   - for every pair of places near enough to fight across, how much of one can be seen from the other is
//     measured with a few lines of sight (0: nothing, 255: everything).
// It is made of the map only: nothing in it says where anyone is. What the bots know of that is in
// mp_bots_picture.inl, which is laid over this.

#define PLACE_MAX 160
#define PLACE_NONE 255
#define PLACE_MAX_LINKS 10

struct s_place {
    real_point3d centre;
    short centre_node;   // the waypoint nearest the middle of it
    short best_node;     // the one that is the best position (highest vantage)
    short first, count;  // its waypoints: g_places.order[first .. first + count)
    float radius;        // from the centre to its furthest waypoint
    float vantage;       // that best waypoint's score
    float open;          // 0..1: how much of the map within fighting distance looks into it
    unsigned char link_count;
    unsigned char links[PLACE_MAX_LINKS]; // the places that can be walked to from it
};

struct s_places {
    bool ready;
    int phase;           // 0 waiting, 1 gathering, 2 measuring sight, 3 done
    int count;
    bool lanes_final;
    int lane_count;       // known directed approaches when distances were measured
    int nav_count;       // the graph it was made from: how many waypoints, and which map
    long nav_tag;
    long stable_since;   // since when the graph has had that many waypoints
    long built_tick;
    // gathering
    int cursor;          // the next waypoint to try as the start of a place
    int seed;            // the one being grown from
    int q_head, q_tail;
    // measuring sight
    int pair_a, pair_b;
    unsigned char of_node[BOT_MAX_WAYPOINTS];
    short order[BOT_MAX_WAYPOINTS];
    short queue[BOT_MAX_WAYPOINTS];
    s_place p[PLACE_MAX];
    unsigned char sees[PLACE_MAX][PLACE_MAX];
    float walk[PLACE_MAX][PLACE_MAX];
};
static s_places g_places;

static bool places_ready(void)
{
    return g_places.ready && g_places.count > 1;
}

static int place_of_node(int node)
{
    if (!g_places.ready || node < 0 || node >= g_places.nav_count || node >= BOT_MAX_WAYPOINTS)
        return -1;
    int pl = g_places.of_node[node];
    return (pl < g_places.count) ? pl : -1;
}

static bool place_node_usable(int i)
{
    return g_nav.nodes[i].kind != 5 && (g_nav.nodes[i].neighbor_count > 0 || g_nav_lanes.head[i]);
}

static bool place_line_clear(const real_point3d &a, const real_point3d &b)
{
    real_point3d from = { a.x, a.y, a.z + 0.6f };
    real_vector3d ray = { b.x - a.x, b.y - a.y, b.z + 0.5f - from.z };
    return !bot_ray_static(from, ray, 0);
}

// A portal joins places but does not make both sides the same room. Keep
// decks and drops distinct even if they overlap or can see each other.
static bool place_same_floor(int a, int b)
{
    const auto &wa = g_nav.nodes[a];
    const auto &wb = g_nav.nodes[b];
    return (wa.kind == 7) == (wb.kind == 7) && fabsf(wa.pos.z - wb.pos.z) < 0.9f &&
        bot_map_has_link(wb, a) && !nav_special_find(a, b) && !nav_special_find(b, a);
}

// A small island can have a jump for its only exit. If it was unassigned
// while the floor was first grouped, append it without renumbering any
// existing place or losing anyone's sightings. Sight lines to this new
// island start unknown, like a newly discovered route.
static int places_lane_end(int node)
{
    auto &g = g_places;
    if (node < 0 || node >= g.nav_count || !nav_lane_node(node))
        return PLACE_NONE;
    int old = g.of_node[node];
    if (old != PLACE_NONE || g.count == PLACE_MAX || !g_nav_lanes.head[node])
        return old;
    int at = g.count > 0 ? g.p[g.count-1].first + g.p[g.count-1].count : 0;
    if (at >= g.nav_count)
        return PLACE_NONE;
    int id = g.count++;
    auto &p = g.p[id];
    p = {};
    p.centre = g_nav.nodes[node].pos;
    p.centre_node = p.best_node = (short)node;
    p.first = (short)at;
    p.count = 1;
    p.vantage = g_nav.nodes[node].vantage;
    g.order[at] = (short)node;
    g.of_node[node] = (unsigned char)id;
    for (int j = 0; j < g.count; ++j) {
        g.walk[id][j] = g.walk[j][id] = id == j ? 0.f : 1e30f;
        g.sees[id][j] = g.sees[j][id] = id == j ? 255 : 0;
    }
    return id;
}

static void places_add_way(int a, int b, float d, bool incremental)
{
    auto &g = g_places;
    if (a == b || a == PLACE_NONE || b == PLACE_NONE)
        return;
    auto &pl = g.p[a];
    bool have = false;
    for (int j = 0; j < pl.link_count; ++j)
        have |= pl.links[j] == b;
    if (!have && pl.link_count < PLACE_MAX_LINKS)
        pl.links[pl.link_count++] = (unsigned char)b;
    if (d >= g.walk[a][b])
        return;
    g.walk[a][b] = d;
    if (!incremental)
        return;
    // Only paths using this new directed edge can get shorter. Distances
    // to a and from b cannot change under positive edge costs.
    for (int i = 0; i < g.count; ++i) {
        if (g.walk[i][a] >= 1e29f)
            continue;
        float before = g.walk[i][a] + d;
        for (int j = 0; j < g.count; ++j) {
            float through = before + g.walk[b][j];
            if (through < g.walk[i][j])
                g.walk[i][j] = through;
        }
    }
}

static void places_add_lanes(int until, bool incremental)
{
    auto &g = g_places;
    if (!g_phys.read)
        return;
    while (g.lane_count < until) {
        const auto &lane = g_nav_lanes.lanes[++g.lane_count];
        const auto &e = lane.edge;
        if (!nav_lane_node(e.from) || !nav_lane_node(e.to) ||
            !nav_lane_fits(lane, nd_effective_gravity(), nd_jump_velocity(),
                nd_run_speed(), nd_stand_height() - nd_crouch_height()))
            continue;
        int a = places_lane_end(e.from);
        int b = places_lane_end(e.to);
        if (a == PLACE_NONE || b == PLACE_NONE || a == b)
            continue;
        float d = vec_dist(g.p[a].centre,e.takeoff) + vec_dist(e.takeoff,e.land) +
            vec_dist(e.land,g.p[b].centre) + .18f*lane.runway;
        places_add_way(a, b, d, incremental);
    }
}

// The gathering is done: tidy up, and work out what does not take lines of sight.
// Add directed jumps to trip estimates and watched entrances without
// merging the two rooms or erasing this match's activity and threat maps.
// Ignore temporary blocks here. The per-player search handles those.
static void places_measure_walk()
{
    s_places &g = g_places;
    int n = g.nav_count, count = g.count;
    g.lane_count = 0;
    g.lanes_final = g_nav_lanes.complete && g_phys.read;
    // The ways from one to the next, and how far it is to walk between any two.
    for (int a = 0; a < count; a++) {
        g.p[a].link_count = 0;
        for (int b = 0; b < count; b++)
            g.walk[a][b] = (a == b) ? 0.0f : 1e30f;
    }
    for (int i = 0; i < n; i++) {
        int a = g.of_node[i];
        if (a == PLACE_NONE)
            continue;
        const s_bot_waypoint &wp = g_nav.nodes[i];
        if (wp.kind == 5)
            continue;
        for (int k = 0; k < wp.neighbor_count; ++k) {
            int nb = wp.neighbors[k];
            if (nb < 0 || nb >= n || g_nav.nodes[nb].kind == 5)
                continue;
            int b = g.of_node[nb];
            if (b == PLACE_NONE || b == a)
                continue;
            float d = vec_dist(g.p[a].centre, wp.pos) + vec_dist(wp.pos, g_nav.nodes[nb].pos) +
                vec_dist(g_nav.nodes[nb].pos, g.p[b].centre);
            places_add_way(a, b, d, false);
        }
    }
    places_add_lanes(g_nav_lanes.count, false);
    count = g.count;
    for (int k = 0; k < count; k++) {
        for (int a = 0; a < count; a++) {
            float ak = g.walk[a][k];
            if (ak > 1e29f)
                continue;
            for (int b = 0; b < count; b++) {
                float through = ak + g.walk[k][b];
                if (through < g.walk[a][b])
                    g.walk[a][b] = through;
            }
        }
    }
}

static void places_finish_gather(void)
{
    s_places &g = g_places;
    int n = g.nav_count;
    // Waypoints nobody took (out of sight of every start, or past the limit on places): to whichever place a
    // link joins them to.
    for (int pass = 0; pass < 12; pass++) {
        bool changed = false;
        for (int i = 0; i < n; i++) {
            if (!place_node_usable(i))
                continue;
            const s_bot_waypoint &wp = g_nav.nodes[i];
            for (int k = 0; k < wp.neighbor_count; k++) {
                int nb = wp.neighbors[k];
                if (nb < 0 || nb >= n || !place_node_usable(nb) || !place_same_floor(i, nb))
                    continue;
                if (g.of_node[i] == PLACE_NONE && g.of_node[nb] != PLACE_NONE) {
                    g.of_node[i] = g.of_node[nb];
                    changed = true;
                } else if (g.of_node[nb] == PLACE_NONE && g.of_node[i] != PLACE_NONE) {
                    g.of_node[nb] = g.of_node[i];
                    changed = true;
                }
            }
        }
        if (!changed)
            break;
    }
    // A place of one or two waypoints (a step, a ledge) is part of whatever it is joined to most.
    static short size[PLACE_MAX];
    static short joined[PLACE_MAX];
    for (int pass = 0; pass < 3; pass++) {
        memset(size, 0, sizeof(size));
        for (int i = 0; i < n; i++) {
            if (g.of_node[i] != PLACE_NONE)
                size[g.of_node[i]]++;
        }
        bool changed = false;
        for (int a = 0; a < g.count; a++) {
            if (size[a] == 0 || size[a] > 2)
                continue;
            memset(joined, 0, sizeof(joined));
            for (int i = 0; i < n; i++) {
                const s_bot_waypoint &wp = g_nav.nodes[i];
                for (int k = 0; k < wp.neighbor_count; k++) {
                    int nb = wp.neighbors[k];
                    if (nb < 0 || nb >= n)
                        continue;
                    int pa = g.of_node[i], pb = g.of_node[nb];
                    if (pa == PLACE_NONE || pb == PLACE_NONE || pa == pb || !place_same_floor(i, nb))
                        continue;
                    if (pa == a)
                        joined[pb]++;
                    else if (pb == a)
                        joined[pa]++;
                }
            }
            int best = -1;
            for (int b = 0; b < g.count; b++) {
                if (joined[b] > 0 && (best < 0 || joined[b] > joined[best]))
                    best = b;
            }
            if (best < 0)
                continue;
            for (int i = 0; i < n; i++) {
                if (g.of_node[i] == a)
                    g.of_node[i] = (unsigned char)best;
            }
            size[best] = (short)(size[best] + size[a]);
            size[a] = 0;
            changed = true;
        }
        if (!changed)
            break;
    }
    // Numbered again without the gaps, and each place's waypoints listed together.
    static unsigned char renumber[PLACE_MAX];
    memset(size, 0, sizeof(size));
    for (int i = 0; i < n; i++) {
        if (g.of_node[i] != PLACE_NONE)
            size[g.of_node[i]]++;
    }
    int count = 0;
    for (int a = 0; a < g.count; a++)
        renumber[a] = (size[a] > 0) ? (unsigned char)count++ : (unsigned char)PLACE_NONE;
    for (int i = 0; i < n; i++) {
        if (g.of_node[i] != PLACE_NONE)
            g.of_node[i] = renumber[g.of_node[i]];
    }
    g.count = count;
    memset(g.p, 0, sizeof(g.p));
    for (int i = 0; i < n; i++) {
        if (g.of_node[i] != PLACE_NONE)
            g.p[g.of_node[i]].count++;
    }
    int at = 0;
    for (int a = 0; a < count; a++) {
        g.p[a].first = (short)at;
        at += g.p[a].count;
        g.p[a].count = 0;
    }
    for (int i = 0; i < n; i++) {
        int a = g.of_node[i];
        if (a == PLACE_NONE)
            continue;
        g.order[g.p[a].first + g.p[a].count++] = (short)i;
    }
    for (int a = 0; a < count; a++) {
        s_place &pl = g.p[a];
        real_point3d sum = { 0.0f, 0.0f, 0.0f };
        for (int k = 0; k < pl.count; k++) {
            const real_point3d &q = g_nav.nodes[g.order[pl.first + k]].pos;
            sum.x += q.x;
            sum.y += q.y;
            sum.z += q.z;
        }
        float inv = 1.0f / (float)(pl.count > 0 ? pl.count : 1);
        pl.centre.x = sum.x * inv;
        pl.centre.y = sum.y * inv;
        pl.centre.z = sum.z * inv;
        float best_d2 = 1e30f, far_d2 = 0.0f, best_v = -1e30f;
        pl.centre_node = -1;
        pl.best_node = -1;
        for (int k = 0; k < pl.count; k++) {
            int node = g.order[pl.first + k];
            float d2 = vec_dist_sq(g_nav.nodes[node].pos, pl.centre);
            if (d2 < best_d2) {
                best_d2 = d2;
                pl.centre_node = (short)node;
            }
            if (d2 > far_d2)
                far_d2 = d2;
            if (g_nav.nodes[node].vantage > best_v) {
                best_v = g_nav.nodes[node].vantage;
                pl.best_node = (short)node;
            }
        }
        pl.radius = sqrtf(far_d2);
        pl.vantage = best_v;
        if (pl.centre_node >= 0)
            pl.centre = g_nav.nodes[pl.centre_node].pos; // (somewhere that can be stood on)
    }
    places_measure_walk();
    count = g.count;
    memset(g.sees, 0, sizeof(g.sees));
    for (int a = 0; a < count; a++)
        g.sees[a][a] = 255;
    g.pair_a = 0;
    g.pair_b = 1;
}

static void places_finish_sight(long now_tick)
{
    s_places &g = g_places;
    for (int a = 0; a < g.count; a++) {
        float looked = 0.0f, could = 0.0f;
        for (int b = 0; b < g.count; b++) {
            if (b == a || vec_dist_sq(g.p[a].centre, g.p[b].centre) > 45.0f * 45.0f)
                continue;
            could += (float)g.p[b].count;
            looked += (float)g.p[b].count * (float)g.sees[b][a] * (1.0f / 255.0f);
        }
        g.p[a].open = (could > 0.0f) ? looked / could : 0.0f;
    }
    g.ready = true;
    g.built_tick = now_tick;
    if (bot_log_enabled()) {
        char line[128];
        csnzprintf(line, sizeof(line), "mp-bots: the map as places: %d places from %d waypoints\n", g.count, g.nav_count);
        bot_log(line);
    }
    // Simulation runs: the places, for looking at afterwards ("botsim PL").
    if (bot_tele_on()) {
        char line[256];
        for (int a = 0; a < g.count; a++) {
            const s_place &pl = g.p[a];
            int seen = 0, some = 0;
            for (int b = 0; b < g.count; b++) {
                if (b != a && g.sees[a][b] >= 128)
                    seen++;
                if (b != a && g.sees[a][b] > 0)
                    some++;
            }
            int len = 0;
            csnzprintf(line, sizeof(line), "botsim PL i=%d x=%d y=%d z=%d n=%d r=%d v=%d open=%d sees=%d some=%d to=", a,
                (int)(pl.centre.x * 100.0f), (int)(pl.centre.y * 100.0f), (int)(pl.centre.z * 100.0f), (int)pl.count,
                (int)(pl.radius * 100.0f), (int)(pl.vantage * 100.0f), (int)(pl.open * 100.0f), seen, some);
            while (line[len] != 0)
                len++;
            for (int k = 0; k < pl.link_count && len < (int)sizeof(line) - 8; k++) {
                csnzprintf(line + len, sizeof(line) - len, k ? ",%d" : "%d", (int)pl.links[k]);
                while (line[len] != 0)
                    len++;
            }
            line[len++] = '\n';
            line[len] = 0;
            bot_tele_out(line);
            // ("botsim PV": how much of each other place it sees, one hex digit each, 0 nothing .. f all.)
            static char row[PLACE_MAX + 48];
            csnzprintf(row, sizeof(row), "botsim PV i=%d v=", a);
            len = 0;
            while (row[len] != 0)
                len++;
            for (int b = 0; b < g.count; b++)
                row[len++] = "0123456789abcdef"[g.sees[a][b] >> 4];
            row[len++] = '\n';
            row[len] = 0;
            bot_tele_out(row);
        }
    }
}

// A few lines of sight a tick until it is done. Made again when the graph it was made from has changed and then
// stood still for a few seconds (a map still being learned grows for a while; one read from its file does not).
static void places_tick(long now_tick)
{
    s_places &g = g_places;
    if (!g_nav.vantage_ready || g_nav.count < 8) {
        g.ready = false;
        g.phase = 0;
        g.nav_count = 0;
        return;
    }
    if (g.nav_count != g_nav.count || g.nav_tag != g_nav.built_for_scenario || now_tick < g.stable_since) {
        // (What was made from the graph as it was goes on being used, if it was the same map, until the new one is done.)
        if (g.nav_tag != g_nav.built_for_scenario || g_nav.count < g.nav_count)
            g.ready = false;
        g.nav_count = g_nav.count;
        g.nav_tag = g_nav.built_for_scenario;
        g.stable_since = now_tick;
        g.phase = 0;
        return;
    }
    if (g.phase == 3) {
        if (g_nav_lanes.complete && g_phys.read && (!g.lanes_final || g.lane_count != g_nav_lanes.count))
            places_measure_walk();
        else if (g.lane_count < g_nav_lanes.count)
            places_add_lanes(g.lane_count+4 < g_nav_lanes.count ? g.lane_count+4 : g_nav_lanes.count, true);
        return;
    }
    if (g.phase == 0) {
        if (now_tick - g.stable_since < 90)
            return;
        g.ready = false;
        memset(g.of_node, PLACE_NONE, sizeof(g.of_node));
        g.count = 0;
        g.cursor = 0;
        g.seed = -1;
        g.q_head = g.q_tail = 0;
        g.phase = 1;
    }
    long rays_before = g_static_rays;
    const long budget = 350;
    if (g.phase == 1) {
        const float reach = clampf(4.6f * g_nav.step, 6.0f, 11.0f);
        while (g_static_rays - rays_before < budget) {
            if (g.q_head >= g.q_tail) {
                while (g.cursor < g.nav_count &&
                       (g.of_node[g.cursor] != PLACE_NONE || !place_node_usable(g.cursor)))
                    g.cursor++;
                if (g.cursor >= g.nav_count || g.count >= PLACE_MAX) {
                    places_finish_gather();
                    g.phase = 2;
                    break;
                }
                g.seed = g.cursor;
                g.of_node[g.seed] = (unsigned char)g.count++;
                g.q_head = g.q_tail = 0;
                g.queue[g.q_tail++] = (short)g.seed;
            }
            int cur = g.queue[g.q_head++];
            const s_bot_waypoint &wp = g_nav.nodes[cur];
            const real_point3d &sp = g_nav.nodes[g.seed].pos;
            for (int k = 0; k < wp.neighbor_count; k++) {
                int nb = wp.neighbors[k];
                if (nb < 0 || nb >= g.nav_count || g.of_node[nb] != PLACE_NONE || !place_node_usable(nb))
                    continue;
                const real_point3d &np = g_nav.nodes[nb].pos;
                if (vec_dist_2d(sp, np) > reach || fabsf(np.z - sp.z) > 1.4f || !place_same_floor(cur, nb))
                    continue;
                if (!place_line_clear(sp, np))
                    continue;
                g.of_node[nb] = g.of_node[g.seed];
                if (g.q_tail < BOT_MAX_WAYPOINTS)
                    g.queue[g.q_tail++] = (short)nb;
            }
        }
        return;
    }
    if (g.phase == 2) {
        while (g_static_rays - rays_before < budget) {
            if (g.pair_a >= g.count - 1) {
                places_finish_sight(now_tick);
                g.phase = 3;
                return;
            }
            int a = g.pair_a, b = g.pair_b;
            if (++g.pair_b >= g.count) {
                g.pair_a++;
                g.pair_b = g.pair_a + 1;
            }
            const s_place &pa = g.p[a];
            const s_place &pb = g.p[b];
            if (pa.count <= 0 || pb.count <= 0 || vec_dist_sq(pa.centre, pb.centre) > 45.0f * 45.0f)
                continue;
            // Up to five waypoints of each, spread through it (three of a place of twenty-six said too little of
            // it: the middle of Guardian came out seeing two places where bots standing on it saw into six).
            int na[5], nb[5];
            int ka = pa.count < 5 ? pa.count : 5, kb = pb.count < 5 ? pb.count : 5;
            for (int i = 0; i < ka; i++)
                na[i] = g.order[pa.first + (i * pa.count) / ka];
            for (int j = 0; j < kb; j++)
                nb[j] = g.order[pb.first + (j * pb.count) / kb];
            int clear = 0;
            for (int i = 0; i < ka; i++) {
                for (int j = 0; j < kb; j++) {
                    if (place_line_clear(g_nav.nodes[na[i]].pos, g_nav.nodes[nb[j]].pos))
                        clear++;
                }
            }
            unsigned char v = (unsigned char)((clear * 255) / (ka * kb));
            g.sees[a][b] = v;
            g.sees[b][a] = v;
        }
    }
}
