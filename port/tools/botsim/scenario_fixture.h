// Synchronous controller for scenario.py. One process per experiment, one
// crossing transaction per slot. The caller owns contacts and integration.
struct ScenarioController {
    s_bot_motion motion[16]={};
    int last_jump[16]={},until[16]={};
    const char *result;
    float wx,wy;
    int phase,src,dst,tuck;
    int step(int slot,int t,int a,int b,int ground,int occupied,int override_jump,
             int reset,int adaptive,real_point3d p,float vx,float vy,float inset,s_motion_tx_phys phys) {
        if (slot<0 || slot>=16 || a<0 || a>=g_nav.count || b<0 || b>=g_nav.count ||
            !bot_map_has_link(g_nav.nodes[a],b)) return 8;
        step_failure=0;
        if (reset) {
            motion_tx_clear(slot);
            motion_tx_done_clear(slot);
            motion_stall_reset(slot,1);
            last_jump[slot]=until[slot]=0;
            motion[slot]={};
        }
        auto e=nav_special_find(a,b);
        real_point3d aim=g_nav.nodes[b].pos;
        const char *action="walk";
        bool jump=false,landed=false,aborted=false,hold=false;
        float x=0,y=0;
        if (e) {
            if (e->kind<1 || e->kind>4) return 9;
            // The fork starts with a fresh entry, like the one-step approach probe.
            if (!motion_tx_get(slot)->phase)
                motion_tx_track(slot,1,t-1,1,1,a,b,e->kind,e->takeoff,e->land,false,p,ground,&phys);
            motion_tx_validate(slot,1,t,false,1,1,p,ground,motion[slot],&aborted,&landed,&phys);
            if (landed) {
                short nodes[]={e->from,e->to};
                int at=1,from=a;
                if (motion_tx_consume_route(slot,1,t,nodes,2,&at,&from,b,nullptr,nullptr)
                    !=_motion_tx_consume_final_dest) return 10;
                until[slot]=0;
            } else if (!aborted) {
                s_motion_tx_exec plan={};
                motion_tx_plan_exec(slot,t,e->kind,e->takeoff,e->land,p,vx,vy,ground,
                                    last_jump[slot],until[slot],phys,&plan);
                aim=plan.aim_target;
                motion_tx_track(slot,1,t,1,1,a,b,e->kind,e->takeoff,e->land,plan.committed,p,ground,&phys);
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
        // Experimental steering only. Preserve the real transaction and the
        // original acceptance region so an easier target cannot fake success.
        if (!ground && inset>0 && tx.kind==_motion_tx_gap && tx.dst_rect>=0 &&
            tx.dst_rect<g_surf.h.rect_count && surf_rect_alive(tx.dst_rect)) {
            const auto &r=g_surf.rects[tx.dst_rect];
            const auto &h=g_surf.h;
            float dx=tx.land.x-tx.takeoff.x, dy=tx.land.y-tx.takeoff.y;
            float length=hypotf(dx,dy);
            if (length>.01f) {
                float nx=-dy/length,ny=dx/length;
                float x0=h.x0+r.x0*h.cell,x1=h.x0+(r.x1+1)*h.cell;
                float y0=h.y0+r.y0*h.cell,y1=h.y0+(r.y1+1)*h.cell;
                float ix=std::min(inset,(x1-x0)*.5f),iy=std::min(inset,(y1-y0)*.5f);
                float delta=nx*(clampf(tx.land.x,x0+ix,x1-ix)-tx.land.x)+
                            ny*(clampf(tx.land.y,y0+iy,y1-iy)-tx.land.y);
                // Begin with an interior margin. Ease off if momentum already
                // covers it, to avoid pushing a bot through the opposite edge.
                if (adaptive & 1) {
                    float side=(p.x-tx.land.x)*nx+(p.y-tx.land.y)*ny;
                    float drift=vx*nx+vy*ny;
                    float inward=(side+.30f*drift)*(delta>0?1.f:-1.f);
                    delta*=clampf(1.f-inward/.18f,0.f,1.f);
                }
                float x=tx.land.x+delta*nx,y=tx.land.y+delta*ny;
                if (x>=x0 && x<x1 && y>=y0 && y<y1) {
                    tx.land.x=x; tx.land.y=y;
                    aim=tx.land;
                }
            }
        }
        if (!hold && !landed && !aborted) {
            if (ground || !motion_tx_air_steer(tx,p,vx,vy,phys.run_speed,&x,&y)) {
                float length=vec_dist_2d(p,aim);
                if (length>.03f) { x=(aim.x-p.x)/length; y=(aim.y-p.y)/length; }
            }
        }
        // Aim for the required horizontal velocity at the descending
        // intersection with landing height. Keep acceleration in the world.
        if ((adaptive & 2) && !ground && !hold && !aborted && !landed &&
            tx.kind>=_motion_tx_hop && tx.kind<=_motion_tx_gap && tx.jump_tick>0 && phys.gravity>0.f) {
            float v=phys.jump_velocity;
            float disc=v*v-2.f*phys.gravity*(tx.land.z-tx.takeoff.z);
            if (disc>=0.f) {
                float left=(v+sqrtf(disc))/phys.gravity-(t-tx.jump_tick)/30.f;
                float scale=phys.run_speed*std::max(.06f,left);
                float dx=tx.land.x-p.x,dy=tx.land.y-p.y;
                scale=std::max(scale,hypotf(dx,dy));
                x=dx/scale;
                y=dy/scale;
                aim=tx.land;
            }
        }
        if ((adaptive & 2) && !ground && !aborted && !landed &&
            tx.kind==_motion_tx_drop && !tx.jump_tick && p.z>tx.land.z) {
            // Brake horizontal drift on short drops without changing the landing test.
            float dx=tx.land.x-p.x-.23f*vx,dy=tx.land.y-p.y-.23f*vy;
            float scale=std::max(.30f,hypotf(dx,dy));
            x=dx/scale; y=dy/scale;
        }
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
