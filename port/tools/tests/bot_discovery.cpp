// port/tools/tests/bot_discovery.cpp
// Standalone host unit tests for port/sdk/online/mp_bots_discovery.inl using a deterministic AABB mock world.
// Compile standalone (no game headers required), e.g.:
//   clang++ -std=c++17 -Wall -Wextra -Werror port/tools/tests/bot_discovery.cpp -o bot_discovery

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

// ---- Minimal game types & globals required by mp_bots_discovery.inl ----

struct real_point3d {
    float x, y, z;
};

#define BOT_MAX_WAYPOINTS 4096
#define BOT_MAX_NEIGHBORS 14

struct s_bot_waypoint {
    real_point3d pos;
    short neighbors[BOT_MAX_NEIGHBORS];
    unsigned char neighbor_count;
    unsigned char kind;
    short sight;
    float vantage;
};

struct s_bot_nav_graph {
    int count;
    s_bot_waypoint nodes[BOT_MAX_WAYPOINTS];
};

static s_bot_nav_graph g_nav;

#define SURF_MAX_RECTS 32000
#define SURF_MAX_PORTALS 120000
#define SURF_BUCKET 8
#define SURF_MAX_BUCKETS (80 * 80)
#define SURF_MAX_BUCKET_ENTRIES 320000

struct s_surf_rect {
    short x0, y0, x1, y1;
    float zlo, zhi;
    int portal_first;
    short portal_count;
    short owner;
};

struct s_surf_portal {
    short to;
    short ax, ay, bx, by;
    short pad;
};

struct s_surf_header {
    long magic, version;
    float x0, y0, cell;
    long w, h;
    long rect_count, portal_count;
};

struct s_surf {
    bool ready;
    s_surf_header h;
    s_surf_rect rects[SURF_MAX_RECTS];
    s_surf_portal portals[SURF_MAX_PORTALS];
    int bw, bh;
    int bucket_first[SURF_MAX_BUCKETS + 1];
    short bucket_list[SURF_MAX_BUCKET_ENTRIES];
};

static s_surf g_surf;

static inline bool surf_rect_alive(int r)
{
    int o = g_surf.rects[r].owner;
    return o >= 0 && o < g_nav.count && g_nav.nodes[o].kind != 5;
}

static bool surf_index(void)
{
    g_surf.ready = false;
    if (g_surf.h.rect_count <= 0 || g_surf.h.cell <= 0.01f || g_surf.h.w <= 0 || g_surf.h.h <= 0)
        return false;
    g_surf.bw = ((int)g_surf.h.w + SURF_BUCKET - 1) / SURF_BUCKET;
    g_surf.bh = ((int)g_surf.h.h + SURF_BUCKET - 1) / SURF_BUCKET;
    int nb = g_surf.bw * g_surf.bh;
    if (nb > SURF_MAX_BUCKETS)
        return false;
    static int fill[SURF_MAX_BUCKETS];
    memset(g_surf.bucket_first, 0, sizeof(int) * (size_t)(nb + 1));
    for (int r = 0; r < g_surf.h.rect_count; r++) {
        const s_surf_rect &R = g_surf.rects[r];
        for (int by = R.y0 / SURF_BUCKET; by <= R.y1 / SURF_BUCKET; by++)
            for (int bx = R.x0 / SURF_BUCKET; bx <= R.x1 / SURF_BUCKET; bx++)
                g_surf.bucket_first[by * g_surf.bw + bx + 1]++;
    }
    for (int b = 0; b < nb; b++)
        g_surf.bucket_first[b + 1] += g_surf.bucket_first[b];
    if (g_surf.bucket_first[nb] > SURF_MAX_BUCKET_ENTRIES)
        return false;
    memcpy(fill, g_surf.bucket_first, sizeof(int) * (size_t)nb);
    for (int r = 0; r < g_surf.h.rect_count; r++) {
        const s_surf_rect &R = g_surf.rects[r];
        for (int by = R.y0 / SURF_BUCKET; by <= R.y1 / SURF_BUCKET; by++)
            for (int bx = R.x0 / SURF_BUCKET; bx <= R.x1 / SURF_BUCKET; bx++)
                g_surf.bucket_list[fill[by * g_surf.bw + bx]++] = (short)r;
    }
    g_surf.ready = true;
    return true;
}

