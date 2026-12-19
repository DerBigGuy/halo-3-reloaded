// Team radio and room searches. Called on the shared six-tick cadence, before
// any bot picks its input. The local and team channels never write into each
// other. In particular a private radar dot is not a call for help.
static void director_broadcast(long now, const s_director_member *members)
{
    auto &d = g_director;
    bool visible[16] = {};
    bool changed = false;
    auto *ge = game_engine_globals;
    int count = 0;
    const bool ball_mode = ge && ge->game_engine_index == _game_engine_oddball;
    const bool public_delivery = ge && !(bot_sim_ab_mask() & _bot_ab_team) &&
        (ge->game_engine_index == _game_engine_ctf || ge->game_engine_index == _game_engine_assault);
    if (ball_mode || public_delivery) {
        // Read the current tracker, not the slower world summary. Never
        // refresh a loose position after pickup or a marker after a drop.
        for (long j = 0; j < ge->multiplayer_weapon_count && j < WORLD_ITEMS; ++j) {
            const auto &ball = ge->multiplayer_weapons[j];
            if (ball.weapon_index == NONE)
                continue;
            int c = ball.carrier_player_index == NONE ? -1 : (int)(ball.carrier_player_index & 0xffff);
            if (ball_mode) {
                int i = count++;
                if (d.loose_object[i] != ball.weapon_index) {
                    d.loose_object[i] = ball.weapon_index;
                    d.loose[i] = {};
                    changed = true;
                }
                changed |= d.holders[i] != c;
                d.holders[i] = c;
                if (c < 0) {
                    // Public loose-ball waypoint. On pickup this freezes in place.
                    real_point3d pos;
                    if (ball.carrier_unit_index == NONE && obj_tracker_pos(ball, &pos))
                        d.loose[i] = {pos, now, _dir_drop};
                }
            }
            if (c < 0 || c >= 16 || !members[c].live || !g_obj_players[c].public_waypoint ||
                g_obj_players[c].handle != ball.carrier_player_index || members[c].unit != ball.carrier_unit_index)
                continue;
            const auto *u = (const unit_datum *)object_try_and_get_unsafe_and_verify_type(
                members[c].unit, _object_mask_unit);
            if (!u || u->unit.active_camouflage > 0.9f)
                continue;
            visible[c] = true;
            // Sample the public HUD at a glance, for travel only. No heading,
            // combat target, line of sight, or subsequent private tracking.
            if (!d.marked[c] || !director_fresh(now, d.marker[c].tick, 17))
                d.marker[c] = {members[c].pos, now, _dir_marker};
        }
    }
    changed |= count != d.ball_count;
    d.ball_count = count;
    for (int p = 0; p < 16; ++p) {
        d.marked[p] = visible[p];
        if (changed && members[p].bot)
            g_brains[p].task_tick = 0;
        if (!members[p].live)
            continue;
        for (int side = 0; side < 16; ++side) {
            if (d.sides[p] == side)
                continue;
            auto &radio = d.radio[side][p];
            const auto &s = g_plan_seen[side][p];
            if (s.tick >= d.round && s.tick >= d.life[p] && director_fresh(now, s.tick, 90))
                director_remember(radio, {s.pos, s.tick, _pic_told});
            if (visible[p])
                director_remember(radio, d.marker[p]);
        }
    }
}

struct s_coach_board {
    bool claimed[PLACE_MAX], occupied[PLACE_MAX], lane[PLACE_MAX], busy[16];
    long checked[PLACE_MAX];
};

// Two different rooms can still mean the same doorway. Reserve the first
// connection on a likely escape path, but permit reuse at a bottleneck.
static int director_exit_lane(int origin, int room)
{
    if (origin < 0 || origin == room)
        return -1;
    const auto &pl = g_places.p[origin];
    float best = 1e28f;
    int lane = -1;
    for (int i = 0; i < pl.link_count; ++i) {
        int x = pl.links[i];
        if (x == room)
            return x;
        float cost = g_places.walk[origin][x] + g_places.walk[x][room];
        if (cost < best) {
            best = cost;
            lane = x;
        }
    }
    return lane;
}

