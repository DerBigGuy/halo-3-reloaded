// ---- Physical jump discovery over walkable g_surf boundaries (included by mp_bots.cpp) ----
//
// Independent, deterministic, read-only incremental discovery pass over open boundary segments of `g_surf`.
// Works identically on both existing shipped/loaded surface maps (including older merged deck+railing or tall ramp
// rectangles) and freshly surveyed maps. Uses only `g_phys`, `g_surf`, `g_nav`, `surf_find_support`,
// `bot_ray_static`, `nav_body_blocked`, `bot_out_of_bounds`, and `bot_line_out_of_bounds`, offering validated jump
// lanes to the host via `nav_discovery_offer(...)`. No simulation writes, no map IDs or hardcoded coordinates,
// no human examples, and strictly bounded static memory.

// Query units include the three possible scenery rays per sphere. Stop
// between anchors/candidates, never halfway through a validated flight.
constexpr int k_nd_live_budget = 1900;
struct s_nav_discovery_stats {
    long ticks;
    long peak_work;
    long rects_scanned;
    long open_segments;
    long anchors_tested;
    long headings_scanned;
    long candidates_tested;
    long offers;
    long rays;
    long spheres;
    long oob_checks;
    long rej_no_floor;
    long rej_wall;
    long rej_oob;
    long rej_owner;
    long rej_access, reanchored;
    long rej_physics;
    long rej_walkable;
    long rej_width;
    long rej_runup;
    long rej_landing;
    long rej_exit;
    long rej_arc;
    long rej_duplicate;
};

static const int k_nd_max_side_anchors = 16;
static const int k_nd_max_cands = 16;
static const int k_nd_max_rect_best = 16;
static const int k_nd_max_emitted = 512;

struct s_nd_anchor {
    float x, y;
    float nx, ny;
};

struct s_nd_cand {
    int r_to;
    float hx, hy;
    float d_enter;
    unsigned char band; // 0: level/elevated across opening, 1: lower deck across drop
};

struct s_nd_lane {
    short from, to;
    real_point3d takeoff;
    real_point3d land;
    float runup;
    float width;
    float min_speed;
    float score;
    bool crouch;
    bool trait_only, walk_obstructed;
};

struct s_nav_discovery {
    bool done;
    long bound_rects;
    long bound_portals;
    int rect_idx;
    int side_idx;
    bool side_prepared;
    int anchor_idx;
    int anchor_count;
    s_nd_anchor anchors[k_nd_max_side_anchors];
    bool anchor_prepared;
    real_point3d anchor_pos;
    float anchor_nx, anchor_ny;
    bool anchor_over_railing;
    int cand_idx;
    int cand_count;
    s_nd_cand cands[k_nd_max_cands];
    int rect_best_count;
    s_nd_lane rect_best[k_nd_max_rect_best];
    int emitted_count, oldest;
    s_nd_lane emitted[k_nd_max_emitted];
    int q_spent;
    s_nav_discovery_stats stats;
};

static s_nav_discovery g_nd;

static inline float nd_minf(float a, float b) { return a < b ? a : b; }
static inline float nd_maxf(float a, float b) { return a > b ? a : b; }
static inline float nd_clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

static inline float nd_dist2d(const real_point3d &a, const real_point3d &b)
{
    float dx = b.x - a.x, dy = b.y - a.y;
    return sqrtf(dx * dx + dy * dy);
}

static inline float nd_effective_gravity(void)
{
    float scale = (g_phys.gravity_scale > 0.05f && g_phys.gravity_scale < 5.0f) ? g_phys.gravity_scale : 1.0f;
    float g = g_phys.gravity * scale;
    return (g > 0.25f && g < 60.0f) ? g : 5.08f;
}

static inline float nd_jump_velocity(void)
{
    return (g_phys.jump_velocity > 0.5f && g_phys.jump_velocity < 20.0f) ? g_phys.jump_velocity : 2.67f;
}

static inline float nd_stand_height(void)
{
    return (g_phys.stand_height >= 0.3f && g_phys.stand_height <= 3.0f) ? g_phys.stand_height : 0.7f;
}

static inline float nd_crouch_height(void)
{
    float sh = nd_stand_height();
    return (g_phys.crouch_height >= 0.2f && g_phys.crouch_height <= sh) ? g_phys.crouch_height : (sh * 0.7f);
}

static inline float nd_crouch_lift(void)
{
    return nd_maxf(0.0f, nd_stand_height() - nd_crouch_height()) * 0.80f;
}

static inline float nd_radius(void)
{
    return (g_phys.radius >= 0.05f && g_phys.radius <= 1.0f) ? g_phys.radius : 0.2f;
}

static inline float nd_body_radius(void)
{
    return nd_clampf(nd_radius() * 0.92f, 0.13f, 0.21f);
}

static inline float nd_run_speed(void)
{
    return (g_phys.run_speed >= 0.5f && g_phys.run_speed <= 12.0f) ? g_phys.run_speed : 2.25f;
}

static inline float nd_max_search_speed(void)
{
    return nd_clampf(nd_run_speed() * 1.55f, 2.5f, 6.5f);
}

static inline float nd_walk_k(void)
{
    return (g_phys.walk_k >= 0.5f && g_phys.walk_k < 1.0f) ? g_phys.walk_k : 0.72f;
}

static inline float nd_slope_tan(void)
{
    if (g_phys.slope_tan > 0.05f && g_phys.slope_tan < 3.0f)
        return g_phys.slope_tan;
    float wk = nd_walk_k();
    return sqrtf(1.0f - wk * wk) / wk;
}

static inline float nd_safe_fall(void)
{
    return (g_phys.safe_fall >= 1.5f && g_phys.safe_fall <= 20.0f) ? g_phys.safe_fall : 4.0f;
}

static inline float nd_soft_fall(void)
{
    return (g_phys.soft_fall >= 0.5f && g_phys.soft_fall <= nd_safe_fall()) ? g_phys.soft_fall : 2.0f;
}

// Budget-accounted read-only collision wrappers.
static inline bool nd_ray(const real_point3d &from, const real_vector3d &delta, float *out_t, float *out_level = 0)
{
    g_nd.q_spent++;
    g_nd.stats.rays++;
    return bot_ray_static(from, delta, out_t, out_level);
}

static inline bool nd_blocked(const real_point3d &p, float radius)
{
    g_nd.q_spent += 4;
    g_nd.stats.spheres++;
    return nav_body_blocked(p, radius);
}

static inline bool nd_oob(const real_point3d &feet)
{
    g_nd.q_spent++;
    g_nd.stats.oob_checks++;
    return bot_out_of_bounds(feet, false);
}

static inline bool nd_line_oob(const real_point3d &a, const real_point3d &b)
{
    float dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
    g_nd.q_spent += 2 + (int)sqrtf(dx*dx + dy*dy + dz*dz);
    g_nd.stats.oob_checks++;
    return bot_line_out_of_bounds(a, b, false);
}

static inline bool nd_owner_usable(int node)
{
    if (node < 0 || node >= g_nav.count)
        return false;
    unsigned char k = g_nav.nodes[node].kind;
    return k != 5 && k != 7;
}

static inline bool nd_body_clear_standing(const real_point3d &feet, float r)
{
    float sh = nd_stand_height();
    if (nd_blocked({feet.x, feet.y, feet.z + r + .035f}, r))
        return false;
    real_point3d waist = { feet.x, feet.y, feet.z + nd_maxf(r * 1.45f, sh * 0.48f) };
    if (nd_blocked(waist, r))
        return false;
    real_point3d head = { feet.x, feet.y, feet.z + nd_maxf(sh - r * 1.02f, sh * 0.65f) };
    return !nd_blocked(head, r);
}

// Ballistic flight time from takeoff feet to landing feet at vertical offset `dz = landing.z - takeoff.z`.
static bool nd_flight_time(float dz, bool crouch, float *out_t)
{
    float g = nd_effective_gravity();
    float v0 = nd_jump_velocity();
    float h_jump = (v0 * v0) / (2.0f * g);
    // Reject drops whose fall from jump apex risks lethal landing velocity.
    float dz_eff = crouch ? (dz - nd_crouch_lift()) : dz;
    if (h_jump - dz_eff > nd_safe_fall() * 0.90f)
        return false;
    if (dz_eff > h_jump - 0.05f)
        return false;
    float disc = v0 * v0 - 2.0f * g * dz_eff;
    if (disc < 0.0f)
        return false;
    float t = (v0 + sqrtf(disc)) / g;
    if (t < 0.10f)
        return false;
    *out_t = t;
    return true;
}

static inline float nd_required_speed(float d_horiz, float t_air, bool crouch)
{
    return ((d_horiz + 0.08f) / t_air) * (crouch ? 1.08f : 1.06f);
}

static inline float nd_min_runup_for_speed(float v_req)
{
    float v_base = nd_run_speed();
    float frac = (v_base > 0.2f) ? (v_req / v_base) : 1.0f;
    return nd_clampf(0.25f + 0.55f * frac, 0.35f, 1.10f);
}

