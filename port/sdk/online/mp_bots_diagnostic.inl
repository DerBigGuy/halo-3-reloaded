// Optional, self-contained bot investigation chunk. Only the existing host-side Full recorder
// or a local trainer writes this. No pointers, raw object data, account IDs, tags or map assets.
// Capture the first navigation failure exactly, or the last live graph if no failure occurs.
#pragma pack(push, 1)
struct s_diag_node {
    float pos[3];
    short links[14], sight;
    unsigned char kind, count;
    float vantage;
};
struct s_diag_crossing {
    short from, to;
    int kind;
    float takeoff[3], land[3];
};
struct s_diag_choice {
    short selected, best, count, reason, mode, task, plan, target, from, step, goal, cursor;
    short source, place, age, known;
    float origin[3], target_pos[3], last_seen[3], velocity[3];
    short path[12];
    s_diag_option options[13];
};
struct s_diag_meta {
    int nodes, specials, changes, choices, discarded, missed_changes, cause, slot;
    int first_choice, last_choice, end_nodes, end_specials;
};
#pragma pack(pop)
static_assert(sizeof(s_diag_node) == 48 && sizeof(s_diag_crossing) == 32 &&
              sizeof(s_diag_choice) == 208 && BOT_MAX_NEIGHBORS == 14, "diagnostic graph ABI");
enum { k_diag_choices = 1280, k_diag_changes = 192 };
struct s_diag_revision { int tick, node; s_diag_node value; };
struct s_diag_history { int tick, slot; s_diag_choice value; };
static struct {
    bool active;
    int tick, last_decision[16], total, changed, missed, pin_start, pin_count;
    s_diag_meta meta;
    s_diag_node nodes[BOT_MAX_WAYPOINTS];
    s_diag_crossing specials[BOT_MAX_SPECIAL];
    s_diag_revision changes[k_diag_changes];
    s_diag_history history[k_diag_choices], pinned[160];
} g_bot_diag;

static void diag_point(float *out, const real_point3d &p)
{
    out[0] = p.x; out[1] = p.y; out[2] = p.z;
}

static void diag_node(s_diag_node &d, const s_bot_waypoint &n)
{
    diag_point(d.pos, n.pos);
    d.kind = n.kind;
    d.sight = n.sight;
    d.vantage = n.vantage;
    d.count = n.neighbor_count <= BOT_MAX_NEIGHBORS ? n.neighbor_count : BOT_MAX_NEIGHBORS;
    for (int i = 0; i < BOT_MAX_NEIGHBORS; ++i) d.links[i] = i < d.count ? n.neighbors[i] : -1;
}

static void diag_graph_begin(bool authority)
{
    auto &g = g_bot_diag;
    g.active = authority;
    g.meta = {};
    g.total = g.changed = g.missed = g.pin_count = g.pin_start = 0;
    for (int i = 0; i < 16; ++i) g.last_decision[i] = -99999;
}

static void diag_graph_snapshot(int tick, int slot, int cause)
{
    auto &g = g_bot_diag;
    if (!g.active || g.meta.nodes || g_nav.count <= 0 || g_nav.count > BOT_MAX_WAYPOINTS ||
        g_nav_special_count < 0 || g_nav_special_count > BOT_MAX_SPECIAL) return;
    g.tick = tick;
    g.meta.nodes = g_nav.count;
    g.meta.specials = g_nav_special_count;
    g.meta.cause = cause;
    g.meta.slot = slot;
    if (slot >= 0) {
        g.pin_start = g.total > 112 ? g.total - 112 : 0;
        for (int i = g.pin_start; i < g.total; ++i) g.pinned[g.pin_count++] = g.history[i % k_diag_choices];
    }
    for (int i = 0; i < g.meta.nodes; ++i) diag_node(g.nodes[i], g_nav.nodes[i]);
    for (int i = 0; i < g.meta.specials; ++i) {
        const auto &s = g_nav_special[i];
        auto &d = g.specials[i];
        d.from = s.from; d.to = s.to; d.kind = s.kind;
        diag_point(d.takeoff, s.takeoff);
        diag_point(d.land, s.land);
    }
    PD_EVENT(PD_GRAPH, g.meta.nodes, g.meta.specials, cause, slot);
}

// Replacements include the complete outbound list, so edge substitutions are unambiguous.
static void diag_graph_update(int node, int dest, int added)
{
    auto &g = g_bot_diag;
    if (!port_diag_enabled() && (!g.active || !g.meta.nodes)) return;
    PD_EVENT(PD_LINK, node, dest, added, g_nav.count);
    if (!g.active || !g.meta.nodes || node < 0 || node >= g_nav.count) return;
    if (g.changed >= k_diag_changes) { ++g.missed; return; }
    auto &r = g.changes[g.changed++];
    r.tick = g_rec.last_tick;
    r.node = node;
    diag_node(r.value, g_nav.nodes[node]);
}

static bool diag_want_intent()
{
    return g_bot_diag.active || port_diag_enabled();
}

