// Additional jump corridors between walkable surfaces. A directed pair can
// have several independent takeoffs. Zero always means the original graph.
// IDs never move while a route or its crossing transaction is using them.
constexpr int k_nav_lane_limit = 4096;
// Dense concave decks can own many independent launch edges. Raising
// the per-origin bound costs no storage, as the pool is shared.
constexpr int k_nav_lane_per_origin = 64;
struct s_nav_lane {
    s_nav_special edge;
    float runway, width, min_speed;
    int blocked_until; // transient geometry, never written to a bake
    short next;
    unsigned char crouch;
    bool logged, walk_obstructed;
};
struct s_nav_lane_book {
    s_nav_lane lanes[k_nav_lane_limit + 1];
    short head[BOT_MAX_WAYPOINTS];
    int count, rejected, duplicate, full;
    long now;
    // Derived from the biped's hard landing limit. Never saved as part
    // of the map. Heavier gravity can make a short downhill jump fatal.
    float safe_impact_sq;
    bool complete;
    // An arc can be clear for another player with different gravity.
    struct s_veto { int id; long until; } veto[16][4];
};
static s_nav_lane_book g_nav_lanes;

// Losses attach to the precise lane, not to every route between the same two rooms.
// Each FFA player has a separate knowledge side, as in leg_cost.
struct s_lane_loss { int tick; unsigned char misses; };
static s_lane_loss g_lane_losses[16][k_nav_lane_limit + 1];

static void nav_lanes_clear()
{
    memset(&g_nav_lanes, 0, sizeof(g_nav_lanes));
    memset(g_lane_losses, 0, sizeof(g_lane_losses));
}

static const s_nav_lane *nav_lane_get(int id, int a, int b)
{
    if (id <= 0 || id > g_nav_lanes.count)
        return nullptr;
    const auto &l = g_nav_lanes.lanes[id];
    return l.edge.from == a && l.edge.to == b ? &l : nullptr;
}

static void nav_lane_veto(int slot, int id, long now)
{
    if (slot < 0 || slot >= 16 || id <= 0 || id > g_nav_lanes.count)
        return;
    auto *oldest = &g_nav_lanes.veto[slot][0];
    for (auto &entry : g_nav_lanes.veto[slot]) {
        if (entry.id == id) { oldest = &entry; break; }
        if (entry.until < oldest->until)
            oldest = &entry;
    }
    *oldest = {id, now + 45};
}

static bool nav_lane_vetoed(int slot, const s_nav_lane &lane, long now)
{
    if (slot >= 0 && slot < 16)
        for (const auto &entry : g_nav_lanes.veto[slot])
            if (entry.until > now && &g_nav_lanes.lanes[entry.id] == &lane)
                return true;
    return false;
}

static bool nav_lane_node(int i)
{
    return i >= 0 && i < g_nav.count && g_nav.nodes[i].kind != 5 && g_nav.nodes[i].kind != 7;
}

static void nav_discovery_offer(int from, int to, const real_point3d &takeoff, const real_point3d &landing,
    float runup, float width, float min_speed, bool crouch, bool walk_obstructed = false)
{
    auto &book = g_nav_lanes;
    const float span = vec_dist_2d(takeoff, landing);
    if (from == to || !nav_lane_node(from) || !nav_lane_node(to) ||
        !(span > 0.35f && span < 16.f && width > 0.f && width <= 16.f &&
          runup > 0.f && runup <= 16.f && min_speed >= 0.f && min_speed <= 15.f &&
          vec_dist_sq(g_nav.nodes[from].pos, takeoff) < 144.f &&
          vec_dist_sq(g_nav.nodes[to].pos, landing) < 144.f)) {
        ++book.rejected;
        return;
    }
    // Keep independent approaches. A second sample from the same patch of
    // floor must not fill the list or change an active plan's launch point.
    int n = 0;
    for (int i = book.head[from]; i; i = book.lanes[i].next) {
        const auto &e = book.lanes[i].edge;
        if (e.to == to && vec_dist_sq(e.takeoff, takeoff) < 0.16f && vec_dist_sq(e.land, landing) < 0.25f) {
            // Neighbouring rectangles can find a shorter line through
            // the same opening. Preserve the old ID, but let the planner
            // consider a material speed, alignment or clearance gain.
            const auto &old = book.lanes[i];
            const bool no_harder = min_speed <= old.min_speed + .025f && (!crouch || old.crouch);
            if (!(min_speed < old.min_speed ||
                  (no_harder && (width > old.width + .30f || runup > old.runway + .35f ||
                                 (!crouch && old.crouch))))) {
                ++book.duplicate;
                return;
            }
        }
        ++n;
    }
    if (n >= k_nav_lane_per_origin || book.count == k_nav_lane_limit) {
        ++book.full;
        return;
    }
    const short id = (short)++book.count;
    auto &l = book.lanes[id];
    l.edge = {(short)from, (short)to, _nav_special_gap, {}, takeoff, landing};
    l.runway = runup;
    l.width = width;
    l.min_speed = min_speed;
    l.crouch = (unsigned char)crouch;
    l.walk_obstructed = walk_obstructed;
    l.next = book.head[from];
    book.head[from] = id;
}

