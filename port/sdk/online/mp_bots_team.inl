// Host adapter for the team policy. Only the allied view is copied to the
// auction. Opponent locations come from the same dated callouts as the coach.
static void team_player_tick(int p, const unit_datum *unit, long now)
{
    auto &data = g_director.players[p];
    const auto &member = g_obj_players[p];
    data = {};
    data.reserved = member.bot && (bot_order_holds(p) || bot_ab_off(p, _bot_ab_objective));
    data.regrab = member.bot && g_game.engine == _game_engine_ctf && now < g_brains[p].juggle_regrab_until;
    float body = clampf(unit->object.body_vitality, 0.0f, 1.0f);
    float shield = clampf(unit->object.shield_vitality, 0.0f, 1.0f);
    data.fitness = 0.15f + body*0.40f + shield*0.45f;
    if (member.bot) {
        const auto &intent = g_bot_intent[p];
        data.recovering = intent.unit_index == member.unit && intent.in_cover &&
            now - intent.cover_enter_tick >= 24;
        s_bot_temper tp;
        bot_char_temper(p, &tp);
        data.bold = tp.bold;
        data.patient = tp.patient;
        data.objective = tp.objective;
        data.team = tp.team;
        data.flank = tp.flank;
        data.range = tp.reach*0.4f;
    }
    const int slot = unit->unit.current_weapon_set.weapon_indices[0];
    long index = slot >= 0 && slot < 4 ? unit->unit.weapon_object_indices[slot] : NONE;
    const auto *weapon = index == NONE ? nullptr : (const weapon_datum *)
        object_try_and_get_unsafe_and_verify_type(index, _object_mask_weapon);
    if (weapon) {
        const bool melee = weapon_is_melee_only(index);
        if (!melee && !bot_weapon_has_shots(weapon)) data.fitness *= 0.45f;
        else if (!melee && weapon->magazines[0].rounds_loaded <= 0 &&
                 weapon->magazines[0].rounds_inventory > 0) data.fitness *= 0.8f;
        s_bot_weapon_use use;
        if (bot_weapon_use(((const object_datum *)weapon)->definition_index, melee, &use))
            data.range += melee ? -0.6f : clampf((use.reach - 15.0f)/30.0f, -0.5f, 0.6f);
    } else data.fitness *= 0.55f;
    const auto &fight = g_plan_fights[p];
    if (fight.enemy >= 0 && fight.enemy < 16 && director_fresh(now, fight.tick, 60) &&
        fight.tick >= g_director.life[p] && fight.tick >= g_director.life[fight.enemy] &&
        g_director.sides[fight.enemy] != member.side) {
        data.fighting = true;
        data.opponent = fight.enemy;
        data.contact = fight.enemy_pos;
    }
}

static bool team_area_ready(int self)
{
    if (self < 0 || self >= 16) return false;
    const auto &d = g_director;
    const int side = d.sides[self];
    return side >= 0 && side < 16 && game_engine_has_teams() && !(bot_sim_ab_mask() & _bot_ab_team) &&
        d.live[self] && d.units[self] == g_obj_players[self].unit && side == g_obj_players[self].side;
}

static bool team_area_claim(int self, int kind, const real_point3d &observed, const c_area *area,
    int subject, bool contested, bool fallback, bool *covered)
{
    if (covered) *covered = false;
    if (!team_area_ready(self)) return fallback;
    const auto &d = g_director;
    const int side = d.sides[self];
    auto view = d.view[self];
    auto target = observed;
    if (kind == _team_hunter) {
        if (subject < 0 || subject >= 16) return fallback;
        const auto shared = director_contact(self, subject, d.tick, true);
        if (!shared.tick) return fallback;
        target = shared.pos;
    }
    // Use the same dated team channel for all bidders, including the first
    // bot to act. A private sighting cannot book a teammate's response.
    float arrival[16] = {};
    bool inside[16] = {};
    int strength = 0;
    const int room = bot_surface_place(target);
    for (int i = 0; i < 16; ++i) {
        auto &m = view.allies[i];
        view.reports[i] = d.sides[i] == side ? s_director_report{} : director_contact(self, i, d.tick, true);
        if (!m.live || i == subject) continue;
        ++strength;
        float dist = vec_dist(m.pos, target);
        inside[i] = area ? obj_in_area(area, m.pos) :
            (kind == _team_loose ? team_approaching(m, target, dist) :
                dist < 5.0f && fabsf(m.pos.z-target.z) < 1.8f);
        int from = places_ready() ? g_pic_player_place[i] : -1;
        if (from >= 0 && from < g_places.count && room >= 0 && !inside[i]) {
            float walk = g_places.walk[from][room] - g_places.p[from].radius - g_places.p[room].radius;
            if (walk >= 1e28f || g_pic_noway_until[i][room] > d.tick) dist += 30.0f;
            else if (walk > dist) dist += (walk-dist)*0.8f;
        }
        arrival[i] = 10.0f*dist + (m.riding ? 25.0f : 0.0f);
    }
    int seats = team_area_needed(kind, contested, director_risk(view,target,d.tick), strength);
    return team_take_seat(self,seats,subject,view,d.players,inside,arrival,covered);
}

