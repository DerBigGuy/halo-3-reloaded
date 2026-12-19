// Host for the production route search. lab.py generates planner.inc in a temporary directory.
#define _CRT_SECURE_NO_WARNINGS
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <vector>
#include <cassert>
#define BOT_MAX_WAYPOINTS 4096
#define BOT_MAX_NEIGHBORS 14
#define BOT_MAX_SPECIAL 3000
struct real_point3d { float x,y,z; };
float vec_dist_sq(real_point3d a,real_point3d b) {
    float x=a.x-b.x,y=a.y-b.y,z=a.z-b.z;
    return x*x+y*y+z*z;
}
float vec_dist(real_point3d a,real_point3d b) { return sqrtf(vec_dist_sq(a,b)); }
float vec_dist_2d(real_point3d a,real_point3d b) { return hypotf(a.x-b.x,a.y-b.y); }
float clampf(float a,float b,float c) { return std::clamp(a,b,c); }
#include "graph.inc"
struct { int count,built_for_scenario,seeded_count,bottom_count; bool surveyed,vantage_ready; float vantage_good; s_bot_waypoint nodes[4096]; } g_nav;
struct s_bot_motion { struct s_delay { short from,to; long until; } delay[4]; };
struct s_bot_brain { bool alive; int side; s_bot_motion motion; } g_brains[16];
struct s_travel_response { real_point3d danger,support; bool supported,ahead; };
long g_route_stamp[16],g_route_stamp_tick[16],g_route_mark[16][4096],g_route_stamp_next=1;
float g_side_danger[16][4096];
// No live players, place reports, player training or runtime-injected portals in a saved graph.
#include "place_types.inc"
struct { int link_count; } g_training;
bool g_train_use_valid;
unsigned char g_train_use[4096][14];
void bot_train_use_rebuild() { assert(false); }
int place_of_node(int) { return -1; }
float motion_recent_visit(int,int,long) { return 0; }
bool bot_node_unreachable(const s_bot_brain*,int,long) { return false; }
static int banned_to = -1;
float bot_portal_edge_cost(int,int to,float cost) { return to==banned_to ? 1e6f : cost; }
struct c_area {};
bool obj_in_area(const c_area *,const real_point3d &) { return false; }
std::vector<int> path;
void capture(const short *parent,int start,int goal) {
    for (int i=goal;i!=start;i=parent[i]) {
        assert(i>=0 && i<g_nav.count && path.size()<4096);
        path.push_back(i);
    }
    path.push_back(start);
    std::reverse(path.begin(),path.end());
}
#include "planner.inc"
#include "mp_bots_traversal_io.inl"
static void leg_result(int slot,int from,int to,long now,bool landed,int lane) {
    if (lane) nav_lane_result(0,lane,now,landed);
    else leg_observe(0,slot,from,to,now,landed);
}
#include "flight_fixture.h"
#include "../tests/bot_discovery_scene.h"
#include "collision_scene.h"
#include "mp_bots_discovery.inl"
static bool bot_ray_solid(const real_point3d &from, const real_vector3d &delta,long, float *fraction,
                          float *normal=nullptr) {
    return bot_ray_static(from,delta,fraction,normal);
}
#include "probe.inc"
#include "select.inc"
#include "places.inc"
#include "collision_trial.h"
#include "survey_fixture.h"
#include "mp_bots_spawn.inl"
#include "spawn_fixture.h"

static void check_place_propagation() {
    nav_lanes_clear();
    g_nav={};
    g_phys.read=true;
    g_phys.gravity=4.17f;
    g_phys.gravity_scale=1.f;
    g_phys.run_speed=2.25f;
    g_phys.jump_velocity=3.08f;
    g_nav.count=g_places.nav_count=5;
    g_places.count=4;
    memset(g_places.of_node,PLACE_NONE,sizeof(g_places.of_node));
    for (int i=0;i<5;i++) {
        g_nav.nodes[i].pos={(float)i*2,0,0};
        if(i==4) break;
        g_places.of_node[i]=(unsigned char)i;
        g_places.order[i]=(short)i;
        auto &p=g_places.p[i];
        p.first=(short)i;
        p.count=1;
        p.centre=g_nav.nodes[i].pos;
    }
    for(int i : {0,2}) g_nav.nodes[i].neighbors[g_nav.nodes[i].neighbor_count++]=(short)(i+1);
    places_measure_walk();
    g_places.sees[0][1]=57;
    assert(g_places.walk[0][3]>1e20f);
    nav_discovery_offer(1,2,{2,0,0},{4,0,0},1,1,1,false);
    places_add_lanes(1,true);
    assert(g_places.walk[0][3]<7 && g_places.walk[3][0]>1e20f);
    nav_discovery_offer(4,3,{8,0,0},{6,0,0},1,1,1,false);
    nav_discovery_offer(3,0,{6,0,0},{0,0,0},1,1,1,false); // too far for a standard player
    places_add_lanes(3,true);
    assert(g_places.count==5 && g_places.of_node[4]==4 && g_places.sees[0][1]==57);
    assert(g_places.walk[4][3]<3 && g_places.walk[3][0]>1e20f);
    float memo[5][5];
    for(int i=0;i<5;++i) for(int j=0;j<5;++j) memo[i][j]=g_places.walk[i][j];
    g_nav_lanes.complete=true;
    places_measure_walk();
    for(int i=0;i<5;++i) for(int j=0;j<5;++j) assert(fabsf(memo[i][j]-g_places.walk[i][j])<.001f);
    assert(g_places.sees[0][1]==57 && g_places.lanes_final);
    puts("Directed place distances and live discovery checks passed");
}

