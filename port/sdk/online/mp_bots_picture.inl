// ---- The picture in a bot's head: where the enemy is, and what the match has taught it (included by mp_bots.cpp) ----
//
// A player carries a picture of the match round with him: he saw one of them go up the ramp four seconds ago, there
// is shooting behind the wall on his left, two of them died a moment ago and are somewhere near the back by now,
// and nobody has come through the tunnel all game. He does not know where anyone is; he knows where they probably
// are, and he decides everything by it: where to go, which way to look, which stretch not to cross, where to stand
// so that whoever comes has to come at him from the front.
//
// The bots had one last-seen position for one enemy, and what their team called out. This is the rest of it, laid
// over the map's places (mp_bots_places.inl):
//
//   What it knows of each enemy   the freshest of: seen him itself, a teammate saw him (team games), heard him
//                                 firing nearby, a dot on the tracker. Forgotten when he dies.
//   Where he could be by now      from where he was last known, every place he could have walked to since, the
//                                 nearer the likelier, and less sure the longer ago it was. Not the place the bot
//                                 is standing in and looking at. An enemy nothing is known of is spread thinly
//                                 over the places the bot cannot see, more where enemies have turned up before.
//   Presence                      the sum of that over all enemies, per place.
//   Threat                        per place: how much enemy is reckoned to be in it, or able to see into it.
//   What the match has taught     where enemies have been met (by the side, in a team game), and where this bot's
//                                 own lives have ended. Both fade over a couple of minutes.
//   Who it is up against          how many times each opponent has killed it, and it him. Someone who keeps coming
//                                 out on top counts for more in the picture than someone it keeps beating: the
//                                 careful keep further out of his way, and the bold go looking for him.
//   Habits                        which rooms keep being fought over, which doors they come in by, what one opponent
//                                 keeps doing, and where nobody was when it looked (mp_bots_patterns.inl).
//
// Nothing here reads where an enemy is unless the bot or its side has seen, heard or tracked him. Where players
// are standing is read only for the bot itself, its teammates, and an enemy at the moment he is in view.

enum { _pic_seen = 1, _pic_told = 2, _pic_heard = 3, _pic_tracker = 4 };

struct s_pic_know {
    real_point3d pos;
    long tick;    // 0: nothing known
    short place;
    unsigned char how;
};

static s_pic_know g_pic_know[16][16];            // [bot][enemy]
static float g_pic_presence[16][PLACE_MAX];      // [bot][place]
static float g_pic_threat[16][PLACE_MAX];        // [bot][place]
static float g_pic_seen_heat[16][PLACE_MAX];     // [whose knowledge (bot_know_side)][place]
static float g_pic_died_heat[16][PLACE_MAX];     // [bot][place]
static unsigned char g_pic_kills[16][16];        // [killer][victim] this match
static short g_pic_player_place[16];             // where each player is standing (see the note above on who may read it)
static bool g_pic_was_alive[16];
static long g_pic_refresh_tick[16];
// Somewhere a bot chose to go and could not get to (no way there from where it was, or it was pulled up at an edge
// on the way): left out of its choosing for a while, or it would choose the same place again the next moment.
static long g_pic_noway_until[16][PLACE_MAX];
static int g_pic_last_pick[16];
static long g_pic_last_pick_tick[16];
// A patient player's own ground: the place it chose to hold, which it goes back to after a fight has taken it
// elsewhere, until it thinks again (a minute or two on, or when its lives keep ending there).
static short g_pic_home[16];
static long g_pic_home_tick[16];
// What it has set out to do. Having chosen a place it keeps to it until it is there, or the time it gave itself is
// up, or it dies, or the place turns out to be out of reach: it does not think again every time something on the way
// makes it drop the waypoint it was walking to (pulled up at a ledge, stuck on a corner).
static short g_pic_commit[16];
static long g_pic_commit_until[16];
static unsigned char g_pic_commit_tries[16];
static bool g_pic_commit_hold[16];
static bool g_pic_no_way_flag[16];
static long g_pic_tick = -1, g_pic_fade_tick = 0, g_pic_places_built = -1, g_pic_where_tick = -1000;

