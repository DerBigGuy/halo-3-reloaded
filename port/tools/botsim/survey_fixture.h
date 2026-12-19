// Simulate a fresh floor survey with only scenario player starts and
// local BSP collision. No saved nodes, object positions or jump examples.
static bool bot_nav_bake_enabled() { return true; }
static void sv_add_player_seeds() {}
static void surf_reset() { g_surf.ready=false; g_surf.h={}; }
static void surf_log(const char *) {}
static bool sv_ray(const real_point3d &a,const real_vector3d &d,float *t,float *n=nullptr) {
    return bot_ray_static(a,d,t,n);
}
#include "survey.inc"

static bool blind_survey(bool build=true) {
    if (build) {
        g_nav.count=g_nav_special_count=0;
        g_special_indexed=-1;
        surf_reset();
        g_sv={};
    }
    int n;
    if(scanf("%d",&n)!=1 || n<=0 || n>SV_MAX_SEEDS) return false;
    for(int i=0;i<n;i++) {
        real_point3d p;
        int kind=0;
        if(scanf("%f%f%f%d",&p.x,&p.y,&p.z,&kind)!=4 || (kind!=0 && kind!=2)) return false;
        if (build) sv_add_seed(p,(unsigned char)kind);
    }
    if (!build) return true;
    g_phys.hop=clampf(g_phys.jump_height+.8f*(g_phys.stand_height-g_phys.crouch_height)-.08f,.8f,3.6f);
    g_phys.gap=1.7f*g_phys.run_speed*g_phys.jump_velocity/g_phys.gravity;
    if(!sv_start_spreading()) return false;
    while(g_sv.queue_head<g_sv.queue_tail && !g_sv.overflow)
        sv_work_moves(g_sv_queue[g_sv.queue_head++]);
    if(g_sv.overflow) return false;
    sv_clearance();
    sv_place_waypoints();
    sv_owners();
    for(int i=0;i<g_sv.layer_count;i++) g_sv_parent_kind[i]=0;
    for(int i=0;i<g_nav.count;i++) sv_link_from(i);
    surf_build();
    printf("survey %d %d %d %d %d %d %d\n",n,g_sv.cols_scanned,g_sv.layer_count,g_sv.move_count,
        g_nav.count,g_nav_special_count,(int)g_surf.h.rect_count);
    return g_surf.ready && g_nav.count>=2;
}
