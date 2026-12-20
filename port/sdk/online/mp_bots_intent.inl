// ---- Unified Decision & Intent Arbiter (Milestone 3) ----
// (Included by mp_bots.cpp inside its anonymous namespace; not compiled on its own.)
//
// Consolidates the competing navigation/behavior pulls (cover retreat, vehicle boarding, combat engagement,
// objective execution, weapon/powerup pickups, strategic plans, chase/radar, gunfire investigation,
// vantage holding, and roaming) into ONE scored intent arbiter with:
//   1. Cover commitment & anti-oscillation (min repick interval, repick cap, post-exit cooldown).
//   2. Single scored utility competition across all active candidate intents.
//   3. Clean commitment hysteresis + anti-180-deg reversal damping so bots follow through on strides
//      and stop flip-flopping between similarly scored destinations.
//   4. Immediate emergency interrupts (heavy incoming fire / low shields, immediate point-blank threat,
//      carry-state change, urgent objective shift, or stuck/stalled recovery).

enum {
    _intent_none = 0,
    _intent_cover = 1,
    _intent_board = 2,
    _intent_engage = 3,
    _intent_objective = 4,
    _intent_pickup = 5,
    _intent_plan = 6,
    _intent_chase = 7,
    _intent_action = 8,
    _intent_hold = 9,
    _intent_roam = 10,
    _intent_coach = 11,
    _intent_support = 12,
};

struct s_bot_intent_cand {
    int kind;               // _intent_*
    float score;            // unified utility score (0..12)
    real_point3d target;    // destination
    int mode;               // e_bot_mode
    bool holding;           // hold position at target instead of active route
    bool approach_by_route; // route around walls/levels toward combat target
    bool to_fight_spot;     // climb to high-ground perch mid-fight
    bool task_through;      // keep moving to objective while shooting on the way
    bool emergency;         // bypasses hysteresis immediately
    int sub_id;             // disambiguator (e.g. plan kind, task kind)
};

// What an objective goal rests on. If any of it changes while the bot is busy fighting, the old goal is dead.
struct s_bot_intent_task {
    int kind, key;
    long object_index, player_abs;
};

// A goal put aside for a fight or a dash to cover. It is looked at once when that is over, then taken up or dropped.
struct s_bot_intent_paused {
    int kind; // _intent_none: nothing put aside
    int sub_id;
    real_point3d pos;
    s_bot_intent_task task;
    long tick;      // when it was put aside
    long free_tick; // when the interruption ended (0: not yet)
};

struct s_bot_intent_state {
    long unit_index;
    long last_tick;
    // Cover commitment & hysteresis
    bool in_cover;
    long cover_enter_tick;
    long cover_repick_after;
    long cover_cooldown_until;
    int cover_repick_count;
    // Unified committed intent
    int cur_kind;
    int cur_sub_id;
    real_point3d cur_pos;
    int cur_mode;
    bool cur_holding;
    long commit_tick;
    long commit_until;
    float best_dist;
    long progress_tick;
    bool last_carried;
    int last_task_kind;
    // Where it was when it last covered some ground. No nearer but still moving is the way round, not a failure.
    real_point3d ground_pos;
    long ground_tick;
    s_bot_intent_task cur_task;
    s_bot_intent_paused paused;
    // A side trip that came to a standstill: worth less for a few seconds.
    int setback_kind;
    real_point3d setback_pos;
    long setback_until;
};

static s_bot_intent_state g_bot_intent[16];

static s_bot_intent_state &bot_intent_get(int abs_idx, long unit_index, long now_tick)
{
    s_bot_intent_state &s = g_bot_intent[abs_idx & 15];
    if (s.unit_index != unit_index || now_tick < s.last_tick || now_tick - s.last_tick > 180) {
        memset(&s, 0, sizeof(s));
        s.unit_index = unit_index;
    }
    s.last_tick = now_tick;
    return s;
}