// Actual downward ray probe for a point on `g_surf.rects[rect_idx]`, handling merged deck+railing rects,
// multi-storey overlaps, and tall ramp rects without ever trusting `(R.zlo + R.zhi) * 0.5f`.
static bool nd_probe_rect_floor(int rect_idx, float x, float y, float *out_z, float *out_level = 0)
{
    const s_surf_rect &R = g_surf.rects[rect_idx];
    const float wk = nd_walk_k();
    float z_cur = R.zhi + 0.25f;
    const float z_bot = R.zlo - 0.35f;
    for (int iter = 0; iter < 4 && z_cur > z_bot; iter++) {
        real_point3d from = { x, y, z_cur };
        real_vector3d down = { 0.0f, 0.0f, z_bot - z_cur };
        float t = 1.0f, lvl = 0.0f;
        if (!nd_ray(from, down, &t, &lvl))
            return false;
        float zh = z_cur + down.k * t;
        // Skip hits started inside a ceiling/upper floor above this rect's top or non-walkable edges.
        if (z_cur - zh < 0.01f || zh > R.zhi + 0.12f || lvl < wk) {
            z_cur = zh - 0.18f;
            continue;
        }
        if (zh >= R.zlo - 0.30f) {
            *out_z = zh;
            if (out_level)
                *out_level = lvl;
            return true;
        }
        return false;
    }
    return false;
}

static bool nd_probe_floor_near(float x, float y, float z_ref, float max_up, float max_down,
    float *out_z, float *out_level = 0)
{
    real_point3d from = { x, y, z_ref + max_up };
    real_vector3d down = { 0.0f, 0.0f, -(max_up + max_down) };
    float t = 1.0f, lvl = 0.0f;
    if (!nd_ray(from, down, &t, &lvl))
        return false;
    if (t < 0.005f || lvl < nd_walk_k())
        return false;
    *out_z = from.z + down.k * t;
    if (out_level)
        *out_level = lvl;
    return true;
}

// Resolve a usable same-deck g_nav owner for a probed floor point.
static int nd_resolve_owner(int rect_hint, const real_point3d &pt)
{
    int best_r = -1;
    if (rect_hint >= 0 && rect_hint < g_surf.h.rect_count && surf_rect_alive(rect_hint)) {
        const s_surf_rect &R = g_surf.rects[rect_hint];
        if (pt.z >= R.zlo - 0.45f && pt.z <= R.zhi + 0.45f && nd_owner_usable(R.owner) &&
            fabsf(g_nav.nodes[R.owner].pos.z - pt.z) <= 1.50f)
        {
            best_r = rect_hint;
        }
    }
    if (best_r < 0) {
        int r = surf_find_support(pt, 0.25f, 0.45f, 0.45f);
        if (r >= 0 && surf_rect_alive(r)) {
            int o = g_surf.rects[r].owner;
            if (nd_owner_usable(o) && fabsf(g_nav.nodes[o].pos.z - pt.z) <= 1.50f)
                best_r = r;
        }
    }
    if (best_r < 0)
        return -1;
    return g_surf.rects[best_r].owner;
}

// A surface rectangle is an index into the world. An old merged one
// can cover a lip, a ramp and the storey below it. Verify a walk all the
// way between the support point and its graph anchor. A hidden step here
// otherwise becomes an unplanned second jump after a "successful" landing.
static bool nd_walk_access(const real_point3d &p, const real_point3d &q)
{
    const float distance=nd_dist2d(p,q);
    if (distance>5.f || fabsf(q.z-p.z)>.19f+nd_slope_tan()*distance)
        return false;
    const int steps=1+(int)(distance/.23f);
    const float step=distance/(float)steps;
    const float r=nd_body_radius();
    float last=p.z;
    float normal=1.f;
    for (int k=1; k<=steps; ++k) {
        const float t=(float)k/(float)steps;
        real_point3d pos={p.x+(q.x-p.x)*t,p.y+(q.y-p.y)*t,last};
        float level;
        if (!nd_probe_floor_near(pos.x,pos.y,last,.37f,.37f,&pos.z,&level))
            return false;
        // Allow continuous slopes but never mistake a flat-topped raised
        // rail for a ramp just because the two ends are close in XY.
        const float dh=fabsf(pos.z-last);
        if (dh>.16f && ((normal>.97f && level>.97f) || dh>step*nd_slope_tan()+.06f))
            return false;
        if (k==steps && fabsf(pos.z-q.z)>.19f)
            return false;
        if (!nd_body_clear_standing(pos,r))
            return false;
        normal=level;
        last=pos.z;
    }
    return !nd_line_oob(p,q);
}

// A straight chord can just graze a doorway post. Test a single bend
// within a stride on either side before penalising a same-floor walk.
// The approach and exit still need continuous floor and body clearance.
static bool nd_walk_around(const real_point3d &p, const real_point3d &q)
{
    const float span=nd_dist2d(p,q);
    if (span<.45f || span>5.f || fabsf(p.z-q.z)>.16f)
        return false;
    const float s=nd_clampf(2.6f*nd_body_radius(),.38f,.58f)/span;
    for (int side=-1; side<=1; side+=2) {
        real_point3d bend={.5f*(p.x+q.x)+s*side*(q.y-p.y),
                           .5f*(p.y+q.y)-s*side*(q.x-p.x),.5f*(p.z+q.z)};
        if (nd_probe_floor_near(bend.x,bend.y,bend.z,.16f,.16f,&bend.z) &&
            nd_walk_access(p,bend) && nd_walk_access(bend,q))
            return true;
    }
    return false;
}

// Walking down a ledge is directional. A standing biped right at the
// foot of the step would intersect its face, while a moving player above
// the lip can simply walk off. Require an open path at knee and body
// height and continuous floor within one soft drop, with no climb out.
static bool nd_step_off_clear(const real_point3d &a, const real_point3d &b)
{
    const float drop=a.z-b.z;
    if (drop<=.16f || drop>nd_minf(1.5f,nd_soft_fall()))
        return false;
    const float dx=b.x-a.x, dy=b.y-a.y, span=nd_dist2d(a,b);
    if (span<.35f || span>5.f)
        return false;
    const float r=nd_body_radius()/span;
    for (int side=-1; side<=1; ++side) {
        for (int level=0; level<2; ++level) {
            const float h=level ? nd_stand_height()-.05f : .15f;
            if (nd_ray({a.x-side*r*dy,a.y+side*r*dx,a.z+h},{dx,dy,0.f},nullptr))
                return false;
        }
    }
    const int steps=1+(int)(span/.20f);
    float z=a.z;
    for (int k=1; k<=steps; ++k) {
        const float t=(float)k/(float)steps;
        float h;
        if (!nd_probe_floor_near(a.x+dx*t,a.y+dy*t,z,.18f,1.6f,&h) || h<b.z-.14f)
            return false;
        z=h;
    }
    return fabsf(z-b.z)<.18f;
}

// Repair an owner only with a nearby anchor on a proven walkable strip.
// Query the existing spatial buckets, testing at most three alternatives
// in distance order. Never attach by XY alone across floors.
static int nd_access_owner(int preferred, const real_point3d &p)
{
    if (nd_owner_usable(preferred) && nd_walk_access(p,g_nav.nodes[preferred].pos))
        return preferred;
    int best[3]={-1,-1,-1};
    float key[3]={9.f,9.f,9.f};
    const float bucket=g_surf.h.cell*SURF_BUCKET;
    const int cx=(int)floorf((p.x-g_surf.h.x0)/bucket);
    const int cy=(int)floorf((p.y-g_surf.h.y0)/bucket);
    const int reach=1+(int)(3.f/bucket);
    const int bh=((int)g_surf.h.h+SURF_BUCKET-1)/SURF_BUCKET;
    for (int y=cy-reach; y<=cy+reach; ++y) {
        if (y<0 || y>=bh)
            continue;
        for (int x=cx-reach; x<=cx+reach; ++x) {
            if (x<0 || x>=g_surf.bw)
                continue;
            const int b=y*g_surf.bw+x;
            for (int k=g_surf.bucket_first[b]; k<g_surf.bucket_first[b+1]; ++k) {
                const int rect=g_surf.bucket_list[k];
                if (!surf_rect_alive(rect))
                    continue;
                int id=g_surf.rects[rect].owner;
                if (id==preferred || !nd_owner_usable(id) || id==best[0] || id==best[1] || id==best[2])
                    continue;
                const auto &q=g_nav.nodes[id].pos;
                const float dx=q.x-p.x, dy=q.y-p.y, dz=q.z-p.z;
                const float d=dx*dx+dy*dy+3.f*dz*dz;
                if (d>=key[2])
                    continue;
                int n=2;
                while (n>0 && d<key[n-1]) {
                    best[n]=best[n-1];
                    key[n]=key[n-1];
                    --n;
                }
                best[n]=id;
                key[n]=d;
            }
        }
    }
    for (int i=0; i<3 && best[i]>=0; ++i) {
        if (nd_walk_access(p,g_nav.nodes[best[i]].pos)) {
            ++g_nd.stats.reanchored;
            return best[i];
        }
    }
    return -1;
}