static int surf_find_support(const real_point3d &p, float xy_margin, float below, float above,
    bool include_pruned = false, float *out_dist_xy = nullptr)
{
    if (!g_surf.ready)
        return -1;
    const float cell = g_surf.h.cell;
    if (xy_margin < 0.0f)
        xy_margin = 0.0f;
    int cx0 = (int)floorf((p.x - xy_margin - g_surf.h.x0) / cell);
    int cx1 = (int)floorf((p.x + xy_margin - g_surf.h.x0) / cell);
    int cy0 = (int)floorf((p.y - xy_margin - g_surf.h.y0) / cell);
    int cy1 = (int)floorf((p.y + xy_margin - g_surf.h.y0) / cell);
    if (cx0 < 0) cx0 = 0;
    if (cy0 < 0) cy0 = 0;
    if (cx1 >= g_surf.h.w) cx1 = (int)g_surf.h.w - 1;
    if (cy1 >= g_surf.h.h) cy1 = (int)g_surf.h.h - 1;
    if (cx0 > cx1 || cy0 > cy1)
        return -1;
    const int bx0 = cx0 / SURF_BUCKET, bx1 = cx1 / SURF_BUCKET;
    const int by0 = cy0 / SURF_BUCKET, by1 = cy1 / SURF_BUCKET;
    const float margin2 = xy_margin * xy_margin;
    int best = -1;
    float best_score = 1e9f;
    float best_d2 = 0.0f;
    for (int by = by0; by <= by1; ++by) {
        for (int bx = bx0; bx <= bx1; ++bx) {
            int b = by * g_surf.bw + bx;
            for (int k = g_surf.bucket_first[b]; k < g_surf.bucket_first[b + 1]; ++k) {
                int r = g_surf.bucket_list[k];
                const s_surf_rect &R = g_surf.rects[r];
                if (!include_pruned && !surf_rect_alive(r))
                    continue;
                if (p.z < R.zlo - below || p.z > R.zhi + above)
                    continue;
                float wx0 = g_surf.h.x0 + (float)R.x0 * cell;
                float wx1 = g_surf.h.x0 + (float)(R.x1 + 1) * cell;
                float wy0 = g_surf.h.y0 + (float)R.y0 * cell;
                float wy1 = g_surf.h.y0 + (float)(R.y1 + 1) * cell;
                float dx = (p.x < wx0) ? (wx0 - p.x) : ((p.x > wx1) ? (p.x - wx1) : 0.0f);
                float dy = (p.y < wy0) ? (wy0 - p.y) : ((p.y > wy1) ? (p.y - wy1) : 0.0f);
                float d2 = dx * dx + dy * dy;
                if (d2 > margin2)
                    continue;
                float dz = (p.z < R.zlo) ? (R.zlo - p.z) : ((p.z > R.zhi) ? (p.z - R.zhi) : 0.0f);
                float span = (R.zhi > R.zlo) ? (R.zhi - R.zlo) : 0.0f;
                float score = dz * 3.0f + sqrtf(d2) + 0.05f * span;
                if (score < best_score) {
                    best_score = score;
                    best = r;
                    best_d2 = d2;
                }
            }
        }
    }
    if (best >= 0 && out_dist_xy)
        *out_dist_xy = sqrtf(best_d2);
    return best;
}

// ---- Mock static AABB world & OOB volumes ----

struct s_offer {
    int from, to;
    real_point3d takeoff, land;
    float runup, width, min_speed;
    bool crouch;
};