static void team_watch_sector(s_bot_task *t, int self, const real_point3d &centre, real_point3d front)
{
    const auto &d = g_director;
    if (vec_dist_sq(centre,front) < 0.25f)
        plan_side_threat_near(d.sides[self], centre, 32.0f, d.tick, 150, &front);
    const auto post = team_sector(self, d.view[self], centre, front);
    obj_task(t, _bot_task_guard, 1, director_post({_dir_cover, 0, post}, centre));
    t->radius = 4.0f;
}

// The placement post may belong to either side in neutral bomb. Look up
// the actual goal at the armed bomb, never the team that spawned the weapon.
static const c_area *team_bomb_post(const real_point3d &pos, int *at, real_point3d *goal)
{
    for (int d = 0; d < 9; ++d) {
        auto &set = game_engine_globals->assault_goal_areas[d];
        c_area *area = nullptr;
        if (!set.exist() || !set.point_in_set(&pos, &area)) continue;
        if (!area) area = set.find_selected_area();
        if (!area) continue;
        *at = d;
        area->get_center(goal);
        return area;
    }
    return nullptr;
}

// Only a short projection from consecutive team reports is used to choose
// a watch lane. A prediction never becomes a contact or a shooting target.
static void team_approach(int side, s_team_frame &f)
{
    for (int p = 0; p < 16; ++p) {
        const auto &t = g_director.radio[side][p];
        if (!director_fresh(f.now, t.last.tick, 150) || g_director.sides[p] == side) continue;
        auto pos = t.last.pos;
        long dt = t.last.tick - t.previous.tick;
        if (dt > 0 && dt <= 45 && t.previous.tick && vec_dist_sq(t.last.pos, t.previous.pos) < 25.0f) {
            float scale = clampf((float)(f.now-t.last.tick+12)/(float)dt, 0.0f, 1.5f);
            pos.x += scale*(t.last.pos.x - t.previous.pos.x);
            pos.y += scale*(t.last.pos.y - t.previous.pos.y);
        }
        float confidence = (1.0f - (f.now-t.last.tick)/150.0f) *
            clampf(1.0f - vec_dist_sq(f.site, pos)/625.0f, 0.0f, 1.0f);
        if (confidence > f.confidence) {
            f.confidence = confidence;
            f.approach = pos;
        }
    }
}

