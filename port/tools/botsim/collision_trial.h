// Offline, static collision trials. This is a kinematic approximation, not
// a Havok replay. Production code chooses the route and the jump inputs.
// Fixed-rate integration and sampled body clearance check what they do.
struct ContactTrial {
    real_point3d pos, launch={},landed={};
    float vx,vy,vz;
    int jumped=0, advanced=0, hit=0, steps=0;
    bool grounded=true;
    s_motion_tx_phys phys;
    real_point3d dest={};
    bool exact_goal=false;
    ScenarioController controls={};
    int lines=0,detours=0;

    // Use the production floor search and funnel during a journey. Retain
    // the same corner cutoffs and support test as live walking. The flight
    // controller takes over when it reaches a measured takeoff corridor.
    void walk(real_point3d goal, float &wx, float &wy, bool entering=false) {
        const float limit=vec_dist(pos,goal)*(entering?2.f:1.4f)+(entering?4.f:2.f);
        real_point3d pts[8];
        short rects[64];
        int n=0,m=0;
        float length=0;
        if(exact_goal && grounded && (!entering || vec_dist_2d(pos,goal)>1.3f) &&
           surf_line(pos,goal,limit,pts,&n,8,rects,&m,64,&length,nullptr) && n) {
            int i=0;
            ++lines;
            while(i+1<n) {
                const auto &a=pts[i],&b=pts[i+1];
                float past=(pos.x-a.x)*(b.x-a.x)+(pos.y-a.y)*(b.y-a.y);
                float d=vec_dist_2d(pos,a);
                if(d>=.55f && (past<=0 || d>=1.20f)) break;
                if(d>=.28f && !surf_segment_supported(pos,b,clampf(g_phys.radius,.18f,.28f),.45f,.55f)) break;
                ++i;
            }
            if(i+1<n) ++detours;
            goal=pts[i];
        }
        const float len=vec_dist_2d(pos,goal);
        if(len>.03f) {
            wx=(goal.x-pos.x)/len;
            wy=(goal.y-pos.y)/len;
        }
    }

    bool floor(real_point3d p,float up,float down,float &height) {
        float t=0,n=0;
        if(!bot_ray_static({p.x,p.y,p.z+up},{0,0,-up-down},&t,&n) || n<g_phys.walk_k)
            return false;
        height=p.z+up-t*(up+down);
        return true;
    }

    bool touches(real_point3d p,bool tuck) {
        const float r=g_phys.radius*.90f;
        float feet=p.z+(tuck?.8f*phys.tuck_height:0);
        float base=feet+r+.035f, top=p.z+g_phys.stand_height-r-.01f;
        for (float h : {base,.5f*(base+top),top})
            if (nav_body_blocked({p.x,p.y,h},r))
                return true;
        return false;
    }

    // The bottom of the collision sphere reaches a stair before a
    // downward ray through its centre does. Require actual support inside
    // the leading footprint and standing clearance on BOTH sides of the
    // step. No horizontal correction, climbing in air or crossing a gap.
    bool step_up(real_point3d &next, float step) {
        float len=hypotf(vx,vy);
        if(!grounded || len<.01f) return false;
        float r=.90f*g_phys.radius, dx=r*vx/len,dy=r*vy/len;
        float best=next.z;
        for (int i=-2;i<=2;++i) {
            float x=i==0?1.f:abs(i)==1?.707f:0.f;
            float y=i==0?0.f:abs(i)==1?.707f*i:.5f*i;
            real_point3d probe={next.x+x*dx-y*dy,next.y+x*dy+y*dx,pos.z};
            float z;
            if(floor(probe,step,.02f,z) && z>best && z-next.z<=step)
                best=z;
        }
        if (best<=next.z+.001f || best>pos.z+step ||
            touches({pos.x,pos.y,best},false) || touches({next.x,next.y,best},false))
            return false;
        next.z=best;
        return true;
    }