static void nav_lane_result(int side, int id, long tick, bool success)
{
    if (side < 0 || side >= 16 || id <= 0 || id > g_nav_lanes.count)
        return;
    auto &history = g_lane_losses[side][id];
    if (success) {
        history = {};
        return;
    }
    if (tick < history.tick || tick - history.tick >= 450)
        history.misses = 0;
    if (history.misses < 3)
        ++history.misses;
    history.tick = (int)tick;
}

static float nav_lane_delay(int side, int id, long tick)
{
    if (side < 0 || side >= 16 || id <= 0 || id > g_nav_lanes.count)
        return 0.f;
    const auto &h = g_lane_losses[side][id];
    const long age = tick - h.tick;
    return h.misses && age >= 0 && age < 450 ? (4.f * h.misses) * (1.f - age / 450.f) : 0.f;
}

// Compare the real flight time with the available speed. Gravity and run
// speed belong to this bot. A slow carrier must not inherit an Infected
// player's reach. Return a negative number if the landing is above the apex.
static float nav_lane_flight(const s_nav_lane &lane, float gravity, float jump, float tuck)
{
    const float rise = lane.edge.land.z - lane.edge.takeoff.z - (lane.crouch ? .8f * tuck : 0.f);
    const float disc = jump * jump - 2.f * gravity * rise;
    if (disc <= .10f * gravity || gravity <= 0.f || jump <= 0.f)
        return -1.f;
    return (jump + sqrtf(disc)) / gravity;
}

static float nav_lane_speed(const s_nav_lane &lane, float gravity, float jump, float tuck)
{
    if (gravity <= 0.f || jump <= 0.f)
        return lane.min_speed;
    const float flight = nav_lane_flight(lane, gravity, jump, tuck);
    if (flight < 0.f)
        return -1.f;
    return (vec_dist_2d(lane.edge.takeoff, lane.edge.land) + .08f) * (lane.crouch ? 1.08f : 1.06f) / flight;
}

static bool nav_lane_fits(const s_nav_lane &lane, float gravity, float jump, float run_speed, float tuck)
{
    const float required = nav_lane_speed(lane, gravity, jump, tuck);
    if (required < 0.f)
        return false;
    if (gravity > 0.f && jump > 0.f && g_nav_lanes.safe_impact_sq > 0.f) {
        const float drop = lane.edge.takeoff.z - lane.edge.land.z + (lane.crouch ? .8f * tuck : 0.f);
        if (jump * jump + 2.f * gravity * drop > g_nav_lanes.safe_impact_sq)
            return false;
    }
    if (run_speed <= 0.f)
        return true;
    return required <= run_speed && lane.runway >= .25f + .55f * required / run_speed - .02f;
}

static bool nav_lane_usable(const s_nav_lane &lane, long now, float gravity, float jump, float run_speed, float tuck)
{
    return now >= lane.blocked_until && nav_lane_fits(lane, gravity, jump, run_speed, tuck);
}

// Cost includes entering and leaving a useful lane. Penalise low clearance
// and marginal jumps more for a cautious player. No map or player IDs.
static float nav_lane_cost(const s_nav_lane &lane, float distance, float gravity, float jump,
    float speed, float tuck, float caution)
{
    const auto &e = lane.edge;
    float path = vec_dist_2d(g_nav.nodes[e.from].pos, e.takeoff) + vec_dist(e.takeoff, e.land) +
        vec_dist_2d(e.land, g_nav.nodes[e.to].pos);
    float ratio = speed > 0.f ? nav_lane_speed(lane, gravity, jump, tuck) / speed : .8f;
    float risk = clampf((ratio - .76f) * 5.f, 0.f, 1.4f) +
        clampf((.85f - lane.width) * 1.6f, 0.f, 1.f) + (lane.crouch ? .35f : 0.f);
    // Near top speed there is little room for an imperfect start or
    // cross-traffic. Even a bold bot should favour a clean run if close.
    const float reserve = clampf((ratio - .88f) * 10.f, 0.f, 1.2f);
    return distance + .55f * clampf(path - distance, 0.f, 20.f) + .18f * lane.runway +
        reserve + risk * clampf(caution, .35f, 1.75f);
}

// Unmeasured crossings can start on a post above the approach OR on a
// strip just below it. Both mean leaving the floor and re-aligning before
// the jump. A continuous descent with space to run needs no such penalty.
// Include the walk to takeoff and back from the landing in either case.
static float nav_cross_setup(const s_nav_special &e, float distance)
{
    if (e.kind != _nav_special_gap && e.kind != _nav_special_drop)
        return 0.f;
    const auto &a = g_nav.nodes[e.from].pos;
    const auto &b = g_nav.nodes[e.to].pos;
    const float rise = e.takeoff.z - a.z;
    const float approach = vec_dist_2d(a, e.takeoff);
    const float extra = approach + vec_dist(e.takeoff, e.land) + vec_dist_2d(e.land, b) - distance;
    const bool step_down = e.kind == _nav_special_gap && rise < -.25f && -rise > .36f * approach;
    const float setup = (rise > .25f || step_down) ? 2.5f + 1.5f * clampf(fabsf(rise), 0.f, 1.5f) : 0.f;
    return .55f * clampf(extra, 0.f, 20.f) + setup;
}
