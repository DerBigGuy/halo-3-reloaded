// Compile the host's real snapshot writer against a tiny deterministic directed graph.
#include <cassert>
#include <cstdio>
#define PORT_GAME_DIAGNOSTICS 1
#include "../../../include/main/port_diagnostics.h"
static unsigned observations[PD_COUNT];
static bool enabled;
extern "C" int __cdecl port_diag_enabled() { return enabled; }
extern "C" int __cdecl port_diag_group(unsigned, unsigned) { return enabled; }
extern "C" void __cdecl port_diag_event(unsigned e, int, int, int, int) {
    assert(e < PD_COUNT);
    observations[e]++;
}
#include "../../../include/items/hit_evidence.h"
enum { BOT_MAX_SPECIAL=3000, BOT_MAX_WAYPOINTS=4096, BOT_MAX_NEIGHBORS=14, BOT_REC_BUFFER=512*1024 };
struct real_point3d { float x,y,z; };
struct real_vector3d { float i,j,k; };
struct s_bot_waypoint {
    real_point3d pos;
    short neighbors[14], sight;
    unsigned char kind, neighbor_count;
    float vantage;
};
struct { s_bot_waypoint nodes[BOT_MAX_WAYPOINTS]; int count; } g_nav;
struct { short from, to; int kind; real_point3d takeoff,land; } g_nav_special[BOT_MAX_SPECIAL];
int g_nav_special_count;
struct { int last_tick, files; bool failed; unsigned used; } g_rec;
struct s_diag_option { unsigned char kind, flags; short base, leaning, score; };
struct s_bot_intent_cand { int mode, kind, sub_id; bool holding, emergency, approach_by_route; real_point3d target; };
struct {
    int route_from_node, route_step_node, route_goal_node, route_idx, route_len, route_nodes[12];
    int plan_kind, focus_why;
    struct { int kind; } task;
} g_brains[16];
struct { int tick; real_point3d pos; short place; unsigned char how; } g_pic_know[16][16];
static FILE *sink;
void rec_put(const void *p, unsigned n) {
    assert(g_rec.used+n <= BOT_REC_BUFFER);
    assert(fwrite(p, 1, n, sink) == n);
    g_rec.used += n;
}
void rec_flush() { ++g_rec.files; g_rec.used=0; }
#include "../../sdk/online/mp_bots_diagnostic.inl"

int main(int argc, char **argv)
{
    assert(argc == 2);
    g_rec.files = 1;
    diag_graph_begin(false);
    assert(!diag_want_intent() && !diag_graph_flush());
    enabled = true;
    diag_graph_begin(true);
    assert(diag_want_intent());
    g_nav.count=4;
    g_nav.nodes[0].neighbors[0]=1;
    g_nav.nodes[0].neighbors[1]=2;
    g_nav.nodes[0].neighbor_count=2;
    g_nav.nodes[1].neighbors[0]=3;
    g_nav.nodes[1].neighbor_count=1;
    g_nav.nodes[3].pos={3,4,1};
    g_nav_special_count=1;
    g_nav_special[0]={1,3,4,{0,0,0},{3,4,1}};
    s_diag_option ranked[2]={{4,0,310,30,340},{1,1,400,-10,390}};
    auto &bot=g_brains[4];
    bot.route_from_node=1; bot.route_step_node=bot.route_goal_node=3;
    bot.route_len=2; bot.route_nodes[0]=1; bot.route_nodes[1]=3;
    g_pic_know[4][7]={95,{2,2,1},1,2};
    diag_intent(4,100,{0,0,0},{1,0,0},ranked,2,0,1,2,{1,4,0,false,false,true,{3,4,1}});
    diag_graph_snapshot(101,4,0);
    g_rec.last_tick=102;
    g_nav.nodes[1].neighbor_count=0;
    diag_graph_update(1,3,0);
    // Roll the decision buffer past its capacity. The incident's evidence must still be valid.
    for (int i=0;i<1450;++i)
        diag_intent(4,103+i,{0,0,0},{},ranked,2,1,1,1,{});
    g_rec.last_tick=1600;
    sink=fopen(argv[1],"wb");
    assert(sink && diag_graph_flush() && !diag_graph_flush());
    assert(observations[PD_CANDIDATE] == 2902 && observations[PD_LINK] == 1 &&
           observations[PD_GRAPH] == 1 && observations[PD_BOT_VIEW] == 1451);
    fclose(sink);
    return 0;
}