    void integrate(float wx,float wy,bool tuck) {
        const float dt=1.f/120.f;
        for(int sub=0;sub<4;++sub) {
            float ax=wx*phys.run_speed-vx,ay=wy*phys.run_speed-vy;
            float f=std::min(1.f,(grounded?14.f:3.f)*dt/std::max(.00001f,hypotf(ax,ay)));
            vx+=f*ax; vy+=f*ay;
            auto next=pos;
            next.x+=vx*dt; next.y+=vy*dt;
            next.z+=vz*dt-.5f*phys.gravity*dt*dt;
            vz-=phys.gravity*dt;
            float z=0, step=grounded?.13f:.004f;
            auto foot=next;
            if (tuck && !grounded)
                foot.z+=.8f*phys.tuck_height;
            bool contact=vz<=0 && floor(foot,step+std::max(0.f,pos.z-next.z),step,z);
            if(contact) {
                next.z=z;
                vz=0;
            }
            if(touches(next,tuck && !contact) && !(contact && step_up(next,step))) {
                ++hit;
                // Do not teleport past a post or rail when the point ray
                // alone was clear. Allow movement along the free axis.
                auto slide=next;
                slide.x=pos.x;
                if(!touches(slide,tuck && !contact)) {
                    next.x=pos.x; vx=0;
                } else {
                    slide=next;
                    slide.y=pos.y;
                    if(!touches(slide,tuck && !contact)) {
                        next.y=pos.y; vy=0;
                    } else {
                        next.x=pos.x; next.y=pos.y;
                        vx=vy=0;
                        if(touches(next,tuck && !contact) && vz>0) {
                            next.z=pos.z; vz=0;
                        }
                    }
                }
                if(contact && !floor(next,.14f,.16f,next.z)) contact=false;
            }
            grounded=contact;
            pos=next;
        }
    }

    const char *run(const std::vector<int> &route, const std::vector<int> &lanes, bool trace) {
        if(!floor(pos,.40f,.40f,pos.z)) return "no_start";
        if(touches(pos,false)) return "obstructed_start";
        int idx=1,first=0;
        for(steps=0;steps<480;steps++) {
            if(idx>=(int)route.size()) {
                if (!exact_goal) return "arrived";
                float remaining=vec_dist_2d(pos,dest);
                if (grounded && remaining<.45f && fabsf(pos.z-dest.z)<.32f) return "arrived";
                if(remaining<.03f || steps-first>85) return "outside_goal";
                float wx=0,wy=0;
                walk(dest,wx,wy);
                if(trace && steps%6==0)
                    printf("exit %d %.3f %.3f %.3f %.2f %.2f %.2f %.2f %d %d %d\n",steps,pos.x,pos.y,pos.z,
                           vx,vy,wx,wy,(int)grounded,hit,detours);
                integrate(wx,wy,false);
                continue;
            }
            const int a=route[idx-1],b=route[idx],id=lanes[idx];
            const auto *lane=nav_lane_get(id,a,b);
            const auto *edge=lane?&lane->edge:nav_special_find(a,b);
            auto goal=g_nav.nodes[b].pos;
            if (edge && edge->kind>4) return "device";
            float wx=0,wy=0;
            bool tuck=false,do_jump=false;
            if(edge) {
                int status=controls.step(0,steps+100,a,b,grounded,0,-1,steps==first,id?2:0,
                    pos,vx,vy,0.f,phys,id);
                if(status) return "controller";
                if(!strcmp(controls.result,"abort")) return "aborted";
                if(!strcmp(controls.result,"advance")) {
                    landed=pos;
                    if (trace && lane) {
                        float dx=lane->edge.land.x-lane->edge.takeoff.x;
                        float dy=lane->edge.land.y-lane->edge.takeoff.y;
                        float len=hypotf(dx,dy);
                        for (int k=-3;k<=3;k++) {
                            real_point3d q={edge->land.x+dx/len*k*.055f,edge->land.y+dy/len*k*.055f,edge->land.z};
                            float z=0;
                            bool found=floor(q,.3f,.3f,z);
                            if(found) q.z=z;
                            printf("pad %d %.3f %.3f %.3f %d %d %d\n",k,q.x,q.y,q.z,(int)found,
                                   (int)touches(q,false),(int)nd_body_clear_standing(q,nd_body_radius()));
                        }
                    }
                    ++advanced;
                    ++idx; first=steps+1;
                    continue;
                }
                do_jump=!strcmp(controls.result,"jump");
                tuck=controls.tuck!=0;
                wx=controls.wx; wy=controls.wy;
                if(exact_goal && grounded && !do_jump && !controls.securing_runway)
                    walk(controls.target,wx,wy,true);
                // Match the edge guard on a measured approach. Only a
                // supported step or an actual jump allows entry over a void.
                if(lane && grounded && !do_jump && !controls.planned_step &&
                   vec_dist_2d(pos,edge->takeoff)<.30f) {
                    float forward=(edge->land.x-pos.x)*wx+(edge->land.y-pos.y)*wy;
                    float len=hypotf(wx,wy);
                    if(forward>0 && len>.01f && !bot_ray_static(
                        {pos.x+.75f*wx/len,pos.y+.75f*wy/len,pos.z+.3f},{0,0,-3.9f},nullptr))
                        wx=wy=0;
                }
            } else {
                float l=vec_dist_2d(pos,goal);
                if(grounded && l<.80f && fabsf(pos.z-goal.z)<.48f) {
                    ++idx; first=steps+1;
                    continue;
                }
                walk(goal,wx,wy);
            }
            if(trace && (steps%6==0 || do_jump))
                printf("control %d %d %d %d %.3f %.3f %.3f %.2f %.2f %.2f %.2f %d %d %d\n",
                    steps,a,b,id,pos.x,pos.y,pos.z,vx,vy,wx,wy,(int)do_jump,(int)grounded,hit);
            if(do_jump) {
                ++jumped;
                launch=pos;
                vz=phys.jump_velocity;
                grounded=false;
            }
            integrate(wx,wy,tuck);
            if(pos.z<std::min(goal.z,g_nav.nodes[a].pos.z)-4) return "fell";
            if(steps-first>155) return "stalled";
        }
        return "timeout";
    }
};

