// Test only. Run the same input decisions at 30 Hz against static polygons.
// This approximates acceleration and air control, not Havok or moving bodies.
// Positive results are arrival ticks. Negative results distinguish retries,
// unsafe movement and timeout. An initial projected marker is reported separately.
struct s_spawn_life;
struct s_spawn_trace {
    int plans, launches, retries;
    bool arrived, rejoined;
};
static s_spawn_trace spawn_trace;
static void spawn_log(long, int, const char *event, const real_point3d &, const s_spawn_life &)
{
    spawn_trace.plans += !strcmp(event,"plan");
    spawn_trace.launches += !strcmp(event,"launch");
    spawn_trace.retries += !strcmp(event,"retry");
    spawn_trace.arrived |= !strcmp(event,"arrived");
    spawn_trace.rejoined |= !strcmp(event,"rejoined");
}
#include "spawn_drive.inc"

static int spawn_trial(const real_point3d &at,const s_spawn_exit &path,
    const s_motion_tx_phys &phys,float acceleration,bool controller=false)
{
    g_spawn_audit={};
    spawn_trace={};
    s_spawn_drive drive={path,1,1,0,1e30f,false,false};
    real_point3d p=at;
    real_vector3d v={};
    bool grounded=true;
    constexpr float dt=1.0f/30.0f;
    for (int tick=1;tick<=(controller ? 490 : 215);++tick) {
        s_spawn_input cmd={};
        if (controller) {
            // No other movement input while the bot is testing a direction.
            // The game may still dodge, fight or take another route.
            real_point3d target={};
            g_spawn_audit.probes=0;
            spawn_drive_tick(0,42,1,tick,p,v,phys,grounded,true,true,cmd,target);
            if (spawn_trace.arrived || spawn_trace.rejoined) {
                assert(grounded && spawn_owner(p)>=0);
                return tick;
            }
            if (g_spawn_audit.lives[0].done) return -5;
        } else {
            int state=spawn_steer(drive,tick,p,v,grounded,cmd);
            if (state==_spawn_arrived) return tick;
            if (state==_spawn_retry) return -1;
        }
        float x=cmd.x*phys.run_speed-v.i, y=cmd.y*phys.run_speed-v.j;
        float scale=clampf((grounded ? acceleration : 2.0f)*dt/std::max(0.001f,hypotf(x,y)),0,1);
        v.i+=x*scale; v.j+=y*scale;
        if (cmd.jump && grounded) {
            v.k=phys.jump_velocity;
            grounded=false;
        }
        real_point3d q={p.x+v.i*dt,p.y+v.j*dt,p.z};
        if (grounded && !spawn_floor(q,0.14f,0.14f)) grounded=false;
        if (!grounded) {
            q.z+=dt*(v.k-0.5f*phys.gravity*dt);
            v.k-=phys.gravity*dt;
            float t=0,normal=0;
            if (q.z<p.z && bot_ray_static({p.x,p.y,p.z+0.001f},{q.x-p.x,q.y-p.y,q.z-p.z-0.001f},&t,&normal)) {
                if (normal<g_phys.walk_k) return -2;
                q.z=p.z+0.001f+t*(q.z-p.z-0.001f);
                grounded=true;
                v.k=0;
            }
        }
        float min_z=controller ? at.z-g_phys.safe_fall : path.land.z-0.55f;
        if (!spawn_body(q) || bot_line_out_of_bounds(p,q) || q.z<min_z) return -3;
        p=q;
    }
    return -4;
}

static void check_spawn_exits() {
    const s_motion_tx_phys phys={4.17f,3.08f,2.25f,.22f};
    const real_point3d origin={-1.85f,0,3.7f}, goal={5,0,1.3f};
    auto scene=[&](float near_x) {
        reset_scene(.25f);
        g_phys.gravity=phys.gravity;
        g_phys.stand_height=.72f;
        g_phys.radius=.17f;
        g_phys.safe_fall=4.f;
        add_solid(-3,-2,3.4f,0,2,3.7f);
        add_solid(near_x,-3,0,8,3,1.3f);
        add_rect_world(near_x,-3,8,3,1.3f,1.3f,add_node(4,0,1.3f));
        int other=add_node(6,0,1.3f);
        g_nav.nodes[0].neighbors[0]=(short)other;
        g_nav.nodes[0].neighbor_count=1;
        assert(surf_index());
    };
    s_spawn_exit exit={};
    scene(3.0f);
    assert(spawn_owner(origin)<0 && spawn_owner(goal)==0);
    real_point3d floor;
    const real_point3d over={origin.x,origin.y,origin.z+1.2f};
    assert(spawn_start(over,floor) && fabsf(floor.z-origin.z)<0.01f);
    assert(!spawn_start(over,floor,true)); // never route through a platform
    assert(spawn_start(origin,floor,true));
    assert(spawn_probe(exit,origin,goal,phys,0) && exit.kind==_spawn_jump);
    for(float accel : {8.f,14.f}) assert(spawn_trial(origin,exit,phys,accel)>0);
    // A direction with a good arc can still fail runtime validation.
    // Check the actual plan, takeoff safety check and arrival handoff.
    for(float accel : {8.f,14.f}) {
        assert(spawn_trial(origin,exit,phys,accel,true)>0);
        assert(spawn_trace.plans && spawn_trace.launches && spawn_trace.arrived);
    }
    // A bot which never actually leaves the spawn must not report success.
    s_spawn_drive drive={exit,1,1,0,1e30f,false,false};
    s_spawn_input input={};
    assert(spawn_steer(drive,1,origin,{},true,input)==_spawn_driving);
    assert(spawn_steer(drive,29,origin,{},true,input)==_spawn_retry);
    assert(spawn_steer(drive,30,exit.takeoff,{},true,input)==_spawn_retry);
    g_nav.nodes[0].pos.z+=2.f;
    assert(spawn_owner(goal)<0);
    g_nav.nodes[0].pos.z-=2.f;
    g_nav.nodes[1].kind=5;
    assert(spawn_owner(goal)<0);
    g_nav.nodes[1].kind=4;
    add_solid(-.1f,-2,4.6f,2,2,5.6f);
    assert(!spawn_probe(exit,origin,goal,phys,0)); // low headroom
    scene(.25f);
    assert(spawn_probe(exit,origin,goal,phys,0) && exit.kind==_spawn_drop);
    assert(spawn_trial(origin,exit,phys,14.f)>0);
    add_oob(0,-4,0,1,4,7);
    assert(!spawn_probe(exit,origin,goal,phys,0)); // a kill volume across the path
    scene(.25f);
    g_phys.safe_fall=1.5f;
    assert(!spawn_probe(exit,origin,goal,phys,0));
    scene(6.5f);
    assert(!spawn_probe(exit,origin,goal,phys,0)); // too far
    puts("Spawn exits, clearance, trajectory, arrival and timeout checks passed");
}
