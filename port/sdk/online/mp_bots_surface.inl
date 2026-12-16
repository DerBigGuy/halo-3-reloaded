// ---- The walkable surface: the floor itself, kept from the survey (included by mp_bots.cpp) ----
//
// The survey (mp_bots_survey.inl) finds every floor of the level on a fine grid and every way between them. The
// waypoints made from it are a few metres apart, and between them was floor the bots knew nothing of: they walked
// waypoint to waypoint in straight lines and felt their way with rays (a drop ahead? a wall? a ledge?), and what the
// rays said and what the map said did not always agree. Now the floor is kept as well:
//  - the floors of the grid that players can get to, merged into rectangles (one storey each, every cell of one walked
//    to its neighbours both ways), so anywhere in one can be walked to from anywhere else in it;
//  - the edges between rectangles that are walked over ("portals");
//  - each rectangle belongs to the waypoint whose ground it is, so the graph and the floor agree: a waypoint taken
//    off the map (the bounds, pruning) takes its floor with it.
// A bot finds its way across the rectangles (surf_line) and walks the shortest line along them, pulled tight round
// the corners (the "funnel"), as a player cuts a corner. Off them is not floor: walking the line needs no ray to tell
// it there is ground ahead.
//
// Made with the survey (surf_build, at the end of mp_bots_survey.inl), written into the map file and the maps shipped
// with the game after the special links, and read back with them. Maps from before it have none: then the bots move
// as before.

#define SURF_MAX_RECTS 32000
#define SURF_MAX_PORTALS 120000
#define SURF_MAX_SIDE 16            // cells: a rectangle is never longer than this
#define SURF_BUCKET 8               // cells to a side of a lookup bucket
#define SURF_MAX_BUCKETS (80 * 80)
#define SURF_MAX_BUCKET_ENTRIES 320000
#define SURF_SEARCH_LIMIT 2500      // rectangles looked at in one search

static const long k_surf_magic = 0x46525553; // "SURF"
static const long k_surf_version = 1;

struct s_surf_rect {
    short x0, y0, x1, y1;   // cells of the survey's grid, inclusive
    float zlo, zhi;         // its floor, lowest and highest
    int portal_first;
    short portal_count;
    short owner;            // the waypoint whose ground it is
};

struct s_surf_portal {
    short to;               // the rectangle it leads into
    short ax, ay, bx, by;   // the line crossed, in half cells from the grid's corner (from the middle of the first
                            // cell along the edge to the middle of the last: the cells' middles are what was tested)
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
    // How it is being used (for the log): lines worked out, and those that could not be.
    long lines, line_fails, line_offsurf;
};
static s_surf g_surf;

// The most a map file's surface part can be.
#define SURF_MAX_BYTES (sizeof(long) + sizeof(s_surf_header) + sizeof(s_surf_rect) * SURF_MAX_RECTS + \
    sizeof(s_surf_portal) * SURF_MAX_PORTALS)

static inline float surf_half_x(int v) { return g_surf.h.x0 + (float)v * g_surf.h.cell * 0.5f; }
static inline float surf_half_y(int v) { return g_surf.h.y0 + (float)v * g_surf.h.cell * 0.5f; }

static inline bool surf_rect_alive(int r)
{
    int o = g_surf.rects[r].owner;
    return o >= 0 && o < g_nav.count && g_nav.nodes[o].kind != 5;
}

static inline real_point3d surf_rect_center(int r)
{
    const s_surf_rect &R = g_surf.rects[r];
    real_point3d p = { surf_half_x(R.x0 + R.x1 + 1), surf_half_y(R.y0 + R.y1 + 1), (R.zlo + R.zhi) * 0.5f };
    return p;
}

// The lookup grid: which rectangles cover each bucket of cells.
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