static std::vector<s_offer> g_offers;

#include "bot_discovery_scene.h"
static bool bot_ray_static(const real_point3d &p,const real_vector3d &v,float *t,float *level) {
    return scene_ray(p,v,t,level);
}
static bool nav_body_blocked(const real_point3d &p,float r) {
    return scene_body(p,r);
}

static void nav_discovery_offer(int from, int to, const real_point3d &takeoff, const real_point3d &landing,
    float runup, float width, float min_speed, bool crouch, bool /*walk_obstructed*/)
{
    s_offer o;
    o.from = from;
    o.to = to;
    o.takeoff = takeoff;
    o.land = landing;
    o.runup = runup;
    o.width = width;
    o.min_speed = min_speed;
    o.crouch = crouch;
    g_offers.push_back(o);
}

#include "../../sdk/online/mp_bots_discovery.inl"

// ---- Scene builder helpers ----

static void reset_world(float cell = 0.5f)
{
    reset_scene(cell);
}

static int run_full_discovery(int budget)
{
    g_offers.clear();
    nav_discovery_reset();
    int ticks = 0;
    while (!nav_discovery_step(budget)) {
        ticks++;
        if (ticks > 50000)
            break;
    }
    return ticks + 1;
}

static bool has_offer(int from, int to, const s_offer **out = nullptr)
{
    for (const s_offer &o : g_offers) {
        if (o.from == from && o.to == to) {
            if (out) *out = &o;
            return true;
        }
    }
    return false;
}

static int g_fails = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, msg); \
        g_fails++; \
    } \
} while (0)

static void test_blackout_bidirectional_and_post_rejection(void)
{
    build_blackout_opening(false);
    run_full_discovery(120);

    const s_offer *ab = nullptr, *ba = nullptr;
    CHECK(has_offer(0, 1, &ab), "should discover deck -> opposing doorway jump");
    CHECK(has_offer(1, 0, &ba), "should discover opposing doorway -> deck jump");
    CHECK(!has_offer(3, 1) && !has_offer(3, 0), "must not jump from narrow post");
    if (ab) {
        CHECK(fabsf(ab->takeoff.z - 2.0f) < 0.05f, "deck->door takeoff must be on deck floor");
        CHECK(fabsf(ab->land.z - 2.0f) < 0.05f, "deck->door landing must be on doorway floor");
        CHECK(ab->runup >= 0.75f, "deck->door must validate sufficient runup");
        CHECK(ab->width >= 0.60f, "deck->door must report usable lane width");
        CHECK(ab->min_speed <= g_phys.run_speed, "deck->door must be achievable at standard speed");
    }
    if (ba) {
        CHECK(fabsf(ba->takeoff.z - 2.0f) < 0.05f, "door->deck takeoff must be on doorway floor");
        CHECK(fabsf(ba->land.z - 2.0f) < 0.05f, "door->deck landing must be on deck floor");
        CHECK(ba->runup >= 0.75f, "door->deck must validate room runup");
        CHECK(ba->width >= 0.55f, "door->deck must report usable doorway width");
        CHECK(ba->min_speed <= g_phys.run_speed, "door->deck must be achievable at standard speed");
    }
}

