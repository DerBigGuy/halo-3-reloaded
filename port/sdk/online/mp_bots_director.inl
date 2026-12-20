// Host-side movement advice. No simulation writes or extra network state.
#include "mp_bots_director_policy.inl"
#include "mp_bots_team_policy.inl"
#include "mp_bots_team_task.inl"

struct s_team_live {
    s_team_plan plan;
    const c_area *defuse;
    real_point3d escape;
    float touch_radius;
    long quarry_unit;
};

struct s_director_advice {
    s_director_order order;
    int subject, room;
    long evidence, since, progress;
    float remaining;
    real_point3d anchor;
    bool shared;
};

struct s_director_state {
    long tick, round, engine;
    int sides[16];
    s_director_team team[16];
    s_team_live strategy[16];
    s_team_player players[16];
    long lost[16];
    long won[16][16]; // observed enemy deaths, indexed by observing side and opponent
    bool live[16];
    s_director_order order[16];
    s_director_view view[16];
    float heat[16][PLACE_MAX];
    long places_tick;
    s_director_trace personal[16][16], radio[16][16];
    s_director_report marker[16], loose[WORLD_ITEMS];
    bool marked[16];
    int ball_count, holders[WORLD_ITEMS];
    long loose_object[WORLD_ITEMS], units[16], checked[16][PLACE_MAX], life[16];
    s_director_advice advice[16];
    long followed[16];
    int rejected[16];
    long retry[16];
};
static s_director_state g_director;
static bool g_director_reset = true;

static void director_invalidate()
{
    g_director_reset = true;
}

static void director_observe(int self, int other, const real_point3d &pos, long tick, int source)
{
    director_remember(g_director.personal[self][other], {pos, tick, source});
}

// Only perception, callouts and a currently public waypoint can authorize
// pursuit. A search destination never counts as a contact.
static s_director_report director_contact(int self, int other, long now, bool shared_only)
{
    int side = g_obj_players[self].side;
    int slot = plan_side_slot(side);
    s_director_report own = {}, shared = {};
    if (!shared_only)
        own = g_director.personal[self][other].last;
    if (slot >= 0) {
        const auto &s = g_plan_seen[slot][other];
        if (s.tick >= g_director.round && s.tick >= g_director.life[other])
            shared = { s.pos, s.tick, _pic_told };
    }
    auto report = director_report(now, own, shared, slot >= 0);
    const auto &marker = g_director.marker[other];
    if (g_director.marked[other] && director_fresh(now, marker.tick, 24) && marker.tick > report.tick)
        return marker;
    return report;
}

static bool director_reported_player(int self, int other, long now, real_point3d *out)
{
    if (self < 0 || self >= 16 || other < 0 || other >= 16)
        return false;
    const auto report = director_contact(self, other, now, false);
    if (!report.tick)
        return false;
    *out = report.pos;
    return true;
}

// The assignment policy cannot enumerate the roster. Copy friendly observations
// first, then expose the side's shared contacts in a separate, dated channel.
static void director_view_for(int self, long now, const s_director_member *members, s_director_view &view)
{
    director_friends(view, self, plan_side_slot(g_director.sides[self]) >= 0, g_director.sides, members);
    for (int p = 0; p < 16; ++p)
        if (!view.allies[p].live && p != self)
            view.reports[p] = director_contact(self, p, now, false);
}

// A moving support map for all modes. Count teammates near the same patch
// and where they will be shortly. Personal radar dots never enter a team map.
static void director_map(int self, long now, const int *projected)
{
    float *heat = g_director.heat[self];
    const auto &view = g_director.view[self];
    for (int i = 0; i < g_places.count; ++i)
        heat[i] *= 0.80f;
    for (int p = 0; p < 16; ++p) {
        if (p == self)
            continue;
        const auto &m = view.allies[p];
        const auto &r = view.reports[p];
        if (m.live) {
            int place = g_pic_player_place[p];
            if (place >= 0 && place < g_places.count)
                heat[place] += m.delayed ? 0.12f : 0.035f;
            if (projected[p] >= 0 && projected[p] != place)
                heat[projected[p]] += 0.045f;
        } else if (r.tick) {
            int place = picture_place_of_pos(r.pos);
            if (place >= 0)
                heat[place] += (r.source >= 3 ? 0.06f : 0.14f) * (1.0f - (now - r.tick) / 90.0f);
        }
    }
}