// The rectangle of floor a point is on (a bot's feet, a waypoint, a spot): the one over or under it nearest its height,
// from a little below the floor to a jump above it. Within `near_cells` cells of one when it is on none (beside a wall,
// where the grid's cells stop short of it). -1 when there is none.
static int surf_find(const real_point3d &p, int near_cells = 1, float above = 1.4f, bool include_pruned = false)
{
    if (!g_surf.ready)
        return -1;
    float fx = (p.x - g_surf.h.x0) / g_surf.h.cell, fy = (p.y - g_surf.h.y0) / g_surf.h.cell;
    int cx = (int)floorf(fx), cy = (int)floorf(fy);
    int best = -1;
    float best_score = 1e9f;
    for (int ring = 0; ring <= near_cells && best < 0; ring++) {
        for (int y = cy - ring; y <= cy + ring; y++) {
            for (int x = cx - ring; x <= cx + ring; x++) {
                if (ring > 0 && x != cx - ring && x != cx + ring && y != cy - ring && y != cy + ring)
                    continue;
                if (x < 0 || y < 0 || x >= g_surf.h.w || y >= g_surf.h.h)
                    continue;
                int b = (y / SURF_BUCKET) * g_surf.bw + (x / SURF_BUCKET);
                for (int k = g_surf.bucket_first[b]; k < g_surf.bucket_first[b + 1]; k++) {
                    int r = g_surf.bucket_list[k];
                    const s_surf_rect &R = g_surf.rects[r];
                    if (x < R.x0 || x > R.x1 || y < R.y0 || y > R.y1)
                        continue;
                    if (p.z < R.zlo - 0.45f || p.z > R.zhi + above || (!include_pruned && !surf_rect_alive(r)))
                        continue;
                    float dz = (p.z < R.zlo) ? R.zlo - p.z : (p.z > R.zhi ? p.z - R.zhi : 0.0f);
                    if (dz < best_score) {
                        best_score = dz;
                        best = r;
                    }
                }
            }
        }
    }
    return best;
}

// Precise world-space surface support check: tests the exact world AABB of each floor rectangle within
// `xy_margin` horizontally and `[R.zlo - below, R.zhi + above]` vertically, ranking exact storey and interior
// support first so stacked floors (bridges over ramps) and narrow catwalk edges stay distinct.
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
    if (cx0 < 0)
        cx0 = 0;
    if (cy0 < 0)
        cy0 = 0;
    if (cx1 >= g_surf.h.w)
        cx1 = (int)g_surf.h.w - 1;
    if (cy1 >= g_surf.h.h)
        cy1 = (int)g_surf.h.h - 1;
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

// Nearest point safely inside floor rectangle `r` (inset slightly so narrow bridges pull toward their center).
static real_point3d surf_closest_point(int r, const real_point3d &p)
{
    const s_surf_rect &R = g_surf.rects[r];
    const float cell = g_surf.h.cell;
    float wx0 = g_surf.h.x0 + (float)R.x0 * cell;
    float wx1 = g_surf.h.x0 + (float)(R.x1 + 1) * cell;
    float wy0 = g_surf.h.y0 + (float)R.y0 * cell;
    float wy1 = g_surf.h.y0 + (float)(R.y1 + 1) * cell;
    float ix = (wx1 - wx0) * 0.45f;
    float iy = (wy1 - wy0) * 0.45f;
    if (ix > 0.18f)
        ix = 0.18f;
    if (iy > 0.18f)
        iy = 0.18f;
    real_point3d out = {
        clampf(p.x, wx0 + ix, wx1 - ix),
        clampf(p.y, wy0 + iy, wy1 - iy),
        clampf(p.z, R.zlo, R.zhi),
    };
    return out;
}

// Bounded chord support check along a->b (up to `max_probe_dist`) so corner-popping never cuts across a drop.
static bool surf_segment_supported(const real_point3d &a, const real_point3d &b, float xy_margin,
    float below, float above, float max_probe_dist = 1.8f)
{
    if (!g_surf.ready)
        return false;
    float dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
    float dist = sqrtf(dx * dx + dy * dy);
    if (dist < 0.15f)
        return surf_find_support(b, xy_margin, below, above) >= 0;
    float span = dist < max_probe_dist ? dist : max_probe_dist;
    int steps = (int)ceilf(span / 0.35f);
    if (steps < 2)
        steps = 2;
    if (steps > 6)
        steps = 6;
    for (int i = 1; i <= steps; ++i) {
        float frac = (span * ((float)i / (float)steps)) / dist;
        real_point3d pt = { a.x + dx * frac, a.y + dy * frac, a.z + dz * frac };
        if (surf_find_support(pt, xy_margin, below, above) < 0)
            return false;
    }
    return true;
}

// ---- Temporary dynamic blockages (parked vehicles, moved crates, occupied doors) ----
// Bounded footprint and soft decaying detour costs so local surface planning routes around obstacles
// without ever blocking an entire room or permanently disconnecting the only exit.

#define SURF_MAX_BLOCKS 24
#define SURF_MAX_CUT_BLOCKS 32

struct s_surf_block {
    short from_rect, to_rect;
    short owner_a, owner_b;
    real_point3d pos;
    float radius;
    long object;
    long until;
    long hold;
};

