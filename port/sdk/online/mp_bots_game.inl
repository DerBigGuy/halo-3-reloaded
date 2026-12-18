// ---- Game sense: what wins this game, read from the game type's own rules (included by mp_bots.cpp) ----
//
// Every game type says what scores: a kill, a second in the hill, a second holding the ball, a capture, a bomb that
// goes off, a territory held. The figures are in the game variant being played, so the bots read them from there (a
// custom King of the Hill that pays for kills is played differently from one that pays nothing for them) and weigh
// what they do by them. The one figure everything else asks for is how much of winning comes from killing: in
// Slayer all of it, in King of the Hill as it comes none (a kill only matters when it clears the hill or the way to
// it). From that, and from where the objective is, each enemy is worth so much to fight (game_enemy_relevance):
// whoever is on the objective, in the way to it or doing the bot harm is worth fighting; someone off to the side who
// is no danger is not worth leaving the objective for, however easy a kill he would be.

struct s_game_sense {
    long tick;
    int engine;
    bool objective;    // there is something to do besides kill: a hill, a flag, the bomb, the ball, territories, the VIP
    float kill_share;  // 0..1: how much of winning comes from killing
    float k, o;        // what killing and the objective pay a minute, as read from the game type
};
static s_game_sense g_game = { -1000, 0, false, 1.0f, 0.0f, 0.0f };

static void game_sense_tick(long now_tick)
{
    if (now_tick >= g_game.tick && now_tick - g_game.tick < 30)
        return;
    g_game.tick = now_tick;
    s_game_engine_globals *ge = game_engine_globals;
    int engine = ge ? (int)ge->game_engine_index : 0;
    g_game.engine = engine;
    const c_game_variant *gv = current_game_variant();
    const c_game_engine_base_variant *base = gv ? gv->get_active_variant() : 0;
    // Both sides of the sum in points a minute: a player in the thick of it makes about a kill and a half a minute;
    // what the objective pays a minute is the game type's own figure times a fair share of the time on it.
    const float kills_a_minute = 1.5f;
    float k = 0.0f, o = 0.0f;
    bool objective = true;
    switch (engine) {
    case _game_engine_king: {
        const c_game_engine_king_variant *v = 0;
        if (base && base->can_be_cast_to(_game_engine_king, (const void **)&v) && v) {
            k = kills_a_minute * (float)v->m_kill_points;
            o = 60.0f * 0.5f * (float)v->m_inside_hill_points;
        } else {
            o = 30.0f;
        }
        break;
    }
    case _game_engine_oddball: {
        const c_game_engine_oddball_variant *v = 0;
        if (base && base->can_be_cast_to(_game_engine_oddball, (const void **)&v) && v) {
            k = kills_a_minute * (float)v->get_kill_points() + 0.5f * (float)v->get_carrier_kill_points();
            o = 60.0f * 0.3f * (float)v->get_carrying_points();
        } else {
            o = 18.0f;
        }
        break;
    }
    case _game_engine_vip: {
        const c_game_engine_vip_variant *v = 0;
        if (base && base->can_be_cast_to(_game_engine_vip, (const void **)&v) && v) {
            k = kills_a_minute * (float)v->get_kill_points();
            o = 1.5f * (float)(v->get_takedown_points() + v->get_destination_arrival_points());
        } else {
            o = 3.0f;
        }
        break;
    }
    case _game_engine_ctf:
    case _game_engine_assault:
    case _game_engine_territories:
        o = 1.0f; // (kills score nothing: a capture, a detonation, a territory held is all that does)
        break;
    case _game_engine_juggernaut:
        // Points come from killing the juggernaut, or from killing as one: the hunt for the juggernaut is the
        // objective (obj_choose_juggernaut), other kills are worth what the variant says.
        o = 1.0f;
        {
            const c_game_engine_juggernaut_variant *v = 0;
            if (base && base->can_be_cast_to(_game_engine_juggernaut, (const void **)&v) && v)
                k = (v->get_kill_points() > 0) ? 2.0f : 0.0f;
        }
        break;
    default:
        objective = false; // Slayer, Infection: killing is the game
        break;
    }
    g_game.objective = objective;
    g_game.k = k;
    g_game.o = o;
    if (!objective) {
        g_game.kill_share = 1.0f;
    } else {
        if (k < 0.0f)
            k = 0.0f;
        if (o <= 0.0f && k <= 0.0f)
            o = 1.0f;
        // (Never quite nothing: a dead enemy is one who cannot contest the objective for a while.)
        g_game.kill_share = clampf(k / (k + (o > 0.0f ? o : 0.0f)), 0.2f, 1.0f);
    }
}