static bool bot_intent_is_interruption(int kind)
{
    return kind == _intent_cover || kind == _intent_board || kind == _intent_engage;
}

static s_bot_intent_task bot_intent_task_now(int abs_idx)
{
    const s_bot_task &t = g_brains[abs_idx & 15].task;
    return { t.kind, t.key, t.object_index, t.player_abs };
}

static void bot_intent_pause(s_bot_intent_state &s, int abs_idx, long now_tick)
{
    if (s.cur_kind == _intent_none || s.cur_kind == _intent_roam || bot_intent_is_interruption(s.cur_kind))
        return;
    s.paused = { s.cur_kind, s.cur_sub_id, s.cur_pos, s.cur_task, now_tick, 0 };
    tele_event(now_tick, abs_idx, "intpause", s.cur_kind, s.cur_sub_id);
}

static void bot_intent_drop_paused(s_bot_intent_state &s, int abs_idx, long now_tick, int why)
{
    if (s.paused.kind != _intent_none)
        tele_event(now_tick, abs_idx, "intdrop", s.paused.kind, why);
    s.paused.kind = _intent_none;
}

// Does the bot itself, or its side, have a recent report of an enemy near here? Reports only, never live positions.
static bool bot_intent_threat_near(int abs_idx, const real_point3d &pos, long now_tick)
{
    const int slot = plan_side_slot(g_obj_players[abs_idx & 15].side);
    for (int e = 0; e < 16; e++) {
        const s_pic_know &k = g_pic_know[abs_idx & 15][e];
        if (k.tick > 0 && now_tick >= k.tick && now_tick - k.tick <= 75 &&
            vec_dist_2d(k.pos, pos) < 9.0f && fabsf(k.pos.z - pos.z) < 3.0f)
            return true;
        if (slot < 0)
            continue;
        const s_plan_sighting &r = g_plan_seen[slot][e];
        if (r.tick > 0 && now_tick >= r.tick && now_tick - r.tick <= 75 &&
            vec_dist_2d(r.pos, pos) < 9.0f && fabsf(r.pos.z - pos.z) < 3.0f)
            return true;
    }
    return false;
}

// Is the goal put aside still worth going back to? 0: yes, otherwise why not (the second figure of "intdrop").
static int bot_intent_paused_invalid(const s_bot_intent_paused &p, int abs_idx, long now_tick,
    const real_point3d &my_pos, const real_point3d &target)
{
    const s_bot_brain &b = g_brains[abs_idx & 15];
    if (p.kind == _intent_objective) {
        const s_bot_intent_task t = bot_intent_task_now(abs_idx);
        if (t.kind != p.task.kind || t.key != p.task.key || t.object_index != p.task.object_index ||
            t.player_abs != p.task.player_abs)
            return 3; // the objective has moved on
    }
    // Below zero there is no clock, and at zero play can continue in overtime.
    const long left = world_time_left_ticks();
    if (left > 0 && bot_trip_ticks(my_pos, target) > (float)left)
        return 4;
    if (places_ready()) {
        const int here = g_pic_player_place[abs_idx & 15];
        const int there = picture_place_of_pos(target);
        if (here >= 0 && here < g_places.count && there >= 0 && there < g_places.count && here != there &&
            (now_tick < g_pic_noway_until[abs_idx & 15][there] || g_places.walk[here][there] > 1e28f))
            return 5; // no known way there from here
    }
    const bool hurt = (b.last_shield < 0.35f && now_tick - b.last_damage_tick <= 90);
    const bool can_wait = (p.kind != _intent_objective || b.task.weight < 2);
    if (hurt && can_wait && bot_intent_threat_near(abs_idx, target, now_tick))
        return 6; // straight back into them, with no shield
    return 0;
}

