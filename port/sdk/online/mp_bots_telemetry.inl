// port/sdk/online/mp_bots_telemetry.inl: Per-match community bot telemetry (Tier 1 JSON summary).
//
// Settings > Privacy > Bot Training Telemetry defaults to Match Summary.
// Read-only with respect to simulation state: observes the local human player and host bot failure hotspots,
// then serializes a compact pseudonymous JSON summary (~5-20 KB) and posts it asynchronously on the Live worker
// thread at match end via port_live_bot_telemetry_upload().

#define BOT_TELE_MAX_LINKS 512
#define BOT_TELE_MAX_FALLS 64
#define BOT_TELE_MAX_STUCK 64
#define BOT_TELE_MAX_FLIPS 32
#define BOT_TELE_MAX_DOUBTS 64
#define BOT_TELE_JSON_CAP (56 * 1024)

// Local diagnostics and host summary counters. Keep an episode open through a sidestep or
// replanning the same leg. Moving sideways alone is not evidence of progress.
static void travel_finish(s_bot_brain &brain, long now, long player, const char *reason)
{
    auto &t = brain.travel_trace;
    tele_event(now, player, reason, now - t.start, t.retries);
    t.active = false;
}

static void travel_observe(s_bot_brain &brain, long now, long player, const real_point3d &pos,
    int intent, bool grounded, bool vehicle)
{
    auto &t = brain.travel_trace;
    if (!t.active)
        return;
    float remaining = vec_dist(pos, t.target);
    bool arrived = remaining < 0.85f && fabsf(pos.z - t.target.z) < 0.6f;
    if (vehicle || now < t.start)
        travel_finish(brain, now, player, "travelcut");
    else if (grounded && vec_dist_sq(pos, t.origin) >= 0.75f * 0.75f &&
        (t.distance - remaining >= 1.0f || (arrived && remaining < t.distance)))
        travel_finish(brain, now, player, "travelgain");
    else if (now - t.start >= 150)
        travel_finish(brain, now, player, "traveltime");
    else if (intent != t.start_intent && brain.route_step_node != t.step)
        travel_finish(brain, now, player, "travelcut");
}

static void travel_stall(s_bot_brain &brain, long now, long player, const real_point3d &pos,
    const real_point3d &goal, int intent, bool pacing)
{
    auto &t = brain.travel_trace;
    if (t.active && (t.step != brain.route_step_node || t.from != brain.route_from_node))
        travel_finish(brain, now, player, "travelcut");
    if (t.active) {
        ++t.retries;
        return;
    }
    t.active = true;
    t.start = now;
    t.start_intent = intent;
    t.retries = 0;
    t.from = brain.route_from_node;
    t.step = brain.route_step_node;
    t.origin = pos;
    t.target = t.step >= 0 && t.step < g_nav.count ? g_nav.nodes[t.step].pos : goal;
    t.distance = vec_dist(pos, t.target);
    tele_event(now, player, "travelstart", t.from, t.step);
    tele_event(now, player, "travelwhy", intent, pacing ? 1 : 0);
}

struct s_bt_spot {
    real_point3d pos;
    unsigned short count;
};

struct s_bt_link {
    short from, to;
    unsigned short uses;
    unsigned char flags; // 1 = jumped, 2 = missing from graph
};

struct s_bt_doubt {
    short from, to;
    unsigned short count;
};

// One sample per live bot per second on the host. Scratch data used
// between samples stays local, including unit handles and room indices.
#include "bot_research.h"

struct s_bot_movement_summary {
    s_bot_research research;
    long live, assigned, followed, reached, searches, hunting, support, nearby;
    long carries, closer, farther, comparisons, idle, no_route, recoveries;
    long visited, rooms, map_tick;
    bool seen[PLACE_MAX];
    struct {
        long unit, tick, since;
        int role, room;
        bool arrived;
        real_point3d goal;
        float distance;
    } previous[16];
};

struct s_bot_match_telemetry {
    s_bot_movement_summary movement;
    bool active;
    unsigned consent_epoch;
    long map_id;
    unsigned long layout_hash;
    long engine;
    bool team_game;
    bool authority;
    long first_tick;
    long last_tick;
    int max_players;
    int max_humans;
    int max_bots;

    // Local human combat telemetry
    long self_handle;
    long self_abs;
    long kills, deaths, assists;
    long prev_kills, prev_deaths;
    long alive_ticks;
    long fight_ticks;
    long zoom_fight_ticks;
    long crouch_fight_ticks;
    long dist_buckets[4]; // <6, 6-14, 14-26, 26+ wu
    long shots;
    long grenades;
    long melees;
    long strafe_reversals;
    long strafe_ticks;
    signed char last_strafe_sign;
    bool prev_firing;
    bool prev_melee;
    int prev_grenade_total;
    bool in_fight;
    long last_fight_tick;
    float fight_min_shield;
    float disengage_shield_sum;
    long disengage_count;

    // Local human spatial / nav traversal (when nav graph exists)
    int last_node;
    long last_node_tick;
    int air_ticks;
    bool jumped;
    int still_ticks;
    real_point3d last_pos;
    bool has_last_pos;
    unsigned short node_visits[BOT_MAX_WAYPOINTS];
    unsigned short node_dwell[BOT_MAX_WAYPOINTS];
    unsigned short node_kills[BOT_MAX_WAYPOINTS];
    unsigned short node_deaths[BOT_MAX_WAYPOINTS];
    int link_count;
    s_bt_link links[BOT_TELE_MAX_LINKS];