#include "mp_bots_patterns.inl"

static int picture_place_of_pos(const real_point3d &pos)
{
    if (!places_ready())
        return -1;
    return place_of_node(nav_find_nearest(pos, true));
}

static void picture_reset(void)
{
    memset(g_pic_know, 0, sizeof(g_pic_know));
    memset(g_pic_presence, 0, sizeof(g_pic_presence));
    memset(g_pic_threat, 0, sizeof(g_pic_threat));
    memset(g_pic_seen_heat, 0, sizeof(g_pic_seen_heat));
    memset(g_pic_died_heat, 0, sizeof(g_pic_died_heat));
    memset(g_pic_kills, 0, sizeof(g_pic_kills));
    memset(g_pic_was_alive, 0, sizeof(g_pic_was_alive));
    memset(g_pic_refresh_tick, 0, sizeof(g_pic_refresh_tick));
    memset(g_motion_visit, 0, sizeof(g_motion_visit));
    memset(g_pic_noway_until, 0, sizeof(g_pic_noway_until));
    memset(g_pic_last_pick_tick, 0, sizeof(g_pic_last_pick_tick));
    memset(g_pic_commit_until, 0, sizeof(g_pic_commit_until));
    memset(g_pic_commit_tries, 0, sizeof(g_pic_commit_tries));
    memset(g_pic_commit_hold, 0, sizeof(g_pic_commit_hold));
    memset(g_pic_no_way_flag, 0, sizeof(g_pic_no_way_flag));
    for (int p = 0; p < 16; p++) {
        g_pic_player_place[p] = -1;
        g_pic_last_pick[p] = -1;
        g_pic_home[p] = -1;
        g_pic_commit[p] = -1;
    }
    g_pic_fade_tick = 0;
    g_pic_where_tick = -1000;
    pattern_reset();
}

// The bot has learned where `enemy` is (or was, at `tick`).
static void picture_note(int bot, int enemy, const real_point3d &pos, long tick, int how)
{
    if (bot < 0 || bot >= 16 || enemy < 0 || enemy >= 16 || tick <= 0)
        return;
    if (how != _pic_told)
        director_observe(bot, enemy, pos, tick, how);
    if (!places_ready())
        return;
    s_pic_know &k = g_pic_know[bot][enemy];
    int place = (how == _pic_seen && g_pic_player_place[enemy] >= 0) ? (int)g_pic_player_place[enemy]
        : picture_place_of_pos(pos);
    if (place < 0)
        return;
    // (Met again after a while out of mind: that counts as one more time enemies have turned up there.)
    if (how == _pic_seen && (k.tick <= 0 || tick - k.tick > 150)) {
        float &heat = g_pic_seen_heat[bot_know_side(bot)][place];
        heat = (heat + 1.0f > 6.0f) ? 6.0f : heat + 1.0f;
    }
    k.pos = pos;
    k.tick = tick;
    k.place = (short)place;
    k.how = (unsigned char)how;
    if (!bot_ab_off(bot, _bot_ab_patterns))
        pattern_note(bot, enemy, place, tick, how);
}