// Measure continuous supported straight run-up behind `takeoff` along `(-dir_x, -dir_y)`.
static float nd_measure_runup(const real_point3d &takeoff, float dir_x, float dir_y)
{
    // Sample more finely than a foot radius. A quarter-unit stride can
    // step over a thin rail. Execution uses at most 1.25 units of runway.
    const float step = 0.125f;
    const float max_dist = 1.25f;
    const float body_r = nd_body_radius();
    const float sh = nd_stand_height();
    const float max_step_dz = nd_minf(.145f, step * nd_slope_tan() + 0.06f);
    real_point3d prev = takeoff;
    float runup = 0.0f;
    for (int s = 1; s <= 10; s++) {
        float dist = (float)s * step;
        if (dist > max_dist)
            break;
        float px = takeoff.x - dir_x * dist;
        float py = takeoff.y - dir_y * dist;
        float pz = prev.z;
        if (!nd_probe_floor_near(px, py, prev.z, 0.32f, 0.48f, &pz))
            break;
        if (fabsf(pz - prev.z) > max_step_dz)
            break;
        real_point3d cur = { px, py, pz };
        if (surf_find_support(cur, 0.14f, 0.35f, 0.35f) < 0)
            break;
        if (nd_oob(cur) || !nd_body_clear_standing(cur, body_r))
            break;
        real_point3d w0 = { prev.x, prev.y, prev.z + sh * 0.55f };
        real_vector3d wd = { cur.x - prev.x, cur.y - prev.y, (cur.z + sh * 0.55f) - w0.z };
        if (nd_ray(w0, wd, 0))
            break;
        prev = cur;
        runup = dist;
    }
    return runup;
}

// The point to which the biped actually backs up needs a whole standing
// footprint. Check both shoulders before choosing it. A short, clear start
// is preferable to backing up into a fence just beyond it.
static float nd_staging_distance(const real_point3d &a, float dx, float dy, float run, float minimum)
{
    for (float back=nd_minf(1.25f,run); back>=minimum; back-=.25f) {
        bool good=true;
        for (int side=-1; side<=1; ++side) {
            float x=a.x-dx*back-dy*.14f*side, y=a.y-dy*back+dx*.14f*side;
            float z=a.z;
            if (!nd_probe_floor_near(x,y,a.z,.40f,.40f,&z) || fabsf(z-a.z)>.34f ||
                !nd_body_clear_standing({x,y,z},nd_body_radius()) ||
                surf_find_support({x,y,z},.16f,.38f,.38f)<0) {
                good=false;
                break;
            }
        }
        if (good)
            return back;
    }
    return 0.f;
}

// Measure lateral takeoff clearance to left and right of `takeoff` perpendicular to `(dir_x, dir_y)`.
static void nd_measure_width(const real_point3d &takeoff, float dir_x, float dir_y,
    float *out_left, float *out_right)
{
    const float rx = dir_y, ry = -dir_x; // unit right vector
    const float step = 0.16f;
    const float body_r = nd_clampf(nd_radius() * 0.80f, 0.12f, 0.20f);
    const float sh = nd_stand_height();
    const float max_step_dz = step * nd_slope_tan() + 0.08f;
    float sides[2] = { 0.0f, 0.0f }; // 0: left (-R), 1: right (+R)
    for (int side = 0; side < 2; side++) {
        float sign = (side == 0) ? -1.0f : 1.0f;
        real_point3d prev = takeoff;
        for (int s = 1; s <= 8; s++) {
            float off = sign * (float)s * step;
            float px = takeoff.x + rx * off;
            float py = takeoff.y + ry * off;
            float pz = prev.z;
            if (!nd_probe_floor_near(px, py, prev.z, 0.28f, 0.42f, &pz))
                break;
            if (fabsf(pz - prev.z) > max_step_dz)
                break;
            real_point3d cur = { px, py, pz };
            if (surf_find_support(cur, 0.12f, 0.32f, 0.32f) < 0)
                break;
            if (nd_oob(cur) || !nd_body_clear_standing(cur, body_r))
                break;
            real_point3d w0 = { prev.x, prev.y, prev.z + sh * 0.55f };
            real_vector3d wd = { cur.x - prev.x, cur.y - prev.y, (cur.z + sh * 0.55f) - w0.z };
            if (nd_ray(w0, wd, 0))
                break;
            prev = cur;
            sides[side] = (float)s * step;
        }
    }
    *out_left = sides[0];
    *out_right = sides[1];
}

static bool nd_check_exit_step(const real_point3d &base, float dx, float dy, float dist, float body_r)
{
    const float sh = nd_stand_height();
    const float max_dz = dist * nd_slope_tan() + 0.10f;
    float px = base.x + dx * dist, py = base.y + dy * dist;
    float pz = base.z;
    if (!nd_probe_floor_near(px, py, base.z, 0.32f, 0.48f, &pz))
        return false;
    if (fabsf(pz - base.z) > max_dz)
        return false;
    real_point3d dst = { px, py, pz };
    if (surf_find_support(dst, 0.14f, 0.35f, 0.35f) < 0)
        return false;
    if (nd_oob(dst) || !nd_body_clear_standing(dst, body_r))
        return false;
    real_point3d w0 = { base.x, base.y, base.z + sh * 0.55f };
    real_vector3d wd = { dst.x - base.x, dst.y - base.y, (dst.z + sh * 0.55f) - w0.z };
    return !nd_ray(w0, wd, 0);
}

// A narrow parapet can support a footprint while the deck immediately
// behind it is lower. Walk the normal towards the deck and distinguish
// a discontinuity from a real ramp. The actual deck must have its own
// surface owner. The longer flight is validated from scratch below.
static bool nd_interior_pad(real_point3d &p, float dx, float dy, int &rect)
{
    const float r = nd_radius();
    const float depth = nd_clampf(2.7f*r, .38f, .66f);
    float z;
    if (!nd_probe_floor_near(p.x + dx*depth, p.y + dy*depth, p.z, .22f, .82f, &z) ||
        p.z-z < .245f)
        return true;
    const float mid = (p.z+z)*.5f;
    float height;
    if (nd_probe_floor_near(p.x + dx*depth*.5f, p.y + dy*depth*.5f, mid, .23f, .23f, &height) &&
        fabsf(height-mid)<.10f)
        return true;
    for (int i = 0; i < 3; ++i) {
        float step = depth + i*r;
        real_point3d q = {p.x + dx*step,p.y + dy*step,z};
        if (i && !nd_probe_floor_near(q.x,q.y,z,.16f,.16f,&q.z))
            continue;
        int target = surf_find_support(q, .14f, .20f, .22f);
        if (target >= 0 && nd_body_clear_standing(q,nd_body_radius())) {
            p = q;
            rect = target;
            return true;
        }
    }
    return false;
}

// A trajectory can touch down slightly short, long or off-centre even
// when its ideal parabola is clear. Don't aim at the first point with
// just enough space to stand. Recover a nearby interior landing before
// computing the required speed, heading and arc.
static bool nd_landing_margin(real_point3d &land, float dx, float dy)
{
    const float r=nd_body_radius();
    const float margin=nd_clampf(.58f*r,.075f,.115f);
    const float sx[]={0.f,1.3f,2.5f,0.f,0.f};
    const float sy[]={0.f,0.f,0.f,1.3f,-1.3f};
    for(int k=0; k<5; ++k) {
        real_point3d q=land;
        if (k) {
            q.x+=margin*(dx*sx[k]-dy*sy[k]);
            q.y+=margin*(dy*sx[k]+dx*sy[k]);
            if (!nd_probe_floor_near(q.x,q.y,land.z,.19f,.19f,&q.z) ||
                !nd_body_clear_standing(q,r) || surf_find_support(q,.12f,.24f,.24f)<0)
                continue;
        }
        bool safe=true;
        for(int j=0; j<4 && safe; ++j) {
            const float offset=(j%2==0 ? -margin : margin);
            real_point3d p={q.x+(j<2 ? dx : -dy)*offset,q.y+(j<2 ? dy : dx)*offset,q.z};
            safe=nd_probe_floor_near(p.x,p.y,q.z,.16f,.16f,&p.z) && nd_body_clear_standing(p,r);
        }
        // Also test the mouth of the landing at body radius. A post can
        // graze the descending body even with room to stand behind it.
        // Moving the target farther beyond the post doesn't clear it.
        if (safe) {
            const float entry=nd_clampf(1.10f*r,.14f,.24f);
            real_point3d lip={q.x-dx*entry,q.y-dy*entry,q.z};
            float z;
            if (nd_probe_floor_near(lip.x,lip.y,q.z,.16f,.16f,&z))
                lip.z=z;
            if (!nd_body_clear_standing(lip,r))
                continue;
            land=q;
            return true;
        }
    }
    return false;
}