// What one bot has done about its advice this life. A job it does not take
// up is given back, and it is left alone for a few seconds.
struct s_coach_record {
    long unit, declined_until;
    long post_since; // the advice whose post it has already stood at
    int post_node;
};
static s_coach_record g_coach_record[16];

static s_coach_record &coach_record(int p, long now)
{
    auto &r = g_coach_record[p];
    if (r.unit != g_director.units[p] || r.declined_until > now + 90) {
        r = {};
        r.unit = g_director.units[p];
        r.post_node = -1;
    }
    return r;
}

static bool coach_declined(int p, long now)
{
    return now < coach_record(p, now).declined_until;
}

// At a post, stop and watch from it for a while instead of wandering off and
// being called straight back. False once it has done its time there, or when
// its own task would not let it stay.
static bool coach_stand(int p, const s_director_advice &a, long now)
{
    auto &r = coach_record(p, now);
    auto &b = g_brains[p];
    if (r.post_since != a.since) {
        r.post_since = a.since;
        r.post_node = -1;
        const auto &pl = g_places.p[a.room];
        const int options[2] = {pl.centre_node, pl.best_node};
        for (int n : options)
            if (n >= 0 && n < g_nav.count && vec_dist_sq(g_nav.nodes[n].pos, a.order.target) < 0.25f)
                r.post_node = n;
        if (r.post_node < 0 || now < b.hold_until_tick)
            return false;
        const auto &at = g_nav.nodes[r.post_node].pos;
        if (b.task.kind != _bot_task_none && vec_dist_2d(at, b.task.pos) > b.task.radius * 1.5f + 2.0f)
            return false;
        s_bot_temper t;
        bot_char_temper(p, &t);
        b.hold_node = r.post_node;
        b.hold_spot = at;
        b.hold_until_tick = now + 90 + (long)(60.0f * t.patient);
        b.hold_shift_tick = now + 45;
        b.hold_on_arrival = false;
        b.watch_next_tick = 0;
        return true;
    }
    return r.post_node >= 0 && b.hold_node == r.post_node && now < b.hold_until_tick;
}

