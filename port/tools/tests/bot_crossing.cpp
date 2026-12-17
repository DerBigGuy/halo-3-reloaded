// Standalone regression for the Narrows landing and route cursor, with synthetic floor queries.
#include <cassert>
#include <cstring>
#include <cmath>
#include <cstdio>
constexpr int NONE = -1;
struct real_point3d { float x,y,z; };
struct { int count,built_for_scenario; struct { int kind; real_point3d pos; } nodes[801]; } g_nav;
struct { bool ready; struct { int rect_count; } h; struct { int owner; } rects[2]; } g_surf;
static int surf_find_support(const real_point3d &p,float,float,float) { return p.z>60.75f?1:0; }
static bool surf_rect_alive(int) { return true; }
int g_nav_special_count=1;
struct s_bot_motion { int delays; };
void motion_delay_leg(s_bot_motion &m,int,int,long) { ++m.delays; }
float vec_dist_2d(real_point3d a,real_point3d b) { return hypotf(a.x-b.x,a.y-b.y); }
float vec_dist_sq(real_point3d a,real_point3d b) { float v=vec_dist_2d(a,b); return v*v+(a.z-b.z)*(a.z-b.z); }
float vec_dist(real_point3d a,real_point3d b) { return sqrtf(vec_dist_sq(a,b)); }
static void tele_event(long,long,const char*,long,long) {}
bool bot_map_has_link(...) { return true; }
void *nav_special_find(int,int) { return nullptr; }
static void leg_result(int,int,int,long,bool,int) {}
#include "../../sdk/online/mp_bots_crossing.inl"