// Validate landing footprint (rejects 1-ray landing posts) and post-landing exit / overshoot safety.
static bool nd_validate_landing_exit(const real_point3d &land, float dir_x, float dir_y, float req_speed)
{
    const float body_r = nd_body_radius();
    const float sh = nd_stand_height();
    const float rx = dir_y, ry = -dir_x;
    const float foot_off = nd_clampf(nd_radius() * 0.70f, 0.12f, 0.16f);
    const float foot_dz = foot_off * nd_slope_tan() + 0.10f;
    int foot_sup = 0;
    const float ox[3] = { dir_x * foot_off, -rx * foot_off, rx * foot_off };
    const float oy[3] = { dir_y * foot_off, -ry * foot_off, ry * foot_off };
    for (int i = 0; i < 3; i++) {
        float pz = land.z;
        if (nd_probe_floor_near(land.x + ox[i], land.y + oy[i], land.z, 0.28f, 0.38f, &pz) &&
            fabsf(pz - land.z) <= foot_dz)
        {
            foot_sup++;
        }
    }
    if (foot_sup < 2)
        return false;

    // Clean forward exit absorbs landing momentum directly.
    if (nd_check_exit_step(land, dir_x, dir_y, 0.35f, body_r))
        return true;

    // Otherwise allow lateral exit onto a balcony/ledge if a back wall catches forward momentum, or at low speed
    // when both lateral directions along a narrow bridge are open.
    real_point3d w0 = { land.x, land.y, land.z + sh * 0.55f };
    real_vector3d wf = { dir_x * 0.45f, dir_y * 0.45f, 0.0f };
    bool backstop = nd_ray(w0, wf, 0);
    bool left_ok = nd_check_exit_step(land, -rx, -ry, 0.35f, body_r);
    bool right_ok = nd_check_exit_step(land, rx, ry, 0.35f, body_r);
    if (backstop && (left_ok || right_ok))
        return true;
    if (!backstop && req_speed <= nd_run_speed() * 0.55f && left_ok && right_ok)
        return true;
    return false;
}

// Overlapping spheres and chords along the predicted ballistic arc.
static bool nd_validate_arc(const real_point3d &takeoff, const real_point3d &land, float t_air, bool crouch)
{
    const float g = nd_effective_gravity();
    const float v0 = nd_jump_velocity();
    const float sh = nd_stand_height();
    const float lift_max = nd_crouch_lift();
    const float r_arc = nd_body_radius();
    const float dx = land.x - takeoff.x, dy = land.y - takeoff.y;
    const float d_horiz = sqrtf(dx * dx + dy * dy);
    // A short horizontal gap can still have a long rise and fall. Limit
    // travel between samples in both axes to catch rail and lintel clips.
    const float descent = fabsf(v0 - g*t_air);
    int samples = (int)ceilf(nd_maxf(d_horiz, nd_maxf(descent,v0)*t_air) / (1.60f*r_arc));
    samples = samples < 8 ? 8 : samples > 40 ? 40 : samples;

    // Out-of-bounds / soft-barrier check along the rising and descending halves of the arc.
    float t_peak = nd_clampf(v0 / g, 0.05f, t_air * 0.90f);
    float f_peak = t_peak / t_air;
    real_point3d apex_pt = {
        takeoff.x + dx * f_peak,
        takeoff.y + dy * f_peak,
        takeoff.z + v0 * t_peak - 0.5f * g * t_peak * t_peak
    };
    if (nd_line_oob(takeoff, apex_pt) || nd_line_oob(apex_pt, land))
        return false;

    real_point3d prev_mid = { takeoff.x, takeoff.y, takeoff.z + sh * 0.52f };
    for (int i = 1; i < samples; i++) {
        float frac = (float)i / (float)samples;
        float t = frac * t_air;
        float px = takeoff.x + dx * frac;
        float py = takeoff.y + dy * frac;
        float zb = takeoff.z + v0 * t - 0.5f * g * t * t;
        float tuck = crouch ? (lift_max * nd_clampf((frac - 0.15f) / 0.25f, 0.0f, 1.0f)) : 0.0f;
        float z_feet = zb + tuck;
        float z_head = zb + sh;
        float z_lo = z_feet + r_arc + 0.025f;
        float z_hi = z_head - r_arc;
        if (z_lo > z_hi)
            z_lo = z_hi;

        real_point3d lo = { px, py, z_lo };
        real_point3d hi = { px, py, z_hi };
        if (nd_blocked(lo, r_arc) || nd_blocked(hi, r_arc))
            return false;

        real_point3d cur_mid = { px, py, (z_lo + z_hi) * 0.5f };
        real_vector3d seg = { cur_mid.x - prev_mid.x, cur_mid.y - prev_mid.y, cur_mid.z - prev_mid.z };
        if (nd_blocked(cur_mid, r_arc) || nd_ray(prev_mid, seg, 0))
            return false;
        prev_mid = cur_mid;
    }
    real_point3d land_mid = { land.x, land.y, land.z + sh * 0.52f };
    real_vector3d last_seg = { land_mid.x - prev_mid.x, land_mid.y - prev_mid.y, land_mid.z - prev_mid.z };
    if (nd_ray(prev_mid, last_seg, 0))
        return false;
    return true;
}

// A missing survey cell can mean a movable Forge piece, a pruned owner,
// or simply coarse sampling. Require a physical break in the walk, or a
// real obstacle. Follow shallow steps and ramps instead of jumping them.
static bool nd_needs_jump(const real_point3d &takeoff, const real_point3d &land)
{
    const float span = nd_dist2d(takeoff,land);
    const int steps = (int)ceilf(span/.16f);
    if (steps<=0 || steps>48)
        return false;
    const float height = nd_stand_height()*.5f;
    real_point3d last = takeoff;
    for (int i=1; i<=steps; ++i) {
        float u = (float)i/steps;
        real_point3d p = {takeoff.x+(land.x-takeoff.x)*u, takeoff.y+(land.y-takeoff.y)*u, last.z};
        if (!nd_probe_floor_near(p.x,p.y,last.z,.245f,.34f,&p.z))
            return true;
        if (nd_ray({last.x,last.y,last.z+height},{p.x-last.x,p.y-last.y,p.z-last.z},nullptr))
            return true;
        last=p;
    }
    return fabsf(land.z-last.z)>.22f;
}

static bool nd_same_corridor(const s_nd_lane &a, const s_nd_lane &b)
{
    if (a.from != b.from || a.to != b.to)
        return false;
    if (nd_dist2d(a.takeoff, b.takeoff) < 1.25f && nd_dist2d(a.land, b.land) < 1.25f)
        return true;
    // Also merge parallel lanes between the same owner pair in the same speed tier.
    float ax = a.land.x - a.takeoff.x, ay = a.land.y - a.takeoff.y;
    float bx = b.land.x - b.takeoff.x, by = b.land.y - b.takeoff.y;
    float la = sqrtf(ax * ax + ay * ay), lb = sqrtf(bx * bx + by * by);
    if (la > 0.1f && lb > 0.1f && (ax * bx + ay * by) > 0.90f * la * lb &&
        a.trait_only == b.trait_only &&
        nd_dist2d(a.takeoff, b.takeoff) < 2.0f && nd_dist2d(a.land, b.land) < 2.0f)
    {
        return true;
    }
    return false;
}

static void nd_record_rect_lane(const s_nd_lane &lane)
{
    for (int i = 0; i < g_nd.rect_best_count; i++) {
        if (nd_same_corridor(g_nd.rect_best[i], lane)) {
            if (lane.score > g_nd.rect_best[i].score)
                g_nd.rect_best[i] = lane;
            return;
        }
    }
    if (g_nd.rect_best_count < k_nd_max_rect_best) {
        g_nd.rect_best[g_nd.rect_best_count++] = lane;
        return;
    }
    int worst = 0;
    for (int i = 1; i < g_nd.rect_best_count; i++) {
        if (g_nd.rect_best[i].score < g_nd.rect_best[worst].score)
            worst = i;
    }
    if (lane.score > g_nd.rect_best[worst].score)
        g_nd.rect_best[worst] = lane;
}

static void nd_flush_rect_best(void)
{
    // The host keeps stable IDs and bounds the number of exits. Offer the
    // most usable lanes first, independent of the order we sampled headings.
    for (int i = 1; i < g_nd.rect_best_count; ++i) {
        const auto value = g_nd.rect_best[i];
        int j = i;
        while (j && g_nd.rect_best[j-1].score < value.score) {
            g_nd.rect_best[j] = g_nd.rect_best[j-1];
            --j;
        }
        g_nd.rect_best[j] = value;
    }
    for (int i = 0; i < g_nd.rect_best_count; i++) {
        const s_nd_lane &lane = g_nd.rect_best[i];
        int dup_idx = -1;
        for (int j = 0; j < g_nd.emitted_count; j++) {
            if (nd_same_corridor(g_nd.emitted[j], lane)) {
                dup_idx = j;
                break;
            }
        }
        if (dup_idx >= 0) {
            // Only re-offer if this lane is materially better (e.g. standard-speed upgrading trait-only, or
            // significantly wider/easier than an earlier edge-grazing offer).
            const auto &old = g_nd.emitted[dup_idx];
            // A later sample from an adjacent strip may reach the same
            // opening at a lower speed. Keep that option even if score
            // changes little. Published IDs can be in use in mid-flight.
            const bool easier = lane.min_speed + .12f < old.min_speed &&
                lane.width >= old.width - .05f && lane.runup >= old.runup - .1f &&
                (!lane.crouch || old.crouch);
            bool upgrade = (old.trait_only && !lane.trait_only) || easier ||
                (lane.score > old.score + 2.5f);
            if (!upgrade) {
                g_nd.stats.rej_duplicate++;
                continue;
            }
            g_nd.emitted[dup_idx] = lane;
        } else if (g_nd.emitted_count < k_nd_max_emitted) {
            g_nd.emitted[g_nd.emitted_count++] = lane;
        } else {
            // Bounded working set for duplicate checks. A full recent list
            // should not discard all crossings on the rest of a large map.
            g_nd.emitted[g_nd.oldest++] = lane;
            if (g_nd.oldest == k_nd_max_emitted)
                g_nd.oldest = 0;
        }
        g_nd.stats.offers++;
        nav_discovery_offer((int)lane.from, (int)lane.to, lane.takeoff, lane.land,
            lane.runup, lane.width, lane.min_speed, lane.crouch, lane.walk_obstructed);
    }
    g_nd.rect_best_count = 0;
}