// Pick a real floor on a reachable path. Use the observed point itself
// for a first check, then try unexplored outlets including other decks.
static void director_send(int p, int role, int subject, const s_director_trace &trace,
    long now, bool shared, s_coach_board &board)
{
    auto &d = g_director;
    auto &a = d.advice[p];
    const auto &r = trace.last;
    const auto &me = d.view[p].allies[p];
    int here = g_pic_player_place[p];
    int origin = r.tick ? picture_place_of_pos(r.pos) : -1;
    if (here < 0 || here >= g_places.count || (role != _dir_sweep && origin < 0) || coach_declined(p, now))
        return;
    bool same = a.order.role == role && a.subject == subject && a.shared == shared &&
        (!r.tick || vec_dist_sq(a.anchor, r.pos) < 25.0f);
    if (same && a.room >= 0 && a.room < g_places.count) {
        float remaining = vec_dist(me.pos, a.order.target);
        if (remaining + 0.8f < a.remaining) {
            a.progress = now;
            a.remaining = remaining;
        }
        bool arrived = remaining < 1.8f && fabsf(me.pos.z - a.order.target.z) < 1.25f;
        bool stalled = now - a.progress >= 105 || (me.delayed && now - a.since >= 45);
        // Reserving a room is a promise to go there. If something else keeps
        // winning, give the job up so a teammate can have it.
        long taken_up = d.followed[p] > a.since ? d.followed[p] : a.since;
        if (arrived && role == _dir_watch && !board.claimed[a.room] && now - a.since < 480 &&
            coach_stand(p, a, now)) {
            a.evidence = r.tick;
            a.progress = now;
            board.claimed[a.room] = board.busy[p] = true;
            int lane = director_exit_lane(origin, a.room);
            if (lane >= 0)
                board.lane[lane] = true;
            return;
        }
        if (!arrived && now - taken_up > 75) {
            coach_record(p, now).declined_until = now + 90;
            tele_event(now, p, "coachpass", role, a.room);
            return;
        }
        if (arrived) {
            d.checked[p][a.room] = now;
            board.checked[a.room] = now;
        } else if (stalled) {
            d.rejected[p] = a.room;
            d.retry[p] = now + 180;
        } else if (!board.claimed[a.room] && g_places.walk[here][a.room] < 1e28f &&
            now >= g_pic_noway_until[p][a.room] && now - a.since < 240 &&
            (!r.tick || board.checked[a.room] <= a.since)) {
            a.evidence = r.tick;
            board.claimed[a.room] = board.busy[p] = true;
            int lane = director_exit_lane(origin, a.room);
            if (lane >= 0)
                board.lane[lane] = true;
            return;
        }
    }
    // Estimate a heading only from two nearby reports, never live velocity.
    real_point3d delta = {};
    if (director_fresh(r.tick, trace.previous.tick, 75) && vec_dist_sq(r.pos, trace.previous.pos) < 100.0f) {
        float scale = 1.0f / (1.0f + vec_dist(r.pos, trace.previous.pos));
        delta = {(r.pos.x - trace.previous.pos.x)*scale, (r.pos.y - trace.previous.pos.y)*scale,
            (r.pos.z - trace.previous.pos.z)*scale};
    }
    s_bot_temper temper;
    bot_char_temper(p, &temper);
    // Those who like distance or a place to settle take the room's lookout.
    const bool lookout = (role == _dir_watch || role == _dir_exit) && temper.reach + temper.patient > 0.4f;
    int best = -1;
    float high = -1e28f;
    real_point3d dest = {};
    for (int i = 0; i < g_places.count; ++i) {
        const auto &pl = g_places.p[i];
        if (pl.centre_node < 0 || pl.centre_node >= g_nav.count || !place_node_usable(pl.centre_node))
            continue;
        int post = lookout && pl.best_node >= 0 && pl.best_node < g_nav.count && place_node_usable(pl.best_node) &&
            !bot_node_unreachable(&g_brains[p], pl.best_node, now) ? pl.best_node : pl.centre_node;
        auto target = g_nav.nodes[post].pos;
        if (i == origin && role == _dir_check && r.source != _pic_heard && r.source != _pic_tracker)
            target = r.pos;
        if (vec_dist_sq(me.pos, target) < 4.0f)
            continue;
        s_director_option opt = {};
        opt.claimed = board.claimed[i];
        opt.occupied = board.occupied[i];
        opt.blocked = now < g_pic_noway_until[p][i] || (d.rejected[p] == i && now < d.retry[p]);
        opt.visited = director_fresh(now, board.checked[i], 300) &&
            (role == _dir_sweep || board.checked[i] >= r.tick);
        opt.travel = g_places.walk[here][i];
        opt.from_report = origin >= 0 ? g_places.walk[origin][i] : 0.0f;
        opt.same_room = i == origin;
        opt.heat = g_pic_seen_heat[shared ? d.sides[p] : p][i];
        opt.exposure = pl.open;
        opt.exits = pl.link_count;
        if (origin >= 0) {
            opt.ahead = ((target.x-r.pos.x)*delta.x + (target.y-r.pos.y)*delta.y +
                (target.z-r.pos.z)*delta.z) / (1.0f + vec_dist(target, r.pos));
            if (role == _dir_watch && g_places.walk[i][origin] < opt.from_report)
                opt.from_report = g_places.walk[i][origin];
        }
        // The job determines which room needs attention. Its occupant chooses
        // a post and approach using their own patience, reach and risk tolerance.
        float score = director_room_score(opt, role, now - r.tick);
        if (shared && (role == _dir_exit || role == _dir_watch)) {
            int lane = director_exit_lane(origin, i);
            if (lane >= 0 && board.lane[lane])
                score -= 6.0f;
        }
        // Break otherwise equal choices independently in free-for-all.
        score += ((i*17 + p*31 + i*p*7) % 23) * 0.055f;
        if (score > high) {
            best = i;
            high = score;
            dest = target;
        }
    }
    if (best < 0)
        return;
    a = {{role, best, dest}, subject, best, r.tick, now, now, vec_dist(me.pos, dest), r.pos, shared};
    d.followed[p] = 0;
    board.claimed[best] = board.busy[p] = true;
    int lane = director_exit_lane(origin, best);
    if (lane >= 0)
        board.lane[lane] = true;
}

