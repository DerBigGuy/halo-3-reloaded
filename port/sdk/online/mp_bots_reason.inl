// Per-player reasoning. No engine reads, RNG, allocation or mutations of other players.
// A proposal isn't support. Only an accepted response with observable progress counts.
enum e_brain_message { bm_idle, bm_request, bm_accept, bm_decline, bm_moving,
    bm_arrived, bm_cancel, bm_complete, bm_refer };
enum e_brain_advice { ba_task=1, ba_lane=2, ba_converge=4, ba_priority=8 };
struct s_brain_refusal { long unit, until; };
struct s_brain_signal {
    int kind, peer, goal, task, predicted, evidence;
    long unit, peer_unit, sent, since, progress, cooldown;
    int side;
    float best;
    s_brain_refusal refused[16];
    int referral, relief;
    long last_need, duty_object, relief_unit, referral_unit;
    bool can_hold, unavailable, local_only;
    real_point3d position, destination;
};
struct s_brain_view {
    long now, unit;
    int self, side, task;
    bool need, protected_job, busy, blocked, contact, weak, armed, escaping;
    bool flexible, local_guard;
    long duty_object;
    float vitality, odds, team, bold, urgency, cover_seconds;
    real_point3d position, destination;
    // Negative distance means unavailable (including opponents and humans).
    float distance[16];
};
struct s_brain_answer {
    s_brain_signal signal;
    bool assist, supported;
    int split_with;
    float cover_delta, fight_delta, assist_score;
};
static bool reason_reply(int kind)
{
    return kind == bm_accept || kind == bm_moving || kind == bm_arrived;
}
static bool reason_fresh(const s_brain_signal &m, long now)
{
    return m.unit != 0 && now > m.sent && now - m.sent <= 3;
}
static int reason_advice(float mine, float suggested, bool critical, bool primary,
    int mine_weight, int suggested_weight, int duplicates, float team,
    bool wide=false, bool join=false, bool aligned=false, float strategic_fit=0.f)
{
    // Independent pieces. Retain a compatible approach or urgency without
    // inheriting the offer's destination, object handle or duty reservation.
    int parts=0;
    if (mine>=0 && aligned) {
        if (wide) parts|=ba_lane;
        if (join) parts|=ba_converge;
        if (primary || suggested_weight>mine_weight) parts|=ba_priority;
    }
    if (suggested < 0) return parts;
    if (mine < 0) return ba_task;
    // Keep a nearer, unclaimed objective when a related non-critical offer
    // already gives us a useful route or timing adjustment.
    if (parts && !duplicates && !critical && mine_weight>=2 && mine+2.f<suggested)
        return parts;
    // A distant routine recommendation can lose to a nearby uncovered job.
    float delta = 0.85f + strategic_fit + team * 0.45f + (primary ? 2.0f : 0.0f) + (critical ? 3.f : 0.f)
        + (suggested_weight - mine_weight) * 0.7f + 1.3f * duplicates;
    return delta >= (suggested - mine) * 0.11f ? ba_task : parts;
}
static s_brain_answer reason_decide(const s_brain_view &v, const s_brain_signal *in)
{
    s_brain_answer a = {};
    auto &out = a.signal;
    out.unit=v.unit; out.side=v.side; out.sent=v.now; out.peer=-1;
    out.position=v.position; out.destination=v.destination; out.task=v.task;
    a.split_with=-1;
    const auto &old=in[v.self];
    bool keep=reason_fresh(old,v.now) && old.unit==v.unit && old.side==v.side;
    out.referral=out.relief=-1;
    out.duty_object=v.duty_object;
    if (keep) {
        out.cooldown=old.cooldown;
        for (int i=0;i<16;i++) out.refused[i]=old.refused[i];
    }
    out.last_need=v.need?v.now:(keep?old.last_need:0);
    auto available=[&](int i) {
        return v.side>=0 && v.side<16 && i>=0 && i<16 && i!=v.self && v.distance[i]>=0 &&
            reason_fresh(in[i],v.now) && in[i].side==v.side;
    };
    auto send=[&](int kind,int peer) {
        out.kind=kind; out.peer=peer; out.peer_unit=in[peer].unit;
        out.since=v.now; out.progress=v.now; out.best=v.distance[peer];
    };
    const int peer=keep?old.peer:-1;
    bool linked=available(peer) && old.peer_unit==in[peer].unit;
    auto addressed=[&](int i) {return in[i].peer==v.self && in[i].peer_unit==v.unit;};
    bool ready=!v.busy && !v.blocked && !v.need && v.armed && v.vitality>0.32f && !v.escaping;
    // A guard or escort can hand over only to a player already on the same
    // duty, physically in place and executing it. Lower slot stays if both
    // get requests. Never transfer a carrier, disarm or return this way.
    out.can_hold=v.flexible && ready && vec_dist_sq(v.position,v.destination)<16.f;
    int relief=-1;
    if (v.flexible && ready) for (int i=0;i<16;i++) {
        const auto &m=in[i];
        if (available(i) && m.can_hold && (m.goal==_intent_objective || m.goal==_intent_hold) && m.task==v.task &&
            m.duty_object==v.duty_object && vec_dist_sq(m.destination,v.destination)<9.f &&
            vec_dist_sq(m.position,v.destination)<16.f && m.kind==bm_idle &&
            (i<v.self || !out.can_hold)) {
            relief=i; break;
        }
    }
    bool covering=false;
    if (out.can_hold) for (int i=0;i<16;i++) {
        const auto &m=in[i];
        if (!available(i) || m.task!=v.task || m.duty_object!=v.duty_object) continue;
        if (m.relief==v.self && m.relief_unit==v.unit) covering=true;
        // Also protect against simultaneous requests on the first handoff tick.
        if ((m.evidence&2) && (!m.can_hold || i>v.self) &&
            vec_dist_sq(v.position,m.destination)<16.f) covering=true;
    }
    bool free_to_help=ready && !covering && (!v.protected_job || relief>=0);
    // Advertise availability on the previous-tick board. An anchor can
    // still cover a caller inside its post without giving up that post.
    out.local_only=!free_to_help && ready && v.local_guard && out.can_hold;
    out.unavailable=!free_to_help && !out.local_only;
    auto can_answer=[&](int i) {
        return free_to_help || (out.local_only && v.distance[i]<=6.f &&
            vec_dist_sq(in[i].position,v.destination)<=12.25f);
    };
    auto candidate=[&](int i) {
        return available(i) && in[i].kind==bm_idle && in[i].cooldown<=v.now &&
            !in[i].unavailable && (!in[i].local_only || (v.distance[i]<=6.f &&
                vec_dist_sq(v.position,in[i].destination)<=12.25f)) &&
            v.distance[i]<=19.f && !(in[i].evidence & (1|4|8|16|32|64)) &&
            !(out.refused[i].unit==in[i].unit && out.refused[i].until>v.now);
    };
    auto retry=[&](int failed) {
        out.refused[failed]={in[failed].unit,v.now+150};
        send(bm_cancel,failed);
        out.cooldown=v.now+3;
        int next=in[failed].referral;
        if (in[failed].kind==bm_refer && candidate(next) && in[next].unit==in[failed].referral_unit) {
            out.referral=next;
            out.referral_unit=in[next].unit;
        }
    };
    if (keep && !linked && (old.kind==bm_request || reason_reply(old.kind))) {
        out.kind=bm_cancel; out.peer=old.peer; out.peer_unit=old.peer_unit;
        out.cooldown=v.now+10;
    } else if (linked && old.kind==bm_request) {
        bool reply=addressed(peer);
        // A short break in sight needn't recall a teammate already en route.
        bool coming=reply && in[peer].kind==bm_moving;
        if ((!v.need && v.now-out.last_need>(coming?36:12)) || (reply && in[peer].kind==bm_arrived)) {
            send(bm_complete,peer); out.cooldown=v.now+45;
        } else if (v.now-old.since>(coming?270:120) || (!reply && v.now-old.since>6) ||
            (reply && (in[peer].kind==bm_decline || in[peer].kind==bm_cancel ||
                       in[peer].kind==bm_refer || in[peer].kind==bm_request))) {
            retry(peer);
        } else {
            send(bm_request,peer); out.since=old.since;
            a.supported=reply && in[peer].kind==bm_moving && v.distance[peer]<8.0f;
        }
    } else if (linked && reason_reply(old.kind)) {
        if (addressed(peer) && in[peer].kind==bm_complete) {
            send(bm_complete,peer); out.cooldown=v.now+10;
        } else if (!addressed(peer) || in[peer].kind!=bm_request || !can_answer(peer) ||
            v.now-old.progress>45 || v.now-old.since>(old.kind==bm_moving?270:120)) {
            send(bm_cancel,peer); out.cooldown=v.now+30;
        } else {
            bool closer=v.distance[peer]+0.45f<old.best;
            send(v.distance[peer]<3.5f?bm_arrived:closer || old.kind==bm_moving?bm_moving:bm_accept,peer);
            out.since=old.since;
            if (!closer) {out.best=old.best; out.progress=old.progress;}
        }
    } else if (v.now>=out.cooldown) {
        int caller=-1, helper=-1;
        float best=1e9f;
        for (int i=0;i<16;i++) if (available(i)) {
            if (addressed(i) && in[i].kind==bm_request &&
                (caller<0 || (can_answer(i)!=can_answer(caller) ? can_answer(i) :
                    v.distance[i]<v.distance[caller]))) caller=i;
            if (!candidate(i)) continue;
            float cost=v.distance[i]+(v.task && in[i].task==v.task?0.0f:2.0f);
            if (in[i].evidence&2) cost+=22.f;
            if (keep && old.referral==i && old.referral_unit==in[i].unit) cost-=3.f;
            if (cost<best) {best=cost; helper=i;}
        }
        if (caller>=0) {
            send(can_answer(caller)?bm_accept:bm_decline,caller);
            if (!can_answer(caller)) {
                out.cooldown=v.now+30;
                if (helper>=0 && !(in[helper].evidence&2)) {
                    out.kind=bm_refer;
                    out.referral=helper; out.referral_unit=in[helper].unit;
                }
            }
        }
        else if (v.need && helper>=0) send(bm_request,helper);
    } else if (keep) {
        out.referral=old.referral; out.referral_unit=old.referral_unit;
    }
    a.assist=reason_reply(out.kind) && out.kind!=bm_arrived;
    if (a.assist && v.protected_job && relief>=0) {
        out.relief=relief; out.relief_unit=in[relief].unit;
    }
    // For the same destination, one player yields the direct approach. Stable
    // tie-breaking keeps both players from repeatedly swapping lanes.
    if (out.kind==bm_idle && !v.protected_job && !v.busy && !v.escaping && v.task)
        for (int i=0;i<v.self;i++) if (available(i) && in[i].goal==_intent_objective &&
            in[i].task==v.task && vec_dist_sq(in[i].destination,v.destination)<9.f) {
            a.split_with=i;
            break;
        }
    if (a.assist) {
        const auto &request=in[out.peer];
        float urgency=(request.evidence&32?0.9f:0.f)+(request.evidence&2?0.6f:0.f);
        a.assist_score=7.6f+v.team*0.8f+v.urgency*0.45f-v.distance[out.peer]*0.06f+urgency;
        // Prefer reachable help over routine travel. Keep a promise while
        // making progress, but never promote it to an emergency.
        if (v.distance[out.peer]<=10.f) a.assist_score+=1.35f;
        if (keep && reason_reply(old.kind) && old.peer==out.peer)
            a.assist_score+=out.kind==bm_moving ? 1.2f : .65f;
    }
    // Time exposed is an estimate, not a probability of dying. Don't surrender a
    // safe exit for a speculative trade or assume a distant promise protects us.
    if (v.contact && v.escaping && v.armed && !v.protected_job && v.vitality<0.35f) {
        float window=0.35f+1.6f*v.vitality+0.45f*v.odds+(a.supported?0.35f:0.0f);
        if (v.cover_seconds>=0 && v.cover_seconds<=window) a.cover_delta=0.8f;
        else if ((v.cover_seconds<0 || v.cover_seconds>window+0.5f) &&
            (v.weak || (v.side>=0 && v.odds>0.38f) || a.supported)) {
            a.cover_delta=-1.8f;
            a.fight_delta=0.65f+0.35f*v.bold+(v.weak?0.45f:0.0f);
        }
    }
    out.evidence=(v.need?1:0) | (v.protected_job?2:0) | (v.busy?4:0) | (v.blocked?8:0) |
        (v.escaping?16:0) | (v.vitality<=0.32f?32:0) | (!v.armed?64:0) | (a.supported?128:0);
    return a;
}

// A request can be accepted by the social policy and still lose to an
// emergency during movement arbitration. Never publish that as a promise.
static void reason_commit(s_brain_answer &answer,const s_brain_signal &old,
    int winner,int predicted,long now)
{
    auto &s=answer.signal;
    s.goal=winner;
    s.predicted=predicted;
    if (answer.assist && predicted!=_intent_support) {
        s.relief=-1; s.relief_unit=0;
        s.kind=old.kind==bm_accept || old.kind==bm_moving ? bm_cancel : bm_decline;
        s.cooldown=now+30;
    }
}
