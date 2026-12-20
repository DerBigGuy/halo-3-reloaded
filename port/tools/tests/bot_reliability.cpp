#include <cassert>
#include <cmath>
#include <cstring>
#include <cstdio>
#define BOT_MAX_SPECIAL 8
struct point { float x,y,z; };
float vec_dist_sq(point a,point b) {
    float x=a.x-b.x,y=a.y-b.y,z=a.z-b.z;
    return x*x+y*y+z*z;
}
struct edge { short from,to; unsigned char kind; point takeoff,land; };
using s_nav_special=edge;
static edge g_nav_special[]={
    {403,565,2,{0,0,0},{0,.4f,1.08f}},
    {565,403,3,{0,.4f,1.08f},{0,0,0}},
    {403,566,2,{0,0,0},{.4f,.4f,1.08f}},
    {403,567,2,{0,0,0},{0,.4f,1.6f}}
};
static int g_nav_special_count=4;
static edge *nav_special_find(int a,int b) {
    for(auto &e:g_nav_special) if (e.from==a && e.to==b) return &e;
    return nullptr;
}
#include "../../sdk/online/mp_bots_reliability.inl"
#include "../../sdk/online/mp_bots_portals.inl"
int main() {
    s_portal_history doors{};
    assert(!doors.any(100));
    doors.note(1,2,100);
    doors.note(1,2,101);
    doors.note(1,3,125);
    assert(doors.cost(1,2,125)>0 && doors.cost(1,2,125)<4.5f);
    assert(!doors.cost(2,1,125) && !doors.cost(4,2,125));
    doors.note(1,2,150);
    assert(doors.cost(1,2,150)>4.5f && doors.cost(1,3,150)>0);
    for (int i=4;i<=6;i++) doors.note(1,(short)i,150+i);
    assert(!doors.cost(1,3,156) && doors.cost(1,2,156)>0);
    assert(!doors.any(99) && !doors.any(336));
    auto cost=[](int side,int n,long t){return leg_cost(side,&g_nav_special[n],t);};
    leg_observe(0,1,403,565,100,false);
    float first=cost(0,0,100);
    assert(first>0 && !cost(1,0,100) && !cost(0,2,100));
    leg_observe(0,1,403,565,101,false);
    assert(cost(0,0,101)<first);
    leg_observe(0,3,403,565,120,false);
    assert(cost(0,0,120)>first && cost(0,2,120)>0);
    assert(!cost(0,1,120) && !cost(0,3,120) && !cost(1,0,120));
    assert(!cost(0,0,90) && !cost(0,0,720));
    assert(leg_cost(0,g_nav_special,120,true)>cost(0,0,120));
    assert(leg_cost(0,g_nav_special,720,true)>0 && !leg_cost(0,g_nav_special,1320,true));
    assert(!leg_cost(0,g_nav_special+2,720,true));
    leg_observe(0,5,403,565,160,true);
    assert(!leg_cost(0,g_nav_special,161,true));
    assert(!cost(0,0,160));
    leg_reset();
    assert(!cost(0,2,161));
    puts("Crossing reliability checks passed");
}