// The kind of player it is settles close calls, and only those: no more than about a third of a point either way,
// and nothing at all on an emergency.
static float bot_intent_leaning(const s_bot_temper &t, const s_bot_intent_cand &c)
{
    if (c.emergency)
        return 0.0f;
    float v = 0.0f;
    switch (c.kind) {
    case _intent_objective: v = 0.35f * t.objective; break;
    case _intent_coach:     v = 0.30f * t.team; break;
    case _intent_chase:     v = 0.30f * t.bold - 0.15f * t.patient; break;
    case _intent_action:    v = 0.25f * t.bold - 0.20f * t.patient; break;
    case _intent_roam:      v = -0.25f * t.patient; break;
    case _intent_plan:
        if (c.sub_id == _plan_support)
            v = 0.35f * t.team;
        else if (c.sub_id == _plan_hunt || c.sub_id == _plan_push)
            v = 0.30f * t.bold - 0.10f * t.patient;
        else if (c.sub_id == _plan_investigate)
            v = 0.25f * t.bold - 0.20f * t.patient;
        break;
    }
    return clampf(v, -0.40f, 0.40f);
}

static bool bot_intent_allow_cover_enter(int abs_idx, long unit_index, long now_tick, float cur_shield, bool shy)
{
    const s_bot_intent_state &s = bot_intent_get(abs_idx, unit_index, now_tick);
    if (shy || cur_shield <= 0.12f)
        return true;
    return now_tick >= s.cover_cooldown_until;
}

static void bot_intent_on_cover_enter(int abs_idx, long unit_index, long now_tick)
{
    s_bot_intent_state &s = bot_intent_get(abs_idx, unit_index, now_tick);
    bot_intent_pause(s, abs_idx, now_tick);
    s.in_cover = true;
    s.cover_enter_tick = now_tick;
    s.cover_repick_after = now_tick + 35;
    s.cover_repick_count = 0;
    s.cur_kind = _intent_cover;
}

static void bot_intent_on_cover_exit(int abs_idx, long unit_index, long now_tick, bool failed_no_cover)
{
    s_bot_intent_state &s = bot_intent_get(abs_idx, unit_index, now_tick);
    s.in_cover = false;
    s.cover_cooldown_until = now_tick + (failed_no_cover ? 90 : 60);
    if (s.cur_kind == _intent_cover)
        s.cur_kind = _intent_none;
}

// Gates cover repicks so a bot behind a pillar/corner doesn't ping-pong between two spots every 0.5 s.
static bool bot_intent_allow_cover_repick(int abs_idx, long unit_index, long now_tick, bool has_cover, bool exposed,
    bool *out_give_up)
{
    *out_give_up = false;
    s_bot_intent_state &s = bot_intent_get(abs_idx, unit_index, now_tick);
    if (!has_cover) {
        s.cover_repick_after = now_tick + 35;
        return true;
    }
    if (!exposed)
        return false;
    if (now_tick < s.cover_repick_after)
        return false;
    if (s.cover_repick_count >= 2) {
        *out_give_up = true;
        return false;
    }
    s.cover_repick_count++;
    s.cover_repick_after = now_tick + 35;
    return true;
}

// Unified scored intent arbiter: chooses one winning intent from `cands[0..count-1]` using utility scoring,
// commitment hysteresis, anti-reversal damping, and immediate emergency interrupts.
// Centi-utility values preserve the individual score adjustments without storing the bot's name.
struct s_diag_option { unsigned char kind, flags; short base, leaning, score; };
static bool diag_want_intent();
static void diag_intent(int slot, int tick, const real_point3d &pos, const real_vector3d &v,
    const s_diag_option *options, int n, int selected, int best, int reason, const s_bot_intent_cand &winner);