// Once a tick for everyone: where the players are standing, who has just died, and the fading of what was learned.
static void picture_shared_tick(long now_tick)
{
    // Reset once on loss of the room graph, not on every tick of a survey.
    const long revision = places_ready() ? g_places.built_tick : -1;
    if (g_pic_tick < 0 || now_tick < g_pic_tick || g_pic_places_built != revision) {
        picture_reset();
        g_pic_places_built = revision;
    }
    g_pic_tick = now_tick;
    if (!places_ready())
        return;
    pattern_shared_tick(now_tick);
    if (now_tick - g_pic_where_tick >= 10) {
        g_pic_where_tick = now_tick;
        for (int p = 0; p < 16; p++) {
            const s_obj_player &o = g_obj_players[p];
            g_pic_player_place[p] = (short)((o.present && o.alive) ? picture_place_of_pos(o.pos) : -1);
            if (o.bot && g_pic_player_place[p] >= 0)
                g_motion_visit[p][g_pic_player_place[p]] = now_tick;
        }
    }
    for (int p = 0; p < 16; p++) {
        bool alive = plan_player_alive(p);
        if (g_pic_was_alive[p] && !alive) {
            // Everyone sees who has died. Wherever he was, he is not there now; and for a bot, where its own life
            // ended is somewhere to think twice about.
            for (int b = 0; b < 16; b++)
                g_pic_know[b][p].tick = 0;
            pattern_life_over(p, now_tick);
            // (And whatever he had set out to do is over: a new life starts with a fresh look.)
            g_pic_commit[p] = -1;
            g_pic_last_pick[p] = -1;
            // (Who did it: whoever last landed a shot on him, as the kill is credited in mp_bots_character.inl.)
            const s_bot_char_hit &hit = g_char_hit[p];
            if (hit.tick > 0 && hit.attacker >= 0 && hit.attacker < 16 && hit.attacker != p && now_tick - hit.tick <= 150 &&
                g_pic_kills[hit.attacker][p] < 250)
                g_pic_kills[hit.attacker][p]++;
            int place = picture_place_of_pos(g_obj_players[p].pos);
            if (place >= 0 && g_obj_players[p].bot) {
                float &heat = g_pic_died_heat[p][place];
                heat = (heat + 1.0f > 3.0f) ? 3.0f : heat + 1.0f;
            }
        }
        g_pic_was_alive[p] = alive;
    }
    if (now_tick - g_pic_fade_tick >= 30) {
        g_pic_fade_tick = now_tick;
        for (int s = 0; s < 16; s++) {
            for (int x = 0; x < g_places.count; x++) {
                g_pic_seen_heat[s][x] *= 0.995f; // half gone in a little over two minutes
                g_pic_died_heat[s][x] *= 0.994f;
            }
        }
    }
}