static bool team_situation(int side, int self, s_team_frame &f, s_team_live &live)
{
    auto *ge = game_engine_globals;
    int des = (int)game_engine_team_index_to_team_designator((e_game_team)side);
    if (des < 0 || des >= 8 || !ge || !game_engine_in_round()) return false;
    const bool bomb = ge->game_engine_index == _game_engine_assault;
    const long rate = game_time_globals && game_time_globals->ticks_per_second > 0 ?
        game_time_globals->ticks_per_second : 30;
    const c_game_variant *variant = current_game_variant();
    const c_game_engine_base_variant *base = variant ? variant->get_active_variant() : nullptr;
    const c_game_engine_ctf_variant *ctf = nullptr;
    const c_game_engine_assault_variant *assault = nullptr;
    if (bomb) {
        if (!base || !base->can_be_cast_to(_game_engine_assault, (const void **)&assault) || !assault)
            return false;
    } else if (!base || !base->can_be_cast_to(_game_engine_ctf, (const void **)&ctf) || !ctf)
        return false;

    live.defuse = nullptr;
    live.touch_radius = 0.45f;
    live.quarry_unit = NONE;
    f.delivery = director_item(side, f.view, f.item, true);
    f.need_home = !bomb && bot_ctf_flag_at_home_to_score();
    f.remaining = -1;
    f.enemy = -1;
    f.time_left = world_time_left_ticks();
    const auto &origin = f.view.allies[self].pos;
    f.home = origin;
    const c_area *home = obj_nearest_area(ge->assault_goal_areas[des], origin, &f.home);
    if (!bomb) {
        auto *stand = obj_nearest_area(ge->assault_bomb_spawn_areas[des], origin, &f.home);
        if (stand) home = stand;
    }
    f.site = f.escape = f.home;
    bool score_seen = false;
    f.leading = true;
    for (int p = 0; p < 16; ++p) {
        if (g_director.sides[p] == side) {
            if (!f.view.allies[p].live && director_fresh(f.now, g_director.lost[p], 180)) {
                ++f.lost;
                long respawn = g_obj_players[p].respawn_ticks;
                if (respawn > 0 && respawn <= 90) ++f.returning;
            }
            if (f.view.allies[p].live) f.player[p] = g_director.players[p];
        } else if (g_director.sides[p] >= 0 && g_director.sides[p] < 16) {
            if (director_fresh(f.now, g_director.won[side][p], 120)) ++f.won;
            score_seen = true;
            long other = g_world.side_score[g_director.sides[p]];
            if (other >= g_world.side_score[side]) f.leading = false;
            if (other > g_world.side_score[side]) f.trailing = true;
        }
    }
    f.leading = f.leading && score_seen;
    const s_multiplayer_weapon_tracker *quarry = nullptr;
    for (long i = 0; i < ge->multiplayer_weapon_count && i < 8; ++i) {
        const auto &tr = ge->multiplayer_weapons[i];
        if (tr.id < 0 || tr.id > 8 || tr.weapon_index == NONE) continue;
        if (bomb && (ge->bomb_weapon_flags[tr.id] & 4)) {
            real_point3d pos, centre;
            if (!obj_tracker_pos(tr, &pos)) continue;
            int at = -1;
            const auto *area = team_bomb_post(pos, &at, &centre);
            if (!area) continue;
            if (at == des) {
                f.base = true;
                live.defuse = area;
                f.site = centre;
                f.threat_object = tr.weapon_index;
                team_bomb_clock(f, assault->m_bomb_fuse_time, ge->bomb_reset_timers[tr.id],
                    ge->timeout_return_second_counter[tr.id], assault->m_bomb_disarming_time,
                    ge->bomb_arming_timers[tr.id], rate);
            } else if (tr.id == side || tr.id == 8) {
                f.delivery = f.planted = true;
                f.item = {tr.id, -1, tr.weapon_index, centre, f.home};
            }
            continue;
        }
        if (!bomb && tr.id == side) {
            f.base = home != nullptr;
            if (!(ge->flag_state[side] & 1)) {
                if (tr.carrier_player_index == NONE && tr.carrier_unit_index == NONE &&
                    obj_tracker_pos(tr, &f.home)) f.base = true;
                f.site = f.home;
                continue;
            }
            if (tr.carrier_player_index == NONE && tr.carrier_unit_index == NONE && obj_tracker_pos(tr, &f.site)) {
                // The CTF touch and auto-reset timers occupy the same arrays
                // as Assault's arming and reset timers (game_engine_ctf.cpp).
                const auto *constants = game_engine_multiplayer_constants_try_and_get();
                if (constants && constants->flag_touch_return_radius > 0.0f)
                    live.touch_radius = constants->flag_touch_return_radius;
                team_flag_clock(f, (short)ctf->m_option_d, ge->bomb_arming_timers[side],
                    ctf->m_option_g, ge->bomb_reset_timers[side], rate);
                f.threat_object = tr.weapon_index;
                continue;
            }
        } else if (bomb && tr.id != side) {
            f.base = home != nullptr;
        } else if (bomb || tr.id != 8) continue;
        if (tr.carrier_player_index == NONE) continue;
        int c = (int)(tr.carrier_player_index & 0xffff);
        if (c >= 16 || f.view.allies[c].live || g_obj_players[c].handle != tr.carrier_player_index) continue;
        if (!quarry || tr.id == side || f.view.reports[c].tick) quarry = &tr;
    }
    if (quarry && f.danger == _team_quiet) {
        int c = (int)(quarry->carrier_player_index & 0xffff);
        const auto &report = f.view.reports[c];
        f.threat_object = quarry->weapon_index;
        f.site = f.escape = f.home;
        if (report.tick && quarry->carrier_unit_index != NONE) {
            f.danger = _team_runner;
            f.site = report.pos;
            f.enemy = c;
            live.quarry_unit = quarry->carrier_unit_index;
        } else if (home) {
            f.danger = _team_missing;
            // A last call can guide a cut-off. Never read the hidden carrier's position.
            const auto &heard = g_director.radio[side][c].last;
            if (director_fresh(f.now, heard.tick, 180)) {
                f.site = heard.pos;
                f.last_call = true;
            }
        }
        // The other side's scoring stand is public even if its carrier
        // has disappeared. Use only our last report (or home) as the origin.
        if (!bomb) {
            int dest = (int)game_engine_team_index_to_team_designator((e_game_team)g_obj_players[c].team);
            if (dest >= 0 && dest < 8 &&
                obj_nearest_area(ge->assault_goal_areas[dest], f.site, &f.escape))
                f.flag_route = home && quarry->id == side;
        }
    }
    team_approach(side, f);
    live.escape = f.escape;
    if (f.danger == _team_drop || f.danger == _team_armed)
        for (int p = 0; p < 16; ++p) if (f.view.allies[p].live) {
            const auto &pos = f.view.allies[p].pos;
            f.player[p].at_site = live.defuse ? obj_in_area(live.defuse, pos) :
                vec_dist_sq(pos, f.site) < live.touch_radius * live.touch_radius;
        }
    return f.delivery || f.danger != _team_quiet || f.base;
}