// Only coordinate friendly deliveries and loose objectives assigned to
// this team. Enemy possession never contributes a position to a team order.
static bool director_item(int team, const s_director_view &view, s_director_item &item, bool plan_sites = false)
{
    auto *ge = game_engine_globals;
    if (!ge || (ge->game_engine_index != _game_engine_assault && ge->game_engine_index != _game_engine_ctf))
        return false;
    bool bomb = ge->game_engine_index == _game_engine_assault;
    int des = (int)game_engine_team_index_to_team_designator((e_game_team)team);
    if (des < 0 || des >= 8)
        return false;
    bool found = false;
    for (long i = 0; i < ge->multiplayer_weapon_count && i < 8; ++i) {
        const auto &tr = ge->multiplayer_weapons[i];
        if (tr.weapon_index == NONE || tr.id < 0 || tr.id > 8)
            continue;
        if (bomb && (ge->bomb_weapon_flags[tr.id] & 4)) {
            if (plan_sites) continue;
            return false;
        }
        if (bomb ? (tr.id != team && tr.id != 8) : tr.id == team)
            continue;
        int c = tr.carrier_player_index == NONE ? -1 : (int)(tr.carrier_player_index & 0xffff);
        if (c >= 0 && (c >= 16 || !view.allies[c].live ||
            g_obj_players[c].handle != tr.carrier_player_index))
            continue;
        if (found && c < 0)
            continue;
        real_point3d pos;
        if (c >= 0)
            pos = view.allies[c].pos;
        else if (tr.carrier_unit_index != NONE || !obj_tracker_pos(tr, &pos))
            continue;
        item = { (int)tr.id, c, tr.weapon_index, pos, pos };
        found = true;
    }
    if (!found)
        return false;
    float nearest = 1e30f;
    for (int d = 0; d < 8; ++d) {
        if (bomb ? d == des : d != des)
            continue;
        float distance;
        real_point3d site;
        if (obj_nearest_area(ge->assault_goal_areas[d], item.pos, &site, &distance) && distance < nearest) {
            nearest = distance;
            item.goal = site;
        }
    }
    return nearest < 1e30f;
}

static bool director_team_task(int p, s_bot_task &t)
{
    const int s = g_obj_players[p].side;
    if (s < 0 || s >= 16 || g_director.sides[p] != s || bot_order_holds(p)) return false;
    const auto &live = g_director.strategy[s];
    const auto &job = live.plan.jobs[p];
    if (!live.plan.active || !job.order.role || job.unit != g_obj_players[p].unit) return false;
    if (!team_bind(job, live.defuse, live.escape, live.quarry_unit, t)) return false;
    if (job.order.role == _dir_return) t.radius = live.touch_radius;
    if (t.kind == _bot_task_take && g_game.engine == _game_engine_ctf &&
        g_director.tick < g_brains[p].juggle_regrab_until && vec_dist_sq(g_obj_players[p].pos, t.pos) < 100.0f)
        t.weight = 3;
    return true;
}

static void director_task(int p, s_bot_task &t)
{
    const auto &o = g_director.order[p];
    if (o.role == _dir_free || o.role == _dir_carry)
        return;
    int side = g_director.sides[p];
    if (side < 0 || side >= 16)
        return;
    if (g_director.strategy[side].plan.active)
        return;
    const auto &side_state = g_director.team[side];
    if (o.role == _dir_recover) {
        // A previously assigned defender can be the only suitable collector.
        // Preserve urgent returns, hunts and protected self-regrabs.
        if ((t.kind == _bot_task_guard || t.kind == _bot_task_none) && game_engine_globals) {
            auto *ge = game_engine_globals;
            for (long i = 0; i < ge->multiplayer_weapon_count && i < 8; ++i) {
                const auto &tr = ge->multiplayer_weapons[i];
                if (tr.id + 1 != side_state.item_key || tr.weapon_index == NONE || tr.carrier_player_index != NONE)
                    continue;
                obj_task(&t, _bot_task_take, 2, o.target);
                t.object_index = tr.weapon_index;
                break;
            }
        }
        return;
    }
    if (t.kind != _bot_task_escort && t.kind != _bot_task_take)
        return;
    if (t.kind == _bot_task_take) {
        const auto *tr = bot_objective_tracker(t.object_index);
        if (!tr || tr->id + 1 != side_state.item_key)
            return;
    }
    obj_task(&t, _bot_task_escort, o.role == _dir_screen || o.role == _dir_support ? 2 : 1, o.target);
    t.directed = true;
    t.has_dest = true;
    t.key = 100 + o.slot;
    t.radius = o.role == _dir_support ? 3.0f : 4.0f;
}

