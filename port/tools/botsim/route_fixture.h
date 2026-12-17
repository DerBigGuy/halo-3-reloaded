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
struct { int count,built_for_scenario; bool vantage_ready; float vantage_good; s_bot_waypoint nodes[4096]; } g_nav;
struct s_bot_motion { struct s_delay { short from,to; long until; } delay[4]; };
struct s_bot_brain { bool alive; int side; s_bot_motion motion; } g_brains[16];
struct s_travel_response { real_point3d danger,support; bool supported,ahead; };
long g_route_stamp[16],g_route_stamp_tick[16],g_route_mark[16][4096],g_route_stamp_next=1;
float g_side_danger[16][4096];
// No live players, place reports, player training or runtime-injected portals in a saved graph.
struct { bool ready; int nav_count,count,of_node[4096]; } g_places;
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
static void leg_result(int slot,int from,int to,long now,bool landed) {
    leg_observe(0,slot,from,to,now,landed);
}
#include "flight_fixture.h"

int main(int argc, char **argv) {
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