static s_surf_block g_surf_blocks[SURF_MAX_BLOCKS];
static int g_surf_block_end;
static s_surf_block g_surf_cut_blocks[SURF_MAX_CUT_BLOCKS];
static int g_surf_cut_block_count;
static long g_surf_block_scenario = -1;
static long g_surf_block_tick = -1;

static void surf_blocks_reset(void)
{
    memset(g_surf_blocks, 0, sizeof(g_surf_blocks));
    g_surf_block_end = 0;
    memset(g_surf_cut_blocks, 0, sizeof(g_surf_cut_blocks));
    g_surf_cut_block_count = 0;
    g_surf_block_tick = -1;
}

static void surf_block_add(long now_tick, short from_rect, short to_rect, short owner_a, short owner_b,
    const real_point3d &pos, float radius, long object, long hold)
{
    if (g_surf_block_scenario != g_nav.built_for_scenario) {
        surf_blocks_reset();
        g_surf_block_scenario = g_nav.built_for_scenario;
    }
    radius = clampf(radius, 0.45f, 1.25f);
    if (hold < 30)
        hold = 30;
    if (hold > 450)
        hold = 450;
    int slot = -1;
    int oldest = 0;
    for (int i = 0; i < SURF_MAX_BLOCKS; ++i) {
        const s_surf_block &b = g_surf_blocks[i];
        if (b.until > now_tick) {
            bool same_obj = (object != NONE && b.object == object);
            bool same_portal = (from_rect >= 0 && to_rect >= 0 && b.from_rect == from_rect && b.to_rect == to_rect);
            bool same_spot = (object == NONE && b.object == NONE && fabsf(b.pos.z - pos.z) < 1.0f &&
                vec_dist_2d(b.pos, pos) < 0.65f);
            if (same_obj || same_portal || same_spot) {
                slot = i;
                break;
            }
        } else if (slot < 0) {
            slot = i;
        }
        if (g_surf_blocks[i].until < g_surf_blocks[oldest].until)
            oldest = i;
    }
    if (slot < 0)
        slot = oldest;
    s_surf_block &dst = g_surf_blocks[slot];
    if (slot >= g_surf_block_end)
        g_surf_block_end = slot + 1;
    dst.from_rect = from_rect;
    dst.to_rect = to_rect;
    dst.owner_a = owner_a;
    dst.owner_b = owner_b;
    dst.pos = pos;
    dst.radius = radius;
    dst.object = object;
    dst.until = now_tick + hold;
    dst.hold = hold;
}

static void surf_blocks_tick(long now_tick)
{
    if (g_surf_block_scenario != g_nav.built_for_scenario) {
        surf_blocks_reset();
        g_surf_block_scenario = g_nav.built_for_scenario;
        return;
    }
    if (now_tick == g_surf_block_tick || (now_tick % 15) != 0)
        return;
    g_surf_block_tick = now_tick;
    for (int i = 0; i < SURF_MAX_BLOCKS; ++i) {
        s_surf_block &b = g_surf_blocks[i];
        if (b.until <= 0)
            continue;
        bool clear = (now_tick >= b.until);
        if (!clear && b.object != NONE) {
            if (!object_try_and_get_unsafe_and_verify_type(b.object, _object_mask_all)) {
                clear = true;
            } else {
                real_point3d cur;
                object_get_origin(b.object, &cur);
                if (vec_dist(cur, b.pos) > 1.0f)
                    clear = true;
            }
        }
        if (clear) {
            b.until = 0;
            b.object = NONE;
        }
    }
    while (g_surf_block_end && !g_surf_blocks[g_surf_block_end - 1].until)
        --g_surf_block_end;
}

static void surf_cut_blocks_begin(void)
{
    g_surf_cut_block_count = 0;
}

static void surf_cut_blocks_push(short owner_a, short owner_b, const real_point3d &pos, float radius, long until, long hold)
{
    if (g_surf_cut_block_count >= SURF_MAX_CUT_BLOCKS)
        return;
    s_surf_block &dst = g_surf_cut_blocks[g_surf_cut_block_count++];
    dst.from_rect = -1;
    dst.to_rect = -1;
    dst.owner_a = owner_a;
    dst.owner_b = owner_b;
    dst.pos = pos;
    dst.radius = clampf(radius, 0.45f, 1.25f);
    dst.object = NONE;
    dst.until = until;
    dst.hold = hold > 0 ? hold : 300;
}