// Extract open (non-portaled) boundary runs on side `side` of `g_surf.rects[rect_idx]` and emit deterministic
// cell-center anchors along each open run. Zero collision queries.
static void nd_build_side_anchors(int rect_idx, int side)
{
    static const float k_nx[4] = { 1.0f, -1.0f, 0.0f, 0.0f };
    static const float k_ny[4] = { 0.0f, 0.0f, 1.0f, -1.0f };
    g_nd.anchor_count = 0;
    g_nd.anchor_idx = 0;
    g_nd.anchor_prepared = false;

    const s_surf_rect &R = g_surf.rects[rect_idx];
    const float cell = g_surf.h.cell;
    const bool along_y = (side < 2);
    const int fixed = (side == 0) ? R.x1 : (side == 1) ? R.x0 : (side == 2) ? R.y1 : R.y0;
    const int lo = along_y ? R.y0 : R.x0;
    const int hi = along_y ? R.y1 : R.x1;
    const int side_len = hi - lo + 1;
    if (side_len <= 0 || side_len > 16)
        return;

    const int edge = (side == 0 || side == 2) ? (2 * (fixed + 1)) : (2 * fixed);
    unsigned short covered = 0;
    for (int k = 0; k < R.portal_count; k++) {
        const s_surf_portal &P = g_surf.portals[R.portal_first + k];
        if (P.to < 0 || P.to >= g_surf.h.rect_count || !surf_rect_alive(P.to))
            continue;
        int p_lo = 0, p_hi = -1;
        if (along_y && P.ax == edge && P.bx == edge) {
            int a = (P.ay < P.by ? P.ay : P.by);
            int b = (P.ay > P.by ? P.ay : P.by);
            p_lo = (a - 1) / 2;
            p_hi = (b - 1) / 2;
        } else if (!along_y && P.ay == edge && P.by == edge) {
            int a = (P.ax < P.bx ? P.ax : P.bx);
            int b = (P.ax > P.bx ? P.ax : P.bx);
            p_lo = (a - 1) / 2;
            p_hi = (b - 1) / 2;
        } else {
            continue;
        }
        if (p_lo < lo) p_lo = lo;
        if (p_hi > hi) p_hi = hi;
        for (int v = p_lo; v <= p_hi; v++)
            covered |= (unsigned short)(1u << (v - lo));
    }

    int stride = (int)floorf(0.55f / cell);
    if (stride < 1)
        stride = 1;

    int i = 0;
    while (i < side_len && g_nd.anchor_count < k_nd_max_side_anchors) {
        if (covered & (1u << i)) {
            i++;
            continue;
        }
        int run_a = i;
        while (i < side_len && !(covered & (1u << i)))
            i++;
        int run_b = i - 1;
        g_nd.stats.open_segments++;
        int run_len = run_b - run_a + 1;

        auto push_anchor = [&](float u_cell) {
            if (g_nd.anchor_count >= k_nd_max_side_anchors)
                return;
            s_nd_anchor &A = g_nd.anchors[g_nd.anchor_count++];
            if (along_y) {
                A.x = g_surf.h.x0 + ((float)fixed + 0.5f) * cell;
                A.y = g_surf.h.y0 + ((float)lo + u_cell + 0.5f) * cell;
            } else {
                A.x = g_surf.h.x0 + ((float)lo + u_cell + 0.5f) * cell;
                A.y = g_surf.h.y0 + ((float)fixed + 0.5f) * cell;
            }
            A.nx = k_nx[side];
            A.ny = k_ny[side];
        };

        if (run_len <= 2) {
            push_anchor(0.5f * (float)(run_a + run_b));
        } else {
            for (int u = run_a; u <= run_b && g_nd.anchor_count < k_nd_max_side_anchors; u += stride)
                push_anchor((float)u);
            // Ensure the far end of an open run is also represented if stride stepped short of it.
            if (((run_b - run_a) % stride) != 0 && g_nd.anchor_count < k_nd_max_side_anchors)
                push_anchor((float)run_b);
        }
    }
}