static void check_ground_contact() {
    auto traverse=[](float rise,bool overhead,bool gap) {
        reset_scene(.5f);
        add_solid(-2,-1,1,gap?-.5f:0.f,1,2);
        add_solid(0,-1,1,2,1,2+rise);
        if(overhead) add_solid(-.5f,-1,2+g_phys.stand_height+.03f,.5f,1,3);
        ContactTrial t={};
        t.pos={-.8f,0,2};
        t.phys={4.17f,3.08f,2.25f,.22f};
        for(int i=0;i<20;i++) t.integrate(1,0,false);
        return t;
    };
    reset_scene(.5f);
    g_surf.ready=true;
    add_solid(-2,-1,1,.08f,1,2);
    add_solid(.38f,-1,1,2,1,2);
    // Old centre rays, spaced .5 apart, miss this .30-wide slot.
    assert(bot_ground_between({-1,0,2},{1,0,2},0,.35f));
    assert(!nav_walk_clear({-1,0,2},{1,0,2},0,1.7f));
    auto stair=traverse(.10f,false,false);
    assert(stair.grounded && !stair.hit && stair.pos.x>.3f && fabsf(stair.pos.z-2.1f)<.001f);
    for(auto t : {traverse(.28f,false,false),traverse(.10f,true,false),traverse(.10f,false,true)})
        assert(t.pos.x<0 && t.hit);
    puts("Grounded steps, railings, ceilings and unsupported approach checks passed");
}

// Discover parallel approaches, add a physical obstacle after planning,
// and let the live collision and graph functions resolve the detour.
static void check_blocked_runway() {
    reset_scene();
    add_solid(-3,-4,1.5f,0,4,2);
    add_solid(1.5f,-4,1.5f,4.5f,4,2);
    add_rect_world(-3,-4,0,4,2,2,add_node(-1.5f,0,2));
    add_rect_world(1.5f,-4,4.5f,4,2,2,add_node(3,0,2));
    surf_index();
    nav_discovery_reset();
    nav_lanes_clear();
    for (int i=0; !nav_discovery_step(k_nd_live_budget); ++i) assert(i<500);
    s_route_prefs prefs={};
    prefs.gravity=g_phys.gravity;
    prefs.jump_velocity=g_phys.jump_velocity;
    prefs.run_speed=g_phys.run_speed;
    prefs.tuck_height=g_phys.stand_height-g_phys.crouch_height;
    auto choose=[&](int slot,long now) {
        prefs.self=slot;
        prefs.now_tick=now;
        path.clear();
        assert(nav_next_step(0,1,0,&prefs)==1 && path.size()==2 && g_route_lanes[0]>0);
        return (int)g_route_lanes[0];
    };
    const s_motion_tx_phys phys={prefs.gravity,prefs.jump_velocity,prefs.run_speed,prefs.tuck_height};
    const int first=choose(0,100);
    const auto &e=g_nav_lanes.lanes[first].edge;
    const float x=.5f*(e.takeoff.x+e.land.x),y=.5f*(e.takeoff.y+e.land.y);
    assert(nav_lane_ready(0,first,0,100,phys,true));
    add_solid(x-.10f,y-.35f,1.95f,x+.10f,y+.35f,4);
    assert(!nav_lane_ready(0,first,0,101,phys,true));
    const int alternate=choose(0,102);
    assert(alternate!=first && nav_lane_ready(0,alternate,0,102,phys,true));
    ContactTrial actor={};
    actor.phys=phys;
    actor.exact_goal=true;
    actor.pos=g_nav.nodes[0].pos;
    actor.dest=g_nav.nodes[1].pos;
    assert(!strcmp(actor.run({0,1},{0,alternate},false),"arrived"));
    assert(actor.jumped==1 && actor.advanced==1 && !actor.hit);
    g_solids.pop_back();
    // A gravity-dependent veto remains private. After expiry the
    // original lane is again the cheapest. A blocked runway is shared.
    assert(choose(1,103)==first && choose(0,146)==first);
    add_solid(e.takeoff.x-.5f,e.takeoff.y-.6f,2,e.takeoff.x-.2f,e.takeoff.y+.6f,3);
    assert(!nav_lane_ready(0,first,0,150,phys,true));
    assert(choose(1,151)!=first);
    g_solids.pop_back();
    assert(choose(1,188)==first);
    nav_lanes_clear();
    puts("Blocked crossing, physical alternate route and expiry checks passed");
}

