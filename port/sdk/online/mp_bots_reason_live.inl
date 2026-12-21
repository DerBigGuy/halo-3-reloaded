// 2 active (the default). HALO3_BOT_BRAIN picks another for comparisons, fixed for the
// lifetime of the process: 0 legacy, 1 shadow (no extra task chooser or RNG calls).
static int reason_mode()
{
    static int mode=-1;
    if (mode<0) {
        const char *v=getenv("HALO3_BOT_BRAIN");
        mode=v && (v[0]=='0'||v[0]=='1') && !v[1] ? v[0]-'0' : 2;
    }
    return mode;
}
static s_brain_signal g_reason_read[16], g_reason_write[16];
static s_horizon g_horizon[16];
static long g_reason_round=-1;
static void reason_tick(long now,bool reset)
{
    if (!reason_mode()) return;
    if (reset || g_reason_round!=g_world.round_start_tick) {
        memset(g_reason_write,0,sizeof(g_reason_write));
        memset(g_horizon,0,sizeof(g_horizon));
        g_reason_round=g_world.round_start_tick;
    }
    for (int p=0;p<16;p++) {
        const auto &m=g_obj_players[p];
        const auto &sig=g_reason_write[p];
        g_reason_read[p]=m.present && m.alive && m.bot && sig.unit==m.unit &&
            sig.side==m.side && reason_fresh(sig,now) ? sig : s_brain_signal{};
    }
}
// Optimistic travel cost in world units. Keep an unknown map distinct from a known disconnection.
static float reason_distance(int p,const real_point3d &from,const real_point3d &to,long now)
{
    float d=vec_dist(from,to);
    if (!places_ready()) return d;
    int a=g_pic_player_place[p], b=picture_place_of_pos(to);
    if (a<0 || b<0 || a>=g_places.count || b>=g_places.count || a==b) return d;
    float walk=g_places.walk[a][b];
    if (walk>1e28f || now<g_pic_noway_until[p][b]) return -1;
    return walk>d ? walk : d;
}
static bool reason_take_advice(int p,s_bot_task &mine,const s_bot_task &offer,
    const real_point3d &here,long now,float team)
{
    int claimed=0;
    for (const auto &m:g_reason_read)
        if (m.side==g_obj_players[p].side && m.unit && m.unit!=g_obj_players[p].unit &&
            m.task==mine.kind && m.goal==_intent_objective && vec_dist(m.destination,mine.pos)<3.f)
            claimed++;
    int role=g_director.order[p].role;
    bool critical=role==_dir_defuse || role==_dir_return;
    float proposal=reason_distance(p,here,offer.pos,now);
    float own=mine.kind==_bot_task_none?-1:reason_distance(p,here,mine.pos,now);
    bool wide=role==_dir_flank || role==_dir_cutoff || (role==_dir_search && g_director.order[p].slot!=0);
    bool join=role==_dir_support || role==_dir_help || role==_dir_screen;
    // Same objective area or heading. Don't turn a distant unrelated emergency
    // into a reason to rush the bot's existing job.
    float separation=vec_dist(mine.pos,offer.pos);
    float a=vec_dist(here,mine.pos), b=vec_dist(here,offer.pos);
    bool aligned=separation<6.f || (a>4.f && b>4.f && a*a+b*b-separation*separation>1.4f*a*b);
    auto fit=[&](const s_bot_task &task) {
        return horizon_fit(g_horizon[p],task.kind,task.key,
            task.kind==_bot_task_guard || task.kind==_bot_task_hunt || task.kind==_bot_task_stand,
            task.kind==_bot_task_escort,task.kind==_bot_task_take || task.kind==_bot_task_hunt);
    };
    int parts=reason_advice(own,proposal,critical,team_primary(role),mine.weight,offer.weight,
        claimed,team,wide,join,aligned,critical?0.f:fit(offer)-fit(mine));
    if (separation>=6.f || proposal<0) parts&=~ba_priority;
    bool take=(parts&ba_task)!=0;
    if (!take) mine.advice=(unsigned char)parts;
    // The next allocation can try a different volunteer. The board is read
    // only on the next shared tick and this player owns just its relief slot.
    int side=g_obj_players[p].side;
    if (!take && side>=0 && side<16) {
        auto &plan=g_director.strategy[side].plan;
        const auto &job=plan.jobs[p];
        if (plan.active && job.unit==g_obj_players[p].unit && job.order.role==role)
            plan.relief[p]={role,job.unit,job.object,now+90};
    }
    tele_event(now,p,"advice",role,parts);
    return take;
}
static void reason_publish(int p,s_brain_answer answer,int winner,int predicted,long now,bool live)
{
    auto &s=answer.signal;
    const auto &old=g_reason_read[p];
    reason_commit(answer,old,winner,predicted,now);
    bool exchange=s.kind!=old.kind || s.peer!=old.peer || old.peer_unit!=s.peer_unit;
    if (exchange || !old.unit || ((s.evidence^old.evidence)&128)) {
        tele_event(now,p,live?"brain":"shadow",s.kind,s.peer);
        tele_event(now,p,"reason",s.evidence,(long)(answer.assist_score*100.f));
    }
    if (s.kind==bm_refer && exchange) tele_event(now,p,"refer",s.peer,s.referral);
    if ((old.unit || s.relief>=0) && (s.relief!=old.relief || s.relief_unit!=old.relief_unit))
        tele_event(now,p,"handoff",s.relief,s.peer);
    if (exchange || s.goal!=old.goal || !old.unit || s.predicted!=old.predicted || s.task!=old.task) {
        tele_event(now,p,"priority",winner,s.task);
        if (!live) tele_event(now,p,"compare",winner,predicted);
    }
    g_reason_write[p]=s;
}