// Validate an open-edge anchor with actual downward rays, handle merged deck+railing rects, fast-reject solid walls,
// and gather candidate landing rects across multiple headings using zero-ray `g_surf` spatial lookups.
static void nd_prepare_anchor(int rect_idx, const s_nd_anchor &anc)
{
    g_nd.cand_count = 0;
    g_nd.cand_idx = 0;
    g_nd.anchor_prepared = true;
    g_nd.stats.anchors_tested++;

    const s_surf_rect &R = g_surf.rects[rect_idx];
    const float cell = g_surf.h.cell;
    float ax = anc.x, ay = anc.y, az = 0.0f;
    if (!nd_probe_rect_floor(rect_idx, ax, ay, &az)) {
        g_nd.stats.rej_no_floor++;
        return;
    }

    // Shipped/merged deck+railing recovery: if a tall rect's outer boundary cell hit a raised rail/lip while 1 cell
    // inward sits a flat deck 0.25..0.90 wu below (not a continuous ramp), anchor from the deck behind the rail.
    bool merged_rail = false;
    if (R.zhi - R.zlo > 0.28f) {
        float in_x = ax - anc.nx * cell;
        float in_y = ay - anc.ny * cell;
        float z_in = 0.0f;
        if (nd_probe_rect_floor(rect_idx, in_x, in_y, &z_in)) {
            float drop_in = az - z_in;
            if (drop_in >= 0.25f && drop_in <= 0.90f) {
                float mid_z = 0.0f;
                bool is_ramp = nd_probe_floor_near(0.5f * (ax + in_x), 0.5f * (ay + in_y),
                    0.5f * (az + z_in), 0.22f, 0.22f, &mid_z) &&
                    fabsf(mid_z - 0.5f * (az + z_in)) <= 0.12f;
                if (!is_ramp) {
                    ax = in_x;
                    ay = in_y;
                    az = z_in;
                    merged_rail = true;
                }
            }
        }
    }

    real_point3d ap = { ax, ay, az };
    if (nd_oob(ap)) {
        g_nd.stats.rej_oob++;
        return;
    }

    // Fast 1-2 ray wall filter: open edge = 1 ray; low railing = 2 rays; full wall = rejected in 2 rays.
    const float sh = nd_stand_height();
    const float g = nd_effective_gravity();
    const float v0 = nd_jump_velocity();
    const float h_jump = (v0 * v0) / (2.0f * g);
    const float lift = nd_crouch_lift();
    const float d_wall = nd_maxf(nd_radius() * 2.5f, cell * 1.15f) + (merged_rail ? cell : 0.0f);
    real_point3d w_from = { ax, ay, az + sh * 0.55f };
    real_vector3d w_dir = { anc.nx * d_wall, anc.ny * d_wall, 0.0f };
    float w_t = 1.0f;
    bool waist_hit = nd_ray(w_from, w_dir, &w_t);
    bool over_railing = merged_rail;
    if (waist_hit) {
        real_point3d h_from = { ax, ay, az + h_jump + lift * 0.5f + 0.12f };
        bool high_hit = nd_ray(h_from, w_dir, 0);
        if (high_hit) {
            // If the hit wasn't a tight wall right against the cell (e.g. a narrow post slightly ahead), check
            // whether +/-35 deg is open before declaring this anchor walled off.
            bool side_open = false;
            if (w_t * d_wall > nd_radius() * 1.4f) {
                static const float k_c35 = 0.819152f, k_s35 = 0.573576f;
                for (int s = -1; s <= 1 && !side_open; s += 2) {
                    float hx = anc.nx * k_c35 - anc.ny * (k_s35 * (float)s);
                    float hy = anc.nx * (k_s35 * (float)s) + anc.ny * k_c35;
                    real_vector3d sd = { hx * d_wall, hy * d_wall, 0.0f };
                    if (!nd_ray(w_from, sd, 0))
                        side_open = true;
                }
            }
            if (!side_open) {
                g_nd.stats.rej_wall++;
                return;
            }
        } else {
            over_railing = true;
        }
    }

    g_nd.anchor_pos = ap;
    g_nd.anchor_nx = anc.nx;
    g_nd.anchor_ny = anc.ny;
    g_nd.anchor_over_railing = over_railing;

    // Build deterministic heading list: 9 fan angles (-60..+60 deg) plus exact bearings to nearby candidate rects
    // so narrow angled doorways cannot slip between fixed ray angles.
    const float v_max = nd_max_search_speed();
    const float max_rise = h_jump + lift - 0.05f;
    const float max_drop = nd_minf(nd_safe_fall() * 0.80f, 3.6f);
    float t_far = 0.0f;
    if (!nd_flight_time(-max_drop, true, &t_far))
        t_far = (2.0f * v0) / g;
    const float d_max = nd_minf(v_max * t_far, 5.5f);
    const float d_min = nd_maxf(nd_radius() * 2.5f, 0.55f);

    static const float k_fan_cos[9] = {
        1.0f, 0.965926f, 0.965926f, 0.866025f, 0.866025f, 0.707107f, 0.707107f, 0.500000f, 0.500000f
    };
    static const float k_fan_sin[9] = {
        0.0f, 0.258819f, -0.258819f, 0.500000f, -0.500000f, 0.707107f, -0.707107f, 0.866025f, -0.866025f
    };
    float head_x[16], head_y[16];
    int head_n = 0;
    for (int f = 0; f < 9; f++) {
        head_x[head_n] = anc.nx * k_fan_cos[f] - anc.ny * k_fan_sin[f];
        head_y[head_n] = anc.nx * k_fan_sin[f] + anc.ny * k_fan_cos[f];
        head_n++;
    }

    // Add exact target-rect headings from the local g_surf buckets (zero collision queries).
    const int owner_from = R.owner;
    int cx0 = (int)floorf((ax - d_max - g_surf.h.x0) / cell);
    int cx1 = (int)floorf((ax + d_max - g_surf.h.x0) / cell);
    int cy0 = (int)floorf((ay - d_max - g_surf.h.y0) / cell);
    int cy1 = (int)floorf((ay + d_max - g_surf.h.y0) / cell);
    if (cx0 < 0) cx0 = 0;
    if (cy0 < 0) cy0 = 0;
    if (cx1 >= g_surf.h.w) cx1 = (int)g_surf.h.w - 1;
    if (cy1 >= g_surf.h.h) cy1 = (int)g_surf.h.h - 1;
    if (cx0 <= cx1 && cy0 <= cy1) {
        int bx0 = cx0 / SURF_BUCKET, bx1 = cx1 / SURF_BUCKET;
        int by0 = cy0 / SURF_BUCKET, by1 = cy1 / SURF_BUCKET;
        for (int by = by0; by <= by1 && head_n < 16; by++) {
            for (int bx = bx0; bx <= bx1 && head_n < 16; bx++) {
                int b = by * g_surf.bw + bx;
                for (int k = g_surf.bucket_first[b]; k < g_surf.bucket_first[b + 1] && head_n < 16; k++) {
                    int rt = g_surf.bucket_list[k];
                    if (rt == rect_idx || !surf_rect_alive(rt))
                        continue;
                    const s_surf_rect &RT = g_surf.rects[rt];
                    if (RT.owner == owner_from || !nd_owner_usable(RT.owner))
                        continue;
                    if (RT.zlo > az + max_rise + 0.35f || RT.zhi < az - max_drop - 0.35f)
                        continue;
                    float wx0 = g_surf.h.x0 + (float)RT.x0 * cell;
                    float wx1 = g_surf.h.x0 + (float)(RT.x1 + 1) * cell;
                    float wy0 = g_surf.h.y0 + (float)RT.y0 * cell;
                    float wy1 = g_surf.h.y0 + (float)(RT.y1 + 1) * cell;
                    float ix = nd_minf((wx1 - wx0) * 0.35f, 0.22f);
                    float iy = nd_minf((wy1 - wy0) * 0.35f, 0.22f);
                    float qx = nd_clampf(ax, wx0 + ix, wx1 - ix);
                    float qy = nd_clampf(ay, wy0 + iy, wy1 - iy);
                    float dx = qx - ax, dy = qy - ay;
                    float dist = sqrtf(dx * dx + dy * dy);
                    if (dist < d_min * 0.7f || dist > d_max)
                        continue;
                    float ux = dx / dist, uy = dy / dist;
                    if (ux * anc.nx + uy * anc.ny < 0.37f) // > ~68 deg off normal
                        continue;
                    bool dup_h = false;
                    for (int hi = 0; hi < head_n; hi++) {
                        if (ux * head_x[hi] + uy * head_y[hi] > 0.992f) { // within ~7 deg
                            dup_h = true;
                            break;
                        }
                    }
                    if (!dup_h) {
                        head_x[head_n] = ux;
                        head_y[head_n] = uy;
                        head_n++;
                    }
                }
            }
        }
    }

    // Step along each heading over `g_surf` buckets (zero collision queries) without breaking early on a shallow
    // drop below an opening: collect at most one landing candidate per elevation band per heading, and require a
    // real gap/railing/elevation before accepting a same-level deck (so angled headings clipping a corner of the
    // takeoff deck continue across the opening).
    const float step_d = nd_clampf(cell * 0.80f, 0.32f, 0.55f);
    for (int hi = 0; hi < head_n; hi++) {
        g_nd.stats.headings_scanned++;
        float hx = head_x[hi], hy = head_y[hi];
        bool found_band[2] = { false, false };
        bool saw_gap = over_railing;
        for (float d = step_d; d <= d_max && (!found_band[0] || !found_band[1]); d += step_d) {
            float px = ax + hx * d;
            float py = ay + hy * d;
            int gx = (int)floorf((px - g_surf.h.x0) / cell);
            int gy = (int)floorf((py - g_surf.h.y0) / cell);
            if (gx < 0 || gy < 0 || gx >= g_surf.h.w || gy >= g_surf.h.h)
                break;
            int b = (gy / SURF_BUCKET) * g_surf.bw + (gx / SURF_BUCKET);
            bool any_same_deck = false;
            int best_r[2] = { -1, -1 };
            float best_zdiff[2] = { 1e9f, 1e9f };
            for (int k = g_surf.bucket_first[b]; k < g_surf.bucket_first[b + 1]; k++) {
                int rt = g_surf.bucket_list[k];
                if (!surf_rect_alive(rt))
                    continue;
                const s_surf_rect &RT = g_surf.rects[rt];
                if (gx < RT.x0 || gx > RT.x1 || gy < RT.y0 || gy > RT.y1)
                    continue;
                if (RT.zlo <= az + 0.35f && RT.zhi >= az - 0.35f)
                    any_same_deck = true;
                if (d < d_min || rt == rect_idx)
                    continue;
                if (RT.owner == owner_from || !nd_owner_usable(RT.owner))
                    continue;
                if (RT.zlo > az + max_rise + 0.35f || RT.zhi < az - max_drop - 0.35f)
                    continue;
                // Band 0: same-level or elevated deck; Band 1: lower deck across drop.
                int band = (RT.zhi >= az - 0.45f) ? 0 : 1;
                if (found_band[band])
                    continue;
                bool elevated = (RT.zlo > az + 0.25f);
                if (band == 0 && !saw_gap && !elevated)
                    continue;
                float zmid = 0.5f * (RT.zlo + RT.zhi);
                float zd = fabsf(zmid - az);
                if (zd < best_zdiff[band]) {
                    best_zdiff[band] = zd;
                    best_r[band] = rt;
                }
            }
            if (!any_same_deck)
                saw_gap = true;
            for (int band = 0; band < 2; band++) {
                if (best_r[band] < 0)
                    continue;
                found_band[band] = true;
                int rt = best_r[band];
                bool dup_c = false;
                for (int ci = 0; ci < g_nd.cand_count; ci++) {
                    const s_nd_cand &C = g_nd.cands[ci];
                    if (C.r_to == rt && (C.hx * hx + C.hy * hy) > 0.94f && fabsf(C.d_enter - d) < 0.70f) {
                        dup_c = true;
                        break;
                    }
                }
                if (dup_c)
                    continue;
                if (g_nd.cand_count < k_nd_max_cands) {
                    s_nd_cand &C = g_nd.cands[g_nd.cand_count++];
                    C.r_to = rt;
                    C.hx = hx;
                    C.hy = hy;
                    C.d_enter = d;
                    C.band = (unsigned char)band;
                } else if (band == 0) {
                    // Prefer same/elevated band candidates over drop-band candidates if full.
                    for (int ci = g_nd.cand_count - 1; ci >= 0; ci--) {
                        if (g_nd.cands[ci].band == 1) {
                            s_nd_cand &C = g_nd.cands[ci];
                            C.r_to = rt;
                            C.hx = hx;
                            C.hy = hy;
                            C.d_enter = d;
                            C.band = 0;
                            break;
                        }
                    }
                }
            }
        }
    }
}

// Physically validate one `(anchor -> candidate)` lane and record it in the current rect's best table if valid.
#include "mp_bots_lane_clearance.inl"