static void check_discovery_to_planner() {
    check_blocked_runway();
    check_ground_contact();
    build_blackout_opening(false);
    // Standing height is clear over this low rail, but a direct walk is
    // not. A shallow pit between two level decks is not a shortcut either.
    assert(nav_walk_clear({-2,0,2},{-.5f,0,2},0,1.7f));
    add_solid(-1.55f,-1,2,-1.35f,1,2.32f);
    assert(!nav_walk_clear({-2,0,2},{-.5f,0,2},0,1.7f));
    auto initial=g_nav.nodes[0].pos;
    g_nav.nodes[0].pos={-1.15f,0,2};
    int near_side=add_node(-2.95f,0,2);
    assert(nav_find_nearest_reachable({-2.f,0,2},0)==near_side);
    --g_nav.count;
    g_nav.nodes[0].pos=initial;
    g_solids.pop_back();
    assert(!nav_walk_clear({-.40f,.6f,2},{2.f,.6f,2},0,1.7f));
    nav_discovery_reset();
    nav_lanes_clear();
    for (int i=0; !nav_discovery_step(k_nd_live_budget); ++i) assert(i<500);
    assert(g_nav_lanes.count>0);
    s_route_prefs prefs={};
    prefs.gravity=g_phys.gravity;
    prefs.jump_velocity=g_phys.jump_velocity;
    prefs.run_speed=g_phys.run_speed;
    prefs.tuck_height=g_phys.stand_height-g_phys.crouch_height;
    const s_motion_tx_phys phys={prefs.gravity,prefs.jump_velocity,prefs.run_speed,prefs.tuck_height};
    path.clear();
    assert(nav_next_step(0,1,0,&prefs)==1);
    int id=g_route_lanes[0], why=-1;
    const auto *lane=nav_lane_get(id,0,1);
    assert(lane && nav_lane_probe(*lane,phys,0,&why) && why==0);
    // An object has appeared mid-flight since surveying. Reject this arc
    // even with a clear platform at both ends, then re-open when it moves.
    add_solid(.68f,-2.f,1.8f,.89f,2.5f,4.f);
    assert(!nav_lane_probe(*lane,phys,0,&why) && why==4);
    assert(!nav_lane_ready(0,id,0,125,phys,true));
    assert(nav_lane_vetoed(0,*lane,169) && !nav_lane_vetoed(1,*lane,169));
    g_solids.pop_back();
    assert(!nav_lane_ready(0,id,0,169,phys,true));
    assert(nav_lane_ready(0,id,0,170,phys,true));
    assert(nav_lane_probe(*lane,phys,0,&why));
    path.clear();
    assert(nav_next_step(1,0,0,&prefs)==0 && g_route_lanes[0]);
    build_blackout_opening(true);
    nav_discovery_reset();
    nav_lanes_clear();
    for (int i=0; !nav_discovery_step(k_nd_live_budget); ++i) assert(i<500);
    for (int k=1;k<=g_nav_lanes.count;++k)
        assert(!nav_lane_get(k,0,1) && !nav_lane_get(k,1,0));
    puts("Discovery, planner and simulated obstruction checks passed");
    check_place_propagation();
}

