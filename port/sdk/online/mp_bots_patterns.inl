// ---- What the match teaches a bot about its opponents' habits (included by mp_bots_picture.inl only) ----
//
// The picture says where the enemy probably is now. This is the slower half: which rooms keep being fought over,
// which way people come into them, and what one particular opponent keeps doing. Each bot has its own copy, made
// only of what reached it through picture_note: seen, called out by a teammate, heard, or a dot on the tracker.
//
//   Activity    how often enemies have lately turned up in a place. One contact per enemy per place every six
//               seconds, however many ticks he was in view for and however many ways the bot learned of it.
//   Flow        which doorway they used: a step from one place to the next watched (or called out) as it happened.
//               Sounds and tracker dots say where, not who or which way, so they never count towards this.
//   Habit       the same for one opponent by name. Believed from the second separate occasion on, less each time
//               he goes another way from there, and not at all after three minutes without seeing it again.
//   Empty       a place the bot has stood in, or kept its eyes on, for over a second with nobody turning up. Good
//               for five seconds (they may walk in since), and it wears the activity and flow there down.
//
// Everything is bounded, fades, uses no random numbers, and is forgotten with the picture on a new map or match, and
// for a player slot that changes hands or sides.

#define PATTERN_HABITS 6
#define PATTERN_RECENT 4

struct s_pat_habit {
    short from, to;
    float weight;     // 0: free
    long tick;
};

// One bot following one enemy, so that the same sighting is never counted twice.
struct s_pat_track {
    short place;                      // where he was last watched or called out
    long tick;                        // 0: not followed
    short edge_from, edge_to;         // the last step counted
    long edge_tick;
    short recent[PATTERN_RECENT];     // the last places a contact was counted in, and when
    long recent_tick[PATTERN_RECENT];
    unsigned char next;
    s_pat_habit habits[PATTERN_HABITS];
};

static s_pat_track g_pat_track[16][16];                       // [bot][enemy]
static float g_pat_activity[16][PLACE_MAX];                   // [bot][place]
static long g_pat_contact_tick[16][PLACE_MAX];                // the newest contact counted there
static float g_pat_contact_weight[16][PLACE_MAX];             // and how much it counted
static float g_pat_flow[16][PLACE_MAX][PLACE_MAX_LINKS];      // [bot][from][which of its links]
static long g_pat_empty_tick[16][PLACE_MAX];                  // last known to be empty
static long g_pat_quiet_tick[16][PLACE_MAX];                  // when being empty last wore down what was learned
static unsigned char g_pat_look[16][PLACE_MAX];               // glances in a row with it in plain view
static short g_pat_stood_place[16];
static long g_pat_stood_since[16];
static long g_pat_refresh_tick[16];
static long g_pat_who[16];                                    // the player each slot's learning belongs to
static int g_pat_side[16];
static long g_pat_death_tick[16];
static long g_pat_fade_tick;

// What slot `p` has learned, and what the others have learned of him.
static void pattern_forget_player(int p)
{
    memset(g_pat_track[p], 0, sizeof(g_pat_track[p]));
    for (int b = 0; b < 16; b++)
        memset(&g_pat_track[b][p], 0, sizeof(g_pat_track[b][p]));
    memset(g_pat_activity[p], 0, sizeof(g_pat_activity[p]));
    memset(g_pat_contact_tick[p], 0, sizeof(g_pat_contact_tick[p]));
    memset(g_pat_contact_weight[p], 0, sizeof(g_pat_contact_weight[p]));
    memset(g_pat_flow[p], 0, sizeof(g_pat_flow[p]));
    memset(g_pat_empty_tick[p], 0, sizeof(g_pat_empty_tick[p]));
    memset(g_pat_quiet_tick[p], 0, sizeof(g_pat_quiet_tick[p]));
    memset(g_pat_look[p], 0, sizeof(g_pat_look[p]));
    g_pat_stood_place[p] = -1;
    g_pat_stood_since[p] = 0;
    g_pat_refresh_tick[p] = 0;
}

static void pattern_reset(void)
{
    for (int p = 0; p < 16; p++) {
        pattern_forget_player(p);
        g_pat_who[p] = NONE;
        g_pat_side[p] = -1;
        g_pat_death_tick[p] = 0;
    }
    g_pat_fade_tick = 0;
}