static bool bot_intent_decide(int abs_idx, long unit_index, long now_tick, const real_point3d &my_pos,
    const real_vector3d &my_vel, bool carried, int task_kind, bool just_stuck, bool emergency_interrupt,
    const s_bot_intent_cand *cands, int count, s_bot_intent_cand *out_win, float *evaluated)
{
    if (count <= 0)
        return false;
    s_bot_intent_state &s = bot_intent_get(abs_idx, unit_index, now_tick);

    bool carry_changed = (carried != s.last_carried);
    bool task_changed_urg = (task_kind != s.last_task_kind &&
        (task_kind == _bot_task_carry || task_kind == _bot_task_take || task_kind == _bot_task_stand));
    s.last_carried = carried;
    s.last_task_kind = task_kind;
    s_bot_temper temper;
    bot_char_temper(abs_idx, &temper);
    // How long it sticks with something is partly who it is (56 to 94 ticks, round the usual 75).
    const long firm = (long)(75.0f * (1.0f + 0.25f * temper.patient));

    // Check whether our currently committed travel/hold intent is still active, arrived, or stalled.
    bool cur_valid = (s.cur_kind != _intent_none);
    bool cur_stalled = false;
    bool cur_arrived = false;
    if (cur_valid) {
        if (!s.cur_holding) {
            float d = vec_dist(my_pos, s.cur_pos);
            cur_arrived = (vec_dist_2d(my_pos, s.cur_pos) < 1.8f && fabsf(my_pos.z - s.cur_pos.z) < 1.6f);
            if (d < s.best_dist - 0.7f) {
                s.best_dist = d;
                s.progress_tick = now_tick;
            }
            // Waiting on purpose (for a teammate, a screen or a lift) is not failing to get there.
            const s_bot_brain &b = g_brains[abs_idx & 15];
            const bool waiting = (now_tick < b.regroup_until_tick || now_tick < b.motion.response.wait_until ||
                b.leap_kind == _nav_special_lift);
            if (waiting || vec_dist(my_pos, s.ground_pos) > 3.0f) {
                s.ground_pos = my_pos;
                s.ground_tick = now_tick;
            }
            const long no_nearer = now_tick - s.progress_tick;
            const bool standstill = (no_nearer >= 85 && now_tick - s.ground_tick >= 85);
            cur_stalled = (standstill || no_nearer >= 300);
            // Got nowhere at all on something it need not do: let something else have a turn.
            if (standstill && !cur_arrived && s.cur_kind >= _intent_pickup && s.cur_kind != _intent_hold) {
                s.setback_kind = s.cur_kind;
                s.setback_pos = s.cur_pos;
                s.setback_until = now_tick + 150;
            }
        }
        if (just_stuck || cur_stalled || carry_changed || task_changed_urg || emergency_interrupt)
            cur_valid = false;
    }

    // The fight or the dash to cover is over: one look at what it was doing before.
    int resume = -1;
    if (s.paused.kind != _intent_none) {
        bool interrupted = emergency_interrupt;
        for (int i = 0; i < count && !interrupted; i++)
            interrupted = bot_intent_is_interruption(cands[i].kind);
        if (carry_changed || task_changed_urg) {
            bot_intent_drop_paused(s, abs_idx, now_tick, 3);
        } else if (now_tick - s.paused.tick > 360) {
            bot_intent_drop_paused(s, abs_idx, now_tick, 1);
        } else if (!interrupted) {
            if (s.paused.free_tick == 0)
                s.paused.free_tick = now_tick;
            for (int i = 0; i < count && resume < 0; i++) {
                const s_bot_intent_cand &c = cands[i];
                if (c.kind != s.paused.kind)
                    continue;
                const bool same_spot = (vec_dist_2d(c.target, s.paused.pos) < 5.0f &&
                    fabsf(c.target.z - s.paused.pos.z) < 2.5f);
                // (A carrier being escorted moves: the same job is the same goal wherever he has got to.)
                if (same_spot || (c.kind == _intent_objective && c.sub_id == s.paused.sub_id))
                    resume = i;
            }
            if (resume >= 0) {
                int why = just_stuck ? 5
                    : bot_intent_paused_invalid(s.paused, abs_idx, now_tick, my_pos, cands[resume].target);
                // (The task may be most of a second old. Have it worked out again next tick, not some time later.)
                if (s.paused.kind == _intent_objective)
                    g_brains[abs_idx & 15].task_tick = now_tick;
                if (why != 0) {
                    bot_intent_drop_paused(s, abs_idx, now_tick, why);
                    resume = -1;
                }
            } else if (now_tick - s.paused.free_tick > 15) {
                bot_intent_drop_paused(s, abs_idx, now_tick, 2); // nothing offers it any more
            }
        }
    }

    // Current horizontal movement direction for anti-180-deg reversal damping (only outside active combat).
    float vspd = sqrtf(my_vel.i * my_vel.i + my_vel.j * my_vel.j);
    float vdx = (vspd > 0.65f) ? (my_vel.i / vspd) : 0.0f;
    float vdy = (vspd > 0.65f) ? (my_vel.j / vspd) : 0.0f;

    s_diag_option diag[13];
    const bool diagnosing = diag_want_intent() && count <= 13;
    int best_idx = -1;
    float best_eval = -1e9f;
    for (int i = 0; i < count; i++) {
        const s_bot_intent_cand &c = cands[i];
        float leaning = bot_intent_leaning(temper, c);
        float eval = c.score + leaning;
        if (i == resume)
            eval += 1.25f; // (as if it had never been interrupted)
        if (!c.emergency && c.kind == s.setback_kind && now_tick < s.setback_until &&
            vec_dist(c.target, s.setback_pos) < 3.0f)
            eval -= 1.0f;

        // Commitment hysteresis bonus for staying with our current intent (prevents ping-ponging!).
        if (cur_valid && !cur_arrived) {
            bool same_kind = (c.kind == s.cur_kind);
            bool same_sub = (c.sub_id == s.cur_sub_id);
            bool same_spot = (vec_dist_2d(c.target, s.cur_pos) < 4.5f);
            if (same_kind && (same_sub || same_spot || c.kind == _intent_engage || c.kind == _intent_objective)) {
                long age = now_tick - s.commit_tick;
                // Strong lock during the first 2.5s or so, softer stickiness for as long again.
                float bonus = (age < firm) ? 1.25f : ((age < 2 * firm) ? 0.65f : 0.30f);
                if (c.kind == _intent_hold)
                    bonus += 0.35f; // don't break a good vantage hold for minor noise
                eval += bonus;
            }
        }

        // Anti-reversal damping: out-of-combat non-emergency candidates that whip > 120 deg behind our
        // current stride must beat our current path by a clear margin so bots don't ping-pong 180 deg!
        // (A fight turns a bot round. Turning back to what it was doing is not a change of mind.)
        if (i != resume && !c.emergency && !c.holding && vspd > 0.65f &&
            c.kind >= _intent_pickup && c.kind != _intent_engage && c.kind != _intent_cover)
        {
            float tx = c.target.x - my_pos.x, ty = c.target.y - my_pos.y;
            float td = sqrtf(tx * tx + ty * ty);
            if (td > 3.0f) {
                float dot = (tx * vdx + ty * vdy) / td;
                if (dot < -0.50f) // > 120 deg reversal
                    eval -= 0.90f;
                else if (dot < 0.0f) // 90..120 deg sharp turn
                    eval -= 0.30f;
            }
        }

        if (diagnosing) {
            diag[i] = {(unsigned char)c.kind, (unsigned char)((c.emergency ? 1 : 0) | (i == resume ? 2 : 0)),
                (short)clampf(c.score * 100, -32767, 32767), (short)clampf(leaning * 100, -32767, 32767),
                (short)clampf(eval * 100, -32767, 32767)};
        }
        if (bot_play_log_on() && abs_idx>=0 && abs_idx<16) {
            auto &f=g_record_current[abs_idx];
            if (f.tick==now_tick && f.unit==unit_index && f.candidate_count<13)
                f.options[f.candidate_count++]={c.kind,c.score,leaning,eval};
        }
        if (evaluated) evaluated[i]=eval;
        if (eval > best_eval) {
            best_eval = eval;
            best_idx = i;
        }
    }

    if (best_idx < 0)
        return false;

    const s_bot_intent_cand &win = cands[best_idx];

    // If we are still within our short non-combat stride commitment window and the new winner is NOT
    // an emergency / combat / cover / objective upgrade, keep gliding smoothly toward our committed spot.
    if (best_idx != resume && cur_valid && !cur_arrived && !win.emergency &&
        s.cur_kind >= _intent_pickup && win.kind >= _intent_pickup &&
        now_tick < s.commit_until && win.kind != s.cur_kind)
    {
        // Only preempt mid-stride if the new candidate is genuinely much better (+1.1 utility).
        bool found_cur = false;
        int retained = -1;
        float cur_score = -1e9f;
        for (int i = 0; i < count; i++) {
            if (cands[i].kind == s.cur_kind &&
                (cands[i].sub_id == s.cur_sub_id || vec_dist_2d(cands[i].target, s.cur_pos) < 4.5f))
            {
                found_cur = true;
                retained = i;
                cur_score = cands[i].score;
                *out_win = cands[i];
                break;
            }
        }
        if (found_cur && win.score < cur_score + 1.10f) {
            if (diagnosing) diag_intent(abs_idx, now_tick, my_pos, my_vel, diag, count, retained, best_idx, 2, *out_win);
            s.cur_pos = out_win->target;
            s.cur_mode = out_win->mode;
            s.cur_holding = out_win->holding;
            s.cur_task = bot_intent_task_now(abs_idx);
            if (resume >= 0)
                bot_intent_drop_paused(s, abs_idx, now_tick, 7);
            return true;
        }
    }

    if (bot_intent_is_interruption(win.kind)) {
        if (!cur_arrived && !cur_stalled && !just_stuck && !carry_changed && !task_changed_urg)
            bot_intent_pause(s, abs_idx, now_tick);
    } else if (resume >= 0) {
        // One look only: it is either back on it now or has found something better.
        if (best_idx == resume) {
            tele_event(now_tick, abs_idx, "intresume", s.paused.kind, now_tick - s.paused.tick);
            s.paused.kind = _intent_none;
        } else {
            bot_intent_drop_paused(s, abs_idx, now_tick, 7);
        }
    }

    *out_win = win;
    bool same_as_cur = (win.kind == s.cur_kind &&
        (win.sub_id == s.cur_sub_id || vec_dist_2d(win.target, s.cur_pos) < 4.5f));
    if (diagnosing)
        diag_intent(abs_idx, now_tick, my_pos, my_vel, diag, count, best_idx, best_idx,
                    best_idx == resume ? 3 : !same_as_cur ? 1 : cur_stalled ? 4 : 0, win);
    if (!same_as_cur || cur_arrived || !cur_valid) {
        s.cur_kind = win.kind;
        s.cur_sub_id = win.sub_id;
        s.cur_pos = win.target;
        s.cur_mode = win.mode;
        s.cur_holding = win.holding;
        s.commit_tick = now_tick;
        s.commit_until = now_tick + firm + (win.holding ? 15 : 0); // about 2.5..3.0s
        s.best_dist = vec_dist(my_pos, win.target);
        s.progress_tick = now_tick;
        s.ground_pos = my_pos;
        s.ground_tick = now_tick;
    } else {
        // (The target has moved: how near it got to where that used to be means nothing.)
        if (vec_dist(win.target, s.cur_pos) > 1.0f)
            s.best_dist = vec_dist(my_pos, win.target);
        s.cur_pos = win.target;
        s.cur_mode = win.mode;
        s.cur_holding = win.holding;
    }
    s.cur_task = bot_intent_task_now(abs_idx);
    return true;
}