// Reserve the first connected room and the actual post. Different
// offsets on paper are sometimes the same bridge or doorway in the map.
struct s_team_lanes { int site[16], lane[16]; };

static real_point3d team_project(int p, const s_team_frame &f, const s_team_plan &plan,
    s_team_lanes &lanes)
{
    const auto &o = plan.jobs[p].order;
    const bool search = o.role == _dir_search;
    const bool defending = o.role == _dir_cutoff ||
        (o.role == _dir_cover && !(f.planted && plan.jobs[p].object == f.item.object));
    const bool paired = o.role == _dir_screen && plan.jobs[p].subject >= 0 && f.item.carrier < 0;
    const real_point3d &anchor = o.role == _dir_anchor ? f.home :
        (o.role == _dir_help || paired || (search && plan.jobs[p].subject >= 0)) ?
            f.view.allies[plan.jobs[p].subject].pos :
        search ? (f.danger == _team_runner ? f.site : plan.search.goal) :
        defending ? (f.danger ? f.site : f.home) : f.delivery ? f.item.pos : f.home;
    const int n = nav_find_nearest(o.target, true);
    if (n < 0) return o.target;
    const int origin = places_ready() ? g_pic_player_place[p] : -1;
    int site = bot_surface_place(anchor);
    if (site < 0 && places_ready()) site = picture_place_of_pos(anchor);
    const int side = g_director.sides[p];
    const auto &prior = g_director.order[p];
    const auto &seed = g_nav.nodes[n];
    const bool close = o.role == _dir_support || o.role == _dir_help || paired || search;
    float best = 1e30f;
    int winner = -1;
    auto check = [&](int q) {
        if (q < 0 || q >= g_nav.count) return;
        const auto &node = g_nav.nodes[q];
        if (node.kind == 5 || !node.neighbor_count || bot_node_unreachable(&g_brains[p], q, f.now)) return;
        const float error = vec_dist_sq(node.pos, o.target);
        if (error > (close ? 16.0f : 49.0f) || fabsf(node.pos.z - o.target.z) > 2.2f) return;
        if (search && team_field_fraction(o.target, f.home, plan.search.goal) > 0.6f &&
            team_field_fraction(node.pos, f.home, plan.search.goal) < 0.5f) return;
        int room = place_of_node(q);
        if (room >= 0 && origin >= 0 && origin < g_places.count &&
            (g_places.walk[origin][room] >= 1e29f || g_pic_noway_until[p][room] > f.now)) return;
        int lane = room < 0 ? -1 : director_exit_lane(site, room);
        s_team_post_option a = {};
        a.error2 = error;
        a.distance2 = vec_dist_sq(node.pos, anchor);
        a.separation2 = 1e30f;
        a.held = prior.role == o.role && prior.slot == o.slot && vec_dist_sq(node.pos,prior.target) < 0.25f;
        a.vantage = node.vantage;
        a.risk = director_risk(f.view,node.pos,f.now);
        if (room >= 0) {
            a.heat = g_pic_seen_heat[side][room];
            a.exposure = g_places.p[room].open;
            if (site >= 0) a.sight = site == room ? 1.0f : g_places.sees[room][site] / 255.0f;
        }
        for (int j = 0; j < 16; ++j) {
            if (j == p) continue;
            const auto &claimed = plan.jobs[j].order;
            if (claimed.role && (j < p || team_primary(claimed.role))) {
                float d = vec_dist_sq(claimed.target, node.pos);
                if (d < a.separation2) a.separation2 = d;
                if (j < p && lane >= 0 && lanes.site[j] == site+1 && lanes.lane[j] == lane+1)
                    a.lane_taken = true;
            } else if (f.view.allies[j].live && !f.view.allies[j].bot) {
                float d = vec_dist_sq(f.view.allies[j].pos, node.pos);
                if (d < a.separation2) a.separation2 = d;
            }
        }
        float score = team_post_cost(o.role, a, f.player[p]);
        if (score < best) {
            best = score;
            winner = q;
            lanes.site[p] = site+1;
            lanes.lane[p] = lane+1;
        }
    };
    check(n);
    for (int i = 0; i < seed.neighbor_count; ++i) check(seed.neighbors[i]);
    // No extra ray casts or path searches. Price only the site's exits
    // and a bounded number of neighbouring firing positions.
    if (site >= 0) {
        const auto &here = g_places.p[site];
        for (int i = 0; i < here.link_count; ++i) {
            const auto &pl = g_places.p[here.links[i]];
            check(pl.centre_node);
            if (pl.best_node != pl.centre_node) check(pl.best_node);
        }
    }
    if (winner >= 0) return g_nav.nodes[winner].pos;
    // If a wing falls outside the nav mesh, fall back to the public goal
    // or the reported position, keeping the party on the right side.
    if (search) return anchor;
    return director_post(o, anchor);
}