// The objective counts for more than kills in this game.
static bool game_objective_first(void)
{
    return g_game.objective && g_game.kill_share < 0.5f;
}

static float game_maxf(float a, float b)
{
    return a > b ? a : b;
}

// ---- The state of the game: what every bot knows about it ----
//
// What a player keeps in his head without thinking about it, worked out once for everyone a few times a second:
// the score and how near each side is to winning, the time left, who holds the hill, where each flag, bomb and ball
// is, whether it is at home, lying about or carried and by whom, which way the carrier is going, and what it is
// resting on (the ground, or the deck of a vehicle). Decisions read it from here; the playtest log writes it out
// (game_world_log), so what the bots knew at any moment can be looked at afterwards.

#define WORLD_SIDES 18
#define WORLD_ITEMS 8
struct s_world_item {
    long weapon;          // the flag, bomb or ball
    int id;               // its number: the team it belongs to (8: nobody's)
    int state;            // 0 at home or where it started, 1 lying where it was dropped, 2 carried
    real_point3d pos;
    real_vector3d vel;    // (carried: the carrier's)
    int carrier;          // absolute player index, -1
    int carrier_side;
    bool armed;           // a bomb set in a goal
    long on_object;       // what it rests on when it is not the level: a vehicle's deck (NONE)
};

struct s_world {
    long tick;
    bool in_round;
    long round_start_tick;
    long time_left;       // ticks; -1 no time limit
    long score_to_win;    // 0: none
    long side_score[WORLD_SIDES];
    float urgency[WORLD_SIDES]; // 0..1: how badly that side needs the objective now (behind, the other near winning, time short)
    // King of the Hill
    bool hill;
    real_point3d hill_pos;
    float hill_radius;
    int hill_count[WORLD_SIDES];
    int hill_holder;      // the side alone in the hill, -1 nobody, -2 contested
    int hill_held;        // that side, for at least two seconds (-1 otherwise): what roles are worked out from
    long hill_holder_since;
    s_world_item items[WORLD_ITEMS];
    int item_count;
};
static s_world g_world;

// Sides are teams in a team game (0..15), 100/101 in Infection or Juggernaut, 200 + player in a free-for-all.
static int world_side_slot(int side)
{
    if (side >= 0 && side < 16)
        return side;
    if (side == 100 || side == 101)
        return 16 + (side - 100);
    if (side >= 200 && side < 216)
        return side - 200; // (a free-for-all has no teams: player n stands in team n's place)
    return -1;
}

static float world_urgency(int side)
{
    int s = world_side_slot(side);
    return (s >= 0) ? g_world.urgency[s] : 0.0f;
}

static long world_time_left_ticks(void)
{
    return g_world.time_left;
}

static int world_hill_allies_inside(int side, bool *out_ours_only)
{
    int s = world_side_slot(side);
    if (out_ours_only)
        *out_ours_only = (s >= 0 && g_world.hill_holder == s);
    return (s >= 0) ? g_world.hill_count[s] : 0;
}