static void test_merged_deck_railing_shipped_rect(void)
{
    reset_world(0.5f);
    // Deck A at z = 2.0, low railing (0.42 wu) covering the outer boundary cell center (x = -0.25),
    // opposing Deck B at x in [0.95, 4.0].
    add_solid(-3.0f, -1.5f, 1.5f, 0.0f, 1.5f, 2.0f);
    add_solid(-0.35f, -1.5f, 2.0f, 0.0f, 1.5f, 2.42f);
    add_solid(0.95f, -1.5f, 1.5f, 4.0f, 1.5f, 2.0f);

    int n_a = add_node(-1.5f, 0.0f, 2.0f);
    int n_b = add_node(2.5f, 0.0f, 2.0f);
    // Shipped-style merged rect spanning [zlo=2.0, zhi=2.42] across both deck and railing!
    add_rect_world(-3.0f, -1.5f, 0.0f, 1.5f, 2.0f, 2.42f, n_a);
    add_rect_world(1.0f, -1.5f, 4.0f, 1.5f, 2.0f, 2.0f, n_b);
    surf_index();

    run_full_discovery(100);
    const s_offer *ab = nullptr;
    CHECK(has_offer(n_a, n_b, &ab), "should discover deck jump over merged deck+railing rect");
    if (ab) {
        CHECK(fabsf(ab->takeoff.z - 2.0f) < 0.05f, "merged rect takeoff must probe actual deck z=2.0, not rail z=2.42");
        CHECK(ab->takeoff.x < -0.35f, "takeoff must step back onto deck behind railing");
    }
}

static void test_angled_non_grid_jump(void)
{
    reset_world(0.5f);
    // Deck A ends at y <= 0.0; opposing doorway B starts at y >= 0.45 across x gap [0.0, 1.55],
    // forcing an ~20-30 deg angled trajectory that misses all 8 cardinal/45-deg grid axes.
    add_solid(-3.0f, -2.5f, 1.5f, 0.0f, 0.0f, 2.0f);
    add_solid(1.55f, 0.35f, 1.5f, 4.5f, 2.5f, 2.0f);
    add_solid(1.55f, 1.75f, 2.0f, 1.85f, 2.5f, 4.0f); // side frame keeping doorway in y in [0.35, 1.75]

    int n_a = add_node(-1.5f, -1.2f, 2.0f);
    int n_b = add_node(3.0f, 1.1f, 2.0f);
    add_rect_world(-3.0f, -2.5f, 0.0f, 0.0f, 2.0f, 2.0f, n_a);
    add_rect_world(1.5f, 0.5f, 4.5f, 2.5f, 2.0f, 2.0f, n_b);
    surf_index();

    run_full_discovery(120);
    const s_offer *ab = nullptr, *ba = nullptr;
    CHECK(has_offer(n_a, n_b, &ab), "should discover ~25 deg off-axis angled jump A->B");
    CHECK(has_offer(n_b, n_a, &ba), "should discover ~25 deg off-axis angled jump B->A");
    if (ab) {
        float dx = ab->land.x - ab->takeoff.x, dy = ab->land.y - ab->takeoff.y;
        CHECK(fabsf(dy) > 0.25f * fabsf(dx) && fabsf(dy) < 0.85f * fabsf(dx),
            "angled jump heading should be genuinely off the 0/45 deg grid axes");
    }
}

static void test_full_wall_blocks_railing_jump(void)
{
    reset_world(0.5f);
    add_solid(-3.0f, -1.5f, 1.5f, 0.0f, 1.5f, 2.0f);
    add_solid(-0.15f, -1.5f, 2.0f, 0.0f, 1.5f, 3.60f); // full wall (1.6 wu tall)
    add_solid(1.10f, -1.5f, 1.5f, 4.0f, 1.5f, 2.0f);

    int n_a = add_node(-1.5f, 0.0f, 2.0f);
    int n_b = add_node(2.5f, 0.0f, 2.0f);
    add_rect_world(-3.0f, -1.5f, 0.0f, 1.5f, 2.0f, 2.0f, n_a);
    add_rect_world(1.0f, -1.5f, 4.0f, 1.5f, 2.0f, 2.0f, n_b);
    surf_index();

    run_full_discovery(100);
    CHECK(!has_offer(n_a, n_b) && !has_offer(n_b, n_a), "full wall must block all jump offers");
}