// He has died (everyone is told): whatever was being followed ends there. His habits are kept.
static void pattern_life_over(int p, long now)
{
    g_pat_death_tick[p] = now;
    for (int b = 0; b < 16; b++)
        g_pat_track[b][p].tick = 0;
    g_pat_stood_place[p] = -1;
    memset(g_pat_look[p], 0, sizeof(g_pat_look[p]));
    memset(g_pat_empty_tick[p], 0, sizeof(g_pat_empty_tick[p]));
}

static void pattern_shared_tick(long now)
{
    for (int p = 0; p < 16; p++) {
        const s_obj_player &o = g_obj_players[p];
        if (o.present && (g_pat_who[p] != o.handle || g_pat_side[p] != o.side)) {
            pattern_forget_player(p);
            g_pat_who[p] = o.handle;
            g_pat_side[p] = o.side;
        }
    }
    if (now - g_pat_fade_tick < 30)
        return;
    g_pat_fade_tick = now;
    for (int b = 0; b < 16; b++) {
        if (!g_obj_players[b].present || !g_obj_players[b].bot)
            continue;
        for (int x = 0; x < g_places.count; x++) {
            float &a = g_pat_activity[b][x];
            a = (a < 0.02f) ? 0.0f : a * 0.985f;  // half gone in three quarters of a minute
            for (int k = 0; k < g_places.p[x].link_count; k++) {
                float &f = g_pat_flow[b][x][k];
                f = (f < 0.02f) ? 0.0f : f * 0.994f; // and in two minutes
            }
        }
    }
}

static int pattern_link(int from, int to)
{
    const s_place &pl = g_places.p[from];
    for (int k = 0; k < pl.link_count; k++) {
        if (pl.links[k] == to)
            return k;
    }
    return -1;
}

static void pattern_habit_note(s_pat_track &t, int from, int to, long tick)
{
    int slot = -1, spare = 0;
    for (int i = 0; i < PATTERN_HABITS; i++) {
        s_pat_habit &h = t.habits[i];
        if (h.weight > 0.0f && h.from == from) {
            if (h.to == to)
                slot = i;
            else
                h.weight *= 0.7f; // (went another way this time)
        }
        const s_pat_habit &s = t.habits[spare];
        if (h.weight < s.weight || (h.weight == s.weight && h.tick < s.tick))
            spare = i;
    }
    if (slot < 0) {
        slot = spare;
        t.habits[slot].from = (short)from;
        t.habits[slot].to = (short)to;
        t.habits[slot].weight = 0.0f;
    } else if (tick - t.habits[slot].tick > 5400) {
        t.habits[slot].weight = 0.0f; // (expired: starts again)
    } else if (tick - t.habits[slot].tick < 300) {
        return; // (round and round in one fight is one occasion)
    }
    s_pat_habit &h = t.habits[slot];
    h.weight = (h.weight + 1.0f > 5.0f) ? 5.0f : h.weight + 1.0f;
    h.tick = tick;
}

// The one way in: `bot` has learned that `enemy` is, or at `tick` was, in `place`. Called from picture_note.
static void pattern_note(int bot, int enemy, int place, long tick, int how)
{
    if (place < 0 || place >= g_places.count || !g_obj_players[bot].bot)
        return;
    // Old news, or news of the life before this one, teaches nothing.
    if (g_pic_tick - tick > 90 || (g_pat_death_tick[enemy] > 0 && tick <= g_pat_death_tick[enemy]))
        return;
    if (tick >= g_pat_empty_tick[bot][place])
        g_pat_empty_tick[bot][place] = 0;
    g_pat_look[bot][place] = 0;

    s_pat_track &t = g_pat_track[bot][enemy];
    bool counted = false;
    for (int i = 0; i < PATTERN_RECENT && !counted; i++)
        counted = t.recent_tick[i] > 0 && t.recent[i] == place && tick - t.recent_tick[i] < 180;
    if (!counted) {
        float weight = (how == _pic_seen) ? 1.0f : (how == _pic_told) ? 0.8f : (how == _pic_heard) ? 0.45f : 0.35f;
        float &a = g_pat_activity[bot][place];
        a = (a + weight > 6.0f) ? 6.0f : a + weight;
        g_pat_contact_tick[bot][place] = tick;
        g_pat_contact_weight[bot][place] = weight;
        t.recent[t.next] = (short)place;
        t.recent_tick[t.next] = tick;
        t.next = (unsigned char)((t.next + 1) % PATTERN_RECENT);
    }

    if ((how != _pic_seen && how != _pic_told) || tick < t.tick)
        return;
    if (t.tick > 0 && tick - t.tick <= 45 && t.place != place) {
        int link = pattern_link(t.place, place);
        // (Strafing back and forth over the join between two places is not coming in by it again and again.)
        bool same = t.edge_tick > 0 && tick - t.edge_tick < 150 &&
            ((t.edge_from == t.place && t.edge_to == place) || (t.edge_from == place && t.edge_to == t.place));
        if (link >= 0 && !same) {
            float &f = g_pat_flow[bot][t.place][link];
            f = (f + 1.0f > 6.0f) ? 6.0f : f + 1.0f;
            pattern_habit_note(t, t.place, place, tick);
            t.edge_from = t.place;
            t.edge_to = (short)place;
            t.edge_tick = tick;
        }
    }
    t.place = (short)place;
    t.tick = tick;
}

