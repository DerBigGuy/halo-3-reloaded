// Persistent purpose, current method, immediate intent. Pure per-bot policy.
// Time is in simulation ticks. No engine pointers, world queries or RNG.
enum e_long_goal { lg_none, lg_pressure, lg_protect, lg_recover, lg_deliver, lg_control, lg_enable };
enum e_method { mt_none, mt_advance, mt_flank, mt_guard, mt_screen, mt_intercept,
    mt_regroup, mt_secure, mt_search, mt_reposition };
enum e_revision { rv_continue, rv_start, rv_respawn, rv_objective, rv_deadline,
    rv_blocked, rv_review, rv_pause, rv_resume, rv_team, rv_progress, rv_score };
struct s_horizon {
    int pending_goal;
    long pending_since;
    long carried_object;
    long owner, unit, next_review, strategy_since, method_since, progress, pause_since, last_failure;
    int side, goal, method, action, revision, phase, task, key, subject, failures, score;
    long object;
    float best;
    bool carrying, late, paused, blocked, supporting, arrived, critical;
    real_point3d anchor;
};
struct s_strategy_input {
    bool regrab, urgent;
    long owner, unit, now;
    int side, phase, score;
    bool objective, carrying, late, home_risk, defending, teammate_carrying;
    float urgency, team, bold, patient;
};
struct s_method_input {
    long now, object;
    int task, key, subject, plan;
    bool fixed, attack, escort, hunt, guard, critical, crowded, wide, blocked, failed, arrived;
    float distance, flank, patient, risk;
    real_point3d destination;
};

static int horizon_strategy(s_horizon &s,const s_strategy_input &v)
{
    bool reset=!s.goal || s.owner!=v.owner || s.side!=v.side || v.now<s.strategy_since;
    if (reset) s={};
    bool spawn=!reset && s.unit!=v.unit;
    int why=reset?rv_start:spawn?rv_respawn:v.carrying!=s.carrying || v.phase!=s.phase?rv_objective:
        v.late!=s.late?rv_deadline:v.score!=s.score?rv_score:rv_continue;
    if (spawn) {
        // Preserve purpose, never inherit the previous body's destination or commitments.
        s.method=s.action=s.failures=0; s.paused=s.supporting=s.blocked=false;
        s.last_failure=0;
    }
    s.unit=v.unit; s.owner=v.owner; s.side=v.side;
    bool event=reset || v.phase!=s.phase || v.carrying!=s.carrying || v.late!=s.late || v.score!=s.score;
    // Check a disputed change continuously. The live task still sees every
    // pickup and drop, even while the broader purpose stays the same.
    if (event || s.pending_goal || v.now>=s.next_review || v.urgent ||
        (s.goal==lg_deliver && !v.carrying)) {
        int goal=lg_control;
        if (v.carrying || (!spawn && s.goal==lg_deliver && v.regrab)) goal=lg_deliver;
        else if (v.home_risk && v.defending) goal=lg_recover;
        else if (v.teammate_carrying && (v.team>-.25f || v.defending)) goal=lg_enable;
        else if (v.defending && !(v.late && v.urgency>.6f)) goal=lg_protect;
        else if (v.objective || v.bold>.35f) goal=lg_pressure;
        else if (v.team>.4f) goal=lg_enable;
        // First alarm, confirmed loss of possession and urgent saves bypass
        // the settling window. A runner briefly dropping an item does not.
        bool immediate=reset || v.carrying || s.goal==lg_deliver || v.score!=s.score ||
            v.late!=s.late || (goal==lg_recover && (v.urgent || !s.phase));
        if (goal==s.goal) s.pending_goal=0;
        else if (!immediate && (event || s.pending_goal || v.now-s.strategy_since>=900+300*v.patient || s.failures>=2)) {
            if (s.pending_goal!=goal) {
                s.pending_goal=goal;
                s.pending_since=v.now;
            }
            immediate=v.now-s.pending_since>=75;
        }
        if (goal!=s.goal && immediate) {
            s.pending_goal=0;
            s.goal=goal; s.strategy_since=v.now; s.method=0;
            if (!why) why=rv_review;
        }
        s.next_review=v.now+60;
        s.phase=v.phase; s.carrying=v.carrying; s.late=v.late; s.score=v.score;
    }
    s.revision=why;
    return why;
}

