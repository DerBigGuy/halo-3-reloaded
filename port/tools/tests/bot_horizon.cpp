#include <cassert>
#include <cstdio>
struct real_point3d {float x,y,z;};
static float vec_dist_sq(real_point3d a,real_point3d b) {
    float x=a.x-b.x,y=a.y-b.y,z=a.z-b.z;
    return x*x+y*y+z*z;
}
enum { _plan_support=2,_plan_push,_plan_investigate,_plan_relocate,_plan_control,_plan_hunt=1 };
enum { _intent_cover=1,_intent_board,_intent_engage,_intent_objective,_intent_pickup,_intent_plan,
       _intent_chase,_intent_action,_intent_support=12 };
#include "../../sdk/online/mp_bots_horizon.inl"
int main(){
    s_horizon h={};
    s_strategy_input v={}; v.owner=11; v.unit=52; v.side=1; v.objective=true;
    s_method_input m={}; m.task=1; m.key=7; m.distance=18; m.attack=true; m.wide=true;
    auto tick=[&](long t,int action){
        v.now=m.now=t;
        horizon_strategy(h,v);
        horizon_method(h,m);
        return horizon_finish(h,action,t);
    };
    tick(1,_intent_objective);
    assert(h.goal==lg_pressure && h.method==mt_flank);
    assert(horizon_fit(h,1,7,false,false,true)>horizon_fit(h,1,8,false,false,true));
    assert(horizon_bid(h,_intent_cover,0,true)==0);
    v.defending=true; m.wide=false;
    tick(61,_intent_engage);
    assert(h.paused && h.revision==rv_pause && h.goal==lg_pressure && h.method==mt_flank);
    assert(horizon_bits(h)==((1+2*16+7*256+4096)<<16));
    tick(100,_intent_cover);
    assert(h.paused && h.method==mt_flank);
    tick(137,_intent_objective);
    assert(!h.paused && h.revision==rv_resume && h.method==mt_flank);
    m.failed=true; tick(146,_intent_objective); tick(147,_intent_objective);
    assert(h.failures==1);
    tick(210,_intent_objective);
    assert(h.method==mt_reposition && h.goal==lg_pressure);
    m.failed=false; v.unit++; m.key++; tick(235,_intent_objective);
    assert(!h.failures && h.revision==rv_respawn && h.goal==lg_pressure && h.method==mt_advance);
    v.home_risk=true; v.phase=3; m.hunt=true; tick(236,_intent_engage);
    assert(h.goal==lg_recover && h.method==mt_intercept && h.paused);
    v.carrying=true; tick(238,_intent_objective);
    assert(h.goal==lg_deliver && h.method==mt_secure);
    v.carrying=false; v.phase=0; v.home_risk=false; v.defending=false; v.teammate_carrying=true;
    m.hunt=false; m.escort=true; tick(240,_intent_objective);
    assert(h.goal==lg_enable && h.method==mt_screen && horizon_bid(h,_intent_support,0,false)>.5f);
    v.side=0; v.objective=v.teammate_carrying=false; m={}; m.plan=_plan_control;
    tick(241,_intent_plan); assert(h.goal==lg_control && h.method==mt_secure && h.revision==rv_start);
    v.objective=true; v.owner++; m={}; m.attack=true; m.crowded=true; m.distance=12;
    tick(242,_intent_objective); assert(h.method==mt_flank);
    v.late=true; tick(243,_intent_objective); assert(h.method==mt_advance && h.revision==rv_deadline);
    // Brief drops during a chase must not oscillate between attack and recovery.
    v={}; v.owner=25; v.objective=true; v.unit=9; v.defending=true;
    v.home_risk=true; v.phase=3; tick(300,_intent_objective);
    for(int t=301;t<601;t++) {
        v.defending=(t%90)>=15; v.phase=v.defending?3:1;
        tick(t,_intent_objective);
        assert(h.goal==lg_recover);
    }
    v.defending=false; v.home_risk=false; v.phase=0;
    for(int t=601;t<676;t++) {tick(t,_intent_objective); assert(h.goal==lg_recover);}
    tick(676,_intent_objective); assert(h.goal==lg_pressure);
    v.carrying=true; tick(677,_intent_objective);
    v.carrying=false; v.regrab=true; tick(678,_intent_objective);
    assert(h.goal==lg_deliver && !h.carrying);
    v.regrab=false; tick(679,_intent_objective); assert(h.goal==lg_pressure);
    v.phase=5; v.defending=v.urgent=v.home_risk=true;
    tick(680,_intent_objective); assert(h.goal==lg_recover);
    puts("Three-layer continuity checks passed");
}