// King of the Hill: what share of a team holds exterior chokes/sightlines round the hill rather than piling in.
// Keeps 1-2 scorers inside the hill and spreads excess teammates onto exterior chokes so a single grenade can't wipe the squad.
static float world_king_guard_share(int side)
{
    int s = world_side_slot(side);
    if (!g_world.hill || s < 0)
        return 0.45f;
    if (g_world.hill_held == s)
        return g_world.hill_count[s] >= 2 ? 0.65f : 0.45f; // ours: 1-2 inside score, rest lock down exterior chokes
    if (g_world.hill_held >= 0 || g_world.hill_holder == -2)
        return g_world.hill_count[s] >= 2 ? 0.35f : 0.25f; // theirs/contested: push in, 1 watcher suppresses from outside
    return g_world.hill_count[s] >= 2 ? 0.55f : 0.35f;     // neutral: 1-2 claim it, rest watch approaches
}

static void world_unit_motion(long unit_index, real_point3d *pos, real_vector3d *vel)
{
    vel->i = vel->j = vel->k = 0.0f;
    const object_datum *o = (const object_datum *)object_try_and_get_unsafe_and_verify_type(unit_index, _object_mask_unit);
    if (!o)
        return;
    object_get_origin(unit_index, pos);
    *vel = o->linear_velocity;
    if (o->parent_object_index != NONE) {
        long root = object_get_ultimate_parent(unit_index);
        const object_datum *ro = (root != NONE && root != unit_index)
            ? (const object_datum *)object_try_and_get_unsafe_and_verify_type(root, 0xFFFFFFFFul) : 0;
        if (ro)
            *vel = ro->linear_velocity;
    }
}