static void nd_eval_candidate(int rect_from, const s_nd_cand &cand)
{
    g_nd.stats.candidates_tested++;
    const float cell = g_surf.h.cell;
    const float sh = nd_stand_height();
    const float body_r = nd_body_radius();
    const float g = nd_effective_gravity();
    const float v0 = nd_jump_velocity();
    const float h_jump = (v0 * v0) / (2.0f * g);
    const float lift = nd_crouch_lift();
    const float v_base = nd_run_speed();
    const float v_max = nd_max_search_speed();
    const float d_min = nd_maxf(nd_radius() * 2.5f, 0.55f);

    // 1. Locate true physical takeoff lip along heading `(hx, hy)` from the boundary cell center.
    real_point3d lip = g_nd.anchor_pos;
    bool heading_railing = g_nd.anchor_over_railing;
    float rail_dist = 0.0f;
    const float lip_step = 0.10f;
    const int lip_steps = (int)floorf((cell * 0.60f) / lip_step);
    for (int s = 1; s <= lip_steps && s <= 6; s++) {
        float nx = lip.x + cand.hx * lip_step;
        float ny = lip.y + cand.hy * lip_step;
        float nz = lip.z;
        if (!nd_probe_floor_near(nx, ny, lip.z, 0.22f, 0.30f, &nz))
            break;
        if (fabsf(nz - lip.z) > lip_step * nd_slope_tan() + 0.08f)
            break;
        real_point3d w0 = { lip.x, lip.y, lip.z + sh * 0.55f };
        real_vector3d wd = { nx - lip.x, ny - lip.y, (nz + sh * 0.55f) - w0.z };
        if (nd_ray(w0, wd, 0))
            break;
        lip.x = nx;
        lip.y = ny;
        lip.z = nz;
    }

    // Check immediate waist/high clearance directly along this heading to detect heading-specific walls/railings.
    {
        real_point3d w0 = { lip.x, lip.y, lip.z + sh * 0.55f };
        real_vector3d wd = { cand.hx * 0.60f, cand.hy * 0.60f, 0.0f };
        float wt = 1.0f;
        if (nd_ray(w0, wd, &wt)) {
            real_point3d h0 = { lip.x, lip.y, lip.z + h_jump + lift * 0.5f + 0.12f };
            if (nd_ray(h0, wd, 0)) {
                g_nd.stats.rej_wall++;
                return;
            }
            heading_railing = true;
            rail_dist = wt * 0.60f;
        }
    }

    // Pull takeoff slightly back from an open lip (clearing doorway lintels without losing reach), or further back
    // before a railing so the rising ballistic arc clears the railing cleanly.
    float setback = heading_railing ? nd_maxf(0.08f, 0.44f - rail_dist) : 0.08f;
    real_point3d takeoff = { lip.x - cand.hx * setback, lip.y - cand.hy * setback, lip.z };
    if (!nd_probe_floor_near(takeoff.x, takeoff.y, lip.z, 0.30f, 0.45f, &takeoff.z) ||
        fabsf(takeoff.z - lip.z) > setback * nd_slope_tan() + 0.14f)
    {
        // Fall back to the anchor cell center if the setback stepped off a narrow ledge.
        takeoff = g_nd.anchor_pos;
    }
    int launch_rect = rect_from;
    if (!nd_interior_pad(takeoff,-cand.hx,-cand.hy,launch_rect) ||
        nd_oob(takeoff) || !nd_body_clear_standing(takeoff, body_r)) {
        g_nd.stats.rej_no_floor++;
        return;
    }

    int from_node = nd_resolve_owner(launch_rect, takeoff);
    if (from_node < 0) {
        g_nd.stats.rej_owner++;
        return;
    }

    // 2. Locate exact physical landing floor on `cand.r_to`, stepped securely past the landing lip.
    const s_surf_rect &RT = g_surf.rects[cand.r_to];
    float wx0 = g_surf.h.x0 + (float)RT.x0 * cell;
    float wx1 = g_surf.h.x0 + (float)(RT.x1 + 1) * cell;
    float wy0 = g_surf.h.y0 + (float)RT.y0 * cell;
    float wy1 = g_surf.h.y0 + (float)(RT.y1 + 1) * cell;
    real_point3d land = { 0.0f, 0.0f, 0.0f };
    bool have_land = false;
    // d_enter is the first coarse heading sample on this rect. Back up
    // one step before probing, otherwise a short uphill jump may demand
    // another half cell of flight solely because of grid alignment.
    const float stride = nd_clampf(cell * 0.80f, 0.32f, 0.55f);
    for (int s = 0; s <= 13; s++) {
        float d = cand.d_enter - stride + (float)s * 0.10f;
        float lx = g_nd.anchor_pos.x + cand.hx * d;
        float ly = g_nd.anchor_pos.y + cand.hy * d;
        if (lx < wx0 || lx > wx1 || ly < wy0 || ly > wy1)
            continue;
        float lz = 0.0f;
        if (nd_probe_rect_floor(cand.r_to, lx, ly, &lz)) {
            land.x = lx;
            land.y = ly;
            land.z = lz;
            have_land = true;
            // Nudge 0.18 wu further onto the landing deck when supported so we don't perch on the outer millimeter.
            float nx = lx + cand.hx * 0.18f;
            float ny = ly + cand.hy * 0.18f;
            float nz = lz;
            if (nx >= wx0 && nx <= wx1 && ny >= wy0 && ny <= wy1 &&
                nd_probe_rect_floor(cand.r_to, nx, ny, &nz) &&
                fabsf(nz - lz) <= 0.18f * nd_slope_tan() + 0.10f)
            {
                land.x = nx;
                land.y = ny;
                land.z = nz;
            }
            break;
        }
    }
    int landing_rect = cand.r_to;
    if (!have_land || !nd_interior_pad(land,cand.hx,cand.hy,landing_rect) ||
        !nd_landing_margin(land,cand.hx,cand.hy)) {
        g_nd.stats.rej_landing++;
        return;
    }
    if (nd_oob(land)) {
        g_nd.stats.rej_oob++;
        return;
    }
    if (!nd_body_clear_standing(land, body_r)) {
        g_nd.stats.rej_landing++;
        return;
    }
    int to_node = nd_resolve_owner(landing_rect, land);
    if (to_node < 0 || to_node == from_node) {
        g_nd.stats.rej_owner++;
        return;
    }

    // 3. Ballistic reach & speed check (zero collision queries).
    float dx = land.x - takeoff.x, dy = land.y - takeoff.y;
    float d_horiz = sqrtf(dx * dx + dy * dy);
    if (d_horiz < d_min || d_horiz > 5.5f) {
        g_nd.stats.rej_physics++;
        return;
    }
    float dir_x = dx / d_horiz, dir_y = dy / d_horiz;
    float dz = land.z - takeoff.z;

    float t_stand = 0.0f, t_crouch = 0.0f;
    bool stand_ok = nd_flight_time(dz, false, &t_stand);
    bool crouch_ok = nd_flight_time(dz, true, &t_crouch);
    float v_stand = stand_ok ? nd_required_speed(d_horiz, t_stand, false) : 1e9f;
    float v_crouch = crouch_ok ? nd_required_speed(d_horiz, t_crouch, true) : 1e9f;
    stand_ok = stand_ok && (v_stand <= v_max);
    crouch_ok = crouch_ok && (v_crouch <= v_max);
    if (!stand_ok && !crouch_ok) {
        g_nd.stats.rej_physics++;
        return;
    }

    // 4. Reject flat unobstructed walks that do not actually require jumping.
    if (!nd_needs_jump(takeoff, land)) {
        g_nd.stats.rej_walkable++;
        return;
    }

    const auto original_takeoff = takeoff;
    // 5. Measure usable takeoff lane width and center away from doorframes/posts when asymmetric.
    float left_c = 0.0f, right_c = 0.0f;
    nd_measure_width(takeoff, dir_x, dir_y, &left_c, &right_c);
    if (nd_minf(left_c, right_c) < 0.08f && nd_maxf(left_c, right_c) >= 0.30f) {
        float shift = nd_clampf((right_c - left_c) * 0.40f, -0.25f, 0.25f);
        float rx = dir_y, ry = -dir_x;
        real_point3d shifted = { takeoff.x + rx * shift, takeoff.y + ry * shift, takeoff.z };
        if (nd_probe_floor_near(shifted.x, shifted.y, takeoff.z, 0.25f, 0.35f, &shifted.z) &&
            fabsf(shifted.z - takeoff.z) <= fabsf(shift) * nd_slope_tan() + 0.10f &&
            surf_find_support(shifted, 0.14f, 0.35f, 0.35f) >= 0 &&
            !nd_oob(shifted) && nd_body_clear_standing(shifted, body_r))
        {
            int new_from = nd_resolve_owner(rect_from, shifted);
            if (new_from >= 0 && new_from != to_node) {
                takeoff = shifted;
                from_node = new_from;
                dx = land.x - takeoff.x;
                dy = land.y - takeoff.y;
                d_horiz = sqrtf(dx * dx + dy * dy);
                if (d_horiz < d_min || d_horiz > 5.5f) {
                    g_nd.stats.rej_physics++;
                    return;
                }
                dir_x = dx / d_horiz;
                dir_y = dy / d_horiz;
                dz = land.z - takeoff.z;
                stand_ok = nd_flight_time(dz, false, &t_stand);
                crouch_ok = nd_flight_time(dz, true, &t_crouch);
                v_stand = stand_ok ? nd_required_speed(d_horiz, t_stand, false) : 1e9f;
                v_crouch = crouch_ok ? nd_required_speed(d_horiz, t_crouch, true) : 1e9f;
                stand_ok = stand_ok && (v_stand <= v_max);
                crouch_ok = crouch_ok && (v_crouch <= v_max);
                if (!stand_ok && !crouch_ok) {
                    g_nd.stats.rej_physics++;
                    return;
                }
                nd_measure_width(takeoff, dir_x, dir_y, &left_c, &right_c);
            }
        }
    }
    const float w_body = nd_clampf(nd_radius() * 0.80f, 0.12f, 0.20f);
    const float usable_width = left_c + right_c + 2.0f * w_body;
    if (usable_width < nd_radius() * 2.30f || (left_c + right_c) < 0.14f) {
        g_nd.stats.rej_width++;
        return;
    }

    // 6. Validate continuous supported run-up behind takeoff (rejects posts, thin rails, and back-walled corners).
    const float best_v = (stand_ok && (!crouch_ok || v_stand <= v_crouch)) ? v_stand : v_crouch;
    const float runup = nd_staging_distance(takeoff,dir_x,dir_y,
        nd_measure_runup(takeoff,dir_x,dir_y),nd_min_runup_for_speed(best_v));
    if (runup < nd_min_runup_for_speed(best_v)) {
        g_nd.stats.rej_runup++;
        return;
    }

    // Centring the launch can move it onto a neighbouring walkable strip.
    if (nd_dist2d(original_takeoff,takeoff)>.01f && !nd_needs_jump(takeoff,land)) {
        g_nd.stats.rej_walkable++;
        return;
    }

    // 7. Validate landing footprint support and post-landing exit / overshoot safety.
    if (!nd_validate_landing_exit(land, dir_x, dir_y, best_v)) {
        g_nd.stats.rej_exit++;
        return;
    }

    // 8. Validate full-body ballistic arc: prefer standing at standard speed, fall back to crouch when elevated,
    // clearing a railing, or bringing speed within standard run speed; also keep trait-dependent longer variants.
    bool chosen = false;
    bool use_crouch = false;
    float use_speed = 0.0f;

    auto clear = [&](float dt, bool tucked) {
        if (!nd_validate_arc(takeoff,land,dt,tucked))
            return false;
        return nav_lane_clearance(takeoff,land,runup,nd_radius()*.85f,nd_stand_height(),dt,v0,g,
            tucked ? nd_crouch_lift() : 0.f, [](real_point3d p,real_vector3d d,float *t) {
                return nd_ray(p,d,t);
            }) == 0;
    };
    if (stand_ok && v_stand <= v_base && runup >= nd_min_runup_for_speed(v_stand)) {
        if (clear(t_stand, false)) {
            chosen = true;
            use_crouch = false;
            use_speed = v_stand;
        }
    }
    if (!chosen && crouch_ok && v_crouch <= v_base && runup >= nd_min_runup_for_speed(v_crouch)) {
        if (clear(t_crouch, true)) {
            chosen = true;
            use_crouch = true;
            use_speed = v_crouch;
        }
    }
    if (!chosen && stand_ok && v_stand > v_base && runup >= nd_min_runup_for_speed(v_stand)) {
        if (clear(t_stand, false)) {
            chosen = true;
            use_crouch = false;
            use_speed = v_stand;
        }
    }
    if (!chosen && crouch_ok && v_crouch > v_base && runup >= nd_min_runup_for_speed(v_crouch)) {
        if (clear(t_crouch, true)) {
            chosen = true;
            use_crouch = true;
            use_speed = v_crouch;
        }
    }
    if (!chosen) {
        g_nd.stats.rej_arc++;
        return;
    }

    // The approach begins at the staging end, not on the lip. The
    // launch itself and the strip in between were validated above.
    real_point3d staging = {takeoff.x-runup*dir_x, takeoff.y-runup*dir_y, takeoff.z};
    if (!nd_probe_floor_near(staging.x,staging.y,staging.z,.40f,.40f,&staging.z)) {
        ++g_nd.stats.rej_access;
        return;
    }
    from_node = nd_access_owner(from_node, staging);
    to_node = nd_access_owner(to_node, land);
    if (from_node < 0 || to_node < 0 || from_node == to_node) {
        ++g_nd.stats.rej_access;
        return;
    }

    // 9. Score and merge into the current rect's best-lanes buffer.
    s_nd_lane lane;
    memset(&lane, 0, sizeof(lane));
    lane.from = (short)from_node;
    lane.to = (short)to_node;
    lane.takeoff = takeoff;
    lane.land = land;
    lane.runup = runup;
    lane.width = usable_width;
    lane.min_speed = use_speed;
    lane.crouch = use_crouch;
    lane.trait_only = (use_speed > v_base);
    float align = nd_clampf(dir_x * g_nd.anchor_nx + dir_y * g_nd.anchor_ny, 0.0f, 1.0f);
    lane.score = (lane.trait_only ? 0.0f : 20.0f) +
        (use_crouch ? 0.0f : 2.5f) +
        nd_minf(usable_width, 2.0f) * 3.0f +
        nd_minf(runup, 1.8f) * 2.0f +
        align * 1.5f -
        use_speed * 1.2f -
        ((dz < -nd_soft_fall()) ? 2.0f : 0.0f);
    // The compact graph can label a diagonal through a low barrier or
    // between stacked floors as a walk. Compare the same endpoints, and
    // keep both edges so a different biped can still route around a block.
    const auto &source=g_nav.nodes[from_node];
    const auto &goal=g_nav.nodes[to_node].pos;
    for (int k=0; k<source.neighbor_count; ++k) {
        if (source.neighbors[k]==to_node && nd_dist2d(source.pos,goal)<=5.f) {
            lane.walk_obstructed=!nd_walk_access(source.pos,goal) && !nd_step_off_clear(source.pos,goal) &&
                !nd_walk_around(source.pos,goal);
            break;
        }
    }
    nd_record_rect_lane(lane);
}