static void test_elevated_crouch_jump(void)
{
    reset_world(0.5f);
    // Standing jump_height is ~0.702 wu; ledge at +0.74 wu requires midair crouch!
    add_solid(-3.0f, -1.5f, 1.5f, 0.0f, 1.5f, 2.0f);
    add_solid(0.90f, -1.5f, 1.5f, 3.5f, 1.5f, 2.74f);

    int n_a = add_node(-1.5f, 0.0f, 2.0f);
    int n_b = add_node(2.2f, 0.0f, 2.74f);
    add_rect_world(-3.0f, -1.5f, 0.0f, 1.5f, 2.0f, 2.0f, n_a);
    add_rect_world(1.0f, -1.5f, 3.5f, 1.5f, 2.74f, 2.74f, n_b);
    surf_index();

    run_full_discovery(100);
    const s_offer *ab = nullptr;
    CHECK(has_offer(n_a, n_b, &ab), "should discover elevated crouch-jump ledge");
    if (ab) {
        CHECK(ab->crouch, "elevated +0.74 wu jump must set crouch=true");
        CHECK(ab->min_speed <= g_phys.run_speed, "elevated +0.74 wu short gap must fit standard run speed");
    }
}

static void test_low_ceiling_beam_rejection(void)
{
    build_blackout_opening(true);
    run_full_discovery(120);
    CHECK(!has_offer(0, 1) && !has_offer(1, 0), "low overhead beam must reject jump arcs");
    CHECK(g_nd.stats.rej_arc > 0, "low overhead beam should increment rej_arc counter");
}

static void test_narrow_slit_rejection(void)
{
    reset_world(0.5f);
    add_solid(-3.0f, -1.5f, 1.5f, 0.0f, 1.5f, 2.0f);
    add_solid(1.30f, -1.5f, 1.5f, 4.0f, 1.5f, 2.0f);
    // Wall with an impassably narrow 0.24 wu slit (center ray passes, 0.40 wu biped does not)
    add_solid(0.55f, -1.5f, 2.0f, 0.75f, -0.12f, 4.0f);
    add_solid(0.55f,  0.12f, 2.0f, 0.75f,  1.5f, 4.0f);

    int n_a = add_node(-1.5f, 0.0f, 2.0f);
    int n_b = add_node(2.5f, 0.0f, 2.0f);
    add_rect_world(-3.0f, -1.5f, 0.0f, 1.5f, 2.0f, 2.0f, n_a);
    add_rect_world(1.5f, -1.5f, 4.0f, 1.5f, 2.0f, 2.0f, n_b);
    surf_index();

    run_full_discovery(100);
    CHECK(!has_offer(n_a, n_b) && !has_offer(n_b, n_a), "narrow 0.24 wu slit must be rejected by full-body arc");
}

static void test_trait_dependent_long_jump(void)
{
    reset_world(0.5f);
    // Gap of ~2.55 wu: unreachable at standard 2.25 wu/s, reachable with ~1.25x-1.4x speed trait.
    add_solid(-3.0f, -1.5f, 1.5f, 0.0f, 1.5f, 2.0f);
    add_solid(2.45f, -1.5f, 1.5f, 5.5f, 1.5f, 2.0f);

    int n_a = add_node(-1.5f, 0.0f, 2.0f);
    int n_b = add_node(4.0f, 0.0f, 2.0f);
    add_rect_world(-3.0f, -1.5f, 0.0f, 1.5f, 2.0f, 2.0f, n_a);
    add_rect_world(2.5f, -1.5f, 5.5f, 1.5f, 2.0f, 2.0f, n_b);
    surf_index();

    run_full_discovery(100);
    const s_offer *ab = nullptr;
    CHECK(has_offer(n_a, n_b, &ab), "should discover longer trait-dependent jump");
    if (ab) {
        CHECK(ab->min_speed > g_phys.run_speed, "long gap must report min_speed > base run_speed");
        CHECK(ab->min_speed <= g_phys.run_speed * 1.55f, "long gap min_speed must stay within search bound");
    }
}