static void game_world_tick(long now_tick)
{
    if (now_tick >= g_world.tick && now_tick - g_world.tick < 15)
        return;
    s_game_engine_globals *ge = game_engine_globals;
    bool in_round = (ge != 0 && game_engine_in_round());
    bool round_began = (in_round && (!g_world.in_round || now_tick < g_world.tick));
    if (round_began)
        g_world.round_start_tick = now_tick;
    g_world.in_round = in_round;
    g_world.tick = now_tick;
    if (!ge)
        return;
    // The score, and the time.
    const c_game_variant *gv = current_game_variant();
    const c_game_engine_base_variant *base = gv ? gv->get_active_variant() : 0;
    long limit_minutes = base ? (long)base->get_miscellaneous_options()->get_round_time_limit_minutes() : 0;
    g_world.time_left = (limit_minutes > 0) ? limit_minutes * 1800 - (now_tick - g_world.round_start_tick) : -1;
    if (g_world.time_left < -1)
        g_world.time_left = 0;
    g_world.score_to_win = game_engine_get_score_to_win_round();
    if (round_began && bot_tele_on()) {
        // What the game type says wins, as the bots read it (once a round).
        char line[256];
        csnzprintf(line, sizeof(line), "botsim V t=%ld engine=%d objective=%d ks=%d k=%ld o=%ld stw=%ld minutes=%ld teams=%d\n",
            now_tick, g_game.engine, g_game.objective ? 1 : 0, (int)(g_game.kill_share * 100.0f), (long)(g_game.k * 100.0f),
            (long)(g_game.o * 100.0f), g_world.score_to_win, limit_minutes, game_engine_has_teams() ? 1 : 0);
        bot_tele_out(line);
    }
    memset(g_world.side_score, 0, sizeof(g_world.side_score));
    bool sides_present[WORLD_SIDES];
    memset(sides_present, 0, sizeof(sides_present));
    c_game_statborg *stats = game_engine_get_statborg();
    for (int p = 0; p < 16; p++) {
        const s_obj_player &o = g_obj_players[p];
        int s = o.present ? world_side_slot(o.side) : -1;
        if (s < 0)
            continue;
        sides_present[s] = true;
        if (game_engine_has_teams() && o.team >= 0 && o.team < 8 && stats) {
            const s_statborg_team &t = stats->teams[o.team];
            g_world.side_score[s] = t.round_locked ? (long)t.total : (long)t.total + (long)t.pending;
        } else if (!game_engine_has_teams()) {
            g_world.side_score[s] = game_engine_get_player_score(o.handle, true);
        }
    }
    for (int s = 0; s < WORLD_SIDES; s++) {
        float u = 0.0f;
        if (sides_present[s]) {
            long best_other = 0;
            for (int t = 0; t < WORLD_SIDES; t++)
                if (t != s && sides_present[t] && g_world.side_score[t] > best_other)
                    best_other = g_world.side_score[t];
            long behind = best_other - g_world.side_score[s];
            if (g_world.score_to_win > 0) {
                float stw = (float)g_world.score_to_win;
                if (behind > 0)
                    u += clampf(1.5f * (float)behind / stw, 0.0f, 0.6f);
                float other_near = (float)best_other / stw; // how near the leader of the rest is to winning
                if (other_near > 0.7f)
                    u += (other_near - 0.7f) * 2.0f;
            }
            if (g_world.time_left >= 0 && g_world.time_left < 1800 && behind >= 0)
                u += 0.4f; // the last minute, and not ahead
        }
        g_world.urgency[s] = clampf(u, 0.0f, 1.0f);
    }
    // The hill.
    g_world.hill = false;
    memset(g_world.hill_count, 0, sizeof(g_world.hill_count));
    int holder = -1;
    if (ge->game_engine_index == _game_engine_king) {
        const c_area *hill = obj_selected_area(ge->king().areas);
        if (hill) {
            g_world.hill = true;
            hill->get_center(&g_world.hill_pos);
            g_world.hill_radius = hill->get_radius();
            for (int p = 0; p < 16; p++) {
                const s_obj_player &o = g_obj_players[p];
                int s = world_side_slot(o.side);
                if (!o.present || !o.alive || s < 0 || !obj_in_area(hill, o.pos))
                    continue;
                if (g_world.hill_count[s]++ == 0)
                    holder = (holder == -1) ? s : -2;
            }
        }
    }
    if (holder != g_world.hill_holder) {
        g_world.hill_holder = holder;
        g_world.hill_holder_since = now_tick;
    }
    g_world.hill_held = (holder >= 0 && now_tick - g_world.hill_holder_since >= 60) ? holder : -1;
    // Flags, bombs, balls.
    g_world.item_count = 0;
    long count = ge->multiplayer_weapon_count;
    if (count > WORLD_ITEMS)
        count = WORLD_ITEMS;
    bool has_items = (ge->game_engine_index == _game_engine_ctf || ge->game_engine_index == _game_engine_assault ||
        ge->game_engine_index == _game_engine_oddball);
    for (long i = 0; has_items && i < count; i++) {
        const s_multiplayer_weapon_tracker &tr = ge->multiplayer_weapons[i];
        if (tr.weapon_index == NONE)
            continue;
        s_world_item &it = g_world.items[g_world.item_count];
        memset(&it, 0, sizeof(it));
        it.weapon = tr.weapon_index;
        it.id = (int)tr.id;
        it.carrier = -1;
        it.carrier_side = -1;
        it.on_object = NONE;
        if (!obj_tracker_pos(tr, &it.pos))
            continue;
        if (tr.carrier_player_index != NONE) {
            it.state = 2;
            it.carrier = (int)(tr.carrier_player_index & 0xFFFF);
            if (it.carrier >= 0 && it.carrier < 16)
                it.carrier_side = g_obj_players[it.carrier].side;
            if (tr.carrier_unit_index != NONE)
                world_unit_motion(tr.carrier_unit_index, &it.pos, &it.vel);
        } else {
            // At home (a flag on its stand, a bomb or ball where it started) or dropped: the game's own flags say
            // which for a flag; anything else counts as dropped once it has been carried.
            bool away = (ge->game_engine_index == _game_engine_ctf && it.id >= 0 && it.id < 9 && (ge->flag_state[it.id] & 1) != 0);
            it.state = away ? 1 : 0;
            // What it rests on.
            real_point3d from = { it.pos.x, it.pos.y, it.pos.z + 0.3f };
            real_vector3d down = { 0.0f, 0.0f, -1.5f };
            collision_result hit;
            memset(&hit, 0, sizeof(hit));
            if (collision_test_vector(k_bot_world_solid_flags, false, &from, &down, tr.weapon_index, NONE, NONE, &hit) &&
                hit.type == _collision_result_object && hit.object_index != NONE)
            {
                it.on_object = object_get_ultimate_parent(hit.object_index);
                if (it.on_object == NONE)
                    it.on_object = hit.object_index;
            }
        }
        if (ge->game_engine_index == _game_engine_assault && it.id >= 0 && it.id <= 8)
            it.armed = (ge->bomb_weapon_flags[it.id] & 4) != 0;
        g_world.item_count++;
    }
}