// In-memory discovery on local collision surfaces. No human crossings
// or saved special moves are supplied to the boundary search.
static int inspect_scene(const char *floor, bool spawns=false, bool observed=false) {
    if(floor) {
        std::ifstream stream(floor,std::ios::binary|std::ios::ate);
        auto size=stream.tellg();
        if(size<40 || size>SURF_MAX_BYTES) return 16;
        std::vector<unsigned char> bytes((size_t)size);
        stream.seekg(0);
        if(!stream.read((char*)bytes.data(),size) ||
           !surf_file_read(bytes.data(),(unsigned)size,g_nav.count) || !g_surf.ready) return 16;
    }
    if(!collision_scene::read()) return 17;
    g_phys.read=true;
    g_phys.gravity_scale=g_phys.trait_speed=g_phys.trait_gravity=1;
    if(scanf("%f%f%f%f%f%f%f%f%f",&g_phys.gravity,&g_phys.jump_velocity,&g_phys.run_speed,
           &g_phys.stand_height,&g_phys.crouch_height,&g_phys.radius,&g_phys.walk_k,
           &g_phys.soft_fall,&g_phys.safe_fall)!=9) return 18;
    g_phys.slope_tan=sqrtf(1-g_phys.walk_k*g_phys.walk_k)/g_phys.walk_k;
    g_phys.jump_height=g_phys.jump_velocity*g_phys.jump_velocity/(2*g_phys.gravity);
    if(spawns) {
        // Read the seed packet on all maps, but only replace a rejected
        // cache. The floor loss test is the same one used by the host.
        if (!blind_survey(nav_lost_playable_floor(g_nav.nodes,g_nav.count))) return 21;
        const s_motion_tx_phys phys = {g_phys.gravity,g_phys.jump_velocity,g_phys.run_speed,
                                     g_phys.stand_height-g_phys.crouch_height};
        real_point3d p;
        while(scanf("%f%f%f",&p.x,&p.y,&p.z)==3) {
            s_spawn_exit link={};
            const auto before=p;
            const bool valid=spawn_start(before,p);
            const int owner=valid ? spawn_owner(p) : -1;
            int i=0;
            if(valid) for(;i<k_spawn_headings;++i)
                if(spawn_bearing(link,p,spawn_centre(),phys,i)) break;
            // Authored markers can be in the air or embedded in trim.
            // Recorded positions already reflect the engine's placement.
            const auto &feet=observed ? before : p;
            int normal=link.kind ? spawn_trial(feet,link,phys,14.0f) : 0;
            int slow=link.kind ? spawn_trial(feet,link,phys,8.0f) : 0;
            printf("%d %d %d %d %d %d %.3f %.3f %.3f %.3f %.3f %.3f",normal,slow,valid && vec_dist_2d(p,before)>0.01f ? 2 : (int)valid,owner,link.kind,i,
                   link.takeoff.x,link.takeoff.y,link.takeoff.z,link.land.x,link.land.y,link.land.z);
            if (valid && owner<0) {
                for (float accel : {14.f,8.f}) {
                    int ticks=spawn_trial(feet,link,phys,accel,true);
                    printf(" %d %d %d %d %d",ticks,spawn_trace.plans,spawn_trace.launches,spawn_trace.retries,(int)spawn_trace.rejoined);
                }
            }
            puts("");
        }
        return feof(stdin) ? 0 : 23;
    }
    if(!floor && !blind_survey()) return 21;
    nav_discovery_reset();
    // L rows supplied only for an explicit controller comparison, never
    // on a blind reconstruction. Keep their IDs and positions unchanged.
    if (!floor || !g_nav_lanes.complete) {
        nav_lanes_clear();
        for(int i=0; !nav_discovery_step(k_nd_live_budget); ++i) if(i>=50000) return 19;
    }
    auto &s=g_nd.stats;
    printf("scan %d %ld %ld %ld %ld %ld %ld %d %d %d\n",(int)collision_scene::mesh.size(),s.ticks,
        s.rects_scanned,s.anchors_tested,s.candidates_tested,s.rays,s.spheres,
        g_nav_lanes.count,g_nav_lanes.full,g_nav_lanes.rejected);
    printf("effort %ld %ld %ld %ld\n",s.rej_access,s.reanchored,s.peak_work,(long)k_nd_live_budget);
    s_route_prefs p={};
    p.gravity=g_phys.gravity; p.jump_velocity=g_phys.jump_velocity;
    p.tuck_height=g_phys.stand_height-g_phys.crouch_height;
    p.run_speed=g_phys.run_speed;
    p.jump_reach=g_phys.jump_height+.8f*p.tuck_height;
    p.gap_reach=1.7f*p.run_speed*p.jump_velocity/p.gravity;
    p.now_tick=100;
    p.caution=1.f;
    p.who=&g_brains[0];
    const s_motion_tx_phys phys={p.gravity,p.jump_velocity,p.run_speed,p.tuck_height};
    g_nav_lanes.safe_impact_sq=1.8f*nd_effective_gravity()*nd_safe_fall();
    // Measure each physical candidate before pruning isolates. Separately
    // report which candidates remain eligible for normal route selection.
    for (int k=1;k<=g_nav_lanes.count;++k) {
        int why=0;
        const auto &l=g_nav_lanes.lanes[k];
        auto actor=phys;
        if(l.min_speed>actor.run_speed) actor.run_speed=l.min_speed+.02f;
        if(nav_lane_probe(l,actor,0,&why))
            check_lane_controls(k,actor);
    }
    // No outcomes from the isolated probes may train the planner.
    memset(g_lane_losses,0,sizeof(g_lane_losses));
    if (!floor) {
        g_nav.seeded_count=g_nav.count;
        g_nav.surveyed=true;
        int kept=0;
        int removed=nav_prune_topology(kept);
        printf("prune %d %d\n",kept,removed);
    }
    for(int k=1;k<=g_nav_lanes.count;k++) {
        const auto &l=g_nav_lanes.lanes[k];
        const auto &e=l.edge;
        int why=0;
        if(!nav_lane_node(e.from) || !nav_lane_node(e.to))
            printf("inactive %d\n",k);
        if(!nav_lane_probe(l,phys,0,&why) && why>1)
            nav_lane_veto(0,k,p.now_tick);
        printf("lane %d %d %d %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %d %d\n",
            k,e.from,e.to,e.takeoff.x,e.takeoff.y,e.takeoff.z,e.land.x,e.land.y,e.land.z,
            l.runway,l.width,l.min_speed,(int)l.crouch|((int)l.walk_obstructed<<1),why);
    }
    real_point3d origin,dest;
    while(scanf("%f%f%f%f%f%f",&origin.x,&origin.y,&origin.z,&dest.x,&dest.y,&dest.z)==6) {
        const int a=nav_find_nearest_reachable(origin,0,p.who,p.now_tick);
        const int b=nav_find_nearest(dest,true);
        if(a<0 || b<0 || a>=g_nav.count || b>=g_nav.count) return 20;
        p.self=0;
        // Keep the old map as a control, then use the full set of offers.
        short heads[BOT_MAX_WAYPOINTS];
        memcpy(heads,g_nav_lanes.head,sizeof(heads));
        for(int pass=0;pass<2;++pass) {
            if(pass==0) memset(g_nav_lanes.head,0,sizeof(heads));
            else memcpy(g_nav_lanes.head,heads,sizeof(heads));
            path.clear();
            g_route_stamp[0]=0;
            int step=nav_next_step(a,b,0,&p);
            printf("path %d %d %d %d",a,b,pass,step);
            for(int i=0;i<(int)path.size();++i)
                printf(" %d:%d",path[i],i>0 && i<=g_route_ahead_count?g_route_lanes[i-1]:0);
            puts("");
            for(int z=1;z<(int)path.size();++z) {
                int from=path[z-1],to=path[z];
                int lane=z<=g_route_ahead_count?g_route_lanes[z-1]:0;
                const auto *edge=lane?&g_nav_lanes.lanes[lane].edge:nav_special_find(from,to);
                auto l=g_nav.nodes[from].pos,r=g_nav.nodes[to].pos;
                auto x=edge?edge->takeoff:l,y=edge?edge->land:r;
                printf("leg %d %d %d %d %d %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f\n",
                    pass,from,to,lane,edge?(int)edge->kind:0,l.x,l.y,l.z,r.x,r.y,r.z,
                    x.x,x.y,x.z,y.x,y.y,y.z);
            }
            if(pass && step>=0) check_path_controls(a,b,phys,9,origin,dest,p);
        }
        // Re-plan independently with life-specific route preference and
        // the range of risk costs used by healthy and cautious bots. Do
        // not reuse the last plan, the course endpoint or any probe losses.
        for(int seed=0;seed<16;++seed) {
            memset(g_lane_losses,0,sizeof(g_lane_losses));
            auto varied=p;
            varied.cautious=(seed&1)!=0;
            varied.caution=(varied.cautious?1.35f:1.f)-.35f*(float)(seed/2)/7.f;
            varied.taste=.25f;
            varied.taste_seed=(unsigned)(seed*2654435761u+40503u);
            path.clear();
            g_route_stamp[0]=0;
            int step=nav_next_step(a,b,0,&varied);
            int id=0,count=0;
            if(step>=0) {
                for (int i=0;i<g_route_ahead_count;++i) if(g_route_lanes[i]) {
                    id=g_route_lanes[i];
                    ++count;
                }
            }
            // Measure the actual flight. Controller launch windows need
            // not coincide with the nominal edge point used by Dijkstra.
            ContactTrial trial={};
            trial.phys=phys;
            trial.pos=origin;
            trial.exact_goal=true;
            trial.dest=dest;
            const char *result="no_path";
            if(step>=0 && path.size()>1 && (int)path.size()<=g_route_ahead_count+1) {
                std::vector<int> ids(1,0);
                for(int i=1;i<(int)path.size();++i) ids.push_back(g_route_lanes[i-1]);
                result=trial.run(path,ids,false);
            }
            printf("choice %d %d %d %d %d %d %.3f %.3f %.3f %.3f %.3f %.3f %s %d %d %d %.3f %.3f %.3f\n",
                a,b,seed,step,id,count,trial.launch.x,trial.launch.y,trial.launch.z,
                trial.landed.x,trial.landed.y,trial.landed.z,result,trial.jumped,trial.advanced,
                trial.hit,trial.pos.x,trial.pos.y,trial.pos.z);
        }
    }
    if(getenv("BOT_SCENE_PAIRS")) check_deck_pairs(p,phys);
    return 0;
}