    // Match-local bot failure hotspots (when authority)
    int fall_count;
    s_bt_spot falls[BOT_TELE_MAX_FALLS];
    int stuck_count;
    s_bt_spot stuck[BOT_TELE_MAX_STUCK];
    int flip_count;
    s_bt_spot flips[BOT_TELE_MAX_FLIPS];
    int doubt_count;
    s_bt_doubt doubts[BOT_TELE_MAX_DOUBTS];
};

static s_bot_match_telemetry g_bt;

static void bot_research_event(const char *what, long a, long b)
{
    if (g_bt.active && g_bt.authority)
        g_bt.movement.research.note(what, a, b);
}

static void bot_telemetry_movement(long now, const s_director_member *members)
{
    if (!g_bt.active || !g_bt.authority || now < g_bt.first_tick || port_config_bot_telemetry() < 1)
        return;
    auto &m = g_bt.movement;
    if (places_ready() && (m.map_tick != g_places.built_tick || m.rooms != g_places.count)) {
        m.rooms = g_places.count;
        m.map_tick = g_places.built_tick;
        m.visited = 0;
        memset(m.seen, 0, sizeof(m.seen));
    }
    for (int p = 0; p < 16; ++p) {
        const auto &b = members[p];
        if (!b.live || !b.bot)
            continue;
        ++m.live;
        int place = g_pic_player_place[p];
        if (places_ready() && place >= 0 && place < m.rooms && !m.seen[place]) {
            m.seen[place] = true;
            ++m.visited;
        }
        const auto &a = g_director.advice[p];
        const auto &o = g_director.order[p];
        auto &prev = m.previous[p];
        bool continuous = prev.unit == b.unit && now - prev.tick == 30;
        if (a.order.role) {
            ++m.assigned;
            m.followed += director_fresh(now, g_director.followed[p], 6);
            m.searches += a.order.role == _dir_check || a.order.role == _dir_exit || a.order.role == _dir_sweep;
        }
        // Arrival is an observed transition, not a count of seconds at a post.
        if (continuous && prev.since && !prev.arrived && vec_dist_sq(prev.goal, b.pos) < 3.24f &&
            fabsf(prev.goal.z - b.pos.z) < 1.25f) {
            ++m.reached;
            prev.arrived = true;
        }
        if (!continuous || a.since != prev.since || a.room != prev.room)
            prev.arrived = false;
        m.hunting += g_brains[p].last_unit_index == b.unit && g_brains[p].task.kind == _bot_task_hunt;
        int side = g_director.sides[p];
        if (o.role == _dir_support && side >= 0 && side < 16) {
            int runner = g_director.team[side].runner - 1;
            if (runner >= 0 && runner < 16 && g_director.order[runner].role == _dir_carry) {
                ++m.support;
                m.nearby += vec_dist_sq(b.pos, members[runner].pos) <= 100.0f;
            }
        }
        float distance = 0;
        if (o.role == _dir_carry) {
            ++m.carries;
            distance = vec_dist(b.pos, o.target);
            if (continuous && prev.role == _dir_carry && vec_dist_sq(prev.goal, o.target) < 0.25f) {
                ++m.comparisons;
                m.closer += distance < prev.distance - 0.5f;
                m.farther += distance > prev.distance + 0.5f;
            }
        }
        prev.unit = b.unit;
        prev.tick = now;
        prev.role = o.role;
        prev.room = a.room;
        prev.since = a.order.role ? a.since : 0;
        prev.goal = a.order.role ? a.order.target : o.target;
        prev.distance = distance;
    }
}
static char g_bt_json[BOT_TELE_JSON_CAP];

static int bot_telemetry_min_seconds(void)
{
    static int min_sec = -1;
    if (min_sec < 0) {
        min_sec = 90;
        const char *v = getenv("HALO3_BOT_TELEMETRY_MIN_SEC");
        if (v && v[0] >= '0' && v[0] <= '9') {
            int n = 0;
            for (int i = 0; v[i] >= '0' && v[i] <= '9' && i < 6; i++)
                n = n * 10 + (v[i] - '0');
            if (n >= 60 && n <= 600)
                min_sec = n;
        }
    }
    return min_sec;
}

static void bt_add_spot(s_bt_spot *arr, int *count, int cap, const real_point3d &pos, float merge_r)
{
    const float r2 = merge_r * merge_r;
    for (int i = 0; i < *count; i++) {
        float dx = arr[i].pos.x - pos.x, dy = arr[i].pos.y - pos.y, dz = arr[i].pos.z - pos.z;
        if (dx * dx + dy * dy + dz * dz <= r2) {
            if (arr[i].count < 65535)
                arr[i].count++;
            return;
        }
    }
    if (*count < cap) {
        arr[*count].pos = pos;
        arr[*count].count = 1;
        (*count)++;
    }
}

static void bot_telemetry_note_fall(const real_point3d &pos)
{
    if (!g_bt.active || port_config_bot_telemetry() < 1)
        return;
    bt_add_spot(g_bt.falls, &g_bt.fall_count, BOT_TELE_MAX_FALLS, pos, 1.8f);
}