// The bot's picture brought up to date (a few times a second): what teammates and its ears add, then presence
// and threat over the places.
static void picture_refresh(int b, long now_tick, const real_point3d &my_pos, int my_place)
{
    if (!places_ready() || b < 0 || b >= 16)
        return;
    if (now_tick >= g_pic_refresh_tick[b] && now_tick - g_pic_refresh_tick[b] < 8)
        return;
    g_pic_refresh_tick[b] = now_tick;
    const int n = g_places.count;
    const int my_side = g_obj_players[b].side;
    const int slot = plan_side_slot(my_side);
    float *pres = g_pic_presence[b];
    float *thr = g_pic_threat[b];
    for (int x = 0; x < n; x++)
        pres[x] = 0.0f;
    if (!bot_ab_off(b, _bot_ab_patterns))
        pattern_look(b, now_tick, my_pos, my_place);

    float unknown = 0.0f;
    static float w[PLACE_MAX];
    for (int e = 0; e < 16; e++) {
        const s_obj_player &o = g_obj_players[e];
        if (e == b || !o.present || o.side == my_side)
            continue;
        if (!plan_player_alive(e))
            continue; // (dead: nowhere, until he is back)
        s_pic_know &k = g_pic_know[b][e];
        // What a teammate saw, the side knows.
        if (slot >= 0) {
            const s_plan_sighting &s = g_plan_seen[slot][e];
            if (s.tick > 0 && s.tick <= now_tick && s.tick > k.tick + 10)
                picture_note(b, e, s.pos, s.tick, _pic_told);
        }
        // Firing near enough to hear: about where, if not exactly.
        for (int i = 0; i < BOT_MAX_ACTION_SPOTS; i++) {
            const s_bot_action_spot &sp = g_action_spots[i];
            if (sp.source_player_abs != e || sp.tick <= 0 || sp.tick > now_tick || now_tick - sp.tick > 45)
                continue;
            if (sp.tick <= k.tick + 20 || vec_dist_sq(my_pos, sp.pos) > 22.0f * 22.0f)
                continue;
            picture_note(b, e, sp.pos, sp.tick, _pic_heard);
        }
        long age = (k.tick > 0) ? now_tick - k.tick : 100000;
        if (age < 0 || age > 600 || k.place < 0 || k.place >= n) {
            unknown += 1.0f;
            continue;
        }
        // Sure of it for a couple of seconds, a quarter sure after twenty.
        float conf = (age < 60) ? 1.0f : clampf(1.0f - (float)(age - 60) / 720.0f, 0.25f, 1.0f);
        float reach = 2.0f + (float)age * (2.3f / 30.0f);
        float total = 0.0f;
        // The way he, or they, have been known to go from there (mp_bots_patterns.inl). It moves the likelihood
        // about; it does not add to it, as all this is shared out to one enemy below.
        float lean[PLACE_MAX_LINKS];
        const s_place &from = g_places.p[k.place];
        for (int i = 0; i < from.link_count; i++)
            lean[i] = (age > 20 && age < 300)
                ? pattern_lean(b, e, k.place, from.links[i], now_tick) * (1.0f - (float)age / 300.0f) : 0.0f;
        for (int x = 0; x < n; x++) {
            float d = g_places.walk[k.place][x];
            if (d > reach) {
                w[x] = 0.0f;
                continue;
            }
            float v = 1.0f / (1.0f + d * 0.2f);
            // (Not where the bot is standing and looking: it would have seen him.)
            float f = 1.0f;
            if (age > 30 && x == my_place)
                f = 0.1f;
            else if (age > 45 && my_place >= 0 && g_places.sees[my_place][x] > 200)
                f = 0.5f;
            // (Nor where it looked a moment ago and found nobody. The stronger of the two, not both.)
            if (k.tick < g_pat_empty_tick[b][x]) {
                float looked = 1.0f - 0.7f * pattern_empty(b, x, now_tick);
                if (looked < f)
                    f = looked;
            }
            v *= f;
            for (int i = 0; i < from.link_count; i++) {
                if (from.links[i] == x)
                    v *= 1.0f + 1.5f * lean[i];
            }
            w[x] = v;
            total += v;
        }
        if (total <= 0.0f) {
            unknown += 1.0f;
            continue;
        }
        // (Someone who has had the better of it counts for more than one enemy, someone it has had the better of
        // for less: by up to a third either way at three kills' difference.)
        float respect = clampf((float)((int)g_pic_kills[e][b] - (int)g_pic_kills[b][e]) * (1.0f / 3.0f), -1.0f, 1.0f);
        float scale = conf * (1.0f + 0.35f * respect) / total;
        for (int x = 0; x < n; x++) {
            if (w[x] > 0.0f)
                pres[x] += w[x] * scale;
        }
        unknown += 1.0f - conf;
    }
    // Those nothing is known of: thinly over what the bot cannot see from here, more where enemies have turned up
    // before, and not where its own side is standing. (A guess counts for a third of something seen.)
    if (unknown > 0.0f) {
        const float *heat = g_pic_seen_heat[bot_know_side(b)];
        float total = 0.0f;
        for (int x = 0; x < n; x++) {
            float v = (0.3f + heat[x]) * (float)(g_places.p[x].count > 6 ? 6 : g_places.p[x].count);
            float f = 1.0f;
            if (x == my_place)
                f = 0.0f;
            else if (my_place >= 0)
                f = 1.0f - 0.8f * (float)g_places.sees[my_place][x] * (1.0f / 255.0f);
            float looked = 1.0f - 0.7f * pattern_empty(b, x, now_tick);
            w[x] = v * (looked < f ? looked : f);
        }
        if (slot >= 0) {
            for (int m = 0; m < 16; m++) {
                if (m != b && g_obj_players[m].present && g_obj_players[m].alive && g_obj_players[m].side == my_side &&
                    g_pic_player_place[m] >= 0 && g_pic_player_place[m] < n)
                    w[g_pic_player_place[m]] *= 0.2f;
            }
        }
        for (int x = 0; x < n; x++)
            total += w[x];
        if (total > 0.0f) {
            float scale = unknown * 0.35f / total;
            for (int x = 0; x < n; x++)
                pres[x] += w[x] * scale;
        }
    }
    // Threat: enemy in the place, or somewhere that looks into it from within range.
    for (int x = 0; x < n; x++)
        thr[x] = pres[x];
    for (int y = 0; y < n; y++) {
        float p = pres[y];
        if (p < 0.01f)
            continue;
        const unsigned char *sees = g_places.sees[y];
        const real_point3d &cy = g_places.p[y].centre;
        for (int x = 0; x < n; x++) {
            if (x == y || sees[x] == 0)
                continue;
            float d2 = vec_dist_sq(cy, g_places.p[x].centre);
            float range = (d2 < 18.0f * 18.0f) ? 1.0f : (d2 < 36.0f * 36.0f) ? 0.55f : 0.3f;
            thr[x] += p * (float)sees[x] * (1.0f / 255.0f) * range;
        }
    }
}

