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
static bool bot_intent_decide(int abs_idx, long unit_index, long now_tick, const real_point3d &my_pos,
    const real_vector3d &my_vel, bool carried, int task_kind, bool just_stuck, bool emergency_interrupt,
    const s_bot_intent_cand *cands, int count, s_bot_intent_cand *out_win)
{
    if (count <= 0)
        return false;
    s_bot_intent_state &s = bot_intent_get(abs_idx, unit_index, now_tick);

    bool carry_changed = (carried != s.last_carried);
    bool task_changed_urg = (task_kind != s.last_task_kind &&
        (task_kind == _bot_task_carry || task_kind == _bot_task_take || task_kind == _bot_task_stand));
    s.last_carried = carried;
    s.last_task_kind = task_kind;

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
            cur_stalled = (now_tick - s.progress_tick >= 85);
        }
        if (just_stuck || cur_stalled || carry_changed || task_changed_urg || emergency_interrupt)
            cur_valid = false;
    }

    // Current horizontal movement direction for anti-180-deg reversal damping (only outside active combat).
    float vspd = sqrtf(my_vel.i * my_vel.i + my_vel.j * my_vel.j);
    float vdx = (vspd > 0.65f) ? (my_vel.i / vspd) : 0.0f;
    float vdy = (vspd > 0.65f) ? (my_vel.j / vspd) : 0.0f;

    int best_idx = -1;
    float best_eval = -1e9f;
    for (int i = 0; i < count; i++) {
        const s_bot_intent_cand &c = cands[i];
        float eval = c.score;

        // Commitment hysteresis bonus for staying with our current intent (prevents ping-ponging!).
        if (cur_valid && !cur_arrived) {
            bool same_kind = (c.kind == s.cur_kind);
            bool same_sub = (c.sub_id == s.cur_sub_id);
            bool same_spot = (vec_dist_2d(c.target, s.cur_pos) < 4.5f);
            if (same_kind && (same_sub || same_spot || c.kind == _intent_engage || c.kind == _intent_objective)) {
                long age = now_tick - s.commit_tick;
                // Strong lock during first 2.5s (75 ticks), softer stickiness up to 5s (150 ticks).
                float bonus = (age < 75) ? 1.25f : ((age < 150) ? 0.65f : 0.30f);
                if (c.kind == _intent_hold)
                    bonus += 0.35f; // don't break a good vantage hold for minor noise
                eval += bonus;
            }
        }

        // Anti-reversal damping: out-of-combat non-emergency candidates that whip > 120 deg behind our
        // current stride must beat our current path by a clear margin so bots don't ping-pong 180 deg!
        if (!c.emergency && !c.holding && vspd > 0.65f &&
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
    if (cur_valid && !cur_arrived && !win.emergency &&
        s.cur_kind >= _intent_pickup && win.kind >= _intent_pickup &&
        now_tick < s.commit_until && win.kind != s.cur_kind)
    {
        // Only preempt mid-stride if the new candidate is genuinely much better (+1.1 utility).
        bool found_cur = false;
        float cur_score = -1e9f;
        for (int i = 0; i < count; i++) {
            if (cands[i].kind == s.cur_kind &&
                (cands[i].sub_id == s.cur_sub_id || vec_dist_2d(cands[i].target, s.cur_pos) < 4.5f))
            {
                found_cur = true;
                cur_score = cands[i].score;
                *out_win = cands[i];
                break;
            }
        }
        if (found_cur && win.score < cur_score + 1.10f) {
            s.cur_pos = out_win->target;
            s.cur_mode = out_win->mode;
            s.cur_holding = out_win->holding;
            return true;
        }
    }

    *out_win = win;
    bool same_as_cur = (win.kind == s.cur_kind &&
        (win.sub_id == s.cur_sub_id || vec_dist_2d(win.target, s.cur_pos) < 4.5f));
    if (!same_as_cur || cur_arrived || !cur_valid) {
        s.cur_kind = win.kind;
        s.cur_sub_id = win.sub_id;
        s.cur_pos = win.target;
        s.cur_mode = win.mode;
        s.cur_holding = win.holding;
        s.commit_tick = now_tick;
        s.commit_until = now_tick + (win.holding ? 90 : 75); // 2.5..3.0s commitment window
        s.best_dist = vec_dist(my_pos, win.target);
        s.progress_tick = now_tick;
    } else {
        s.cur_pos = win.target;
        s.cur_mode = win.mode;
        s.cur_holding = win.holding;
    }
    return true;
}