static float surf_portal_block_penalty(int from_r, int to_r, float mx, float my, float mz,
    const s_bot_motion::s_delay *avoid, const s_bot_motion *motion, long now_tick)
{
    float pen = 0.0f;
    if (avoid && from_r == avoid->from && to_r == avoid->to && (now_tick <= 0 || avoid->until > now_tick)) {
        float frac = (now_tick > 0) ? clampf((float)(avoid->until - now_tick) / 150.0f, 0.25f, 1.0f) : 1.0f;
        pen += 4.5f * frac;
    }
    const int from_owner = g_surf.rects[from_r].owner;
    const int to_owner = g_surf.rects[to_r].owner;
    if (motion && now_tick > 0 && from_owner != to_owner) {
        for (int i = 0; i < 4; ++i) {
            const auto &d = motion->delay[i];
            if (d.until > now_tick && d.from == from_owner && d.to == to_owner) {
                float frac = clampf((float)(d.until - now_tick) / 300.0f, 0.25f, 1.0f);
                pen += 5.0f * frac;
                break;
            }
        }
    }
    for (int i = 0; i < g_surf_cut_block_count; ++i) {
        const s_surf_block &c = g_surf_cut_blocks[i];
        bool link_hit = (c.owner_a >= 0 && c.owner_b >= 0 && from_owner == c.owner_a && to_owner == c.owner_b);
        bool spot_hit = false;
        if (!link_hit && fabsf(mz - c.pos.z) < 1.5f) {
            float dx = mx - c.pos.x, dy = my - c.pos.y;
            spot_hit = (dx * dx + dy * dy) <= c.radius * c.radius;
        }
        if (link_hit || spot_hit) {
            float frac = (now_tick > 0 && c.until > now_tick)
                ? clampf((float)(c.until - now_tick) / (float)c.hold, 0.35f, 1.0f) : 1.0f;
            pen += 6.5f * frac;
            break;
        }
    }
    if (now_tick > 0) {
        for (int i = 0; i < g_surf_block_end; ++i) {
            const s_surf_block &b = g_surf_blocks[i];
            if (b.until <= now_tick)
                continue;
            bool portal_hit = (b.from_rect == from_r && b.to_rect == to_r);
            bool spot_hit = false;
            if (!portal_hit && fabsf(mz - b.pos.z) < 1.5f) {
                float dx = mx - b.pos.x, dy = my - b.pos.y;
                spot_hit = (dx * dx + dy * dy) <= b.radius * b.radius;
            }
            if (portal_hit || spot_hit) {
                float frac = clampf((float)(b.until - now_tick) / (float)(b.hold > 0 ? b.hold : 300), 0.3f, 1.0f);
                pen += 6.5f * frac;
                break;
            }
        }
    }
    return pen > 8.0f ? 8.0f : pen;
}

// ---- Finding the way across it ----

static int g_surf_stamp;
static int g_surf_seen[SURF_MAX_RECTS];     // search number it was last reached in
static bool g_surf_closed[SURF_MAX_RECTS];
static float g_surf_g[SURF_MAX_RECTS];
static float g_surf_ex[SURF_MAX_RECTS], g_surf_ey[SURF_MAX_RECTS]; // where it was entered
static int g_surf_via[SURF_MAX_RECTS];      // the portal it was entered by
static short g_surf_parent[SURF_MAX_RECTS];
struct s_surf_open { float f; int r; };
static s_surf_open g_surf_heap[SURF_SEARCH_LIMIT * 4 + 16];

static void surf_heap_push(int &n, float f, int r)
{
    if (n >= (int)(sizeof(g_surf_heap) / sizeof(g_surf_heap[0])))
        return;
    int i = n++;
    while (i > 0) {
        int up = (i - 1) / 2;
        if (g_surf_heap[up].f <= f)
            break;
        g_surf_heap[i] = g_surf_heap[up];
        i = up;
    }
    g_surf_heap[i].f = f;
    g_surf_heap[i].r = r;
}

static int surf_heap_pop(int &n)
{
    int top = g_surf_heap[0].r;
    s_surf_open last = g_surf_heap[--n];
    int i = 0;
    for (;;) {
        int c = i * 2 + 1;
        if (c >= n)
            break;
        if (c + 1 < n && g_surf_heap[c + 1].f < g_surf_heap[c].f)
            c++;
        if (g_surf_heap[c].f >= last.f)
            break;
        g_surf_heap[i] = g_surf_heap[c];
        i = c;
    }
    if (n > 0)
        g_surf_heap[i] = last;
    return top;
}