// The game state into the playtest log, once a second: "botsim GS" (the score, the time, the hill), "botsim IT" (each
// flag, bomb, ball), "botsim H" (each person playing: where, how, with what).
static void game_world_log(long now_tick)
{
    if (!bot_tele_on() || (now_tick % 30) != 0)
        return;
    char line[512];
    csnzprintf(line, sizeof(line), "botsim GS t=%ld engine=%d ks=%d stw=%ld tl=%ld hill=%d hx=%ld hy=%ld hz=%ld hr=%ld holder=%d held=%d sc=",
        now_tick, g_game.engine, (int)(g_game.kill_share * 100.0f), g_world.score_to_win,
        g_world.time_left >= 0 ? g_world.time_left / 30 : -1L, g_world.hill ? 1 : 0, (long)(g_world.hill_pos.x * 100.0f),
        (long)(g_world.hill_pos.y * 100.0f), (long)(g_world.hill_pos.z * 100.0f), (long)(g_world.hill_radius * 100.0f),
        g_world.hill_holder, g_world.hill_held);
    int n = (int)strlen(line);
    for (int s = 0; s < WORLD_SIDES && n < (int)sizeof(line) - 40; s++) {
        bool present = false;
        for (int p = 0; p < 16 && !present; p++)
            present = g_obj_players[p].present && world_side_slot(g_obj_players[p].side) == s;
        if (!present)
            continue;
        csnzprintf(line + n, sizeof(line) - n, "%d:%ld:%d:%d,", s, g_world.side_score[s],
            (int)(g_world.urgency[s] * 100.0f), g_world.hill_count[s]);
        n = (int)strlen(line);
    }
    if (n < (int)sizeof(line) - 2) {
        line[n++] = '\n';
        line[n] = 0;
    }
    bot_tele_out(line);
    for (int i = 0; i < g_world.item_count; i++) {
        const s_world_item &it = g_world.items[i];
        csnzprintf(line, sizeof(line), "botsim IT t=%ld id=%d st=%d x=%ld y=%ld z=%ld vx=%ld vy=%ld c=%d cs=%d armed=%d on=%ld\n",
            now_tick, it.id, it.state, (long)(it.pos.x * 100.0f), (long)(it.pos.y * 100.0f), (long)(it.pos.z * 100.0f),
            (long)(it.vel.i * 100.0f), (long)(it.vel.j * 100.0f), it.carrier, it.carrier_side, it.armed ? 1 : 0,
            it.on_object != NONE ? (long)(it.on_object & 0xFFFF) : -1L);
        bot_tele_out(line);
    }
    // The people.
    for (int p = 0; p < 16; p++) {
        const s_obj_player &o = g_obj_players[p];
        if (!o.present || o.bot)
            continue;
        const unit_datum *u = (o.alive && o.unit != NONE)
            ? (const unit_datum *)object_try_and_get_unsafe_and_verify_type(o.unit, _object_mask_unit) : 0;
        long vehicle = (u && u->object.parent_object_index != NONE) ? object_get_ultimate_parent(o.unit) : NONE;
        csnzprintf(line, sizeof(line), "botsim H t=%ld p=%d team=%d side=%d alive=%d x=%ld y=%ld z=%ld sh=%ld veh=%ld\n",
            now_tick, p, o.team, o.side, u ? 1 : 0, (long)(o.pos.x * 100.0f), (long)(o.pos.y * 100.0f),
            (long)(o.pos.z * 100.0f), u ? (long)(u->object.shield_vitality * 100.0f) : -1L,
            vehicle != NONE ? (long)(vehicle & 0xFFFF) : -1L);
        bot_tele_out(line);
    }
}