static void test_oob_barrier_rejection(void)
{
    reset_world(0.5f);
    add_solid(-3.0f, -1.5f, 1.5f, 0.0f, 1.5f, 2.0f);
    add_solid(1.30f, -1.5f, 1.5f, 4.0f, 1.5f, 2.0f);
    add_oob(0.45f, -2.0f, 0.0f, 0.85f, 2.0f, 5.0f);

    int n_a = add_node(-1.5f, 0.0f, 2.0f);
    int n_b = add_node(2.5f, 0.0f, 2.0f);
    add_rect_world(-3.0f, -1.5f, 0.0f, 1.5f, 2.0f, 2.0f, n_a);
    add_rect_world(1.5f, -1.5f, 4.0f, 1.5f, 2.0f, 2.0f, n_b);
    surf_index();

    run_full_discovery(100);
    CHECK(!has_offer(n_a, n_b) && !has_offer(n_b, n_a), "OOB/soft-barrier in gap must reject jump");
}

static void test_flat_walkable_not_offered(void)
{
    reset_world(0.5f);
    // One continuous flat deck split into two adjacent rects without a portal.
    add_solid(-3.0f, -1.5f, 1.5f, 3.0f, 1.5f, 2.0f);
    int n_a = add_node(-1.5f, 0.0f, 2.0f);
    int n_b = add_node( 1.5f, 0.0f, 2.0f);
    add_rect_world(-3.0f, -1.5f, 0.0f, 1.5f, 2.0f, 2.0f, n_a);
    add_rect_world( 0.0f, -1.5f, 3.0f, 1.5f, 2.0f, 2.0f, n_b);
    surf_index();

    run_full_discovery(100);
    CHECK(g_offers.empty(), "flat unobstructed deck must not emit bogus jump offers");
    // Delete two metres of survey cells, leaving the real collider in
    // place. Lack of survey support still does not imply a gap.
    g_surf.rects[0].x1-=2;
    g_surf.rects[1].x0+=2;
    surf_index();
    run_full_discovery(100);
    CHECK(g_nd.stats.candidates_tested>0 && g_nd.stats.rej_walkable>0 && g_offers.empty(),
          "missing survey strip is physically walkable");
}

static void test_support_and_graph_anchor_must_agree(void)
{
    reset_world(.5f);
    add_solid(-2.f,-1.5f,1.5f,3.f,1.5f,2.f);
    const int wrong = add_node(.25f,.25f,3.25f);
    const int correct = add_node(1.f,.25f,2.f);
    add_rect_world(-2.f,-1.5f,.5f,1.5f,2.f,3.25f,wrong);
    add_rect_world(.5f,-1.5f,3.f,1.5f,2.f,2.f,correct);
    surf_index();
    nav_discovery_reset();
    const real_point3d pad = {0,.25f,2.f};
    CHECK(nd_access_owner(wrong,pad)==correct, "map owner on another storey must be repaired");
    add_solid(.4f,-1.5f,2.f,.52f,1.5f,2.5f);
    CHECK(nd_access_owner(wrong,pad)<0, "do not attach a landing through a railing");
    CHECK(!nd_walk_access(pad,g_nav.nodes[correct].pos), "an extra climb is not a walk");
}

static void test_bend_around_post(void)
{
    reset_world(.5f);
    add_solid(-2.f,-1.5f,1.f,2.f,1.5f,2.f);
    const real_point3d a={-1,0,2}, b={1,0,2};
    add_solid(-.08f,-.08f,2.f,.08f,.08f,2.7f);
    CHECK(!nd_walk_access(a,b), "the direct path intersects a post");
    CHECK(nd_walk_around(a,b), "walk around a post without jumping");
    add_solid(-.08f,-1.5f,2.f,.08f,1.5f,2.4f);
    CHECK(!nd_walk_around(a,b), "a full railing still needs a jump");
}