static void bot_telemetry_note_flip(const real_point3d &pos)
{
    if (!g_bt.active || port_config_bot_telemetry() < 1)
        return;
    bt_add_spot(g_bt.flips, &g_bt.flip_count, BOT_TELE_MAX_FLIPS, pos, 2.5f);
}

// A recovery can happen on a perfectly sound link or between waypoints. Count it
// once at the bot's feet. Permanent graph edits are reported separately as doubts.
static void bot_telemetry_note_stuck(const real_point3d &pos)
{
    if (g_bt.active && g_bt.authority && port_config_bot_telemetry() >= 1) {
        ++g_bt.movement.recoveries;
        bt_add_spot(g_bt.stuck, &g_bt.stuck_count, BOT_TELE_MAX_STUCK, pos, 1.8f);
    }
}

static void bot_telemetry_note_given_up(int from, int to)
{
    if (!g_bt.active || port_config_bot_telemetry() < 1)
        return;
    if (from < 0 || from >= g_nav.count || to >= g_nav.count)
        return;
    for (int i = 0; i < g_bt.doubt_count; i++) {
        if (g_bt.doubts[i].from == (short)from && g_bt.doubts[i].to == (short)to) {
            if (g_bt.doubts[i].count < 65535)
                g_bt.doubts[i].count++;
            return;
        }
    }
    if (g_bt.doubt_count < BOT_TELE_MAX_DOUBTS) {
        g_bt.doubts[g_bt.doubt_count].from = (short)from;
        g_bt.doubts[g_bt.doubt_count].to = (short)to;
        g_bt.doubts[g_bt.doubt_count].count = 1;
        g_bt.doubt_count++;
    }
}

static bool bt_graph_has_edge(int from, int to)
{
    if (from < 0 || from >= g_nav.count)
        return false;
    const s_bot_waypoint &wp = g_nav.nodes[from];
    for (int i = 0; i < wp.neighbor_count; i++) {
        if (wp.neighbors[i] == to)
            return true;
    }
    return false;
}

static void bt_note_link(int from, int to, bool jumped)
{
    if (from < 0 || to < 0 || from == to)
        return;
    unsigned char flags = (unsigned char)((jumped ? 1 : 0) | (!bt_graph_has_edge(from, to) ? 2 : 0));
    for (int i = 0; i < g_bt.link_count; i++) {
        if (g_bt.links[i].from == (short)from && g_bt.links[i].to == (short)to) {
            if (g_bt.links[i].uses < 65535)
                g_bt.links[i].uses++;
            g_bt.links[i].flags |= flags;
            return;
        }
    }
    if (g_bt.link_count < BOT_TELE_MAX_LINKS) {
        g_bt.links[g_bt.link_count].from = (short)from;
        g_bt.links[g_bt.link_count].to = (short)to;
        g_bt.links[g_bt.link_count].uses = 1;
        g_bt.links[g_bt.link_count].flags = flags;
        g_bt.link_count++;
    }
}

struct s_bt_json_buf {
    char *data;
    unsigned int cap;
    unsigned int len;
};

static void bt_j_str(s_bt_json_buf *b, const char *s)
{
    while (*s && b->len + 1 < b->cap)
        b->data[b->len++] = *s++;
    b->data[b->len] = 0;
}

static void bt_j_int(s_bt_json_buf *b, long v)
{
    char tmp[32];
    csnzprintf(tmp, sizeof(tmp), "%ld", v);
    bt_j_str(b, tmp);
}

static void bt_j_ulong(s_bt_json_buf *b, unsigned long v)
{
    char tmp[32];
    csnzprintf(tmp, sizeof(tmp), "%lu", v);
    bt_j_str(b, tmp);
}

static void bt_j_f2(s_bt_json_buf *b, float v)
{
    // Format rounded to 2 decimals without locale surprises; guard NaN/Inf/overflow.
    if (!(v > -1e6f && v < 1e6f))
        v = 0.0f;
    long c = (long)(v >= 0.0f ? (v * 100.0f + 0.5f) : (v * 100.0f - 0.5f));
    char tmp[32];
    if (c < 0) {
        long ac = -c;
        csnzprintf(tmp, sizeof(tmp), "-%ld.%02ld", ac / 100, ac % 100);
    } else {
        csnzprintf(tmp, sizeof(tmp), "%ld.%02ld", c / 100, c % 100);
    }
    bt_j_str(b, tmp);
}

static void bt_emit_spots(s_bt_json_buf *b, const s_bt_spot *spots, int count)
{
    bt_j_str(b, "[");
    for (int i = 0; i < count; i++) {
        if (i > 0)
            bt_j_str(b, ",");
        bt_j_str(b, "[");
        bt_j_f2(b, spots[i].pos.x);
        bt_j_str(b, ",");
        bt_j_f2(b, spots[i].pos.y);
        bt_j_str(b, ",");
        bt_j_f2(b, spots[i].pos.z);
        bt_j_str(b, ",");
        bt_j_int(b, (long)spots[i].count);
        bt_j_str(b, "]");
    }
    bt_j_str(b, "]");
}