// The portal's two ends, left and right as seen crossing it from rectangle `from`, pulled in from the ends by
// `margin` (to the middle when it is shorter than that).
static void surf_portal_ends(int from, const s_surf_portal &P, float margin, float *lx, float *ly, float *rx, float *ry)
{
    float ax = surf_half_x(P.ax), ay = surf_half_y(P.ay), bx = surf_half_x(P.bx), by = surf_half_y(P.by);
    float dx = bx - ax, dy = by - ay;
    float len = sqrtf(dx * dx + dy * dy);
    if (len > margin * 2.0f) {
        float ux = dx / len, uy = dy / len;
        ax += ux * margin; ay += uy * margin;
        bx -= ux * margin; by -= uy * margin;
    } else {
        ax = bx = (ax + bx) * 0.5f;
        ay = by = (ay + by) * 0.5f;
    }
    // Which way the crossing goes: from the middle of `from` to the portal. Left of that is anticlockwise.
    real_point3d c = surf_rect_center(from);
    float mx = (ax + bx) * 0.5f - c.x, my = (ay + by) * 0.5f - c.y;
    // (a is on the left when (m x (a - mid)) > 0)
    float cross = mx * (ay - (ay + by) * 0.5f) - my * (ax - (ax + bx) * 0.5f);
    if (cross >= 0.0f) {
        *lx = ax; *ly = ay; *rx = bx; *ry = by;
    } else {
        *lx = bx; *ly = by; *rx = ax; *ry = ay;
    }
}

// Twice the signed area of the triangle a b c: negative when c is to the left of a->b.
static inline float surf_tri2(float ax, float ay, float bx, float by, float cx, float cy)
{
    return (cx - ax) * (by - ay) - (bx - ax) * (cy - ay);
}