static real_point3d director_post(const s_director_order &o, const real_point3d &anchor)
{
    // Project intentions onto floor the bot already knows. A point in empty
    // space alongside a bridge is not itself a new navigation connection.
    int n = nav_find_nearest(o.target, true);
    if (n >= 0 && g_nav.nodes[n].neighbor_count && vec_dist_sq(o.target, g_nav.nodes[n].pos) < 25.0f)
        return g_nav.nodes[n].pos;
    real_point3d half = { (o.target.x + anchor.x)*0.5f, (o.target.y + anchor.y)*0.5f,
        (o.target.z + anchor.z)*0.5f };
    n = nav_find_nearest(half, true);
    if (n >= 0 && g_nav.nodes[n].neighbor_count && vec_dist_sq(half, g_nav.nodes[n].pos) < 25.0f)
        return g_nav.nodes[n].pos;
    return o.target;
}

#include "mp_bots_coach.inl"
#include "mp_bots_team.inl"

static void bot_telemetry_movement(long now, const s_director_member *members);

// Ground truth is a one-way, opt-in local diagnostic. It is never the report
// buffer, an input to the assignment policy, or part of uploaded telemetry.
static void director_log(long now, const s_director_member *members)
{
    if (now % 30 || !bot_tele_on())
        return;
    char line[230];
    csnzprintf(line, sizeof(line), "botsim DF %ld %ld %ld\n", now, g_director.round, g_director.engine);
    bot_tele_out(line);
    bool logged[18] = {};
    for (int p = 0; p < 16; ++p) {
        const auto &m = members[p];
        if (!m.live)
            continue;
        const auto &advice = g_director.advice[p];
        const auto &o = advice.order.role ? advice.order : g_director.order[p];
        int side = g_director.sides[p];
        const auto &b = g_brains[p];
        const auto &target = o.role ? o.target : m.pos;
        const auto *plan = side >= 0 && side < 16 && g_director.strategy[side].plan.active ?
            &g_director.strategy[side].plan : nullptr;
        const bool applied = m.bot && b.alive && b.last_unit_index == m.unit &&
            (advice.order.role ? director_fresh(now, g_director.followed[p], 6) :
                (plan && o.role == _dir_carry) ? b.task_carrying :
                b.task.directed && (!plan || (o.role && b.task.key == team_task_key(o))));
        csnzprintf(line, sizeof(line), "botsim DP %d %d %d %ld %ld %ld %d %ld %ld %ld %d %d\n",
            p, side, (int)m.bot, (long)(100*m.pos.x), (long)(100*m.pos.y), (long)(100*m.pos.z),
            o.role, (long)(100*target.x), (long)(100*target.y), (long)(100*target.z), (int)applied,
            m.bot && b.last_unit_index == m.unit ? b.task.kind : 0);
        bot_tele_out(line);
        if (advice.order.role) {
            csnzprintf(line, sizeof(line), "botsim DA %d %d %d %ld %d %ld\n", p, advice.subject,
                advice.room, advice.evidence ? now - advice.evidence : -1L, (int)advice.shared, now - advice.since);
            bot_tele_out(line);
        }
        int slot = plan_side_slot(side);
        bool first = slot >= 0 && !logged[slot];
        if (first && plan) {
            csnzprintf(line, sizeof(line), "botsim DT %d %d %d %d %d %d %d %ld %ld %d %d %d %d\n",
                side, plan->phase, plan->available, plan->humans, plan->runners, plan->defenders, plan->helpers,
                plan->deadline, plan->work, (int)plan->covered, (int)plan->collecting, (int)plan->push,
                (int)(plan->group_until > now));
            bot_tele_out(line);
            const auto &search = plan->search;
            if (search.active) {
                csnzprintf(line, sizeof(line), "botsim DQ %d %ld %d %d %ld %ld %ld %ld\n",
                    side, now-search.started, search.sector, search.rotations, now-search.progress,
                    (long)(search.goal.x*100.0f), (long)(search.goal.y*100.0f), (long)(search.goal.z*100.0f));
                bot_tele_out(line);
            }
        }
        if (plan && o.role) {
            const auto &j = plan->jobs[p];
            const auto &choice = g_bot_intent[p];
            csnzprintf(line, sizeof(line), "botsim DJ %d %d %d %ld %ld %ld %ld %d %d\n",
                p, o.slot, j.subject, now-j.since, (long)j.eta, (long)(j.odds*100.0f),
                j.progress ? now-j.progress : 0L, (int)(now < plan->relief[p].until),
                m.bot && choice.unit_index == m.unit ? choice.cur_kind : -1);
            bot_tele_out(line);
        }
        for (int j = 0; j < 16; ++j) {
            if (j == p)
                continue;
            for (int scope = 0; scope < 2; ++scope) {
                if (scope ? !first : !m.bot)
                    continue;
                auto r = scope ? director_contact(p, j, now, true) : g_director.view[p].reports[j];
                if (!r.tick)
                    continue;
                csnzprintf(line, sizeof(line), "botsim DC %d %d %d %ld %ld %ld %ld\n",
                    scope ? 16 + slot : p, j, r.source, now - r.tick,
                    (long)(100*r.pos.x), (long)(100*r.pos.y), (long)(100*r.pos.z));
                bot_tele_out(line);
            }
        }
        if (slot >= 0)
            logged[slot] = true;
    }
}