// 0..1: how sure the bot is that nobody is in `place`, going by its own eyes a moment ago.
static float pattern_empty(int b, int place, long now)
{
    long seen = g_pat_empty_tick[b][place];
    if (seen <= 0 || now < seen || now - seen >= 150)
        return 0.0f;
    return 1.0f - (float)(now - seen) / 150.0f;
}

static void pattern_found_empty(int b, int place, long now)
{
    g_pat_empty_tick[b][place] = now;
    if (g_pat_quiet_tick[b][place] > 0 && now - g_pat_quiet_tick[b][place] < 90)
        return;
    g_pat_quiet_tick[b][place] = now;
    g_pat_activity[b][place] *= 0.85f;
    for (int y = 0; y < g_places.count; y++) {
        int k = pattern_link(y, place);
        if (k >= 0)
            g_pat_flow[b][y][k] *= 0.94f;
    }
}

// What the bot can tell is empty from where it is and the way it is facing. From picture_refresh, after the bot's
// own eyes have had their say this tick.
static void pattern_look(int b, long now, const real_point3d &my_pos, int my_place)
{
    if (now < g_pat_refresh_tick[b] || now - g_pat_refresh_tick[b] > 30) {
        memset(g_pat_look[b], 0, sizeof(g_pat_look[b])); // (it was busy with something else in between)
        g_pat_stood_place[b] = -1;
    }
    g_pat_refresh_tick[b] = now;
    if (my_place < 0 || my_place >= g_places.count || !g_obj_players[b].alive)
        return;
    if (g_pat_stood_place[b] != my_place) {
        g_pat_stood_place[b] = (short)my_place;
        g_pat_stood_since[b] = now;
    }
    static bool met[PLACE_MAX];
    memset(met, 0, sizeof(met));
    for (int e = 0; e < 16; e++) {
        const s_pic_know &k = g_pic_know[b][e];
        if (k.tick > 0 && now - k.tick < 45 && k.place >= 0 && k.place < g_places.count)
            met[k.place] = true;
    }
    if (!met[my_place] && now - g_pat_stood_since[b] >= 45)
        pattern_found_empty(b, my_place, now);
    const float yaw = g_brains[b].yaw;
    for (int x = 0; x < g_places.count; x++) {
        if (x == my_place)
            continue;
        const real_point3d &c = g_places.p[x].centre;
        bool looking = !met[x] && g_places.sees[my_place][x] >= 200 && vec_dist_sq(my_pos, c) < 25.0f * 25.0f &&
            fabsf(angle_diff(yaw, atan2f(c.y - my_pos.y, c.x - my_pos.x))) < 0.9f;
        if (!looking) {
            g_pat_look[b][x] = 0;
            continue;
        }
        if (g_pat_look[b][x] < 5)
            g_pat_look[b][x]++;
        else
            pattern_found_empty(b, x, now);
    }
}