// The bot's line along the floor from `from` to `goal`: the corners to walk to in turn, the last of them the goal
// itself, and the rectangles crossed. False when either end is off the floor, or there is no way across it within the
// search's reach no longer than `max_len`.
static bool surf_line(const real_point3d &from, const real_point3d &goal, float max_len, real_point3d *pts, int *pt_count,
    int max_pts, short *rects, int *rect_count, int max_rects, float *out_len, const s_bot_motion::s_delay *avoid,
    const s_bot_motion *motion = nullptr, long now_tick = 0)
{
    *pt_count = 0;
    *rect_count = 0;
    int s = surf_find_support(from, 0.35f, 0.45f, 0.85f);
    if (s < 0)
        s = surf_find(from, 2);
    int t = surf_find_support(goal, 0.35f, 0.45f, 0.85f);
    if (t < 0)
        t = surf_find(goal, 2, 0.9f);
    if (s < 0 || t < 0) {
        g_surf.line_offsurf++;
        return false;
    }
    g_surf.lines++;
    // A* over the rectangles, each entered at the middle of the portal it was entered by.
    if (++g_surf_stamp <= 0) {
        memset(g_surf_seen, 0, sizeof(g_surf_seen));
        g_surf_stamp = 1;
    }
    int open_n = 0;
    g_surf_seen[s] = g_surf_stamp;
    g_surf_closed[s] = false;
    g_surf_g[s] = 0.0f;
    g_surf_ex[s] = from.x;
    g_surf_ey[s] = from.y;
    g_surf_via[s] = -1;
    g_surf_parent[s] = -1;
    surf_heap_push(open_n, 0.0f, s);
    int looked = 0;
    bool found = (s == t);
    while (open_n > 0 && !found && looked < SURF_SEARCH_LIMIT) {
        int r = surf_heap_pop(open_n);
        if (g_surf_closed[r])
            continue;
        g_surf_closed[r] = true;
        looked++;
        if (r == t) {
            found = true;
            break;
        }
        const s_surf_rect &R = g_surf.rects[r];
        for (int k = 0; k < R.portal_count; k++) {
            int pi = R.portal_first + k;
            const s_surf_portal &P = g_surf.portals[pi];
            int n = P.to;
            if (n < 0 || n >= g_surf.h.rect_count || !surf_rect_alive(n))
                continue;
            if (g_surf_seen[n] == g_surf_stamp && g_surf_closed[n])
                continue;
            float mx = g_surf.h.x0 + (float)(P.ax + P.bx) * g_surf.h.cell * 0.25f;
            float my = g_surf.h.y0 + (float)(P.ay + P.by) * g_surf.h.cell * 0.25f;
            const s_surf_rect &N = g_surf.rects[n];
            float mz = (R.zlo + R.zhi + N.zlo + N.zhi) * 0.25f;
            float dx = mx - g_surf_ex[r], dy = my - g_surf_ey[r];
            float g = g_surf_g[r] + sqrtf(dx * dx + dy * dy) +
                surf_portal_block_penalty(r, n, mx, my, mz, avoid, motion, now_tick);
            if (g_surf_seen[n] == g_surf_stamp && g >= g_surf_g[n])
                continue;
            g_surf_seen[n] = g_surf_stamp;
            g_surf_closed[n] = false;
            g_surf_g[n] = g;
            g_surf_ex[n] = mx;
            g_surf_ey[n] = my;
            g_surf_via[n] = pi;
            g_surf_parent[n] = (short)r;
            float hx = goal.x - mx, hy = goal.y - my;
            surf_heap_push(open_n, g + sqrtf(hx * hx + hy * hy), n);
        }
    }
    if (!found) {
        g_surf.line_fails++;
        return false;
    }
    // The rectangles crossed, from the start, and true physical length (penalties never reject the only exit).
    static short chain[SURF_SEARCH_LIMIT + 4];
    int chain_n = 0;
    for (int r = t; r >= 0 && chain_n < SURF_SEARCH_LIMIT + 2; r = g_surf_parent[r])
        chain[chain_n++] = (short)r;
    float total = 0.0f;
    float px = from.x, py = from.y;
    for (int k = chain_n - 2; k >= 0; --k) {
        int r = chain[k];
        float dx = g_surf_ex[r] - px, dy = g_surf_ey[r] - py;
        total += sqrtf(dx * dx + dy * dy);
        px = g_surf_ex[r];
        py = g_surf_ey[r];
    }
    {
        float hx = goal.x - px, hy = goal.y - py;
        total += sqrtf(hx * hx + hy * hy);
    }
    if (out_len)
        *out_len = total;
    if (total > max_len + (avoid ? 1.5f : 0.0f)) {
        g_surf.line_fails++;
        return false;
    }
    for (int k = 0; k < chain_n && *rect_count < max_rects; k++)
        rects[(*rect_count)++] = chain[chain_n - 1 - k];
    // The funnel (string pulling): the portals' ends, left and right, and the tightest line through them.
    static float lx[SURF_SEARCH_LIMIT + 4], ly[SURF_SEARCH_LIMIT + 4], rx[SURF_SEARCH_LIMIT + 4], ry[SURF_SEARCH_LIMIT + 4];
    static float pz[SURF_SEARCH_LIMIT + 4];
    int np = 0;
    lx[np] = rx[np] = from.x;
    ly[np] = ry[np] = from.y;
    pz[np] = from.z;
    np++;
    for (int k = chain_n - 1; k >= 1; k--) {
        int a = chain[k], b = chain[k - 1];
        const s_surf_portal &P = g_surf.portals[g_surf_via[b]];
        surf_portal_ends(a, P, 0.28f, &lx[np], &ly[np], &rx[np], &ry[np]);
        const s_surf_rect &A = g_surf.rects[a], &B = g_surf.rects[b];
        pz[np] = (A.zlo + A.zhi + B.zlo + B.zhi) * 0.25f;
        np++;
    }
    lx[np] = rx[np] = goal.x;
    ly[np] = ry[np] = goal.y;
    pz[np] = goal.z;
    np++;

    float apx = lx[0], apy = ly[0];
    float plx = lx[0], ply = ly[0], prx = rx[0], pry = ry[0];
    int apex_i = 0, left_i = 0, right_i = 0;
    int i = 1;
    for (; i < np && *pt_count < max_pts - 1; i++) {
        // The right side.
        if (surf_tri2(apx, apy, prx, pry, rx[i], ry[i]) <= 0.0f) {
            bool same = (apx == prx && apy == pry);
            if (same || surf_tri2(apx, apy, plx, ply, rx[i], ry[i]) > 0.0f) {
                prx = rx[i]; pry = ry[i]; right_i = i;
            } else {
                // Right crossed over left: the left end is a corner.
                real_point3d c = { plx, ply, pz[left_i] };
                pts[(*pt_count)++] = c;
                apx = plx; apy = ply; apex_i = left_i;
                prx = plx = apx; pry = ply = apy;
                left_i = right_i = apex_i;
                i = apex_i;
                continue;
            }
        }
        // The left side.
        if (surf_tri2(apx, apy, plx, ply, lx[i], ly[i]) >= 0.0f) {
            bool same = (apx == plx && apy == ply);
            if (same || surf_tri2(apx, apy, prx, pry, lx[i], ly[i]) < 0.0f) {
                plx = lx[i]; ply = ly[i]; left_i = i;
            } else {
                real_point3d c = { prx, pry, pz[right_i] };
                pts[(*pt_count)++] = c;
                apx = prx; apy = pry; apex_i = right_i;
                prx = plx = apx; pry = ply = apy;
                left_i = right_i = apex_i;
                i = apex_i;
                continue;
            }
        }
    }
    // (A line with more corners than there is room for ends at the last that fits: it is worked out again from there
    // long before the bot gets to it.)
    if (i >= np || *pt_count == 0)
        pts[(*pt_count)++] = goal;
    return true;
}