static void nav_discovery_reset(void)
{
    memset(&g_nd, 0, sizeof(g_nd));
    g_nd.bound_rects = g_surf.ready ? g_surf.h.rect_count : -1;
    g_nd.bound_portals = g_surf.ready ? g_surf.h.portal_count : -1;
}

static bool nd_advance(int budget)
{
    if (g_nd.done)
        return true;
    if (!g_surf.ready || !g_phys.read || g_surf.h.rect_count <= 0 || g_nav.count <= 0)
        return false;
    if (g_nd.bound_rects != g_surf.h.rect_count || g_nd.bound_portals != g_surf.h.portal_count)
        nav_discovery_reset();
    if (budget <= 0)
        return false;

    g_nd.q_spent = 0;
    g_nd.stats.ticks++;
    // Guard against unbounded zero-query looping on maps with thousands of interior/dead rects in one tick.
    int rect_steps = 0;
    const int k_max_rects_per_tick = 256;

    while (g_nd.rect_idx < g_surf.h.rect_count) {
        if (g_nd.q_spent >= budget || rect_steps >= k_max_rects_per_tick)
            return false;

        int r = g_nd.rect_idx;
        if (!surf_rect_alive(r) || !nd_owner_usable(g_surf.rects[r].owner)) {
            g_nd.rect_idx++;
            g_nd.side_idx = 0;
            g_nd.side_prepared = false;
            g_nd.anchor_prepared = false;
            rect_steps++;
            continue;
        }

        if (g_nd.side_idx >= 4) {
            nd_flush_rect_best();
            g_nd.stats.rects_scanned++;
            g_nd.rect_idx++;
            g_nd.side_idx = 0;
            g_nd.side_prepared = false;
            g_nd.anchor_prepared = false;
            rect_steps++;
            continue;
        }

        if (!g_nd.side_prepared) {
            nd_build_side_anchors(r, g_nd.side_idx);
            g_nd.side_prepared = true;
        }

        if (g_nd.anchor_idx >= g_nd.anchor_count) {
            g_nd.side_idx++;
            g_nd.side_prepared = false;
            g_nd.anchor_prepared = false;
            continue;
        }

        if (!g_nd.anchor_prepared) {
            nd_prepare_anchor(r, g_nd.anchors[g_nd.anchor_idx]);
            if (g_nd.q_spent >= budget)
                return false;
        }

        if (g_nd.cand_idx < g_nd.cand_count) {
            nd_eval_candidate(r, g_nd.cands[g_nd.cand_idx++]);
            if (g_nd.q_spent >= budget)
                return false;
            continue;
        }

        g_nd.anchor_idx++;
        g_nd.anchor_prepared = false;
    }

    nd_flush_rect_best();
    g_nd.done = true;
    return true;
}

static bool nav_discovery_step(int budget)
{
    const bool done = nd_advance(budget);
    if (g_nd.q_spent > g_nd.stats.peak_work)
        g_nd.stats.peak_work = g_nd.q_spent;
    return done;
}