static void director_tick(long now)
{
    auto &d = g_director;
    bool reset = g_director_reset || now < d.tick || d.round != g_world.round_start_tick || d.engine != g_game.engine;
    if (reset) {
        memset(&d, 0, sizeof(d));
        d.round = g_world.round_start_tick;
        d.engine = g_game.engine;
        g_director_reset = false;
        for (auto &b : g_brains) {
            b.task_tick = 0;
            b.task.directed = false;
        }
    }
    if (!reset && now % 6)
        return;
    d.tick = now;
    if (d.places_tick != g_places.built_tick || !places_ready()) {
        memset(d.heat, 0, sizeof(d.heat));
        memset(d.checked, 0, sizeof(d.checked));
        memset(d.advice, 0, sizeof(d.advice));
        memset(d.retry, 0, sizeof(d.retry));
        d.places_tick = g_places.built_tick;
    }

    s_director_member members[16] = {};
    const bool tactics = game_engine_has_teams() && (bot_sim_ab_mask() & _bot_ab_team) == 0;
    if (tactics) for (int q = 0; q < 16; ++q) {
        // Only a teammate who was actually in the fight can report a win.
        // Read the previous snapshot before invalidating the old lives.
        const auto &a = d.players[q];
        const int side = d.sides[q], victim = a.opponent;
        if (!a.fighting || side < 0 || side >= 16 || victim < 0 || victim >= 16 ||
            !d.live[victim] || !g_obj_players[victim].present || g_obj_players[victim].side != d.sides[victim])
            continue;
        if (!plan_player_alive(victim)) d.won[side][victim] = now;
    }
    int projected[16];
    for (int i = 0; i < 16; ++i) {
        const auto &p = g_obj_players[i];
        auto &m = members[i];
        if (d.units[i] != p.unit || d.sides[i] != p.side || !p.present || !p.alive) {
            d.life[i] = now;
            if (!p.present || d.sides[i] != p.side)
                memset(d.checked[i], 0, sizeof(d.checked[i]));
            d.units[i] = p.unit;
            d.advice[i] = {};
            d.followed[i] = d.retry[i] = 0;
            for (int j = 0; j < 16; ++j) {
                d.personal[i][j] = d.personal[j][i] = {};
                d.radio[j][i] = {};
            }
            d.marker[i] = {};
            d.marked[i] = false;
        }
        if (!p.present || d.sides[i] != p.side) {
            memset(d.heat[i], 0, sizeof(d.heat[i]));
            if (p.present)
                g_brains[i].task_tick = 0;
            d.lost[i] = 0;
            for (auto &side : d.won) side[i] = 0;
        }
        else if (d.live[i] && !plan_player_alive(i)) d.lost[i] = now;
        d.live[i] = false;
        d.players[i] = {};
        d.sides[i] = p.present ? p.side : -1;
        projected[i] = -1;
        if (!p.present || !plan_player_alive(i))
            continue;
        const auto *u = (const unit_datum *)object_try_and_get_unsafe_and_verify_type(p.unit, _object_mask_unit);
        if (!u)
            continue;
        m.live = true;
        d.live[i] = true;
        m.bot = p.bot;
        m.unit = p.unit;
        m.pos = p.pos;
        m.riding = u->object.parent_object_index != NONE;
        m.velocity = u->object.linear_velocity;
        const auto &b = g_brains[i];
        m.delayed = p.bot && b.last_unit_index == p.unit && director_fresh(now, b.stuck_last_tick, 90);
        if (places_ready() && !m.riding) {
            real_point3d ahead = { m.pos.x + m.velocity.i * 0.85f, m.pos.y + m.velocity.j * 0.85f, m.pos.z };
            projected[i] = picture_place_of_pos(ahead);
        }
    }
    // Resolve fights only after all life and side changes are known.
    if (tactics) for (int i = 0; i < 16; ++i) if (members[i].live) {
        const auto *u = (const unit_datum *)object_try_and_get_unsafe_and_verify_type(members[i].unit, _object_mask_unit);
        if (u) team_player_tick(i, u, now);
    }
    director_broadcast(now, members);
    // Snapshot only after the live roster is complete, before any bot acts.
    bool planned[16] = {};
    for (int i = 0; i < 16; ++i) {
        if (!members[i].live) {
            d.order[i] = {};
            d.view[i] = {};
            continue;
        }
        auto &v = d.view[i];
        director_view_for(i, now, members, v);
        if (places_ready() && members[i].bot)
            director_map(i, now, projected);
        int side = d.sides[i];
        if (side < 0 || side >= 16 || planned[side] || !game_engine_has_teams())
            continue;
        planned[side] = true;
        // Private hearing and radar cannot leak into team assignments.
        s_director_view team_view = v;
        for (int j = 0; j < 16; ++j)
            team_view.reports[j] = d.sides[j] == side ? s_director_report{} : director_contact(i, j, now, true);
        if (tactics && team_strategy(side, i, team_view, now)) continue;
        d.strategy[side] = {};
        s_director_item item = {};
        if (director_item(side, v, item)) {
            director_assign(d.team[side], team_view, item, now);
        } else {
            d.team[side] = {};
        }
    }
    for (int s = 0; s < 16; ++s)
        if (!planned[s]) {
            d.team[s] = {};
            d.strategy[s] = {};
        }

    for (int i = 0; i < 16; ++i) {
        int side = d.sides[i];
        if (!members[i].live)
            continue;
        auto &old = d.order[i];
        auto next = (side >= 0 && side < 16) ? d.team[side].orders[i] : s_director_order{};
        const bool managed = side >= 0 && side < 16 && d.strategy[side].plan.active;
        const bool fresh = managed && next.role && next.role != _dir_carry &&
            d.strategy[side].plan.jobs[i].since == now;
        bool changed = old.role != next.role || old.slot != next.slot || fresh;
        if (next.role >= _dir_screen && !team_primary(next.role)) {
            if (!managed) next.target = director_post(next, d.team[side].anchor);
            if (!changed && vec_dist_sq(next.target, old.target) < 1.5f)
                next.target = old.target;
            if (managed) d.strategy[side].plan.jobs[i].order.target = next.target;
        }
        old = next;
        if (!members[i].bot)
            continue;
        auto &brain = g_brains[i];
        if (changed) {
            brain.task_tick = 0;
            // In active mode this is a reason to ask again, not permission to
            // erase the player's route, vehicle choice or current commitment.
            if (reason_mode()==2) continue;
            brain.route_tick = 0;
            brain.hold_until_tick = 0;
            brain.regroup_until_tick = 0;
            brain.lane_node = -1;
            brain.veh_want = NONE;
            if (managed && !bot_order_holds(i)) {
                brain.focus_until_tick = brain.task_spot_tick = 0;
                brain.hold_on_arrival = false;
                brain.goal_node = -1;
                auto &state = g_bot_intent[i];
                if (state.unit_index == members[i].unit) {
                    if (!bot_intent_is_interruption(state.cur_kind)) state.commit_until = now;
                    if (state.paused.kind == _intent_objective) bot_intent_drop_paused(state, i, now, 3);
                }
            }
        } else if (brain.task.directed && next.role >= _dir_screen && !bot_order_holds(i) &&
            (reason_mode()!=2 || brain.task.key==team_task_key(next))) {
            brain.task.pos = next.target;
        }
    }
    director_coach(now, members);
    if (now % 30 == 0)
        bot_telemetry_movement(now, members);
    director_log(now, members);
}