// A proposal is weighed against an incumbent only when both are still offered.
// Never reconstruct an old carrier, dropped object or area from memory.
static float horizon_fit(const s_horizon &s,int task,int key,bool defend,bool escort,bool attack)
{
    float fit=(s.goal==lg_protect || s.goal==lg_recover) && defend ? .85f :
        s.goal==lg_enable && escort ? .85f : s.goal==lg_pressure && attack ? .65f : 0.f;
    if (s.method && s.task==task && s.key==key && !s.failures) fit+=.7f;
    return fit;
}
static bool horizon_method(s_horizon &s,const s_method_input &v)
{
    bool changed=!s.method || s.task!=v.task || s.key!=v.key || s.subject!=v.subject ||
        s.object!=v.object || (v.fixed && vec_dist_sq(s.anchor,v.destination)>25.f);
    bool failure=!changed && ((v.blocked && !s.blocked) || v.failed) &&
        (!s.last_failure || v.now-s.last_failure>=45);
    s.blocked=v.blocked;
    if (changed) {
        s.task=v.task; s.key=v.key; s.subject=v.subject; s.object=v.object;
        s.anchor=v.destination; s.best=v.distance; s.progress=v.now;
        s.failures=0; s.last_failure=0;
        if (!s.revision) s.revision=rv_objective;
    } else if (v.arrived || v.distance+.8f<s.best) {
        s.best=v.distance; s.progress=v.now;
        if (v.arrived) s.failures=0;
    }
    if (failure) {
        s.last_failure=v.now;
        if (s.failures<3) ++s.failures;
        s.revision=rv_blocked;
    }
    long interval=360+(long)(120.f*v.patient);
    bool due=!s.paused && v.now-s.method_since>=interval;
    if (!changed && (v.arrived!=s.arrived || v.critical!=s.critical) && !s.revision) s.revision=rv_progress;
    s.arrived=v.arrived; s.critical=v.critical;
    if (!changed && !failure && !due && s.revision!=rv_progress && s.revision!=rv_deadline && s.revision!=rv_score &&
        s.revision!=rv_objective && s.revision!=rv_team) return false;
    int next=mt_advance;
    if (v.critical || s.carrying) next=mt_secure;
    else if (v.arrived || v.guard) next=mt_guard;
    else if (v.hunt) next=mt_intercept;
    else if (v.escort || v.plan==_plan_support) next=mt_screen;
    else if (v.plan==_plan_control) next=mt_secure;
    else if (v.plan==_plan_hunt || v.plan==_plan_investigate) next=mt_search;
    else if (v.plan==_plan_relocate) next=mt_reposition;
    else if (s.goal==lg_enable && !v.attack) next=mt_regroup;
    else if (s.goal==lg_control && !v.attack) next=mt_search;
    else if (v.wide || (v.distance>6 && !s.late && (v.crowded || v.risk+.5f*v.flank>.55f)))
        next=mt_flank;
    if (s.failures && !v.arrived && !v.critical)
        next=s.failures==1 && (failure?s.method!=mt_flank:s.method==mt_flank)?mt_flank:mt_reposition;
    bool revised=changed || next!=s.method || failure;
    if (revised && !s.revision) s.revision=rv_review;
    s.method=next; s.method_since=v.now;
    return revised;
}
static float horizon_bid(const s_horizon &s,int kind,int sub,bool emergency)
{
    if (!s.method || (emergency && (kind!=_intent_objective || s.critical))) return 0.f;
    if (kind==_intent_support) return s.goal==lg_enable?.85f:s.goal==lg_protect?-.3f:.2f;
    if (kind==_intent_objective && sub==s.task)
        return s.failures>=2?-.4f:(s.paused?.65f:.35f)+((s.goal==lg_pressure || s.goal==lg_deliver)?.35f:0.f);
    if (kind==_intent_plan) {
        if ((s.goal==lg_control && sub==_plan_control) || (s.goal==lg_enable && sub==_plan_support) ||
            (s.goal==lg_pressure && sub==_plan_push)) return 1.f;
        if (s.method==mt_reposition && sub==_plan_relocate) return .9f;
    }
    if ((kind==_intent_chase || kind==_intent_action) &&
        (s.method==mt_guard || s.method==mt_screen || s.method==mt_secure)) return -1.25f;
    return 0.f;
}
static bool horizon_finish(s_horizon &s,int action,long now)
{
    bool interrupt=action==_intent_engage || action==_intent_cover || action==_intent_board ||
        action==_intent_support;
    bool log=s.action!=action || s.revision!=rv_continue;
    if (interrupt && !s.paused) {
        s.pause_since=now;
        if (!s.revision) s.revision=rv_pause;
    } else if (!interrupt && s.paused) {
        if (!s.revision) s.revision=rv_resume;
        if (s.pause_since>=s.method_since) {
            long elapsed=now-s.pause_since;
            s.method_since+=elapsed<240?elapsed:240;
        }
    }
    s.paused=interrupt; s.action=action;
    return log;
}
static int horizon_bits(const s_horizon &s)
{
    // High bits previously unused in the local recorder state word.
    return (s.goal<<16)|(s.method<<20)|(s.revision<<24)|(s.paused?1<<28:0);
}
