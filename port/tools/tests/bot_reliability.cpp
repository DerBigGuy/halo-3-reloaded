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
int main() {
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
    leg_observe(0,5,403,565,160,true);
    assert(!cost(0,0,160));
    leg_reset();
    assert(!cost(0,2,161));
    puts("Crossing reliability checks passed");
}