static void bot_telemetry_flush_and_reset(void)
{
    if (!g_bt.active)
        return;
    long duration_sec = (g_bt.last_tick - g_bt.first_tick) / 30;
    const int exclusions = (port_config_bot_telemetry() < 1 || g_bt.consent_epoch != port_config_bot_telemetry_epoch() ? 1 : 0) |
        (duration_sec < bot_telemetry_min_seconds() ? 2 : 0) |
        (g_bt.max_players < 2 ? 4 : 0) | (g_bt.alive_ticks < 300 ? 8 : 0);
    const bool should_send = exclusions == 0;
    PD_EVENT(PD_CAPTURE, 10, duration_sec, exclusions, g_bt.alive_ticks);
    if (should_send) {
        s_bt_json_buf jb = { g_bt_json, sizeof(g_bt_json), 0 };
        jb.data[0] = 0;

        float zoom_pct = g_bt.fight_ticks > 0 ? (100.0f * (float)g_bt.zoom_fight_ticks / (float)g_bt.fight_ticks) : 0.0f;
        float crouch_pct = g_bt.fight_ticks > 0 ? (100.0f * (float)g_bt.crouch_fight_ticks / (float)g_bt.fight_ticks) : 0.0f;
        float strafe_rate = g_bt.strafe_ticks > 0 ? (30.0f * (float)g_bt.strafe_reversals / (float)g_bt.strafe_ticks) : 0.0f;
        float disengage_shield = g_bt.disengage_count > 0 ? (g_bt.disengage_shield_sum / (float)g_bt.disengage_count) : -1.0f;

        bt_j_str(&jb, "{\"version\":1,\"mapId\":");
        bt_j_int(&jb, g_bt.map_id);
        bt_j_str(&jb, ",\"layoutHash\":");
        bt_j_ulong(&jb, g_bt.layout_hash);
        bt_j_str(&jb, ",\"engine\":");
        bt_j_int(&jb, g_bt.engine);
        bt_j_str(&jb, ",\"durationSec\":");
        bt_j_int(&jb, duration_sec);
        bt_j_str(&jb, ",\"teamGame\":");
        bt_j_str(&jb, g_bt.team_game ? "true" : "false");
        bt_j_str(&jb, ",\"authority\":");
        bt_j_str(&jb, g_bt.authority ? "true" : "false");
        bt_j_str(&jb, ",\"players\":");
        bt_j_int(&jb, g_bt.max_players);
        bt_j_str(&jb, ",\"humans\":");
        bt_j_int(&jb, g_bt.max_humans);
        bt_j_str(&jb, ",\"bots\":");
        bt_j_int(&jb, g_bt.max_bots);

        bt_j_str(&jb, ",\"combat\":{\"kills\":");
        bt_j_int(&jb, g_bt.kills);
        bt_j_str(&jb, ",\"deaths\":");
        bt_j_int(&jb, g_bt.deaths);
        bt_j_str(&jb, ",\"assists\":");
        bt_j_int(&jb, g_bt.assists);
        bt_j_str(&jb, ",\"shots\":");
        bt_j_int(&jb, g_bt.shots);
        bt_j_str(&jb, ",\"grenades\":");
        bt_j_int(&jb, g_bt.grenades);
        bt_j_str(&jb, ",\"melees\":");
        bt_j_int(&jb, g_bt.melees);
        bt_j_str(&jb, ",\"distBuckets\":[");
        bt_j_int(&jb, g_bt.dist_buckets[0]);
        bt_j_str(&jb, ",");
        bt_j_int(&jb, g_bt.dist_buckets[1]);
        bt_j_str(&jb, ",");
        bt_j_int(&jb, g_bt.dist_buckets[2]);
        bt_j_str(&jb, ",");
        bt_j_int(&jb, g_bt.dist_buckets[3]);
        bt_j_str(&jb, "],\"zoomPct\":");
        bt_j_f2(&jb, zoom_pct);
        bt_j_str(&jb, ",\"crouchFightPct\":");
        bt_j_f2(&jb, crouch_pct);
        bt_j_str(&jb, ",\"strafeRate\":");
        bt_j_f2(&jb, strafe_rate);
        bt_j_str(&jb, ",\"disengageShield\":");
        bt_j_f2(&jb, disengage_shield);
        bt_j_str(&jb, ",\"disengageCount\":");
        bt_j_int(&jb, g_bt.disengage_count);
        if (g_bt.authority && g_bt.movement.live) {
            const auto &m = g_bt.movement;
            bt_j_str(&jb, ",\"botMovement\":{\"version\":1");
            auto field = [&](const char *key, long value) {
                bt_j_str(&jb, ",\"");
                bt_j_str(&jb, key);
                bt_j_str(&jb, "\":");
                bt_j_int(&jb, value);
            };
            field("liveSeconds", m.live);
            field("adviceSeconds", m.assigned);
            field("followedSeconds", m.followed);
            field("arrivals", m.reached);
            field("searchSeconds", m.searches);
            field("huntSeconds", m.hunting);
            field("supportSeconds", m.support);
            field("within10Seconds", m.nearby);
            field("carrySeconds", m.carries);
            field("carryComparisons", m.comparisons);
            field("closer", m.closer);
            field("farther", m.farther);
            field("idleWakes", m.idle);
            field("noRoute", m.no_route);
            field("recoveries", m.recoveries);
            field("roomsVisited", m.visited);
            field("roomsMapped", m.rooms);
            field("researchVersion", 1);
            field("crossStarts", m.research.crossStarts);
            field("crossLanded", m.research.crossLanded);
            field("landingTicks", m.research.landingTicks);
            field("crossMissed", m.research.crossMissed);
            field("crossTimeout", m.research.crossTimeout);
            field("crossGroundStall", m.research.crossGroundStall);
            field("crossExhausted", m.research.crossExhausted);
            field("entryStalls", m.research.entryStalls);
            field("travelStarts", m.research.travelStarts);
            field("travelGains", m.research.travelGains);
            field("travelTimeouts", m.research.travelTimeouts);
            field("travelInterrupted", m.research.travelInterrupted);
            field("travelDeaths", m.research.travelDeaths);
            field("travelRetries", m.research.travelRetries);
            field("gainTicks", m.research.gainTicks);
            field("pacingEpisodes", m.research.pacingEpisodes);
            bt_j_str(&jb, "}");
        }
        // Shots fired and landed on an enemy, by the game's kind of shot (mp_bots_shots.inl), when this machine
        // hosted: [kind, fired, landed] for this player, for the bots together and for the other people together.
        if (g_bt.authority && g_shots.valid) {
            static const char *const k_groups[3] = { ",\"acc\":{\"self\":[", "],\"bots\":[", "],\"others\":[" };
            for (int group = 0; group < 3; group++) {
                bt_j_str(&jb, k_groups[group]);
                bool first = true;
                for (int k = 0; k < BOT_SHOT_KINDS; k++) {
                    unsigned long fired = 0, landed = 0;
                    for (int a = 0; a < 16; a++) {
                        int of = (a == (int)g_bt.self_abs) ? 0 : (g_shots.bot[a] ? 1 : 2);
                        if (of == group) {
                            fired += g_shots.fired[a][k];
                            landed += g_shots.landed[a][k];
                        }
                    }
                    if (fired == 0)
                        continue;
                    bt_j_str(&jb, first ? "[" : ",[");
                    first = false;
                    bt_j_int(&jb, k);
                    bt_j_str(&jb, ",");
                    bt_j_ulong(&jb, fired);
                    bt_j_str(&jb, ",");
                    bt_j_ulong(&jb, landed);
                    bt_j_str(&jb, "]");
                }
            }
            bt_j_str(&jb, "]}");
        }
        bt_j_str(&jb, "}");

        // Top 64 nav nodes by activity (only when graph was active on this machine)
        bt_j_str(&jb, ",\"topNodes\":[");
        if (g_bt.authority && g_nav.count > 0) {
            int picks[64];
            long scores[64];
            int n_picks = 0;
            int limit = g_nav.count < BOT_MAX_WAYPOINTS ? g_nav.count : BOT_MAX_WAYPOINTS;
            for (int i = 0; i < limit; i++) {
                long sc = (long)g_bt.node_visits[i] + (long)g_bt.node_dwell[i] * 2 +
                    (long)g_bt.node_kills[i] * 8 + (long)g_bt.node_deaths[i] * 4;
                if (sc <= 0)
                    continue;
                if (n_picks < 64) {
                    picks[n_picks] = i;
                    scores[n_picks] = sc;
                    n_picks++;
                } else {
                    int low = 0;
                    for (int k = 1; k < 64; k++)
                        if (scores[k] < scores[low])
                            low = k;
                    if (sc > scores[low]) {
                        picks[low] = i;
                        scores[low] = sc;
                    }
                }
            }
            for (int i = 0; i < n_picks; i++) {
                int idx = picks[i];
                const real_point3d &p = g_nav.nodes[idx].pos;
                if (i > 0)
                    bt_j_str(&jb, ",");
                bt_j_str(&jb, "{\"id\":");
                bt_j_int(&jb, idx);
                bt_j_str(&jb, ",\"x\":");
                bt_j_f2(&jb, p.x);
                bt_j_str(&jb, ",\"y\":");
                bt_j_f2(&jb, p.y);
                bt_j_str(&jb, ",\"z\":");
                bt_j_f2(&jb, p.z);
                bt_j_str(&jb, ",\"v\":");
                bt_j_int(&jb, g_bt.node_visits[idx]);
                bt_j_str(&jb, ",\"d\":");
                bt_j_int(&jb, g_bt.node_dwell[idx]);
                bt_j_str(&jb, ",\"k\":");
                bt_j_int(&jb, g_bt.node_kills[idx]);
                bt_j_str(&jb, ",\"dt\":");
                bt_j_int(&jb, g_bt.node_deaths[idx]);
                bt_j_str(&jb, "}");
            }
        }
        bt_j_str(&jb, "]");

        // Top 128 used nav links (prioritizing human-discovered links missing from the shipped graph)
        bt_j_str(&jb, ",\"usedLinks\":[");
        if (g_bt.authority && g_bt.link_count > 0 && g_nav.count > 0) {
            int picks[128];
            long scores[128];
            int n_picks = 0;
            for (int i = 0; i < g_bt.link_count; i++) {
                long sc = (long)g_bt.links[i].uses + ((g_bt.links[i].flags & 2) ? 1000 : 0) +
                    ((g_bt.links[i].flags & 1) ? 50 : 0);
                if (n_picks < 128) {
                    picks[n_picks] = i;
                    scores[n_picks] = sc;
                    n_picks++;
                } else {
                    int low = 0;
                    for (int k = 1; k < 128; k++)
                        if (scores[k] < scores[low])
                            low = k;
                    if (sc > scores[low]) {
                        picks[low] = i;
                        scores[low] = sc;
                    }
                }
            }
            int emitted = 0;
            for (int i = 0; i < n_picks; i++) {
                const s_bt_link &l = g_bt.links[picks[i]];
                if (l.from < 0 || l.from >= g_nav.count || l.to < 0 || l.to >= g_nav.count)
                    continue;
                if (emitted++ > 0)
                    bt_j_str(&jb, ",");
                const real_point3d &a = g_nav.nodes[l.from].pos;
                const real_point3d &c = g_nav.nodes[l.to].pos;
                bt_j_str(&jb, "{\"f\":");
                bt_j_int(&jb, l.from);
                bt_j_str(&jb, ",\"t\":");
                bt_j_int(&jb, l.to);
                bt_j_str(&jb, ",\"u\":");
                bt_j_int(&jb, l.uses);
                bt_j_str(&jb, ",\"fl\":");
                bt_j_int(&jb, l.flags);
                bt_j_str(&jb, ",\"fx\":");
                bt_j_f2(&jb, a.x);
                bt_j_str(&jb, ",\"fy\":");
                bt_j_f2(&jb, a.y);
                bt_j_str(&jb, ",\"fz\":");
                bt_j_f2(&jb, a.z);
                bt_j_str(&jb, ",\"tx\":");
                bt_j_f2(&jb, c.x);
                bt_j_str(&jb, ",\"ty\":");
                bt_j_f2(&jb, c.y);
                bt_j_str(&jb, ",\"tz\":");
                bt_j_f2(&jb, c.z);
                bt_j_str(&jb, "}");
            }
        }
        bt_j_str(&jb, "]");

        // Bot failure hotspots (when authority)
        bt_j_str(&jb, ",\"hotspots\":{\"falls\":");
        bt_emit_spots(&jb, g_bt.falls, g_bt.fall_count);
        bt_j_str(&jb, ",\"stuck\":");
        bt_emit_spots(&jb, g_bt.stuck, g_bt.stuck_count);
        bt_j_str(&jb, ",\"flips\":");
        bt_emit_spots(&jb, g_bt.flips, g_bt.flip_count);
        bt_j_str(&jb, ",\"doubts\":[");
        for (int i = 0; i < g_bt.doubt_count; i++) {
            if (i > 0)
                bt_j_str(&jb, ",");
            bt_j_str(&jb, "[");
            bt_j_int(&jb, g_bt.doubts[i].from);
            bt_j_str(&jb, ",");
            bt_j_int(&jb, g_bt.doubts[i].to);
            bt_j_str(&jb, ",");
            bt_j_int(&jb, g_bt.doubts[i].count);
            bt_j_str(&jb, "]");
        }
        bt_j_str(&jb, "]}}");

        if (jb.len > 0 && jb.len + 1 < jb.cap) {
            PD_EVENT(PD_CAPTURE, 11, jb.len, g_bt.map_id, g_bt.engine);
            port_live_bot_telemetry_upload(jb.data, jb.len);
            if (bot_log_enabled()) {
                char line[160];
                csnzprintf(line, sizeof(line), "mp-bots: telemetry queued (%u bytes, map %ld, %lds)\n",
                    jb.len, g_bt.map_id, duration_sec);
                bot_log(line);
            }
        } else {
            PD_ADD(PM_RECORD_DROPS, 1);
            PD_EVENT(PD_CAPTURE, 12, jb.len, jb.cap, 0);
        }
    }
    memset(&g_bt, 0, sizeof(g_bt));
    g_bt.last_node = -1;
    g_bt.self_handle = NONE;
}

