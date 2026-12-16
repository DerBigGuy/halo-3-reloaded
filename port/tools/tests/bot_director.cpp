// Standalone policy checks. No game libraries or live session required.
#include <cmath>
#include <cstdio>
#include <cassert>
struct real_point3d { float x, y, z; };
struct real_vector3d { float i, j, k; };
static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static float vec_dist_sq(real_point3d a, real_point3d b) {
    return (a.x-b.x)*(a.x-b.x)+(a.y-b.y)*(a.y-b.y)+(a.z-b.z)*(a.z-b.z);
}
static float vec_dist(real_point3d a, real_point3d b) { return std::sqrt(vec_dist_sq(a,b)); }
#include "../../sdk/online/mp_bots_director_policy.inl"

static int count(const s_director_team &s, int role) {
    int n = 0;
    for (const auto &o : s.orders)
        n += o.role == role;
    return n;
}

int main() {
    s_director_member m[16] = {};
    int sides[16] = {};
    for (int i = 0; i < 16; ++i) {
        m[i].unit = 100 + i;
        m[i].live = true;
        m[i].bot = i != 0;
        m[i].pos.x = (float)i;
        sides[i] = i & 1;
    }
    s_director_view v;
    director_friends(v, 0, true, sides, m);
    assert(v.allies[2].live && !v.allies[1].live && !v.allies[1].unit);
    s_director_item item = { 0, 0, 12, {}, {0,65,0} };
    s_director_team a = {}, b = {};
    director_assign(a, v, item, 90);
    assert(count(a, _dir_screen) == 2 && count(a, _dir_support) == 1 && count(a, _dir_flank) == 2);
    assert(count(a, _dir_advance) == 2 && count(a, _dir_recover) == 0);
    // A new report should not flip both screens in mid-crossing. Sustained
    // risk on the left eventually shifts the first screen onto that approach.
    {
        auto team = a;
        auto view = v;
        const float initial = team.open;
        view.reports[1] = {{-6.5f, 8, 0}, 100, 1};
        director_assign(team, view, item, 100);
        assert(team.open == initial);
        view.reports[1].tick = 185;
        director_assign(team, view, item, 185);
        assert(team.open == -initial);
        bool screened = false;
        for (auto &order : team.orders) {
            if (order.role == _dir_screen && order.slot == 0) {
                assert(order.target.x < 0);
                screened = true;
            }
        }
        assert(screened);
        view.reports[1] = {{6.5f, 8, 5}, 300, 1};
        director_assign(team, view, item, 300);
        assert(team.open == -initial);
    }
    // Change the entire hidden side, keeping the same reports.
    for (int i = 1; i < 16; i += 2) {
        m[i].pos = { -18, 17, 9 };
        m[i].velocity = { -4, 2, 3 };
        m[i].delayed = true;
    }
    director_friends(v, 0, true, sides, m);
    director_assign(b, v, item, 90);
    for (int p = 0; p < 16; ++p) {
        assert(a.orders[p].role == b.orders[p].role && a.orders[p].slot == b.orders[p].slot);
        assert(vec_dist_sq(a.orders[p].target, b.orders[p].target) == 0);
    }
    s_director_report own = {{0,1,0},80,1}, told = {{5,0,2},89,2};
    assert(director_report(90, own, told, true).tick == 89);
    assert(director_report(90, own, told, false).tick == 80);
    assert(!director_report(180, own, told, true).tick);
    assert(!director_report(60, own, told, true).tick);
    assert(!director_report(124, {{},80,4}, {}, false).tick);
    s_director_trace memory = {};
    director_remember(memory, own);
    director_remember(memory, {{9,0,0}, 88, 4});
    assert(memory.last.source == 1 && memory.last.tick == 80);
    for (int i=1; i<=12; ++i)
        director_remember(memory, {{0.1f*i,1,0}, 80+i, 1});
    assert(memory.previous.tick == 80 && memory.last.tick == 92);
    director_remember(memory, told);
    assert(memory.last.tick == 92);
    assert(!director_report(190, memory.last, {}, false).tick);
    assert(director_fresh(190, memory.last.tick, director_memory_ticks(memory.last.source)));
    assert(!director_fresh(633, memory.last.tick, director_memory_ticks(memory.last.source)));
    assert(director_memory_ticks(4) < director_memory_ticks(1));
    float walk[16] = {};
    bool busy[16] = {};
    for (int p=0; p<16; ++p) walk[p] = (float)p;
    assert(director_responder(v,2,walk,busy,-1)==4);
    busy[4]=true;
    assert(director_responder(v,2,walk,busy,8)==8);
    v.allies[8].delayed=true;
    assert(director_responder(v,2,walk,busy,8)==6);
    v.allies[8].delayed=false;
    s_director_option room = {};
    room.same_room = true;
    s_director_option exit = {};
    exit.from_report = 7;
    exit.exits = 3;
    assert(director_room_score(room,_dir_check,105)>director_room_score(exit,_dir_check,105));
    room.visited=true;
    assert(director_room_score(room,_dir_check,105)<director_room_score(exit,_dir_check,105));
    assert(director_room_score(room,_dir_exit,105)<-1e28f);
    float open = director_room_score(exit,_dir_exit,105);
    exit.claimed=true;
    assert(director_room_score(exit,_dir_exit,105)<-1e28f);
    exit.claimed=false;
    exit.ahead=1;
    assert(director_room_score(exit,_dir_exit,105)>open);
    exit.travel=1e30f;
    assert(director_room_score(exit,_dir_sweep,105)<-1e28f);
    v.reports[1] = own;
    assert(director_risk(v, {0,1,0}, 90) > 0 && director_risk(v, {0,1,4}, 90) == 0);
    item.carrier = -1;
    director_assign(a,v,item,120);
    assert(a.runner == 1 && a.orders[0].role == _dir_recover && count(a,_dir_recover)==1);
    director_assign(a,v,item,127);
    assert(!a.runner && count(a,_dir_recover)==1 && a.collector != 1);
    v.allies[0].unit++;
    director_assign(b,v,item,96);
    assert(!b.runner && count(b,_dir_recover)==1);
    item.carrier = 2;
    director_assign(a,v,item,140);
    assert(a.runner == 3 && a.orders[2].role == _dir_carry);
    v.allies[2].live = false;
    item.carrier = -1;
    director_assign(a,v,item,141);
    assert(!a.runner && count(a,_dir_recover)==1 && a.orders[2].role==_dir_free);
    // A collector moving closer keeps the assignment on a long route.
    // A stranded collector hands over and cannot reclaim it on the next tick.
    a = {};
    item.pos = {0,20,0};
    director_assign(a,v,item,180);
    int first = a.collector;
    assert(first > 0);
    v.allies[first-1].pos.y = 2;
    director_assign(a,v,item,485);
    assert(a.collector == first);
    v.allies[first-1].delayed = true;
    director_assign(a,v,item,581);
    assert(a.collector && a.collector != first);
    int replacement = a.collector;
    director_assign(a,v,item,587);
    assert(a.collector == replacement);
    director_friends(v, 0, false, sides, m);
    for (int i = 1; i < 16; ++i) assert(!v.allies[i].live);
    puts("Director policy checks passed");
    return 0;
}