// The log, every ten seconds: how much of the bots' walking was along the floor.
static long g_surf_ticks_on, g_surf_ticks_off;
static void surf_tick_log(long now_tick)
{
    if (!bot_tele_on() || (now_tick % 300) != 0 || now_tick == 0)
        return;
    char line[200];
    csnzprintf(line, sizeof(line), "botsim SU t=%ld ready=%d on=%ld off=%ld lines=%ld fails=%ld offsurf=%ld\n", now_tick,
        g_surf.ready ? 1 : 0, g_surf_ticks_on, g_surf_ticks_off, g_surf.lines, g_surf.line_fails, g_surf.line_offsurf);
    bot_tele_out(line);
}

// ---- In the map file ----

// Bytes of the surface part of a map file: a count, then the header, rectangles and portals (0 when there is none).
static unsigned int surf_file_bytes(void)
{
    if (!g_surf.ready)
        return (unsigned int)sizeof(long);
    return (unsigned int)(sizeof(long) + sizeof(s_surf_header) + sizeof(s_surf_rect) * (size_t)g_surf.h.rect_count +
        sizeof(s_surf_portal) * (size_t)g_surf.h.portal_count);
}

static unsigned int surf_file_write(unsigned char *p)
{
    long n = g_surf.ready ? (long)(surf_file_bytes() - sizeof(long)) : 0;
    memcpy(p, &n, sizeof(n));
    if (n <= 0)
        return (unsigned int)sizeof(long);
    unsigned char *q = p + sizeof(long);
    memcpy(q, &g_surf.h, sizeof(s_surf_header));
    q += sizeof(s_surf_header);
    memcpy(q, g_surf.rects, sizeof(s_surf_rect) * (size_t)g_surf.h.rect_count);
    q += sizeof(s_surf_rect) * (size_t)g_surf.h.rect_count;
    memcpy(q, g_surf.portals, sizeof(s_surf_portal) * (size_t)g_surf.h.portal_count);
    q += sizeof(s_surf_portal) * (size_t)g_surf.h.portal_count;
    return (unsigned int)(q - p);
}

// Reads the surface part of a map file (`bytes` of it, from its count on). False when it is not one; nothing is
// changed then. A part that is only the count (no surface) reads as none.
static bool surf_file_read(const unsigned char *p, unsigned int bytes, int waypoint_count)
{
    g_surf.ready = false;
    if (bytes < sizeof(long))
        return false;
    long n = 0;
    memcpy(&n, p, sizeof(n));
    if (n == 0)
        return bytes == sizeof(long);
    if (n < (long)sizeof(s_surf_header) || (unsigned int)n + sizeof(long) != bytes)
        return false;
    s_surf_header h;
    memcpy(&h, p + sizeof(long), sizeof(h));
    if (h.magic != k_surf_magic || h.version != k_surf_version || h.rect_count <= 0 || h.rect_count > SURF_MAX_RECTS ||
        h.portal_count < 0 || h.portal_count > SURF_MAX_PORTALS || h.w <= 0 || h.h <= 0 || h.w > 4096 || h.h > 4096 ||
        (unsigned int)n != sizeof(h) + sizeof(s_surf_rect) * (unsigned int)h.rect_count +
            sizeof(s_surf_portal) * (unsigned int)h.portal_count)
        return false;
    const unsigned char *q = p + sizeof(long) + sizeof(h);
    const s_surf_rect *rects = (const s_surf_rect *)q;
    const s_surf_portal *portals = (const s_surf_portal *)(q + sizeof(s_surf_rect) * (size_t)h.rect_count);
    for (long r = 0; r < h.rect_count; r++) {
        const s_surf_rect &R = rects[r];
        if (R.x0 < 0 || R.y0 < 0 || R.x1 < R.x0 || R.y1 < R.y0 || R.x1 >= h.w || R.y1 >= h.h || R.owner < 0 ||
            R.owner >= waypoint_count || R.portal_first < 0 || R.portal_count < 0 ||
            R.portal_first + R.portal_count > h.portal_count)
            return false;
    }
    for (long k = 0; k < h.portal_count; k++) {
        if (portals[k].to < 0 || portals[k].to >= h.rect_count)
            return false;
    }
    g_surf.h = h;
    memcpy(g_surf.rects, rects, sizeof(s_surf_rect) * (size_t)h.rect_count);
    memcpy(g_surf.portals, portals, sizeof(s_surf_portal) * (size_t)h.portal_count);
    return surf_index();
}