// How far out from a task's place counts as on it.
static float game_task_reach(const s_bot_task &t)
{
    float r = t.radius;
    if (t.area) {
        float ar = t.area->get_radius();
        if (ar > r)
            r = ar;
    }
    return clampf(r, 2.0f, 14.0f);
}

// How far a bot with a place to stay around (guarding, escorting) may go from it, for a fight or a plan. A guard
// meets an enemy coming at what it guards rather than waiting on the spot for him to arrive: anything within a
// good distance of the place is coming at it.
static bool game_post_allows(const s_bot_task &t, const real_point3d &where)
{
    float d = vec_dist_2d(where, t.pos);
    if (t.directed && t.kind == _bot_task_guard)
        return d < t.radius + 4.0f && fabsf(where.z - t.pos.z) < 3.0f;
    if (d < t.radius + 5.0f)
        return true;
    return t.kind == _bot_task_guard && d < t.radius + 17.0f;
}

// How much fighting this enemy now does for winning, to this bot: 0..1. 1 is "this is the game" (Slayer, the flag
// carrier, the one the bot is hunting, someone on the objective); kill_share is an enemy who is merely there.
static float game_enemy_relevance(const s_bot_brain &brain, const real_point3d &my_pos, int enemy_abs,
    const real_point3d &epos, float dist, bool hurting_me, float threat_value)
{
    if (!g_game.objective || g_game.kill_share >= 0.9f)
        return 1.0f;
    const s_bot_task &t = brain.task;
    if (threat_value >= 1.5f)
        return 1.0f; // carrying the flag, the bomb, the ball; the VIP; the juggernaut
    if ((t.kind == _bot_task_hunt) && enemy_abs == t.player_abs)
        return 1.0f;
    float r = g_game.kill_share;
    // Doing the bot harm, or in its face: a player deals with that whatever the game.
    if (hurting_me)
        r = game_maxf(r, dist < 15.0f ? 0.9f : 0.6f);
    if (dist < 6.0f)
        r = game_maxf(r, 0.85f);
    if (t.kind != _bot_task_none) {
        float reach = game_task_reach(t) + 6.0f;
        float de = vec_dist(epos, t.pos);
        if (de < reach)
            r = game_maxf(r, 0.95f); // on the objective or right by it
        else if (de < reach + 10.0f)
            r = game_maxf(r, 0.6f);
        // In the way: near the line from the bot to the objective, and between the two.
        float ax = t.pos.x - my_pos.x, ay = t.pos.y - my_pos.y;
        float len2 = ax * ax + ay * ay;
        if (len2 > 4.0f) {
            float u = ((epos.x - my_pos.x) * ax + (epos.y - my_pos.y) * ay) / len2;
            if (u > -0.1f && u < 1.1f) {
                float px = my_pos.x + ax * u - epos.x, py = my_pos.y + ay * u - epos.y;
                float off = sqrtf(px * px + py * py);
                if (off < 6.0f)
                    r = game_maxf(r, 0.8f);
            }
        }
    }
    return r;
}

// ---- Focus: the objective, or the fight in front of the bot ----
//
// One decision, made in one place, that everything else the bot does goes by: is it putting the objective first
// for now, or the fight? It is weighed from the game type's own rules (kill_share: what a kill pays toward winning,
// against what the objective pays) and from where things stand:
//  - the objective's side: how much the game pays for it, more when the task is urgent (the choosers give weight 2:
//    a flag lying close, the hill to hold, a carrier to stop) and more again while the bot is on it, scoring;
//  - the fight's side: what killing this enemy pays (kill_share, times what he means for winning: relevance), and
//    whether the bot can ignore him at all: someone at arm's length, or beating the bot at close range, a player has
//    to deal with whatever the game.
// With the objective first, the bot goes to it, or stays in it, and shoots whoever it sees on the way; it does not
// stop to duel, climb to a perch, chase someone round a corner, board a tank to get at it or hide until its shield
// is back (only when nearly dead). With the fight first it fights, as in Slayer. Once made, the decision stands for
// a second and a half unless something forces a rethink (an enemy at arm's length, a new hit, the enemy gone, the
// bot picking up the flag), so it does not flip back and forth from one tick to the next.
enum { _focus_free = 0, _focus_objective = 1, _focus_fight = 2 };