static void diag_intent(int slot, int tick, const real_point3d &pos, const real_vector3d &v,
    const s_diag_option *options, int n, int selected, int best, int reason, const s_bot_intent_cand &winner)
{
    if (slot < 0 || slot > 15 || n < 1 || n > 13 || selected < 0 || selected >= n || best < 0 || best >= n) return;
    auto &g = g_bot_diag;
    const auto &brain = g_brains[slot];
    if (reason == 0 && tick - g.last_decision[slot] < 150 && tick >= g.last_decision[slot]) return;
    if (reason == 2 && tick - g.last_decision[slot] < 15 && tick >= g.last_decision[slot]) return;
    g.last_decision[slot] = tick;
    int subject = -1, known = 0;
    for (int i = 0; i < 16; ++i) {
        const auto &k = g_pic_know[slot][i];
        if (!k.tick || k.tick > tick || tick - k.tick > 450) continue;
        ++known;
        if (subject == -1 || k.tick > g_pic_know[slot][subject].tick) subject = i;
    }
    const auto &last = g_pic_know[slot][subject < 0 ? 0 : subject];
    if (port_diag_group(2, 500)) {
        PD_EVENT(PD_CHOICE, slot, selected, best, reason);
        PD_EVENT(PD_BOT_VIEW, slot, subject, known, subject >= 0 ? tick - last.tick : -1);
        PD_EVENT(PD_GOAL, slot, winner.kind, winner.sub_id, winner.emergency);
        PD_EVENT(PD_COMMIT, slot, winner.mode, winner.holding, winner.approach_by_route);
        PD_EVENT(PD_PLAN, slot, brain.plan_kind, brain.focus_why, brain.task.kind);
        if (subject >= 0) PD_EVENT(PD_SIGHT, slot, subject, last.how, last.place);
        if (reason != 0) for (int i = 0; i < n; ++i) {
            const auto &o = options[i];
            PD_EVENT(PD_CANDIDATE, slot | (i << 8) | (o.kind << 16), o.base, o.leaning, o.score);
        }
    }
    if (!g.active) return;
    auto &entry = g.history[g.total++ % k_diag_choices];
    entry.tick = tick; entry.slot = slot;
    auto &d = entry.value;
    d = {};
    d.selected = (short)selected; d.best = (short)best; d.count = (short)n; d.reason = (short)reason;
    d.mode = (short)winner.mode; d.task = (short)brain.task.kind; d.plan = (short)brain.plan_kind;
    d.target = (short)subject; d.from = (short)brain.route_from_node; d.step = (short)brain.route_step_node;
    d.goal = (short)brain.route_goal_node; d.cursor = (short)brain.route_idx; d.known = (short)known;
    d.age = -1; d.place = -1;
    if (subject >= 0) {
        d.age = (short)(tick - last.tick); d.place = last.place; d.source = last.how;
        diag_point(d.last_seen, last.pos);
    }
    diag_point(d.origin, pos); diag_point(d.target_pos, winner.target);
    d.velocity[0] = v.i; d.velocity[1] = v.j; d.velocity[2] = v.k;
    for (int i = 0; i < 12; ++i)
        d.path[i] = i < brain.route_len ? (short)brain.route_nodes[i] : -1;
    for (int i = 0; i < n; ++i) d.options[i] = options[i];
    if (g.meta.nodes && g.meta.slot >= 0 && g.pin_count < 160) g.pinned[g.pin_count++] = entry;
}

template<typename T>
static void diag_emit(int kind, int tick, int index, const T &value)
{
    static_assert(sizeof(hit_evidence::header) + sizeof(T) < 256, "graph record size");
    const hit_evidence::header h = {6, sizeof(h)+sizeof(T), 1, (unsigned char)kind, tick, index, -1};
    rec_put(&h, sizeof(h));
    rec_put(&value, sizeof(value));
}

static bool diag_graph_flush()
{
    auto &g = g_bot_diag;
    if (!g.active) return false;
    diag_graph_snapshot(g_rec.last_tick, -1, -1);
    g.active = false;
    if (!g.meta.nodes || !g_rec.files || g_rec.failed || g_rec.files >= 64 || g_rec.used) return false;
    auto &m = g.meta;
    const unsigned fixed = 16 + sizeof(m) + (16 + sizeof(s_diag_node)) * (m.nodes + g.changed) +
                           (16 + sizeof(s_diag_crossing)) * m.specials;
    if (fixed > BOT_REC_BUFFER) return false;
    const int free_choices = (BOT_REC_BUFFER - fixed) / (16 + sizeof(s_diag_choice));
    m.choices = g.total < k_diag_choices ? g.total : k_diag_choices;
    if (m.choices > free_choices) m.choices = free_choices;
    m.changes = g.changed; m.missed_changes = g.missed; m.discarded = g.total - m.choices;
    const int pinned = g.pin_start < m.discarded ? g.pin_count : 0;
    m.first_choice = pinned ? g.pinned[0].tick : m.choices ? g.history[m.discarded % k_diag_choices].tick : -1;
    m.last_choice = m.choices ? g.history[(g.total - 1) % k_diag_choices].tick : -1;
    m.end_nodes = g_nav.count; m.end_specials = g_nav_special_count;
    diag_emit(14, g.tick, -1, m);
    for (int i = 0; i < m.nodes; ++i) diag_emit(15, g.tick, i, g.nodes[i]);
    for (int i = 0; i < m.specials; ++i) diag_emit(16, g.tick, i, g.specials[i]);
    for (int i = 0; i < m.changes; ++i)
        diag_emit(18, g.changes[i].tick, g.changes[i].node, g.changes[i].value);
    for (int i = 0; i < pinned; ++i) {
        const auto &entry = g.pinned[i];
        diag_emit(17, entry.tick, entry.slot, entry.value);
    }
    for (int i = m.discarded + pinned; i < g.total; ++i) {
        const auto &entry = g.history[i % k_diag_choices];
        diag_emit(17, entry.tick, entry.slot, entry.value);
    }
    const long previous = g_rec.files;
    rec_flush();
    return g_rec.files > previous;
}