// The places worth watching from where the bot stands: where an enemy is likeliest to come into view, the
// likeliest first, each with how much it counts against the first (1 for the first). A way in counts for more than
// somewhere merely in sight, and what is looked at is the near end of it: the doorway, not the middle of the room
// beyond. Returns how many (none when the picture has nothing to say).
static int picture_watch_list(int b, int my_place, const real_point3d &my_pos, real_point3d *out, float *weight, int max)
{
    if (!places_ready() || b < 0 || b >= 16 || my_place < 0 || my_place >= g_places.count || max <= 0)
        return 0;
    const float *pres = g_pic_presence[b];
    const s_place &mine = g_places.p[my_place];
    int top[4];
    float top_score[4];
    bool top_link[4];
    int count = 0;
    if (max > 4)
        max = 4;
    for (int y = 0; y < g_places.count; y++) {
        if (y == my_place || pres[y] < 0.02f || g_places.walk[my_place][y] > 40.0f)
            continue;
        float score = pres[y] * (0.25f + (float)g_places.sees[my_place][y] * (1.0f / 255.0f));
        bool link = false;
        for (int k = 0; k < mine.link_count; k++) {
            if (mine.links[k] == y)
                link = true;
        }
        if (link)
            score *= 1.5f;
        if (score < 0.04f)
            continue;
        int k = count < max ? count : max - 1;
        if (count == max && score <= top_score[k])
            continue;
        while (k > 0 && top_score[k - 1] < score) {
            top[k] = top[k - 1];
            top_score[k] = top_score[k - 1];
            top_link[k] = top_link[k - 1];
            k--;
        }
        top[k] = y;
        top_score[k] = score;
        top_link[k] = link;
        if (count < max)
            count++;
    }
    for (int i = 0; i < count; i++) {
        const s_place &pl = g_places.p[top[i]];
        out[i] = pl.centre;
        if (top_link[i]) {
            float best_d2 = 1e30f;
            for (int k = 0; k < pl.count; k++) {
                const real_point3d &np = g_nav.nodes[g_places.order[pl.first + k]].pos;
                float d2 = vec_dist_sq(my_pos, np);
                if (d2 < best_d2) {
                    best_d2 = d2;
                    out[i] = np;
                }
            }
        }
        weight[i] = top_score[i] / top_score[0];
    }
    return count;
}

// The route to where the bot was going turned out not to exist from where it is.
static void picture_goal_no_way(int b)
{
    if (b >= 0 && b < 16)
        g_pic_no_way_flag[b] = true;
}