struct s_focus_input {
    long now;
    bool inside;          // standing in the task's area
    bool going;           // on the way to the task
    bool carried;         // carrying the flag, the bomb, the ball
    bool enemy;           // someone in view to shoot at
    bool enemy_is_quarry; // ... the one the task is hunting
    bool pass_contact;    // an incidental rival outside the approach to the ball
    float pursuit;        // 0..1: how long the ball holder it is after has been sitting in one place
    float enemy_dist;
    float relevance, danger;
    bool hurt_by_him;     // he has hit the bot in the last couple of seconds
    long last_damage_tick;
};

static int game_decide_focus(s_bot_brain &brain, long player_abs, const s_bot_task &t, const s_focus_input &in)
{
    int want = _focus_free, why = 0;
    if (!g_game.objective || t.kind == _bot_task_none) {
        want = _focus_free; // (Slayer, or nothing to do for the game type: the fight decides, as it always did)
    } else if (t.kind == _bot_task_guard || t.kind == _bot_task_escort) {
        want = _focus_free; // (its post sets how far it goes for a fight: game_post_allows)
        why = 1;
    } else if (in.carried) {
        want = _focus_objective;
        why = 2;
    } else if (!in.enemy) {
        want = _focus_objective;
        why = 3;
    } else if (in.enemy_is_quarry) {
        want = _focus_fight; // the fight is the objective
        why = 4;
    } else if (in.pass_contact) {
        want = _focus_objective;
        why = 7;
    } else {
        float objective = 1.0f - g_game.kill_share;
        if (t.weight >= 2)
            objective += 0.2f;
        if (in.inside)
            objective += 0.3f;
        // Behind, the other side close to winning, the clock running out: the objective is worth more than ever.
        objective += 0.35f * world_urgency(g_obj_players[player_abs & 15].side);
        // (And each bot's own leaning: some play the game, some play for kills. mp_bots_character.inl.)
        {
            s_bot_temper tp;
            bot_char_temper((int)player_abs, &tp);
            objective += 0.20f * tp.objective;
        }
        // Someone left to sit with the ball is winning the game. (Not a reason to ignore anybody close by.)
        if (in.enemy_dist > 7.0f)
            objective += 0.30f * in.pursuit;
        float fight = g_game.kill_share * in.relevance;
        if (in.enemy_dist < 4.0f)
            fight += 0.6f;
        else if (in.enemy_dist < (in.danger >= 1.5f ? 8.0f : 5.0f))
            fight += 0.4f;
        if (in.hurt_by_him && in.enemy_dist < 12.0f)
            fight += 0.35f;
        // On the objective or right by it: going to the objective is going at him, shooting.
        if (in.relevance >= 0.95f && !in.inside)
            fight -= 0.2f;
        want = (fight > objective) ? _focus_fight : _focus_objective;
        why = (want == _focus_fight) ? 6 : 5;
    }
    if (want == brain.focus)
        return brain.focus;
    // A rethink before the decision is due only when something has changed that cannot wait.
    bool new_hit = (in.last_damage_tick > brain.focus_hurt_tick && in.now - in.last_damage_tick <= 2);
    bool forced = in.carried || in.pass_contact || in.enemy_is_quarry || !in.enemy || (in.enemy && in.enemy_dist < 3.5f) || new_hit || brain.focus == _focus_free ||
        want == _focus_free;
    if (in.now < brain.focus_until_tick && !forced)
        return brain.focus;
    if (new_hit)
        brain.focus_hurt_tick = in.last_damage_tick;
    brain.focus = want;
    brain.focus_why = why;
    brain.focus_until_tick = in.now + 45;
    tele_event(in.now, player_abs, "focus", want, why);
    return brain.focus;
}