// 0..1: how strongly `enemy`, last known in `from`, can be expected to go on to `to`. His own habit if he has shown
// one, else the way they mostly go; the better of the two, since one step seen goes into both.
static float pattern_lean(int b, int enemy, int from, int to, long now)
{
    float lean = 0.0f;
    const s_pat_track &t = g_pat_track[b][enemy];
    // Sound and radar can suggest the usual path through a room. They cannot
    // identify the opponent, even though the engine indexes reports by slot.
    int source = g_pic_know[b][enemy].how;
    bool identified = source == _pic_seen || source == _pic_told;
    for (int i = 0; identified && i < PATTERN_HABITS; i++) {
        const s_pat_habit &h = t.habits[i];
        if (h.weight <= 1.0f || h.from != from || h.to != to || now < h.tick || now - h.tick >= 5400)
            continue;
        float v = clampf((h.weight - 1.0f) / 3.0f, 0.0f, 1.0f) * (1.0f - (float)(now - h.tick) / 5400.0f);
        if (v > lean)
            lean = v;
    }
    int link = pattern_link(from, to);
    if (link >= 0) {
        float total = 0.0f;
        for (int k = 0; k < g_places.p[from].link_count; k++)
            total += g_pat_flow[b][from][k];
        if (total > 1.5f) {
            float v = 0.6f * g_pat_flow[b][from][link] / (total + 2.0f);
            if (v > lean)
                lean = v;
        }
    }
    return lean;
}

// 0..1: how hard `place` has lately been fought over, as far as this bot knows. The same for every personality: how
// much to mind is the caller's business. One contact is hardly anything (about 0.2 at most), three are a good deal.
// The newest contact is phased in over five seconds, as the live picture (g_pic_threat) still has that one.
static float bot_pattern_cost(int player, int place, long now)
{
    if (player < 0 || player >= 16 || !places_ready() || place < 0 || place >= g_places.count ||
        g_pic_places_built != g_places.built_tick)
        return 0.0f;
    long last = g_pat_contact_tick[player][place];
    if (last <= 0 || now < last || now - last >= 2700)
        return 0.0f;
    long age = now - last;
    float a = g_pat_activity[player][place];
    if (age < 150)
        a -= g_pat_contact_weight[player][place] * (1.0f - (float)age / 150.0f);
    if (a <= 0.0f)
        return 0.0f;
    float cost = a * a / (a * a + 4.0f);
    if (age > 1800)
        cost *= (float)(2700 - age) / 900.0f;
    return clampf(cost, 0.0f, 1.0f);
}

// ---- Openings: what the above is good for when choosing where to go ----

enum { _pat_none = 0, _pat_flank = 1, _pat_intercept = 2, _pat_ambush = 3, _pat_contain = 4 };

struct s_pat_focus {
    int enemy;        // -1: nobody known of well enough
    int place;        // where he was last known
    int next;         // where he can be expected to go from there (-1: no telling)
    long age;
    float conf, next_conf;
    bool mate_on_him; // a teammate is near enough to be keeping him busy
    float inflow[PLACE_MAX]; // 0..1: how much of a way in each place has proved to be
};

static void pattern_focus(int b, int my_place, long now, bool team_game, s_pat_focus *f)
{
    memset(f, 0, sizeof(*f));
    f->enemy = f->place = f->next = -1;
    const int n = g_places.count;
    for (int y = 0; y < n; y++) {
        for (int k = 0; k < g_places.p[y].link_count; k++) {
            if (g_places.p[y].links[k] < n)
                f->inflow[g_places.p[y].links[k]] += g_pat_flow[b][y][k];
        }
    }
    for (int x = 0; x < n; x++)
        f->inflow[x] = (f->inflow[x] > 1.5f) ? f->inflow[x] / (f->inflow[x] + 3.0f) : 0.0f;

    const int my_side = g_obj_players[b].side;
    float best = 0.0f;
    for (int e = 0; e < 16; e++) {
        const s_pic_know &k = g_pic_know[b][e];
        if (e == b || !g_obj_players[e].present || g_obj_players[e].side == my_side || k.tick <= 0 || k.place < 0 ||
            k.place >= n || now < k.tick || now - k.tick > 240 || g_places.walk[my_place][k.place] > 60.0f)
            continue;
        float conf = (k.how == _pic_seen) ? 1.0f : (k.how == _pic_told) ? 0.85f : (k.how == _pic_heard) ? 0.55f : 0.45f;
        conf *= (1.0f - (float)(now - k.tick) / 300.0f) * (1.0f - 0.8f * pattern_empty(b, k.place, now));
        float worth = conf / (1.0f + 0.04f * g_places.walk[my_place][k.place]);
        if (worth > best) {
            best = worth;
            f->enemy = e;
            f->place = k.place;
            f->age = now - k.tick;
            f->conf = conf;
        }
    }
    if (f->enemy < 0)
        return;
    const s_place &pl = g_places.p[f->place];
    for (int k = 0; k < pl.link_count; k++) {
        float lean = pattern_lean(b, f->enemy, f->place, pl.links[k], now) *
            (1.0f - 0.7f * pattern_empty(b, pl.links[k], now));
        if (lean > 0.2f && lean > f->next_conf) {
            f->next = pl.links[k];
            f->next_conf = lean;
        }
    }
    for (int m = 0; team_game && m < 16; m++) {
        int at = g_pic_player_place[m];
        if (m != b && g_obj_players[m].present && g_obj_players[m].alive && g_obj_players[m].side == my_side &&
            at >= 0 && at < n && g_places.walk[at][f->place] < 18.0f)
            f->mate_on_him = true;
    }
}