static void check_lanes() {
    // Full adjacency and two different runways between the same floors.
    g_nav.count=2;
    g_nav.nodes[0].neighbor_count=BOT_MAX_NEIGHBORS;
    g_nav.nodes[1].pos={0,2.6f,.3f};
    nav_discovery_offer(0,1,{0,0,0},{0,2.6f,.3f},1.2f,1.5f,2.1f,false);
    nav_discovery_offer(0,1,{.05f,0,0},{.05f,2.6f,.3f},1.2f,1.5f,2.1f,false);
    nav_discovery_offer(0,1,{1,0,0},{1,2.6f,.3f},1.1f,.7f,2.1f,true);
    assert(g_nav_lanes.count==2 && g_nav_lanes.duplicate==1 && !nav_lane_get(1,1,0));
    s_route_prefs p={};
    p.gravity=4.17f; p.jump_velocity=3.08f; p.tuck_height=.22f; p.run_speed=2.25f;
    p.now_tick=100;
    p.who=&g_brains[0];
    auto route=[&]() {
        path.clear();
        int step=nav_next_step(0,1,0,&p);
        float gap;
        assert(nav_closest_reachable(0,g_nav.nodes[1].pos,nullptr,&gap,&p)==(step==1 ? 1 : 0));
        return step==1 ? (int)g_route_lanes[0] : -1;
    };
    assert(route()==1);
    assert(nav_next_step(1,0,0,&p)==-1);
    // Direct walking wins on open ground. A proven barrier must send
    // this biped to a measured jump, never force a slower biped to jump.
    g_nav.nodes[0].neighbors[0]=1;
    assert(route()==0);
    g_nav_lanes.lanes[1].walk_obstructed=true;
    assert(route()==1);
    p.run_speed=1.f;
    assert(!route_walk_obstructed(0,1,&p) && route()==0);
    p.run_speed=2.25f;
    g_nav.nodes[0].neighbors[0]=0;
    nav_lane_result(0,1,100,false);
    assert(route()==2);
    p.side=1;
    assert(route()==1);
    p.side=0;
    nav_lane_result(0,1,100,true);
    nav_lane_veto(0,1,100);
    assert(route()==2);
    p.self=1;
    assert(route()==1);
    p.self=0;
    g_nav_lanes.lanes[2].blocked_until=190;
    assert(route()==-1);
    p.now_tick=145;
    assert(route()==1);
    p.now_tick=200;
    p.run_speed=1.3f;
    assert(route()==-1);
    p.gravity=2.f;
    assert(route()==1);
    p.gravity=8.f;
    p.run_speed=2.25f;
    assert(route()==-1);
    // A much faster biped could clear the distance under high gravity,
    // but falling from the apex would exceed its safe landing speed.
    auto shelf=g_nav_lanes.lanes[1].edge;
    shelf.takeoff={.3f,0.f,-.32f};
    assert(nav_cross_setup(shelf,2.6f)>2.5f);
    shelf.takeoff={0.f,1.1f,-.32f};
    assert(nav_cross_setup(shelf,2.6f)<1.f);
    auto down=g_nav_lanes.lanes[1];
    down.edge.land.z=-2.f;
    g_nav_lanes.safe_impact_sq=1.8f*4.17f*4.f;
    assert(nav_lane_fits(down,4.17f,3.08f,3.5f,.22f));
    assert(!nav_lane_fits(down,8.f,3.08f,3.5f,.22f));
    assert(nav_lane_fits(down,2.5f,3.08f,3.5f,.22f));
    unsigned char bytes[96];
    assert(!nav_lane_write(bytes,sizeof(bytes),2));
    g_nav_lanes.complete=true;
    assert(!nav_lane_write(bytes,sizeof(bytes)-1,2));
    assert(nav_lane_write(bytes,sizeof(bytes),2)==sizeof(bytes));
    nav_lanes_clear();
    assert(!nav_lane_read(bytes,sizeof(bytes)-1));
    assert(nav_lane_read(bytes,sizeof(bytes)));
    assert(nav_lane_get(1,0,1)->walk_obstructed && !nav_lane_get(1,0,1)->logged);
    assert(nav_lane_get(2,0,1)->crouch && !nav_lane_get(2,0,1)->blocked_until);
    nav_lanes_clear();
    bytes[8+44+4]=255; // corrupt the second row
    assert(!nav_lane_read(bytes,sizeof(bytes)) && !g_nav_lanes.count && !g_nav_lanes.complete);
    // A later strip finds a slightly shorter approach that needs
    // standard speed. Its publication cannot move a jump in flight.
    p.gravity=4.17f;
    nav_discovery_offer(0,1,{0,0,0},{0,2.90f,.3f},1.2f,1.5f,2.31f,false);
    const auto *active=nav_lane_get(1,0,1);
    assert(active && route()==-1);
    nav_discovery_offer(0,1,{0,0,0},{0,2.69f,.3f},1.2f,1.5f,2.16f,false);
    assert(route()==2 && active==nav_lane_get(1,0,1) && active->edge.land.y==2.90f);
    g_nav_lanes.complete=true;
    assert(nav_lane_write(bytes,sizeof(bytes),2)==sizeof(bytes));
    nav_lanes_clear();
    assert(nav_lane_read(bytes,sizeof(bytes)) && route()==2);
    nav_lanes_clear();
    // A directed jump is the only return from 8. Node 9 really has no
    // way home. A temporary obstruction must not remove 8 permanently.
    g_nav={};
    g_nav.surveyed=true;
    g_nav.count=g_nav.seeded_count=10;
    for(int i=0;i<10;++i) {
        auto &w=g_nav.nodes[i];
        w.kind=i==0?0:1;
        w.pos={(float)i,0,0};
        if (i<8) w.neighbors[w.neighbor_count++]=(short)((i+1)%8);
    }
    for(int i : {8,9})
        nav_discovery_offer(0,i,{0,0,0},{2,0,0},1,1,1,false);
    nav_discovery_offer(8,0,{8,0,0},{6,0,0},1,1,1,false);
    g_nav_lanes.lanes[3].blocked_until=100;
    int kept=0;
    assert(nav_prune_topology(kept)==1 && kept==9 && g_nav.nodes[8].kind!=5 && g_nav.nodes[9].kind==5);
    nav_lanes_clear();
    g_nav={};
    puts("Parallel route, trait, block, pruning and cache checks passed");
}