static void test_directional_short_drop(void)
{
    reset_world(.5f);
    add_solid(-2.f,-1.f,1.f,0.f,1.f,2.f);
    add_solid(0.f,-1.f,.5f,2.f,1.f,1.35f);
    const real_point3d a={-1,0,2}, b={1,0,1.35f};
    CHECK(nd_step_off_clear(a,b), "the open step down is not a forced jump");
    CHECK(!nd_step_off_clear(b,a), "climbing back up still needs a jump");
    add_solid(-.2f,-.8f,2.f,0.f,.8f,2.35f);
    CHECK(!nd_step_off_clear(a,b), "a low railing closes the walk off");
}

static void test_landing_with_no_room_for_error(void)
{
    reset_world(.5f);
    add_solid(-2.f,-1.5f,1.5f,3.f,1.5f,2.f);
    const int owner = add_node(1.f,.25f,2.f);
    add_rect_world(-2.f,-1.5f,3.f,1.5f,2.f,2.f,owner);
    surf_index();
    nav_discovery_reset();
    real_point3d landing = {0,.25f,2.f};
    // The centre and the +/- .09 error box are clear, but the
    // descending body still catches a lip a little farther back.
    add_solid(-.46f,-1.f,2.f,-.30f,1.f,2.5f);
    CHECK(nd_landing_margin(landing,1,0) && landing.x>.1f, "leave room for a short touchdown");
    landing={0,.25f,2.f};
    add_solid(-.35f,-1.f,2.f,-.20f,1.f,2.5f);
    CHECK(nd_body_clear_standing(landing,nd_body_radius()), "centre itself should fit");
    CHECK(nd_landing_margin(landing,1,0) && landing.x>.1f, "move the aim past an unforgiving lip");
    landing={0,.25f,2.f};
    add_solid(.20f,-1.f,2.f,.35f,1.f,2.5f);
    CHECK(!nd_landing_margin(landing,1,0), "no steady landing between two posts");
}

static void test_budget_invariance_and_determinism(void)
{
    build_blackout_opening(false);
    int ticks_small = run_full_discovery(25);
    std::vector<s_offer> offers_small = g_offers;

    g_offers.clear();
    int ticks_large = run_full_discovery(100000);
    std::vector<s_offer> offers_large = g_offers;

    CHECK(ticks_small > 1, "small budget must run incrementally across multiple ticks");
    CHECK(ticks_large == 1, "large budget should complete small scene in one tick");
    CHECK(offers_small.size() == offers_large.size() && !offers_small.empty(),
        "offer count must be identical regardless of per-tick budget");
    for (size_t i = 0; i < offers_small.size() && i < offers_large.size(); i++) {
        const s_offer &a = offers_small[i], &b = offers_large[i];
        CHECK(a.from == b.from && a.to == b.to && a.crouch == b.crouch &&
            a.takeoff.x == b.takeoff.x && a.takeoff.y == b.takeoff.y && a.takeoff.z == b.takeoff.z &&
            a.land.x == b.land.x && a.land.y == b.land.y && a.land.z == b.land.z &&
            a.runup == b.runup && a.width == b.width && a.min_speed == b.min_speed,
            "offers must be bit-for-bit deterministic across budgets");
    }
}

int main(void)
{
    test_blackout_bidirectional_and_post_rejection();
    test_merged_deck_railing_shipped_rect();
    test_angled_non_grid_jump();
    test_full_wall_blocks_railing_jump();
    test_elevated_crouch_jump();
    test_low_ceiling_beam_rejection();
    test_narrow_slit_rejection();
    test_trait_dependent_long_jump();
    test_oob_barrier_rejection();
    test_flat_walkable_not_offered();
    test_support_and_graph_anchor_must_agree();
    test_bend_around_post();
    test_directional_short_drop();
    test_landing_with_no_room_for_error();
    test_budget_invariance_and_determinism();

    if (g_fails == 0) {
        printf("bot_discovery: all tests passed.\n");
        return 0;
    }
    fprintf(stderr, "bot_discovery: %d failure(s).\n", g_fails);
    return 1;
}