static void surf_reset(void)
{
    g_surf.ready = false;
    g_surf.h.rect_count = 0;
    g_surf.h.portal_count = 0;
    g_surf.lines = g_surf.line_fails = g_surf.line_offsurf = 0;
    g_surf_ticks_on = g_surf_ticks_off = 0;
    surf_blocks_reset();
}

static void surf_log(const char *how)
{
    if (!bot_tele_on() && !bot_log_enabled())
        return;
    long cells = 0;
    for (long r = 0; r < g_surf.h.rect_count; r++) {
        const s_surf_rect &R = g_surf.rects[r];
        cells += (long)(R.x1 - R.x0 + 1) * (long)(R.y1 - R.y0 + 1);
    }
    char line[200];
    csnzprintf(line, sizeof(line), "botsim SF how=%s ok=%d rects=%ld portals=%ld cells=%ld cell=%d w=%ld h=%ld\n", how,
        g_surf.ready ? 1 : 0, g_surf.h.rect_count, g_surf.h.portal_count, cells, (int)(g_surf.h.cell * 100.0f), g_surf.h.w,
        g_surf.h.h);
    if (bot_tele_on())
        bot_tele_out(line);
    else
        bot_log(line);
}

// ---- For the look (where a bot looks while it walks) ----

// Where the bot's way goes next, from the floor's line it is walking and then the route's waypoints after it:
// `near` about 3.5 world units along it, `far` about 9 along it (or as far as it is known), and whether it turns more
// than 25 degrees before `far` (a corner coming). False when the bot is not walking the floor's line this tick.
static bool nav_route_lookahead(const s_bot_brain &brain, const real_point3d &my_pos, real_point3d *out_near,
    real_point3d *out_far, bool *out_has_corner)
{
    if (!brain.surf_on || brain.surf_pt_count <= 0)
        return false;
    real_point3d poly[16];
    int n = 0;
    poly[n++] = my_pos;
    for (int k = 0; k < brain.surf_pt_count && n < 16; k++)
        poly[n++] = brain.surf_pts[k];
    // Beyond the line's end, the route as the graph has it.
    if (brain.surf_goal_idx >= 0) {
        for (int k = brain.surf_goal_idx + 1; k < brain.route_len && n < 16; k++) {
            int w = brain.route_nodes[k];
            if (w < 0 || w >= g_nav.count)
                break;
            poly[n++] = g_nav.nodes[w].pos;
        }
    }
    auto along = [&](float want) -> real_point3d {
        float left = want;
        for (int k = 1; k < n; k++) {
            float seg = vec_dist(poly[k - 1], poly[k]);
            if (seg >= left && seg > 0.001f) {
                float t = left / seg;
                real_point3d p = { poly[k - 1].x + (poly[k].x - poly[k - 1].x) * t,
                    poly[k - 1].y + (poly[k].y - poly[k - 1].y) * t, poly[k - 1].z + (poly[k].z - poly[k - 1].z) * t };
                return p;
            }
            left -= seg;
        }
        return poly[n - 1];
    };
    *out_near = along(3.5f);
    *out_far = along(9.0f);
    bool corner = false;
    float walked = 0.0f;
    for (int k = 1; k + 1 < n && walked < 9.0f && !corner; k++) {
        walked += vec_dist(poly[k - 1], poly[k]);
        float ax = poly[k].x - poly[k - 1].x, ay = poly[k].y - poly[k - 1].y;
        float bx = poly[k + 1].x - poly[k].x, by = poly[k + 1].y - poly[k].y;
        float la = sqrtf(ax * ax + ay * ay), lb = sqrtf(bx * bx + by * by);
        if (la > 0.2f && lb > 0.2f && (ax * bx + ay * by) / (la * lb) < 0.906f) // (cos 25 degrees)
            corner = true;
    }
    *out_has_corner = corner;
    return true;
}

// (The map file buffer in mp_bots.cpp has room for the largest surface part.)
typedef char surf_fits_map_file_buffer[(SURF_MAX_BYTES <= 3000000) ? 1 : -1];