// The bot is choosing again. If there turned out to be no way to what it chose last, or it has been twenty seconds
// and it never arrived, that place is left alone for a while and it thinks again. If it only dropped the waypoint
// it was walking to (a ledge, a corner it stuck on), it still means to go there: until that has happened a few
// times over.
static void picture_pick_over(int b, long now_tick, bool arrived)
{
    if (b < 0 || b >= 16)
        return;
    int last = g_pic_last_pick[b];
    bool no_way = g_pic_no_way_flag[b];
    g_pic_no_way_flag[b] = false;
    g_pic_last_pick[b] = -1;
    if (arrived) {
        g_pic_commit[b] = -1;
        return;
    }
    if (last < 0 || last >= PLACE_MAX)
        return;
    long since = now_tick - g_pic_last_pick_tick[b];
    if (no_way || since >= 600) {
        g_pic_noway_until[b][last] = now_tick + 750;
        g_pic_commit[b] = -1;
    } else if (g_pic_commit[b] == last && ++g_pic_commit_tries[b] >= 4) {
        g_pic_noway_until[b][last] = now_tick + 450;
        g_pic_commit[b] = -1;
    }
}

struct s_pic_choice {
    int place;
    int node;
    bool hold;     // somewhere to stay and watch from, not just to pass through
    bool kept;     // what it had already set out for, not a fresh choice
    float score;
    float shoot;   // how much enemy it reckons to have in its sights from there, at the distance it likes
    float near;    // how much enemy it reckons to be right there
    int play;      // the opening it saw in it, if any (_pat_*, mp_bots_patterns.inl)
};

