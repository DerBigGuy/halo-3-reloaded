#include "mp_bots_profile_steer.inl"
// Synchronous controller for scenario.py. One process per experiment, one
// crossing transaction per slot. The caller owns contacts and integration.
struct ScenarioController {
    s_bot_motion motion[16]={};
    int last_jump[16]={},until[16]={};
    const char *result;
    float wx,wy;
    int phase,src,dst,tuck;
    bool securing_runway=false,planned_step=false;
    int step(int slot,int t,int a,int b,int ground,int occupied,int override_jump,
             int reset,int adaptive,real_point3d p,float vx,float vy,float inset,s_motion_tx_phys phys,
             int lane_id=0) {
        const auto *lane=nav_lane_get(lane_id,a,b);
        s_motion_lane runway={};
        if (lane) {
            runway={lane_id,lane->runway,lane->width,
                nav_lane_speed(*lane,phys.gravity,phys.jump_velocity,phys.tuck_height),lane->crouch!=0};
        }
        if (slot<0 || slot>=16 || a<0 || a>=g_nav.count || b<0 || b>=g_nav.count ||
            (!lane && (lane_id || !bot_map_has_link(g_nav.nodes[a],b)))) return 8;
        step_failure=0;
        securing_runway=planned_step=false;
        if (reset) {
            motion_tx_clear(slot);
            motion_tx_done_clear(slot);
            motion_stall_reset(slot,1);
            last_jump[slot]=until[slot]=0;
            motion[slot]={};
        }
        auto e=lane?&lane->edge:nav_special_find(a,b);
        real_point3d aim=g_nav.nodes[b].pos;
        const char *action="walk";
        float run_fraction=1.f;
        bool jump=false,landed=false,aborted=false,hold=false;
        float x=0,y=0;
        if (e) {
            if (e->kind<1 || e->kind>4) return 9;
            // The fork starts with a fresh entry, like the one-step approach probe.
            if (!motion_tx_get(slot)->phase)
                motion_tx_track(slot,1,t-1,1,1,a,b,e->kind,e->takeoff,e->land,false,p,ground,&phys,lane?&runway:nullptr);
            motion_tx_validate(slot,1,t,false,1,1,p,ground,motion[slot],&aborted,&landed,&phys,lane!=nullptr);
            if (landed) {
                short nodes[]={e->from,e->to};
                int at=1,from=a;
                if (motion_tx_consume_route(slot,1,t,nodes,2,&at,&from,b,nullptr,nullptr)
                    !=_motion_tx_consume_final_dest) return 10;
                until[slot]=0;
            } else if (!aborted) {
                s_motion_tx_exec plan={};
                motion_tx_plan_exec(slot,t,e->kind,e->takeoff,e->land,p,vx,vy,ground,
                                    last_jump[slot],until[slot],phys,&plan,lane?&runway:nullptr);
                aim=plan.aim_target;
                securing_runway=plan.in_takeoff_zone || plan.backing_up || plan.committed;
                planned_step=plan.supported_step;
                if (lane && ground && plan.run_fraction>0.f)
                    run_fraction=plan.run_fraction;
                motion_tx_track(slot,1,t,1,1,a,b,e->kind,e->takeoff,e->land,plan.committed,p,ground,&phys,lane?&runway:nullptr);
                int wait=motion_tx_landing_yield(slot,t,occupied && ground && !plan.committed &&
                                                 vec_dist_2d(p,e->takeoff)<1.9f,true);
                hold=wait!=0;
                aborted=wait==2;
                if (aborted) step_failure=6;
                action=hold?"yield":plan.backing_up?"backoff":ground?"approach":"air";
                jump=plan.want_jump && !hold && t-last_jump[slot]>16;
                if (override_jump>=0) jump=override_jump!=0;
                jump=jump && ground && !aborted;
                if (jump) {
                    motion_tx_note_jump(slot,1,t,p,&phys);
                    last_jump[slot]=t;
                    until[slot]=t+plan.leap_window_ticks;
                }
            }
        } else {
            landed=ground && vec_dist_2d(p,aim)<.32f && fabsf(p.z-aim.z)<.45f;
            jump=ground && override_jump==1;
        }
        auto tx=*motion_tx_get(slot);
        if (!ground && inset>0)
            bot_profile_aim(tx,p,vx,vy,inset,adaptive,aim);
        if (!hold && !landed && !aborted) {
            if (ground || !motion_tx_air_steer(tx,p,vx,vy,phys.run_speed,&x,&y)) {
                float length=vec_dist_2d(p,aim);
                if (length>.03f) { x=run_fraction*(aim.x-p.x)/length; y=run_fraction*(aim.y-p.y)/length; }
            }
        }
        if ((adaptive & 2) && !ground && !hold && !aborted && !landed)
            bot_profile_velocity(tx,p,vx,vy,t,phys,x,y,aim);
        result=aborted?"abort":landed?"advance":jump?"jump":action;
        wx=x; wy=y;
        target=aim;
        phase=tx.phase; src=tx.src_rect; dst=tx.dst_rect;
        tuck=motion_tx_want_crouch(slot,t,ground);
        return 0;
    }
    real_point3d target;
};

#include "sweep_fixture.h"

static int scenario_steps() {
    if (sweeping) return sweep_all();
    ScenarioController ctl{};
    int slot,t,a,b,ground,occupied,override_jump,reset,adaptive;
    real_point3d p;
    float vx,vy,inset;
    s_motion_tx_phys phys;
    while (scanf("%d%d%d%d%d%d%d%d%d%f%f%f%f%f%f%f%f%f%f",&slot,&t,&a,&b,&ground,&occupied,
                 &override_jump,&reset,&adaptive,&p.x,&p.y,&p.z,&vx,&vy,&phys.gravity,&phys.jump_velocity,
                 &phys.run_speed,&phys.tuck_height,&inset)==19) {
        int status=ctl.step(slot,t,a,b,ground,occupied,override_jump,reset,adaptive,p,vx,vy,inset,phys);
        if (status) return status;
        printf("%s %.6f %.6f %.6f %.6f %.6f %d %d %d %d %d\n",
               ctl.result,ctl.wx,ctl.wy,ctl.target.x,ctl.target.y,ctl.target.z,
               ctl.phase,ctl.src,ctl.dst,ctl.tuck,step_failure);
        fflush(stdout);
    }
    return feof(stdin)?0:11;
}