// Route one responder to a call. Other teammates can watch exits, help
// another fight, or keep looking in rooms the team has not checked yet.
static int director_answer(const s_director_view &v, int caller, int role, int subject,
    const s_director_trace &trace, s_coach_board &board, long now)
{
    int room = picture_place_of_pos(trace.last.pos);
    if (room < 0)
        return -1;
    int incumbent = -1;
    float walk[16] = {};
    for (int p = 0; p < 16; ++p) {
        if (!v.allies[p].live)
            continue;
        int at = g_pic_player_place[p];
        bool failed = (now < g_director.retry[p] && g_director.rejected[p] == room) ||
            now < g_pic_noway_until[p][room] || (v.allies[p].bot && coach_declined(p, now));
        walk[p] = at < 0 || failed ? 1e30f :
            g_places.walk[at][room] + 0.2f*vec_dist(v.allies[p].pos, trace.last.pos);
        if (v.allies[p].bot && walk[p] < 1e28f) {
            // The intent arbiter handles willingness. Rank responders by
            // availability here, without giving team preference a second vote.
            const auto &b = g_brains[p];
            if (role == _dir_help && caller >= 0 && !(bot_sim_ab_mask() & _bot_ab_team)) {
                const auto &mate = v.allies[caller];
                float distance = vec_dist(v.allies[p].pos, mate.pos);
                // A long detour will arrive after this fight. A guard can
                // cover a nearby crossfire without abandoning its sector.
                float reach = 7.5f + 8.0f*g_director.players[caller].fitness;
                if (distance > reach || walk[p] > reach*1.5f ||
                    (b.task.kind == _bot_task_guard && vec_dist_sq(b.task.pos, mate.pos) > 144.0f))
                    walk[p] = 1e30f;
                else walk[p] += distance*0.35f - g_director.players[p].team*1.3f;
            }
            if (b.last_unit_index == v.allies[p].unit && b.last_shield < 0.35f && now - b.last_damage_tick <= 120)
                walk[p] += 12.0f;
        }
        const auto &a = g_director.advice[p];
        if (a.subject == subject && a.order.role == role && a.shared)
            incumbent = p;
    }
    int best = director_responder(v, caller, walk, board.busy, incumbent);
    if (best >= 0)
        director_send(best, role, subject, trace, now, true, board);
    return best;
}

// Only the identity of the carrier crosses this boundary. A position can
// come from personal perception, a callout, or a permitted HUD cue.
static s_director_trace director_evidence(int self, int c, int item, long now, bool shared)
{
    auto &d = g_director;
    auto t = shared ? d.radio[d.sides[self]][c] : d.personal[self][c];
    if (d.marker[c].tick > t.last.tick)
        director_remember(t, d.marker[c]);
    if (item >= 0 && g_game.engine == _game_engine_oddball && d.loose[item].tick > t.last.tick)
        t = {d.loose[item], {}};
    if (!director_fresh(now, t.last.tick, director_memory_ticks(t.last.source)))
        return {};
    return t;
}