static void bot_telemetry_tick(const player_action *actions, unsigned long valid_mask, bool authority)
{
    bool enabled = (port_config_bot_telemetry() >= 1);
    bool playing = enabled && !game_is_ui_shell() && tls_game_globals()->options.game_playback == 0 &&
        game_engine_running() && game_engine_in_round() && game_engine_globals && player_mapping_globals;
    long now_tick = playing ? game_time_get() : 0;
    if (!playing || (g_bt.active && now_tick < g_bt.last_tick)) {
        bot_telemetry_flush_and_reset();
        if (!playing)
            return;
    }
    if (g_bt.active && now_tick == g_bt.last_tick)
        return;

    long self_handle = NONE;
    for (int u = 0; u < 4 && self_handle == NONE; u++)
        self_handle = player_mapping_globals->player_indices[u];
    s_data_array *players = tls_player_data();
    long self_abs = self_handle & 0xFFFF;
    if (self_handle == NONE || self_abs >= 16 || !players || !players->data)
        return;
    player_datum *me = (player_datum *)datum_try_and_get_absolute(players, self_abs);
    if (!me || (me->flags & 2) != 0)
        return;

    if (!g_bt.active) {
        memset(&g_bt, 0, sizeof(g_bt));
        const c_map_variant *variant = &game_engine_globals->map_info;
        g_bt.active = true;
        g_bt.consent_epoch = port_config_bot_telemetry_epoch();
        g_bt.map_id = variant->map_id;
        g_bt.layout_hash = bot_map_layout_hash(variant);
        g_bt.engine = game_engine_globals->game_engine_index;
        g_bt.team_game = game_engine_has_teams();
        g_bt.authority = authority;
        g_bt.first_tick = now_tick;
        g_bt.last_tick = now_tick;
        g_bt.self_handle = self_handle;
        g_bt.self_abs = self_abs;
        g_bt.last_node = -1;
        g_bt.prev_grenade_total = -1;
    }
    g_bt.last_tick = now_tick;

    // Count players / humans / bots every ~1s
    if ((now_tick % 30) == 0) {
        int tot = 0, hum = 0, bot = 0;
        c_data_iterator<player_datum> it;
        it.begin(players);
        while (it.next()) {
            player_datum *pl = it.get_datum();
            if (!pl || (pl->flags & 2) != 0)
                continue;
            tot++;
            if (port_is_virtual_bot_player_id(&pl->player_identifier))
                bot++;
            else
                hum++;
        }
        if (tot > g_bt.max_players) g_bt.max_players = tot;
        if (hum > g_bt.max_humans) g_bt.max_humans = hum;
        if (bot > g_bt.max_bots) g_bt.max_bots = bot;
    }

    // Read scoreboard stats for local player
    c_game_statborg *sb = game_engine_get_statborg();
    if (sb) {
        long k = (long)sb->get_player_stat(self_handle, _statborg_entry_kills);
        long d = (long)sb->get_player_stat(self_handle, _statborg_entry_deaths);
        long a = (long)sb->get_player_stat(self_handle, _statborg_entry_assists);
        if (k > g_bt.prev_kills && g_bt.last_node >= 0 && g_bt.last_node < BOT_MAX_WAYPOINTS) {
            if (g_bt.node_kills[g_bt.last_node] < 65535)
                g_bt.node_kills[g_bt.last_node]++;
        }
        if (d > g_bt.prev_deaths && g_bt.last_node >= 0 && g_bt.last_node < BOT_MAX_WAYPOINTS) {
            if (g_bt.node_deaths[g_bt.last_node] < 65535)
                g_bt.node_deaths[g_bt.last_node]++;
        }
        g_bt.kills = g_bt.prev_kills = k;
        g_bt.deaths = g_bt.prev_deaths = d;
        g_bt.assists = a;
    }

    unit_datum *my_unit = (me->unit_index != NONE)
        ? (unit_datum *)object_try_and_get_unsafe_and_verify_type(me->unit_index, _object_mask_unit) : 0;
    if (!my_unit) {
        g_bt.last_node = -1;
        g_bt.has_last_pos = false;
        g_bt.in_fight = false;
        g_bt.prev_firing = false;
        g_bt.prev_melee = false;
        g_bt.prev_grenade_total = -1;
        return;
    }

    g_bt.alive_ticks++;
    real_point3d pos = my_unit->object.position;
    bool in_vehicle = (my_unit->object.parent_object_index != NONE);
    if (in_vehicle)
        object_get_origin(me->unit_index, &pos);

    float shield = my_unit->object.shield_vitality;
    bool firing = my_unit->unit.primary_trigger > 0.1f;
    bool zoomed = my_unit->unit.zoom_level >= 0;
    bool crouched = (!in_vehicle && my_unit->unit.crouch_amount > 0.5f);
    bool melee_btn = false;
    float move_y = 0.0f;
    if (actions && (valid_mask & (1ul << self_abs)) != 0) {
        const player_action &pa = actions[self_abs];
        if (pa.primary > 0.1f)
            firing = true;
        melee_btn = ((pa.flags & (1ul << 5)) != 0);
        move_y = pa.move.y;
    }
    if (firing && !g_bt.prev_firing)
        g_bt.shots++;
    g_bt.prev_firing = firing;
    if (melee_btn && !g_bt.prev_melee)
        g_bt.melees++;
    g_bt.prev_melee = melee_btn;

    int gtot = 0;
    for (int i = 0; i < 4; i++)
        if (my_unit->unit.grenade_counts[i] > 0)
            gtot += my_unit->unit.grenade_counts[i];
    if (g_bt.prev_grenade_total >= 0 && gtot < g_bt.prev_grenade_total)
        g_bt.grenades += (g_bt.prev_grenade_total - gtot);
    g_bt.prev_grenade_total = gtot;

    // Sample nearest visible enemy every 3 ticks (10 Hz) to measure engagement range, fight ratio, and disengage shield.
    if ((now_tick % 3) == 0) {
        real_point3d my_eye = pos;
        my_eye.z += 0.52f;
        bool team_game = game_engine_has_teams();
        float best_d2 = 1.0e30f;
        bool saw_enemy = false;
        c_data_iterator<player_datum> it;
        it.begin(players);
        while (it.next()) {
            player_datum *pl = it.get_datum();
            if (!pl || pl == me || (pl->flags & 2) != 0 || pl->unit_index == NONE)
                continue;
            if (!is_enemy_player(me, pl, team_game))
                continue;
            unit_datum *eu = (unit_datum *)object_try_and_get_unsafe_and_verify_type(pl->unit_index, _object_mask_unit);
            if (!eu)
                continue;
            real_point3d ep = eu->object.position;
            if (eu->object.parent_object_index != NONE)
                object_get_origin(pl->unit_index, &ep);
            float d2 = vec_dist_sq(pos, ep);
            if (d2 >= best_d2 || d2 > 45.0f * 45.0f)
                continue;
            real_point3d eeye = ep;
            eeye.z += 0.52f;
            if (bot_has_los(my_eye, eeye, me->unit_index, pl->unit_index)) {
                best_d2 = d2;
                saw_enemy = true;
            }
        }
        if (saw_enemy) {
            g_bt.fight_ticks += 3;
            if (zoomed)
                g_bt.zoom_fight_ticks += 3;
            if (crouched)
                g_bt.crouch_fight_ticks += 3;
            if (firing) {
                float d = sqrtf(best_d2);
                int bkt = d < 6.0f ? 0 : (d < 14.0f ? 1 : (d < 26.0f ? 2 : 3));
                g_bt.dist_buckets[bkt]++;
            }
            if (!g_bt.in_fight) {
                g_bt.in_fight = true;
                g_bt.fight_min_shield = shield;
            } else if (shield < g_bt.fight_min_shield) {
                g_bt.fight_min_shield = shield;
            }
            g_bt.last_fight_tick = now_tick;
        } else if (g_bt.in_fight && now_tick - g_bt.last_fight_tick >= 30) {
            // Broke LOS cleanly while alive and damaged -> disengage sample!
            if (g_bt.fight_min_shield < 0.85f) {
                g_bt.disengage_shield_sum += g_bt.fight_min_shield;
                g_bt.disengage_count++;
            }
            g_bt.in_fight = false;
        }
    }

    if (g_bt.in_fight && !in_vehicle) {
        g_bt.strafe_ticks++;
        signed char sign = move_y > 0.25f ? 1 : (move_y < -0.25f ? -1 : 0);
        if (sign != 0) {
            if (g_bt.last_strafe_sign != 0 && sign != g_bt.last_strafe_sign)
                g_bt.strafe_reversals++;
            g_bt.last_strafe_sign = sign;
        }
    } else {
        g_bt.last_strafe_sign = 0;
    }

    // Track human nav node visits, dwell seconds, and human-traversed links (when graph is ready on authority)
    if (authority && g_map_memory.active && bot_map_graph_settled() && !in_vehicle && g_nav.count > 0) {
        float moved = g_bt.has_last_pos ? sqrtf(vec_dist_sq(pos, g_bt.last_pos)) : 99.0f;
        g_bt.last_pos = pos;
        g_bt.has_last_pos = true;
        if (moved > 1.2f) {
            g_bt.last_node = -1;
            g_bt.air_ticks = 0;
            g_bt.jumped = false;
            return;
        }
        real_point3d feet = { pos.x, pos.y, pos.z + 0.3f };
        real_vector3d under = { 0.0f, 0.0f, -0.6f };
        if (!bot_ray_solid(feet, under, me->unit_index, 0)) {
            if (++g_bt.air_ticks >= 6)
                g_bt.jumped = true;
            return;
        }
        g_bt.air_ticks = 0;

        float r = g_nav.step * 0.9f;
        if (r < 1.2f) r = 1.2f;
        int best = -1;
        float best_d2 = r * r;
        int limit = g_nav.count < BOT_MAX_WAYPOINTS ? g_nav.count : BOT_MAX_WAYPOINTS;
        for (int i = 0; i < limit; i++) {
            const s_bot_waypoint &wp = g_nav.nodes[i];
            if (wp.kind == 5 || fabsf(wp.pos.z - pos.z) > 1.0f)
                continue;
            float dx = wp.pos.x - pos.x, dy = wp.pos.y - pos.y;
            float d2 = dx * dx + dy * dy;
            if (d2 < best_d2) {
                best_d2 = d2;
                best = i;
            }
        }
        if (best >= 0) {
            if (best != g_bt.last_node) {
                if (g_bt.last_node >= 0 && now_tick - g_bt.last_node_tick <= 150) {
                    const real_point3d &a = g_nav.nodes[g_bt.last_node].pos, &b = g_nav.nodes[best].pos;
                    float dx = b.x - a.x, dy = b.y - a.y;
                    float reach = g_nav.step * 2.4f;
                    if (dx * dx + dy * dy <= reach * reach && fabsf(b.z - a.z) <= 3.2f)
                        bt_note_link(g_bt.last_node, best, g_bt.jumped);
                }
                if (g_bt.node_visits[best] < 65535)
                    g_bt.node_visits[best]++;
                g_bt.last_node = best;
                g_bt.still_ticks = 0;
            }
            g_bt.last_node_tick = now_tick;
            g_bt.jumped = false;
            if (moved < 0.01f) {
                if (++g_bt.still_ticks >= 30) {
                    g_bt.still_ticks = 0;
                    if (g_bt.node_dwell[best] < 65535)
                        g_bt.node_dwell[best]++;
                }
            }
        } else if (g_bt.last_node >= 0 && now_tick - g_bt.last_node_tick > 150) {
            g_bt.last_node = -1;
        }
    }
}