int main()
{
    g_nav.count=801;
    g_surf.ready=true;
    g_surf.h.rect_count=2;
    g_surf.rects[1].owner=709;
    g_nav.nodes[31].pos={-2.66f,27.04f,60.90f};
    real_point3d depart={-.93f,25.16f,60.53f}, land={-1.33f,25.56f,60.90f};
    assert(vec_dist(land,g_nav.nodes[31].pos)>1.2f);
    motion_tx_track(1,45,3207,1,1,709,31,_motion_tx_hop,depart,land,true,depart,false);
    assert(motion_tx_committed(1,3207));
    assert(!motion_tx_surface_confirmed(*motion_tx_get(1),depart,true));
    assert(!motion_tx_surface_confirmed(*motion_tx_get(1),land,false));
    bool aborted=false,landed=false;
    s_bot_motion m={};
    motion_tx_validate(1,45,3208,false,1,1,land,true,m,&aborted,&landed);
    assert(landed && !aborted && !m.delays);
    short nodes[]={709,31,2};
    int idx=1,from=709;
    auto consume=[&](int tick,int len,int goal) {
        return motion_tx_consume_route(1,45,tick,nodes,len,&idx,&from,goal,nullptr,nullptr);
    };
    assert(consume(3208,2,31)==_motion_tx_consume_final_dest && from==-1);
    assert(consume(3208,2,31)==_motion_tx_consume_none);
    assert(motion_tx_anchor_node(1,45,3209,land)==31);
    int anchored=-1,forward[]={31,2};
    assert(motion_tx_should_anchor_to(1,45,3209,land,709,&anchored) && anchored==31);
    assert(motion_tx_route_reselects_recent(1,45,3209,land,709,forward,2,nullptr));
    assert(!motion_tx_route_reselects_recent(1,45,3209,land,31,forward+1,1,nullptr));
    motion_tx_discard_pending(1);
    assert(!motion_tx_track(1,45,3209,1,1,709,31,_motion_tx_hop,depart,land,true,land,true));
    assert(!motion_tx_recently_completed(1,45,3209,709,31,depart));
    assert(!motion_tx_recently_completed(1,46,3209,709,31,land));
    for (int len=2;len<=3;len++) {
        idx=1; from=709;
        motion_tx_note_completed(1,45,3210,709,31,_motion_tx_hop,depart,land,land,true);
        assert(consume(3210,len,2)==(len==2?_motion_tx_consume_final_replan:_motion_tx_consume_mid));
        assert(idx==2 && from==31);
    }
    int stalls=0;
    for (int tick=3300; tick<3500; ++tick) {
        int result=motion_stall_check(1,45,tick,tick>=3400,land,{5,5,60},709,31,nullptr,nullptr);
        if (tick<3400) assert(result==_motion_stall_none);
        if (result==_motion_stall_no_disp) ++stalls;
    }
    assert(stalls==1);
    // Repeated reports without moving should cause a detour. Real traversals
    // of the same short step should remain available after walking back.
    s_motion_tx tx={};
    tx.from_node=709; tx.to_node=31;
    tx.takeoff=depart; tx.land=land;
    for (int moving=0;moving<=1;moving++) {
        motion_stall_reset(1,45);
        tx.commit_pos=moving ? depart : land;
        for (int tick=3600;tick<=3650;tick+=50) {
            tx.commit_tick=tick-1;
            motion_stall_note_land(1,45,tick,tx,land);
        }
        int a,b;
        int result=motion_stall_check(1,45,3650,true,land,{5,5,60},709,31,&a,&b);
        if (moving) assert(result==_motion_stall_none);
        else assert(result==_motion_stall_false_success && a==709 && b==31);
    }
    // High climb (+1.08 wu) execution: alignment, no past-trap below landing, physics crouch-tuck
    // through apex, in-air steering, bounded backoff/retry and progress-aware bounded deadlines.
    g_nav.nodes[403].pos={0.0f,0.0f,60.00f};
    g_nav.nodes[565].pos={0.70f,0.0f,61.08f};
    real_point3d climb_take={0.0f,0.0f,60.00f}, climb_land={0.70f,0.0f,61.08f};
    s_motion_tx_phys phys=motion_tx_default_phys(1.0f,1.0f);
    s_motion_tx_exec ex={};
    motion_tx_clear(2);
    motion_tx_done_clear(2);
    motion_stall_reset(2,77);
    // Lateral approach aligns behind takeoff instead of jumping sideways.
    motion_tx_plan_exec(2,3995,_motion_tx_climb,climb_take,climb_land,{0.10f,0.85f,60.00f},0.0f,0.0f,true,0,0,phys,&ex);
    assert(!ex.want_jump && ex.aim_target.x<climb_take.x);
    // Forward of takeoff but still on the lower deck must still jump (never suppressed by `past`).
    motion_tx_plan_exec(2,3996,_motion_tx_climb,climb_take,climb_land,{0.45f,0.0f,60.00f},0.0f,0.0f,true,0,0,phys,&ex);
    assert(ex.want_jump && ex.in_takeoff_zone && !ex.committed && ex.aim_target.x>climb_land.x);
    // Entry remains uncommitted until the actual takeoff jump; mid-air crouch stays active past apex.
    motion_tx_track(2,77,4000,1.0f,1.0f,403,565,_motion_tx_climb,climb_take,climb_land,false,{0.10f,0.0f,60.00f},true,&phys);
    assert(motion_tx_get(2)->phase==_motion_tx_entry);
    motion_tx_note_jump(2,77,4000,{0.10f,0.0f,60.00f},&phys);
    assert(motion_tx_get(2)->phase==_motion_tx_commit && motion_tx_get(2)->attempts==1);
    assert(!motion_tx_want_crouch(2,4000,true));
    assert(motion_tx_want_crouch(2,4014,false));
    assert(motion_tx_want_crouch(2,4022,false));
    assert(motion_tx_want_crouch(2,4027,false));
    assert(!motion_tx_want_crouch(2,4027,true));
    // Closed-loop in-air steering corrects lateral drift while climbing and damps overshoot above deck.
    float wx=0.0f,wy=0.0f;
    assert(motion_tx_air_steer(*motion_tx_get(2),{0.35f,0.30f,60.85f},1.5f,1.0f,phys.run_speed,&wx,&wy) && wx>0.5f && wy<-0.3f);
    assert(motion_tx_air_steer(*motion_tx_get(2),{0.68f,0.0f,61.12f},2.0f,0.0f,phys.run_speed,&wx,&wy) && wx<-0.5f);
    // Missed attempt #1 jammed under the ledge triggers one bounded backoff, then attempt #2 lands.
    s_bot_motion m_retry={};
    for (int tick=4001;tick<=4020;++tick) {
        real_point3d p={0.35f,0.0f,60.00f+0.05f*(float)(tick-4000)};
        motion_tx_validate(2,77,tick,false,1.0f,1.0f,p,false,m_retry,&aborted,&landed,&phys);
        assert(!aborted && !landed);
        motion_tx_track(2,77,tick,1.0f,1.0f,403,565,_motion_tx_climb,climb_take,climb_land,true,p,false,&phys);
    }
    motion_tx_validate(2,77,4024,false,1.0f,1.0f,{0.55f,0.0f,60.00f},true,m_retry,&aborted,&landed,&phys);
    assert(!aborted && !landed);
    motion_tx_plan_exec(2,4024,_motion_tx_climb,climb_take,climb_land,{0.55f,0.0f,60.00f},0.0f,0.0f,true,4000,4032,phys,&ex);
    assert(ex.backing_up && !ex.want_jump && ex.aim_target.x<0.0f);
    motion_tx_plan_exec(2,4029,_motion_tx_climb,climb_take,climb_land,{0.0f,0.0f,60.00f},0.0f,0.0f,true,4000,4032,phys,&ex);
    assert(!ex.backing_up && ex.want_jump);
    motion_tx_note_jump(2,77,4030,{0.0f,0.0f,60.00f},&phys);
    assert(motion_tx_get(2)->attempts==2 && motion_tx_get(2)->max_commit_ticks<=105);
    for (int tick=4031;tick<=4057;++tick) {
        real_point3d p={0.02f*(float)(tick-4030),0.0f,60.00f+0.04f*(float)(tick-4030)};
        motion_tx_validate(2,77,tick,false,1.0f,1.0f,p,false,m_retry,&aborted,&landed,&phys);
        assert(!aborted && !landed);
        motion_tx_track(2,77,tick,1.0f,1.0f,403,565,_motion_tx_climb,climb_take,climb_land,true,p,false,&phys);
    }
    motion_tx_validate(2,77,4058,false,1.0f,1.0f,climb_land,true,m_retry,&aborted,&landed,&phys);
    assert(landed && !aborted && !m_retry.delays);
    // Exhausted attempt #2 landing back on the takeoff floor aborts promptly without stalling.
    s_bot_motion m_fail={};
    motion_tx_clear(3);
    motion_tx_done_clear(3);
    motion_stall_reset(3,78);
    motion_tx_track(3,78,5000,1.0f,1.0f,403,565,_motion_tx_climb,climb_take,climb_land,false,climb_take,true,&phys);
    motion_tx_note_jump(3,78,5000,climb_take,&phys);
    for (int tick=5001;tick<=5012;++tick) {
        motion_tx_validate(3,78,tick,false,1.0f,1.0f,{0.2f,0.0f,60.6f},false,m_fail,&aborted,&landed,&phys);
        motion_tx_track(3,78,tick,1.0f,1.0f,403,565,_motion_tx_climb,climb_take,climb_land,true,{0.2f,0.0f,60.6f},false,&phys);
    }
    motion_tx_note_jump(3,78,5020,climb_take,&phys);
    for (int tick=5021;tick<=5030;++tick) {
        motion_tx_validate(3,78,tick,false,1.0f,1.0f,{0.2f,0.0f,60.6f},false,m_fail,&aborted,&landed,&phys);
        motion_tx_track(3,78,tick,1.0f,1.0f,403,565,_motion_tx_climb,climb_take,climb_land,true,{0.2f,0.0f,60.6f},false,&phys);
    }
    motion_tx_validate(3,78,5031,false,1.0f,1.0f,climb_take,true,m_fail,&aborted,&landed,&phys);
    assert(aborted && !landed && m_fail.delays==1);
    // Two-unit uphill gap. Slow and reversing launches in the captured
    // approach need a run-up even though the gap is not longer than two.
    {
        real_point3d take={0,0,60}, land={0,2,60.30f};
        motion_tx_clear(7);
        motion_tx_done_clear(7);
        motion_tx_track(7,82,5500,1,1,403,565,_motion_tx_gap,take,land,false,{0,-.31f,60},true,&phys);
        motion_tx_plan_exec(7,5501,_motion_tx_gap,take,land,{0,-.31f,60},0,-.02f,true,0,0,phys,&ex);
        assert(ex.backing_up && !ex.want_jump);
        motion_tx_plan_exec(7,5505,_motion_tx_gap,take,land,{0,-.40f,60},0,-.65f,true,0,0,phys,&ex);
        assert(!ex.backing_up && !ex.want_jump && ex.aim_target.y>0);
        motion_tx_plan_exec(7,5511,_motion_tx_gap,take,land,{0,-.22f,60},0,2.01f,true,0,0,phys,&ex);
        assert(ex.want_jump && !ex.backing_up);
        // The landing decision runs after planning. Fourteen held frames
        // must not consume the eight movement ticks reserved for backing up.
        motion_tx_clear(7);
        motion_tx_track(7,82,5600,1,1,403,565,_motion_tx_gap,take,land,false,{0,-.23f,60},true,&phys);
        for (int t=5601;t<=5615;++t) {
            motion_tx_plan_exec(7,t,_motion_tx_gap,take,land,{0,-.23f,60},0,0,true,0,0,phys,&ex);
            assert(ex.backing_up && !ex.want_jump);
            assert(motion_tx_landing_yield(7,t,t<5615,true)==(t<5615?1:0));
        }
        assert(motion_tx_get(7)->reset_ticks==8);
        motion_tx_plan_exec(7,5616,_motion_tx_gap,take,land,{0,-.23f,60},0,0,true,0,0,phys,&ex);
        assert(motion_tx_get(7)->reset_ticks==7);
    }
    // Grounded no-progress stall aborts before the full flight deadline; entry stall is also bounded.
    s_bot_motion m_stall={};
    motion_tx_clear(4);
    motion_tx_done_clear(4);
    motion_stall_reset(4,79);
    motion_tx_track(4,79,6000,1.0f,1.0f,403,565,_motion_tx_climb,climb_take,climb_land,true,climb_take,true,&phys);
    int stall_abort_tick=-1;
    for (int tick=6001;tick<=6040;++tick) {
        motion_tx_validate(4,79,tick,false,1.0f,1.0f,climb_take,true,m_stall,&aborted,&landed,&phys);
        if (aborted) { stall_abort_tick=tick; break; }
        motion_tx_track(4,79,tick,1.0f,1.0f,403,565,_motion_tx_climb,climb_take,climb_land,true,climb_take,true,&phys);
    }
    assert(stall_abort_tick==6027 && m_stall.delays==1);
    s_bot_motion m_entry={};
    motion_tx_clear(5);
    motion_tx_done_clear(5);
    motion_stall_reset(5,80);
    motion_tx_track(5,80,7000,1.0f,1.0f,403,565,_motion_tx_climb,climb_take,climb_land,false,{-2.0f,0.0f,60.00f},true,&phys);
    int entry_abort_tick=-1;
    for (int tick=7001;tick<=7100;++tick) {
        motion_tx_validate(5,80,tick,false,1.0f,1.0f,{-2.0f,0.0f,60.00f},true,m_entry,&aborted,&landed,&phys);
        if (aborted) { entry_abort_tick=tick; break; }
        motion_tx_track(5,80,tick,1.0f,1.0f,403,565,_motion_tx_climb,climb_take,climb_land,false,{-2.0f,0.0f,60.00f},true,&phys);
    }
    assert(entry_abort_tick==7091 && m_entry.delays==1);
    // Gap run-up: standing still at the lip triggers a single bounded backoff, then launches at speed.
    real_point3d gap_take={0.0f,0.0f,60.00f}, gap_land={2.5f,0.0f,60.00f};
    long nom_dl=motion_tx_commit_deadline(_motion_tx_gap,gap_take,gap_land,1.0f,motion_tx_default_phys(1.0f,1.0f));
    long lowg_dl=motion_tx_commit_deadline(_motion_tx_gap,gap_take,gap_land,0.5f,motion_tx_default_phys(1.0f,0.5f));
    assert(nom_dl>=50 && lowg_dl>nom_dl && lowg_dl<=105);
    motion_tx_clear(6);
    motion_tx_done_clear(6);
    motion_stall_reset(6,81);
    motion_tx_track(6,81,8000,1.0f,1.0f,403,565,_motion_tx_gap,gap_take,gap_land,false,{-0.10f,0.0f,60.00f},true,&phys);
    motion_tx_plan_exec(6,8001,_motion_tx_gap,gap_take,gap_land,{-0.10f,0.0f,60.00f},0.0f,0.0f,true,0,0,phys,&ex);
    assert(ex.backing_up && !ex.want_jump && ex.aim_target.x<0.0f);
    motion_tx_plan_exec(6,8006,_motion_tx_gap,gap_take,gap_land,{-0.45f,0.0f,60.00f},0.0f,0.0f,true,0,0,phys,&ex);
    assert(!ex.backing_up);
    motion_tx_plan_exec(6,8010,_motion_tx_gap,gap_take,gap_land,{-0.10f,0.0f,60.00f},2.0f,0.0f,true,0,0,phys,&ex);
    assert(!ex.backing_up && ex.want_jump && ex.align_tol<0.45f);
    // Approaching a drop/hop from another elevation (ramp/stairs) or jumping far from takeoff
    // must never prematurely commit or steal takeoff_zone from surface pathfinding.
    real_point3d drop_take={0.0f,0.0f,60.00f}, drop_land={0.70f,0.0f,58.00f};
    motion_tx_clear(7);
    motion_tx_done_clear(7);
    motion_stall_reset(7,82);
    motion_tx_track(7,82,9000,1.0f,1.0f,403,565,_motion_tx_drop,drop_take,drop_land,false,{-3.0f,0.0f,59.20f},true,&phys);
    motion_tx_plan_exec(7,9001,_motion_tx_drop,drop_take,drop_land,{-3.0f,0.0f,59.20f},0.0f,0.0f,true,0,0,phys,&ex);
    assert(!ex.committed && !ex.in_takeoff_zone && !ex.want_jump && fabsf(ex.aim_target.x-drop_take.x)<0.01f);
    motion_tx_plan_exec(7,9002,_motion_tx_drop,drop_take,drop_land,{-3.0f,0.0f,60.35f},0.0f,0.0f,false,0,0,phys,&ex);
    assert(!ex.committed && !ex.in_takeoff_zone);
    // Sideways drop approach (along > 0.05 but large lateral) must stay uncommitted and aim at takeoff.
    motion_tx_plan_exec(7,9003,_motion_tx_drop,drop_take,drop_land,{0.20f,2.50f,60.00f},0.0f,0.0f,true,0,0,phys,&ex);
    assert(!ex.committed && !ex.in_takeoff_zone && fabsf(ex.aim_target.x-drop_take.x)<0.01f);
    // Shallow drop already down at landing height aims at land (not pushed outside confirmation radius).
    real_point3d sdrop_land={0.70f,0.0f,59.55f};
    motion_tx_plan_exec(7,9004,_motion_tx_drop,drop_take,sdrop_land,{0.70f,0.0f,59.55f},0.0f,0.0f,true,0,0,phys,&ex);
    assert(fabsf(ex.aim_target.x-sdrop_land.x)<0.01f);
    // Drop stalled on upper lip (knee-high curb not checked by waist-only survey) gets one bounded hop.
    motion_tx_clear(8);
    motion_tx_done_clear(8);
    motion_stall_reset(8,83);
    motion_tx_track(8,83,9100,1.0f,1.0f,403,565,_motion_tx_drop,drop_take,drop_land,true,{0.10f,0.0f,60.00f},true,&phys);
    motion_tx_plan_exec(8,9104,_motion_tx_drop,drop_take,drop_land,{0.10f,0.0f,60.00f},0.0f,0.0f,true,0,0,phys,&ex);
    assert(ex.committed && !ex.want_jump);
    motion_tx_plan_exec(8,9108,_motion_tx_drop,drop_take,drop_land,{0.10f,0.0f,60.00f},0.0f,0.0f,true,0,0,phys,&ex);
    assert(ex.committed && ex.want_jump);
    motion_tx_note_jump(8,83,9108,{0.10f,0.0f,60.00f},&phys);
    assert(motion_tx_get(8)->max_commit_ticks >= 8 + motion_tx_flight_ticks(_motion_tx_hop,drop_take,drop_land,phys));
    assert(motion_tx_get(8)->max_commit_ticks <= 85);
    motion_tx_plan_exec(8,9118,_motion_tx_drop,drop_take,drop_land,{0.10f,0.0f,60.00f},0.0f,0.0f,true,9108,9135,phys,&ex);
    assert(!ex.want_jump);
    // Hop missed attempt #1 on the takeoff side must not stay trapped in mid_leap while grounded,
    // must trigger bounded backoff, re-anchor progress on backoff finish, and retry promptly.
    real_point3d hop_take={0.0f,0.0f,60.00f}, hop_land={0.70f,0.0f,60.00f};
    motion_tx_clear(9);
    motion_tx_done_clear(9);
    motion_stall_reset(9,84);
    motion_tx_plan_exec(9,9200,_motion_tx_hop,hop_take,hop_land,hop_take,0.0f,0.0f,true,9190,9230,phys,&ex);
    assert(!ex.committed && ex.want_jump);
    motion_tx_plan_exec(9,9200,_motion_tx_hop,hop_take,hop_land,{-2.5f,0.0f,59.25f},0.0f,0.0f,true,0,0,phys,&ex);
    assert(!ex.committed && !ex.in_takeoff_zone && !ex.want_jump);
    motion_tx_track(9,84,9200,1.0f,1.0f,403,565,_motion_tx_hop,hop_take,hop_land,false,hop_take,true,&phys);
    motion_tx_note_jump(9,84,9200,hop_take,&phys);
    s_bot_motion m_hop={};
    motion_tx_validate(9,84,9204,false,1.0f,1.0f,{0.20f,0.0f,60.35f},false,m_hop,&aborted,&landed,&phys);
    assert(!aborted && !landed);
    motion_tx_track(9,84,9204,1.0f,1.0f,403,565,_motion_tx_hop,hop_take,hop_land,true,{0.20f,0.0f,60.35f},false,&phys);
    motion_tx_plan_exec(9,9214,_motion_tx_hop,hop_take,hop_land,{0.35f,0.0f,60.00f},0.0f,0.0f,true,9200,9230,phys,&ex);
    assert(ex.backing_up && !ex.want_jump);
    motion_tx_track(9,84,9214,1.0f,1.0f,403,565,_motion_tx_hop,hop_take,hop_land,true,{0.35f,0.0f,60.00f},true,&phys);
    motion_tx_plan_exec(9,9231,_motion_tx_hop,hop_take,hop_land,{0.0f,0.0f,60.00f},0.0f,0.0f,true,9200,9235,phys,&ex);
    assert(!ex.backing_up && ex.want_jump);
    motion_tx_validate(9,84,9232,false,1.0f,1.0f,{0.0f,0.0f,60.00f},true,m_hop,&aborted,&landed,&phys);
    assert(!aborted && !landed && !m_hop.delays);
    // Overshooting past a climb landing on the lower deck realigns toward takeoff instead of jumping away.
    motion_tx_plan_exec(9,9240,_motion_tx_climb,climb_take,climb_land,{1.10f,0.0f,60.00f},0.0f,0.0f,true,0,0,phys,&ex);
    assert(!ex.want_jump && ex.aim_target.x<climb_take.x);
    // Blackout: midair after an adjacent climb, over a metre left of the intended runway.
    // A second incident was centred, but falling almost stationary after a failed jump.
    motion_tx_clear(10);
    const real_point3d lip={-3.76f,2.86f,-7.95f},deck={-3.76f,4.86f,-7.65f};
    motion_tx_plan_exec(10,4865,_motion_tx_gap,lip,deck,{-2.59f,2.30f,-7.40f},
        -1.68f,.17f,false,0,0,phys,&ex);
    assert(!ex.committed && !ex.want_jump && !ex.in_takeoff_zone);
    motion_tx_plan_exec(10,5041,_motion_tx_gap,lip,deck,{-3.83f,2.89f,-7.33f},
        0.f,.27f,false,0,0,phys,&ex);
    assert(!ex.committed);
    motion_tx_plan_exec(10,5050,_motion_tx_gap,lip,deck,{-3.76f,3.0f,-7.80f},
        0.f,2.1f,false,0,0,phys,&ex);
    assert(ex.committed);
    // A slow slip below the lip or a hop already on the receiving side must
    // keep steering for the landing. Reversing here sends the bot into the void.
    motion_tx_plan_exec(10,5051,_motion_tx_gap,lip,deck,{-3.76f,3.1f,-8.05f},
        0.f,.24f,false,0,0,phys,&ex);
    assert(ex.committed && ex.aim_target.y==deck.y);
    motion_tx_plan_exec(10,5052,_motion_tx_gap,lip,deck,{-3.76f,4.1f,-7.4f},
        0.f,.24f,false,0,0,phys,&ex);
    assert(ex.committed && ex.aim_target.y==deck.y);
    motion_tx_track(10,83,5060,1.f,1.f,117,207,_motion_tx_gap,lip,deck,true,lip,true,&phys);
    motion_tx_plan_exec(10,5066,_motion_tx_gap,lip,deck,{-3.0f,3.0f,-7.60f},
        1.f,.27f,false,5060,5110,phys,&ex);
    assert(ex.committed);
    // Discovered lanes carry the actual approach, including a safe way
    // to recover from rest at the lip. An adjacent railing isn't a runway.
    motion_tx_clear(11);
    g_surf.ready=false;
    const s_motion_lane runway={7,1.3f,1.1f,2.05f,false};
    motion_tx_track(11,85,6000,1.f,1.f,117,207,_motion_tx_gap,lip,deck,false,lip,true,&phys,&runway);
    auto plan=[&](long t,float side,float along,float vx,float vy) {
        real_point3d p={lip.x+side,lip.y+along,lip.z};
        motion_tx_plan_exec(11,t,_motion_tx_gap,lip,deck,p,vx,vy,true,0,0,phys,&ex,&runway);
    };
    auto &choice=*motion_tx_get(11);
    assert(choice.lane==7 && choice.phase==_motion_tx_entry);
    plan(6000,1.2f,0,0,2.f);
    assert(!ex.want_jump && ex.aim_target.x==lip.x && ex.aim_target.y<lip.y-1.f);
    assert(!motion_tx_runup(choice,85,6001,{lip.x+.6f,lip.y-.4f,lip.z},0,2.f));
    assert(motion_tx_runup(choice,85,6001,{lip.x,lip.y-.6f,lip.z},0,2.f));
    assert(!motion_tx_runup(choice,85,6001,lip,0,0));
    assert(!motion_tx_runup(choice,85,6004,lip,0,2.f));
    plan(6001,0,0,0,0);
    assert(!ex.want_jump && ex.backing_up && ex.aim_target.y<lip.y-1.f);
    plan(6008,0,-.5f,0,-1.f);
    assert(ex.backing_up && !ex.want_jump);
    plan(6025,0,-1.15f,0,-1.f);
    assert(!ex.backing_up && !ex.want_jump && ex.aim_target.y==deck.y);
    // The old cliff guard stopped at 0.30, leaving no way to reach
    // the shorter launch window on a long jump.
    plan(6037,0,-.298f,0,2.2f);
    assert(ex.supported_step && !ex.want_jump && ex.run_fraction>.8f);
    plan(6040,0,-.04f,1.f,2.2f);
    assert(!ex.want_jump);
    plan(6041,0,-.04f,0,2.2f);
    assert(ex.want_jump && !ex.committed);
    assert(!ex.supported_step);
    const s_motion_lane slow={8,1.f,1.f,.96f,true};
    motion_tx_plan_exec(10,6041,_motion_tx_gap,lip,deck,lip,0,.97f,true,0,0,phys,&ex,&slow);
    assert(ex.want_jump && ex.run_fraction>.35f && ex.run_fraction<.5f && !ex.supported_step);
    motion_tx_plan_exec(10,6041,_motion_tx_gap,lip,deck,lip,0,2.25f,true,0,0,phys,&ex,&slow);
    assert(!ex.want_jump && !ex.supported_step && ex.backing_up);
    const s_motion_lane side_entry={8,.75f,1.4f,.50f,false};
    motion_tx_plan_exec(10,6041,_motion_tx_gap,lip,deck,{lip.x+.4f,lip.y-.4f,lip.z},0,0,true,0,0,phys,&ex,&side_entry);
    assert(ex.in_takeoff_zone && !ex.want_jump && ex.run_fraction>.2f && ex.run_fraction<.85f);
    const s_motion_lane moderate={10,1.25f,1.2f,1.73f,false};
    motion_tx_plan_exec(10,6041,_motion_tx_gap,lip,deck,{lip.x,lip.y-.1f,lip.z},0,1.73f,true,0,0,phys,&ex,&moderate);
    assert(ex.want_jump && ex.run_fraction<.8f);
    const s_motion_lane step_up={9,1.25f,1.6f,.82f,false};
    const real_point3d short_deck={lip.x,lip.y+.78f,lip.z+.84f};
    motion_tx_plan_exec(10,6041,_motion_tx_gap,lip,short_deck,lip,0,2.25f,true,0,0,phys,&ex,&step_up);
    assert(!ex.want_jump && ex.backing_up);
    motion_tx_plan_exec(10,6041,_motion_tx_gap,lip,short_deck,lip,0,.82f,true,0,0,phys,&ex,&step_up);
    assert(ex.want_jump && ex.run_fraction>.34f && ex.run_fraction<.40f);
    assert(!motion_tx_surface_confirmed(choice,deck,true));
    auto flying=choice;
    flying.ever_airborne=true;
    assert(!motion_tx_surface_confirmed(flying,lip,true));
    assert(!motion_tx_surface_confirmed(flying,deck,false));
    assert(!motion_tx_surface_confirmed(flying,{deck.x,deck.y,deck.z-.5f},true));
    assert(motion_tx_surface_confirmed(flying,deck,true));
    motion_tx_track(11,85,6041,1.f,1.f,117,207,_motion_tx_gap,lip,deck,false,lip,true,&phys,&runway);
    bool cancelled=false;
    s_bot_motion lane_motion={};
    ++g_nav_special_count;
    assert(motion_tx_validate(11,85,6042,false,1,1,lip,true,lane_motion,&cancelled,nullptr,&phys,true));
    assert(!cancelled);
    assert(!motion_tx_validate(11,85,6043,false,1,1,lip,true,lane_motion,&cancelled,nullptr,&phys,false));
    assert(cancelled);
    puts("Crossing and stall checks passed");
}
