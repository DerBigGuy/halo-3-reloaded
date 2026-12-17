// Synchronous controller for scenario.py. One process per experiment, one
// crossing transaction per slot. The caller owns contacts and integration.
static int scenario_steps() {
    s_bot_motion motion[16]={};
    int last_jump[16]={},until[16]={};
    int slot,t,a,b,ground,occupied,override_jump;
    real_point3d p;
    float vx,vy;
    s_motion_tx_phys phys;
    while (scanf("%d%d%d%d%d%d%d%f%f%f%f%f%f%f%f%f",&slot,&t,&a,&b,&ground,&occupied,
                 &override_jump,&p.x,&p.y,&p.z,&vx,&vy,&phys.gravity,&phys.jump_velocity,
                 &phys.run_speed,&phys.tuck_height)==16) {
        if (slot<0 || slot>=16 || a<0 || a>=g_nav.count || b<0 || b>=g_nav.count ||
            !bot_map_has_link(g_nav.nodes[a],b)) return 8;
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
        const auto &tx=*motion_tx_get(slot);
        if (!hold && !landed && !aborted) {
            if (ground || !motion_tx_air_steer(tx,p,vx,vy,phys.run_speed,&x,&y)) {
                float length=vec_dist_2d(p,aim);
                if (length>.03f) { x=(aim.x-p.x)/length; y=(aim.y-p.y)/length; }
            }
        }
        printf("%s %.6f %.6f %.6f %.6f %.6f %d %d %d %d\n",
               aborted?"abort":landed?"advance":jump?"jump":action,x,y,aim.x,aim.y,aim.z,
               (int)tx.phase,tx.src_rect,tx.dst_rect,(int)motion_tx_want_crouch(slot,t,ground));
        fflush(stdout);
    }
    return feof(stdin)?0:11;
}