// Where to go next, with nothing more pressing to do: every place on the map weighed by what the bot believes is
// where, and by the kind of player it is. The bold go to where the enemy is. The patient go to where they can see
// the enemy coming from somewhere sheltered and raised, and stay. Those who like the side door go to where the
// enemy is as well (it is the way they take there that differs: the route is bent round what the enemy can see,
// in mp_bots.cpp). Everyone thinks twice about a place that looks into a lot of enemy for little in return, and
// about where their own last lives ended.
static bool picture_choose(int b, long now_tick, int my_node, const s_bot_temper &t, float positional, float ideal_dist,
    bool team_game, s_pic_choice *out)
{
    if (!places_ready() || b < 0 || b >= 16)
        return false;
    const int my_place = place_of_node(my_node);
    if (my_place < 0)
        return false;
    const int n = g_places.count;
    const float *pres = g_pic_presence[b];
    const float *thr = g_pic_threat[b];
    const float bold = t.bold, patient = t.patient;
    const float patient_up = patient > 0.0f ? patient : 0.0f;
    const float flank_up = t.flank > 0.0f ? t.flank : 0.0f;
    const float pref = clampf(ideal_dist * (1.0f + 0.35f * t.reach), 3.0f, 30.0f);
    const float good = g_nav.vantage_good > 1.0f ? g_nav.vantage_good : 1.0f;
    const int my_side = g_obj_players[b].side;
    // Its own ground, if it is the kind to have any. Thought about again after a minute or two, at once when two of
    // its lives have ended there lately or it has turned out it cannot get back to it; and a bot that is not patient
    // has none.
    int home = g_pic_home[b];
    if (home >= n || patient_up <= 0.2f)
        home = -1;
    if (home >= 0 && (now_tick - g_pic_home_tick[b] > (long)(1800.0f + 1800.0f * patient_up) ||
            g_pic_died_heat[b][home] >= 2.4f || now_tick < g_pic_noway_until[b][home]))
        home = -1;
    g_pic_home[b] = (short)home;

    int best = -1;
    float best_score = -1e30f, best_shoot = 0.0f, best_near = 0.0f;
    int best_play = _pat_none;
    // Still on its way to what it chose before: that, without thinking again.
    int commit = g_pic_commit[b];
    bool kept = false;
    if (commit >= 0 && commit < n && commit != my_place && now_tick < g_pic_commit_until[b] &&
        now_tick >= g_pic_noway_until[b][commit] && g_places.walk[my_place][commit] < 1e29f)
    {
        best = commit;
        best_score = 0.0f;
        kept = true;
    }
    static s_pat_focus focus;
    const bool openings = !bot_ab_off(b, _bot_ab_patterns);
    if (!kept && openings)
        pattern_focus(b, my_place, now_tick, team_game, &focus);
    for (int x = 0; x < n && !kept; x++) {
        const s_place &pl = g_places.p[x];
        float travel = g_places.walk[my_place][x];
        if (pl.count < 2 || travel > 1e29f || now_tick < g_pic_noway_until[b][x])
            continue;
        float shoot = 0.0f;
        for (int y = 0; y < n; y++) {
            if (y == x || pres[y] < 0.01f)
                continue;
            float sees = (float)g_places.sees[x][y] * (1.0f / 255.0f);
            float d = vec_dist(pl.centre, g_places.p[y].centre);
            if (sees > 0.0f) {
                float fit = (d < pref * 0.5f) ? 0.4f + 0.6f * d / (pref * 0.5f)
                    : (d <= pref * 1.4f) ? 1.0f : clampf(1.0f - (d - pref * 1.4f) / (pref * 1.5f), 0.15f, 1.0f);
                shoot += pres[y] * sees * fit;
            }
        }
        float near = pres[x];
        for (int k = 0; k < pl.link_count; k++)
            near += 0.5f * pres[pl.links[k]];
        float shoot_c = shoot > 1.5f ? 1.5f : shoot;
        float near_c = near > 1.5f ? 1.5f : near;
        float vantage = clampf(pl.vantage / good, 0.0f, 1.5f);

        float s = 0.0f;
        s += (1.6f + 1.2f * bold - 0.8f * patient + 0.7f * flank_up) * near_c * 1.6f;
        s += (1.2f + 1.0f * patient + 0.6f * t.reach - 0.4f * bold) * shoot_c * 2.0f;
        float exposed = thr[x] - 0.7f * shoot;
        if (exposed > 0.0f)
            s -= (0.8f - 0.6f * bold) * (exposed > 2.0f ? 2.0f : exposed);
        s += patient_up * ((1.0f - pl.open) * 1.2f + vantage * 0.8f - 0.2f * (float)(pl.link_count > 3 ? pl.link_count - 3 : 0));
        s += positional * vantage * 0.8f;
        // An opening the match has shown it. (Worth less where the enemy it reckons to meet there has already been
        // counted above: that is the same knowledge.)
        int play = _pat_none;
        float met = near_c + shoot_c;
        if (openings)
            s += pattern_opening(b, x, my_place, now_tick, team_game, t, focus, &play) *
                (1.0f - 0.5f * (met > 1.0f ? 1.0f : met));
        s -= travel * (0.045f + 0.025f * patient_up);
        s -= (2.6f - patient_up) * motion_recent_visit(b, x, now_tick);
        // Reward unexplored reachable loops on voluntary patrols. A dead end or a
        // one-way drop with no return must have some other reason to visit it.
        if (!g_motion_visit[b][x] && pl.link_count >= 2 && g_places.walk[x][my_place] < 1e29f &&
            travel < 45.0f) {
            float novelty = 1.5f + 0.6f * flank_up;
            if (team_game) {
                for (int mate = 0; mate < 16; ++mate) {
                    if (mate != b && g_obj_players[mate].present && g_obj_players[mate].bot &&
                        g_obj_players[mate].side == g_obj_players[b].side)
                        novelty -= 0.30f * motion_recent_visit(mate, x, now_tick);
                }
            }
            if (novelty > 0.0f)
                s += novelty;
        }
        s -= g_pic_died_heat[b][x] * (1.3f - 0.4f * bold);
        if (team_game) {
            if (fabsf(t.team) > 0.1f) {
                bool mate_near = false;
                for (int m = 0; m < 16 && !mate_near; m++) {
                    if (m == b || !g_obj_players[m].present || !g_obj_players[m].alive || g_obj_players[m].side != my_side)
                        continue;
                    int mp = g_pic_player_place[m];
                    if (mp == x)
                        mate_near = true;
                    for (int k = 0; k < pl.link_count && !mate_near; k++) {
                        if (pl.links[k] == mp)
                            mate_near = true;
                    }
                }
                if (mate_near)
                    s += t.team * 1.2f;
            }
            if (pl.centre_node >= 0)
                s -= 3.0f * bot_spot_claimed(pl.centre_node, b, now_tick, 6.0f);
        }
        // (Where it already is: the patient are inclined to stay, the rest to move on.)
        if (x == my_place) {
            // An empty lookout should not immediately renew its own hold.
            if (near < 0.1f && shoot < 0.1f && motion_recent_visit(b, x, now_tick) > 0.95f)
                continue;
            s += (patient > 0.0f) ? 0.9f * patient : -1.5f;
        }
        // (Its own ground: worth a walk back to.)
        if (x == home)
            s += 1.5f + 2.0f * patient_up;
        s += bot_rand_float() * 1.2f;
        if (s > best_score) {
            best_score = s;
            best = x;
            best_shoot = shoot;
            best_near = near;
            best_play = play;
        }
    }
    if (best < 0)
        return false;
    const s_place &pl = g_places.p[best];
    float hold_p = 0.10f + 0.60f * patient_up + 0.25f * positional + (best_shoot > 0.25f ? 0.15f : 0.0f) -
        0.35f * (bold > 0.0f ? bold : 0.0f);
    if (best_near > 0.6f)
        hold_p *= 0.5f;
    if (best_play == _pat_ambush || best_play == _pat_contain)
        hold_p += 0.15f;
    out->hold = (best == home) || (bot_rand_float() < clampf(hold_p, 0.03f, 0.92f));
    if (kept) {
        out->hold = g_pic_commit_hold[b];
    } else {
        // (Long enough to walk there half as slowly again as a straight run, and a few seconds over.)
        g_pic_commit[b] = (short)best;
        g_pic_commit_until[b] = now_tick + (long)clampf(g_places.walk[my_place][best] * 21.0f + 150.0f, 240.0f, 900.0f);
        g_pic_commit_tries[b] = 0;
        g_pic_commit_hold[b] = out->hold;
    }
    // Somewhere a patient bot has chosen to hold becomes its ground.
    if (out->hold && home < 0 && patient_up > 0.2f) {
        g_pic_home[b] = (short)best;
        g_pic_home_tick[b] = now_tick;
    }
    // Which waypoint of it: to hold, the best position in it that nobody on the side has; to pass through, its middle.
    // (Not one the bot has found it cannot get to.)
    const s_bot_brain *who = &g_brains[b];
    int node = pl.centre_node;
    if (node >= 0 && bot_node_unreachable(who, node, now_tick))
        node = -1;
    if (out->hold || node < 0) {
        float best_node_score = -1e30f;
        for (int k = 0; k < pl.count; k++) {
            int cand = g_places.order[pl.first + k];
            if (!place_node_usable(cand) || bot_node_unreachable(who, cand, now_tick))
                continue;
            float ns = g_nav.nodes[cand].vantage + bot_rand_float() * 0.4f -
                3.0f * bot_spot_claimed(cand, b, now_tick, 3.0f);
            if (ns > best_node_score) {
                best_node_score = ns;
                node = cand;
            }
        }
    } else if (node == my_node && pl.best_node >= 0) {
        node = pl.best_node;
    }
    if (node < 0 || node >= g_nav.count)
        return false;
    g_pic_last_pick[b] = best;
    g_pic_last_pick_tick[b] = now_tick;
    out->place = best;
    out->kept = kept;
    out->node = node;
    out->score = best_score;
    out->shoot = best_shoot;
    out->near = best_near;
    out->play = best_play;
    return true;
}