static void director_coach(long now, const s_director_member *members)
{
    if (!places_ready())
        return;
    auto &d = g_director;
    bool teams = game_engine_has_teams();
    bool done[16] = {};
    for (int self = 0; self < 16; ++self) {
        if (!members[self].live || done[self])
            continue;
        const auto &v = d.view[self];
        int side = d.sides[self];
        bool shared = teams && side >= 0 && side < 16;
        s_coach_board board = {};
        for (int p = 0; p < 16; ++p) {
            if (!v.allies[p].live || (!shared && p != self))
                continue;
            done[p] = true;
            int here = g_pic_player_place[p];
            if (here >= 0 && here < g_places.count) {
                board.occupied[here] = true;
                d.checked[p][here] = now;
            }
            for (int j = 0; j < g_places.count; ++j)
                if (d.checked[p][j] > board.checked[j])
                    board.checked[j] = d.checked[p][j];
        }
        // The delivery board has already assigned any responder, using
        // the same limited pool as defence and attack. Do not double book.
        if (shared && d.strategy[side].plan.active) {
            for (int p = 0; p < 16; ++p)
                if (v.allies[p].live) d.advice[p] = {};
            continue;
        }
        const bool tactics = shared && !(bot_sim_ab_mask() & _bot_ab_team);
        const bool slayer = g_game.engine == _game_engine_slayer;
        const bool hill = g_game.engine == _game_engine_king && g_world.hill;
        const bool ball = g_game.engine == _game_engine_oddball;
        int carrier = -1, item = -1;
        for (int i = 0; i < (ball ? d.ball_count : g_world.item_count); ++i) {
            if (!ball && (g_world.items[i].armed ||
                (g_game.engine == _game_engine_ctf && g_world.items[i].id != side)))
                continue;
            int c = ball ? d.holders[i] : g_world.items[i].carrier;
            if (c < 0 || c >= 16)
                continue;
            carrier = c;
            item = i;
            if (!v.allies[carrier].live)
                break;
        }
        bool friendly = carrier >= 0 && v.allies[carrier].live;
        bool loose = ball && d.ball_count == 1 && carrier < 0 && d.loose[0].tick == now;
        s_director_trace focus = {};
        if (hill)
            focus.last = {g_world.hill_pos, now, 0};
        else if (loose)
            focus.last = d.loose[0];
        else if (friendly && ball)
            focus.last = {v.allies[carrier].pos, now, 0};
        else if (carrier >= 0 && !friendly)
            focus = director_evidence(self, carrier, item, now, shared);

        // Keep scorers, carriers, returners and existing delivery formations
        // on their own jobs. The coach only uses the available teammates.
        bool available[16] = {}, responder[16] = {};
        for (int p = 0; p < 16; ++p) {
            if (!v.allies[p].live || (!shared && p != self))
                continue;
            const auto &t = g_brains[p].task;
            bool guard = t.kind == _bot_task_guard && t.weight == 1 && !t.shy;
            bool fighting = slayer && director_fresh(now, g_plan_fights[p].tick, 24) &&
                g_plan_fights[p].tick >= d.life[p];
            bool eligible = slayer || (hill && guard && vec_dist_sq(t.pos, g_world.hill_pos) < 4.0f) ||
                (ball && (d.ball_count == 1 || t.kind == _bot_task_none)) ||
                (carrier >= 0 && !friendly && (guard || t.kind == _bot_task_none || t.kind == _bot_task_hunt));
            bool formation = d.order[p].role && (t.directed || !(guard || t.kind == _bot_task_hunt));
            available[p] = eligible && !fighting && v.allies[p].bot && !v.allies[p].riding && !formation &&
                p != carrier && !g_brains[p].task_carrying && !bot_order_holds(p);
            responder[p] = tactics && v.allies[p].bot && !v.allies[p].riding &&
                !d.players[p].reserved && !d.players[p].fighting && !d.players[p].recovering &&
                d.players[p].fitness >= 0.45f &&
                p != carrier && !g_brains[p].task_carrying && !d.order[p].role &&
                (guard || t.kind == _bot_task_none);
            board.busy[p] = tactics ? !responder[p] : !available[p];
            if (!available[p] && !responder[p])
                d.advice[p] = {};
        }

        if (shared && (slayer || tactics)) {
            // A teammate (including a human) already in a fight is the caller.
            // Assign at most one helper per reported opponent.
            s_director_view reports = v;
            if (tactics) for (int j = 0; j < 16; ++j)
                reports.reports[j] = d.sides[j] == side ? s_director_report{} : director_contact(self, j, now, true);
            bool helped[16] = {};
            for (int p = 0; p < 16; ++p) {
                if (!v.allies[p].live)
                    continue;
                const auto &f = g_plan_fights[p];
                if (f.enemy < 0 || f.enemy >= 16 || helped[f.enemy] ||
                    f.tick < d.life[p] || f.tick < d.life[f.enemy] || !director_fresh(now, f.tick, 60))
                    continue;
                if (tactics && (!d.players[p].fighting || team_help_value(reports, d.players, p, now, p == carrier) < 0.07f))
                    continue;
                s_director_trace call = {{f.enemy_pos, f.tick, _pic_told}, {}};
                if (director_answer(reports, p, _dir_help, f.enemy, call, board, now) >= 0)
                    helped[f.enemy] = true;
            }
            if (tactics) for (int p = 0; p < 16; ++p) {
                if (!v.allies[p].live) continue;
                bool sent = responder[p] && board.busy[p];
                board.busy[p] = !available[p] || sent;
                if (!available[p] && !sent) d.advice[p] = {};
            }
            for (int j = 0; slayer && j < 16; ++j) {
                const auto &t = d.radio[side][j];
                if (!director_fresh(now, t.last.tick, 210))
                    continue;
                if (!focus.last.tick || t.last.tick > focus.last.tick) {
                    focus = t;
                    carrier = j;
                }
                if (!helped[j] && director_fresh(now, t.last.tick, 90))
                    director_answer(v, -1, _dir_check, j, t, board, now);
            }
        }
        if (shared && !slayer && !hill && !friendly && focus.last.tick)
            director_answer(v, -1, _dir_check, carrier, focus, board, now);

        // Teammates with jobs of their own, people included, already watch the
        // way out they are standing in. Send the others to the rest.
        if (shared && focus.last.tick) {
            int origin = picture_place_of_pos(focus.last.pos);
            for (int p = 0; p < 16 && origin >= 0; ++p) {
                const auto &m = v.allies[p];
                int at = g_pic_player_place[p];
                if (!m.live || available[p] || p == carrier || m.riding || at < 0 || at >= g_places.count ||
                    g_places.walk[origin][at] > 14.0f ||
                    m.velocity.i*m.velocity.i + m.velocity.j*m.velocity.j > 1.0f)
                    continue;
                int lane = director_exit_lane(origin, at);
                if (lane >= 0)
                    board.lane[lane] = true;
            }
        }

        // Those already on a job keep their rooms. Only then are the rest given
        // out, or a lower player number would take a room from under a teammate.
        bool working[16];
        for (int p = 0; p < 16; ++p)
            working[p] = d.advice[p].order.role != _dir_free;
        for (int turn = 0; turn < 32; ++turn) {
            const int p = turn & 15;
            if (working[p] != (turn < 16) || !available[p] || board.busy[p])
                continue;
            if (shared && focus.last.tick) {
                int role = hill || friendly || loose ? _dir_watch : _dir_exit;
                director_send(p, role, carrier, focus, now, true, board);
            } else if (!shared && carrier >= 0 && !friendly && focus.last.tick) {
                int origin = picture_place_of_pos(focus.last.pos);
                bool checked = origin >= 0 && board.checked[origin] >= focus.last.tick;
                director_send(p, checked ? _dir_exit : _dir_check, carrier, focus, now, false, board);
            } else if (shared && carrier >= 0 && !friendly && !slayer) {
                // A personal sound or radar blip can guide this bot alone.
                // Never reserve a team room from a private observation.
                auto local = director_evidence(p, carrier, item, now, false);
                if (local.last.tick) {
                    s_coach_board personal = {};
                    for (int j = 0; j < g_places.count; ++j)
                        personal.checked[j] = d.checked[p][j];
                    director_send(p, _dir_check, carrier, local, now, false, personal);
                    board.busy[p] = personal.busy[p];
                }
            }
            if (!board.busy[p] && ((slayer && shared) || (ball && carrier >= 0 && !friendly)))
                director_send(p, _dir_sweep, carrier, {}, now, shared, board);
            if (!board.busy[p])
                d.advice[p] = {};
        }
    }
}