// What going to `x` offers, 0 to about 1.4, by the one best reason (they overlap, so they are never added up).
static float pattern_opening(int b, int x, int my_place, long now, bool team_game, const s_bot_temper &t,
    const s_pat_focus &f, int *play)
{
    const s_place &pl = g_places.p[x];
    const float travel = g_places.walk[my_place][x];
    const float flank_up = t.flank > 0.0f ? t.flank : 0.0f;
    const float patient_up = t.patient > 0.0f ? t.patient : 0.0f;
    const float team_up = t.team > 0.0f ? t.team : 0.0f;
    float best = 0.0f;
    *play = _pat_none;

    // To lie in wait: sheltered, not itself a place they keep coming to, and looking at one they do.
    float way_in = 0.0f;
    for (int k = 0; k < pl.link_count; k++) {
        int y = pl.links[k];
        float seen = (float)g_places.sees[x][y] * (1.0f / 255.0f);
        if (seen > 0.35f && f.inflow[y] * seen > way_in)
            way_in = f.inflow[y] * seen;
    }
    if (way_in > 0.0f) {
        float v = way_in * (1.0f - clampf(pl.open, 0.0f, 1.0f)) * (1.0f - f.inflow[x]) *
            (1.0f - bot_pattern_cost(b, x, now)) * (0.5f + 0.7f * patient_up);
        if (v > best) {
            best = v;
            *play = _pat_ambush;
        }
    }
    if (f.enemy < 0)
        return best;

    const int at = f.place;
    const real_point3d &him = g_places.p[at].centre;
    // To come at him from another side than the one the bot is on, without half the map to walk for it.
    const float direct = g_places.walk[my_place][at];
    const float onward = g_places.walk[x][at];
    if (x != at && x != my_place && direct > 6.0f && onward < 14.0f && travel < direct * 1.6f + 8.0f &&
        g_places.sees[at][x] < 200)
    {
        const real_point3d &me = g_places.p[my_place].centre;
        float ax = me.x - him.x, ay = me.y - him.y, bx = pl.centre.x - him.x, by = pl.centre.y - him.y;
        float len = sqrtf((ax * ax + ay * ay) * (bx * bx + by * by));
        float side = (len > 0.01f) ? clampf(0.6f - (ax * bx + ay * by) / len, 0.0f, 1.0f) : 0.0f;
        float v = side * f.conf * (f.mate_on_him ? 0.9f : 0.6f) * (0.7f + 0.8f * flank_up);
        if (v > best) {
            best = v;
            *play = _pat_flank;
        }
    }
    // To be where he is going before he is: only on a way he has been known to take, and only if there is time.
    if (f.next >= 0 && x != at &&
        (x == f.next || (g_places.sees[x][f.next] >= 120 && vec_dist_sq(pl.centre, g_places.p[f.next].centre) < 22.0f * 22.0f)))
    {
        float left = g_places.walk[at][f.next] - (float)f.age * (2.3f / 30.0f);
        float v = f.conf * f.next_conf * clampf((left + 8.0f - travel) / 8.0f, 0.0f, 1.0f) * 1.2f;
        if (v > best) {
            best = v;
            *play = _pat_intercept;
        }
    }
    // To close a way out that nobody on the side has, while a teammate has him busy.
    if (team_game && f.mate_on_him && x != at && pattern_link(at, x) >= 0) {
        bool taken = false;
        for (int m = 0; m < 16 && !taken; m++)
            taken = m != b && g_obj_players[m].present && g_obj_players[m].alive &&
                g_obj_players[m].side == g_obj_players[b].side && g_pic_player_place[m] == x;
        if (!taken) {
            float v = f.conf * (0.45f + 0.4f * pattern_lean(b, f.enemy, at, x, now)) * (0.7f + 0.5f * team_up);
            if (v > best) {
                best = v;
                *play = _pat_contain;
            }
        }
    }
    return clampf(best, 0.0f, 1.4f);
}