int main(int argc, char **argv) {
    if (argc==2 && !strcmp(argv[1],"blind")) return inspect_scene(nullptr);
    if (argc==2 && !strcmp(argv[1],"lanes")) { check_lanes(); check_discovery_to_planner(); check_spawn_exits(); return 0; }
    // The closest floor is only accessible through a special link.
    g_nav.count=2;
    g_nav.nodes[0].neighbor_count=1;
    g_nav.nodes[0].neighbors[0]=1;
    g_nav.nodes[1].pos={2,0,1};
    g_nav_special_count=1;
    auto &link=g_nav_special[0];
    link.to=1; link.kind=_nav_special_climb; link.land=g_nav.nodes[1].pos;
    s_route_prefs limits={};
    limits.jump_reach=.5f;
    float gap;
    auto nearest=[&](){return nav_closest_reachable(0,g_nav.nodes[1].pos,nullptr,&gap,&limits);};
    assert(nearest()==0 && gap>2);
    limits.jump_reach=1;
    assert(nearest()==1 && gap==0);
    link.kind=_nav_special_gap;
    limits.gap_reach=1;
    assert(nearest()==0);
    limits.gap_reach=2;
    assert(nearest()==1);
    banned_to=1;
    assert(nearest()==0);
    banned_to=-1;
    g_special_indexed=-1;
    link={};
    g_nav.nodes[0]={};
    g_nav.nodes[1]={};
    if (scanf("%d%d",&g_nav.count,&g_nav_special_count)!=2 || g_nav.count<2 ||
        g_nav.count>4096 || g_nav_special_count<0 || g_nav_special_count>3000) return 2;
    for (int i=0;i<g_nav.count;i++) {
        auto &w=g_nav.nodes[i];
        if (scanf("%f%f%f%hhu%hhu",&w.pos.x,&w.pos.y,&w.pos.z,&w.kind,&w.neighbor_count)!=5 ||
            w.neighbor_count>14) return 2;
        for (int j=0;j<w.neighbor_count;j++)
            if (scanf("%hd",&w.neighbors[j])!=1) return 2;
    }
    for (int i=0;i<g_nav_special_count;i++) {
        auto &e=g_nav_special[i];
        if (scanf("%hd%hd%hhu%f%f%f%f%f%f",&e.from,&e.to,&e.kind,&e.takeoff.x,&e.takeoff.y,
            &e.takeoff.z,&e.land.x,&e.land.y,&e.land.z)!=9 || e.from<0 || e.from>=g_nav.count) return 2;
    }
    int lane_count=0;
    if (scanf(" L%d",&lane_count)==1) {
        if (lane_count<0 || lane_count>k_nav_lane_limit) return 15;
        for (int i=0;i<lane_count;++i) {
            int from,to,tuck;
            real_point3d a,b;
            float runway,width,speed;
            if (scanf("%d%d%d%f%f%f%f%f%f%f%f%f",&from,&to,&tuck,&a.x,&a.y,&a.z,&b.x,&b.y,&b.z,
                      &runway,&width,&speed)!=12) return 15;
            if(tuck<0 || tuck>3) return 15;
            nav_discovery_offer(from,to,a,b,runway,width,speed,(tuck&1)!=0,(tuck&2)!=0);
        }
        if (g_nav_lanes.count!=lane_count) return 15;
        g_nav_lanes.complete=true;
    }
    if (argc==3 && !strcmp(argv[1],"spawn-samples")) return inspect_scene(argv[2],true,true);
    if (argc==3 && !strcmp(argv[1],"spawns")) return inspect_scene(argv[2],true);
    if (argc==3 && !strcmp(argv[1],"scene")) return inspect_scene(argv[2]);
    if (argc==2 && !strcmp(argv[1],"examples")) {
        int map;
        unsigned long long survey;
        if (scanf("%d%llx",&map,&survey)!=2) return 14;
        std::vector<s_bot_waypoint> original(g_nav.nodes,g_nav.nodes+g_nav.count);
        long original_specials=g_nav_special_count;
        nav_gap_reset();
        nav_gap_install(map,survey);
        printf("%d\n",g_gap_count);
        for (int i=0;i<g_gap_count;++i) {
            const auto &e=g_nav_special[g_gap_first+i];
            assert(nav_special_find(e.from,e.to)==&e);
            printf("%d %d %d %.6f %.6f %.6f %.6f %.6f %.6f\n",e.from,e.to,e.kind,
                   e.takeoff.x,e.takeoff.y,e.takeoff.z,e.land.x,e.land.y,e.land.z);
        }
        std::vector<s_bot_waypoint> saved(g_nav.nodes,g_nav.nodes+g_nav.count);
        long count=g_nav_special_count;
        nav_gap_strip(saved.data(),g_nav.count,&count);
        assert(count==original_specials);
        for (int i=0;i<g_nav.count;++i) {
            assert(original[i].neighbor_count==saved[i].neighbor_count);
            assert(std::equal(original[i].neighbors,original[i].neighbors+original[i].neighbor_count,saved[i].neighbors));
        }
        argc=1;
    }
    if (argc==3 && !strcmp(argv[2],"sweep")) sweeping=true;
    if (argc>=2) return flight_cases(argv[1],argc==3,argc==3 && !strcmp(argv[2],"approach"),
                                    sweeping || (argc==3 && !strcmp(argv[2],"scenario")));
    int a,b,from,to,ticks,group;
    s_bot_brain bot={};
    s_route_prefs prefs={};
    prefs.self=-1;
    prefs.who=&bot;
    while (scanf("%d%d%d%d%d%f%f%d",&a,&b,&from,&to,&ticks,&prefs.jump_reach,&prefs.gap_reach,&group)==8) {
        bot.motion={};
        motion_delay_leg(bot.motion,from,to,1);
        // Mode 2 evaluates a fresh teammate after two independent failures.
        if (group==2) {
            bot.motion={};
            leg_observe(0,1,from,to,0,false);
            leg_observe(0,2,from,to,1,false);
        } else if (group==1) {
            auto *failed=nav_special_find(from,to);
            int used=1;
            for (int i=0;failed && i<g_nav_special_count && used<4;i++) {
                auto &e=g_nav_special[i];
                if (&e!=failed && e.kind==failed->kind && vec_dist(e.takeoff,failed->takeoff)<0.8f &&
                    vec_dist(e.land,failed->land)<1.2f) {
                    motion_delay_leg(bot.motion,e.from,e.to,1);
                    used++;
                }
            }
        }
        prefs.now_tick=301-ticks;
        path.clear();
        int first=nav_next_step(a,b,0,&prefs);
        if (group==2) leg_reset();
        if (first>=0) {
            assert(path.size()>1 && first==path[1]);
            assert(g_route_ahead_count==std::min(11,(int)path.size()-1));
            for (int i=0;i<g_route_ahead_count;i++) assert(g_route_ahead[i]==path[i+1]);
        }
        for (int i:path) printf("%d ",i);
        puts("");
    }
}