static void check_path_controls(int a,int b,const s_motion_tx_phys &phys,int tests,
        real_point3d origin,real_point3d dest,const s_route_prefs &prefs) {
    for(int i=0;i<tests;++i) {
        ContactTrial trial={};
        trial.phys=phys;
        trial.pos=origin;
        trial.exact_goal=true;
        trial.dest=dest;
        if(i>0) {
            float angle=(i-1)*.785398163f;
            trial.pos.x+=.35f*cosf(angle);
            trial.pos.y+=.35f*sinf(angle);
            trial.vx=-1.1f*sinf(angle);
            trial.vy=1.1f*cosf(angle);
        }
        // Each perturbed body starts a new search from its own floor.
        memset(g_lane_losses,0,sizeof(g_lane_losses));
        g_route_stamp[prefs.self]=0;
        path.clear();
        int start=nav_find_nearest_reachable(trial.pos,0,prefs.who,prefs.now_tick);
        const char *result="no_path";
        if(start>=0 && nav_next_step(start,b,0,&prefs)>=0 && path.size()>1 &&
           (int)path.size()<=g_route_ahead_count+1) {
            std::vector<int> lanes(1,0);
            for(int k=1;k<(int)path.size();++k) lanes.push_back(g_route_lanes[k-1]);
            result=trial.run(path,lanes,i==0 && getenv("BOT_SCENE_TRACE"));
        }
        printf("floor_path %d %d %d %d %d\n",a,b,i,trial.lines,trial.detours);
        printf("trial %d %d %d %s %d %d %d %d %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f\n",
            a,b,i,result,trial.steps,trial.jumped,trial.advanced,trial.hit,trial.launch.x,trial.launch.y,trial.launch.z,
            trial.landed.x,trial.landed.y,trial.landed.z,trial.pos.x,trial.pos.y,trial.pos.z);
    }
}

// Independent approaches to each surveyed lane. Keep failures separated
// from rejected speed/clearance so the audit has a proper denominator.
static void check_lane_controls(int id, s_motion_tx_phys phys) {
    const auto &l=g_nav_lanes.lanes[id];
    const auto &e=l.edge;
    float norm=vec_dist_2d(e.takeoff,e.land);
    float dx=(e.land.x-e.takeoff.x)/norm,dy=(e.land.y-e.takeoff.y)/norm;
    float r=std::min(l.runway,1.25f);
    std::vector<int> nodes={e.from,e.to}, lanes={0,id};
    const char *outcomes[3]={};
    const char *focus=getenv("BOT_SCENE_TRACE_LANE");
    int contact_mask=0;
    for(int i=0;i<3;++i) {
        step_failure=0;
        float off=i==0?0.f:i==1?.14f:-.14f;
        ContactTrial trial={};
        trial.pos={e.takeoff.x-r*dx-off*dy,e.takeoff.y-r*dy+off*dx,e.takeoff.z};
        trial.vx=-dy*off*4.f;
        trial.vy=dx*off*4.f;
        trial.phys=phys;
        // Resolve the true foot height on a sloping runway. Neither
        // launch height in mid-air nor an unsupported offset counts as
        // a valid start. Keep failed starts in the denominator.
        float floor_z;
        const bool support=trial.floor(trial.pos,.41f,.41f,floor_z);
        if(support) trial.pos.z=floor_z;
        auto result=support?trial.run(nodes,lanes,focus && atoi(focus)==id):"no_floor";
        if(trial.hit) contact_mask|=1<<i;
        bool clear=!strcmp(result,"arrived") && trial.jumped==1 && trial.advanced==1;
        outcomes[i]=clear?"ok":!strcmp(result,"arrived")?"retry":result;
        if(!clear) {
            printf("miss %d %d %d %d %d %d %.3f %.3f %.3f %.3f %.3f %.3f\n",
                id,i,step_failure,trial.steps,trial.jumped,trial.hit,
                trial.launch.x,trial.launch.y,trial.launch.z,trial.pos.x,trial.pos.y,trial.pos.z);
        }
    }
    printf("check %d %s %s %s\n",id,outcomes[0],outcomes[1],outcomes[2]);
    printf("contacts %d %d\n",id,contact_mask);
}