static bool team_strategy(int side, int self, const s_director_view &view, long now)
{
    if (side < 0 || side >= 8 || (g_game.engine != _game_engine_ctf && g_game.engine != _game_engine_assault))
        return false;
    auto &d = g_director;
    auto &live = d.strategy[side];
    s_team_frame f = {};
    f.view = view;
    f.now = now;
    if (!team_situation(side, self, f, live)) return false;
    // The room distances are directed and include detours. Penalise a leg
    // the bot already failed. A missing survey alone must not prevent play.
    int to = -1;
    bool cached = false;
    real_point3d last = {};
    auto trip = [&](int p, const real_point3d &goal) -> float {
        if (!cached || vec_dist_sq(goal, last) > 0.01f) {
            to = bot_surface_place(goal);
            last = goal;
            cached = true;
        }
        int from = places_ready() ? g_pic_player_place[p] : -1;
        float distance = vec_dist(view.allies[p].pos, goal);
        float delay = 0.0f;
        if (to >= 0 && from >= 0 && from < g_places.count && from != to && distance > 1.5f) {
            const float walk = g_places.walk[from][to];
            if (walk >= 1e29f || g_pic_noway_until[p][to] > now) delay = 360.0f;
            else {
                const float extra = walk - g_places.p[from].radius - g_places.p[to].radius - distance;
                if (extra > 0.0f) distance += extra*0.8f;
            }
        }
        const float speed = g_phys.read && g_phys.run_speed > 2.25f ? g_phys.run_speed : 2.25f;
        return delay + 30.0f*distance/speed;
    };
    team_assign(live.plan, f, trip);
    auto &out = d.team[side];
    out = {};
    if (f.delivery) {
        out.item_key = f.item.id + 1;
        out.runner = f.item.carrier + 1;
        out.anchor = f.item.pos;
    }
    s_team_lanes lanes = {};
    for (int p = 0; p < 16; ++p) {
        auto &j = live.plan.jobs[p];
        if (j.order.role && !team_primary(j.order.role) && j.order.role != _dir_carry) {
            j.order.target = team_project(p, f, live.plan, lanes);
            j.eta = trip(p, j.order.target);
        }
        out.orders[p] = j.order;
    }
    return true;
}