// Whole-path control experiment on independent map endpoints. Test each
// directed pair once even if several launch lanes connect it. No lane is
// given to the planner and legacy walking/portal choices remain possible.
// Long detours beyond one production prefix and unmodelled devices are
// explicit outcomes, not successful trials or deleted rows.
static void check_deck_pairs(const s_route_prefs &prefs,const s_motion_tx_phys &phys) {
    short heads[BOT_MAX_WAYPOINTS];
    memcpy(heads,g_nav_lanes.head,sizeof(heads));
    const char *trace=getenv("BOT_SCENE_TRACE_PAIR");
    auto compare=[&](int a,int b,int i) {
        for(int pass=0;pass<2;++pass) {
            if(!pass) memset(g_nav_lanes.head,0,sizeof(heads));
            else memcpy(g_nav_lanes.head,heads,sizeof(heads));
            // Run without evidence from the preceding probe or the
            // other fork. Otherwise, subsequent planners avoid misses.
            memset(g_lane_losses[prefs.side],0,sizeof(g_lane_losses[prefs.side]));
            memset(g_leg_history[prefs.side],0,sizeof(g_leg_history[prefs.side]));
            g_route_stamp[prefs.self]=0;
            path.clear();
            ContactTrial tr={};
            tr.phys=phys;
            tr.pos=g_nav.nodes[a].pos;
            tr.dest=g_nav.nodes[b].pos;
            tr.exact_goal=true;
            const int from=nav_find_nearest_reachable(tr.pos,0,prefs.who,prefs.now_tick);
            const int to=nav_find_nearest(tr.dest,true);
            const char *outcome="no_path";
            int first=0, legs=0;
            const char *route="none";
            // Respect the production direct-walk shortcut in both
            // forks. Discovery should never be credited for a walk.
            if(from>=0 && to>=0 && vec_dist_2d(tr.pos,tr.dest)<3.5f &&
               fabsf(tr.pos.z-tr.dest.z)<.7f && nav_walk_clear(tr.pos,tr.dest,0,1.7f)) {
                route="walk";
                outcome=tr.run({from},{0},trace && atoi(trace)==i && pass);
            } else if(from>=0 && to>=0 && from==to) {
                route="same_owner";
                outcome=tr.run({from},{0},false);
            } else if(from>=0 && to>=0 && nav_next_step(from,to,0,&prefs)>=0 && path.size()>1) {
                if((int)path.size()>g_route_ahead_count+1) {
                    outcome="long_route";
                    route="long";
                } else {
                    std::vector<int> ids(1,0);
                    for(int k=1;k<(int)path.size();++k) {
                        const int id=g_route_lanes[k-1];
                        ids.push_back(id);
                        if(id) {
                            ++legs;
                            if(!first) first=id;
                        }
                    }
                    route=first?(path.size()==2?"direct":"multi"):"base";
                    outcome=tr.run(path,ids,trace && atoi(trace)==i && pass);
                }
            }
            if(pass) {
                const int base_kind=path.size()==2 && nav_special_find(from,to)
                    ? nav_special_find(from,to)->kind : 0;
                printf("selection %d %d %d %d %d\n",a,b,base_kind,(int)path.size(),
                    (int)route_walk_obstructed(a,b,&prefs));
            }
            printf("pair %d %d %d %d %d %d %s %d %d %s %d %d %d %d %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f\n",
                a,b,i,pass,from,to,route,first,legs,outcome,tr.steps,tr.jumped,tr.advanced,tr.hit,
                g_nav.nodes[a].pos.x,g_nav.nodes[a].pos.y,g_nav.nodes[a].pos.z,
                tr.dest.x,tr.dest.y,tr.dest.z,tr.pos.x,tr.pos.y,tr.pos.z);
        }
    };
    // Rechecking the same endpoints across a different discovery pass
    // must not hide the pairs that no longer have a jump in the graph.
    int count=0;
    if(scanf(" P%d",&count)==1) {
        if(count<0 || count>k_nav_lane_limit) std::abort();
        for(int k=0;k<count;++k) {
            int a,b,i;
            if(scanf("%d%d%d",&a,&b,&i)!=3 || a<0 || b<0 || a>=g_nav.count || b>=g_nav.count)
                std::abort();
            compare(a,b,i);
        }
        return;
    }
    for(int a=0;a<g_nav.count;++a) {
        int seen[k_nav_lane_per_origin],n=0;
        for(int i=heads[a];i;i=g_nav_lanes.lanes[i].next) {
            const auto &l=g_nav_lanes.lanes[i];
            const int b=l.edge.to;
            if(!route_can_use_lane(l,&prefs) || std::find(seen,seen+n,b)!=seen+n)
                continue;
            seen[n++]=b;
            compare(a,b,i);
        }
    }
}
