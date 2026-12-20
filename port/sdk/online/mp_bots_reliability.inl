// Per-side evidence for directed surveyed crossings. FFA uses the player's
// private side. No influence on threat, stored map data or physical validity.
struct s_leg_history {
    int tick;
    short from, to;
    unsigned char misses, witness, kind, nearby;
};
static s_leg_history g_leg_history[16][BOT_MAX_SPECIAL];

static void leg_reset()
{
    memset(g_leg_history,0,sizeof(g_leg_history));
}

static bool leg_current(const s_leg_history &h,const s_nav_special &e,long now)
{
    return h.misses && h.from==e.from && h.to==e.to && h.kind==e.kind &&
        now>=h.tick && now-h.tick<600;
}

static float leg_cost(int side,const s_nav_special *e,long now,bool adaptive=false)
{
    if (!e || side<0 || side>=16 || e->kind<1 || e->kind>4) return 0;
    const auto &h=g_leg_history[side][e-g_nav_special];
    // After repeated misses favour even a sizeable detour. Only extend
    // direct evidence, never a penalty inferred for a neighbouring link.
    if (adaptive && h.misses>=3 && !h.nearby && h.from==e->from && h.to==e->to &&
        h.kind==e->kind && now>=h.tick && now-h.tick<1200)
        return 36.f*(1.f-(now-h.tick)/1200.f);
    if (!leg_current(h,*e,now)) return 0;
    float weight=h.nearby ? 6.f : h.misses==1 ? 2.f : h.misses==2 ? 9.f : 16.f;
    return weight*(1.f-(now-h.tick)/600.f);
}

// Navigation costs are soft even for repeated failures. Successful crossings
// clear the directed penalty immediately. Never discourage a reverse move.
static void leg_observe(int side,int slot,int from,int to,long now,bool arrived)
{
    if (side<0 || side>=16 || slot<0 || slot>=16) return;
    const auto *e=nav_special_find(from,to);
    if (!e || e->kind<1 || e->kind>4) return;
    auto &h=g_leg_history[side][e-g_nav_special];
    if (arrived) {
        h={};
        return;
    }
    bool active=leg_current(h,*e,now) && !h.nearby;
    if (active && h.witness==slot && now-h.tick<30) return;
    int misses=active ? h.misses+1 : 1;
    if (active && h.witness!=slot) ++misses;
    h={(int)now,e->from,e->to,(unsigned char)(misses>3?3:misses),(unsigned char)slot,e->kind,0};
    if (misses<3) return;
    // Only corroborated failures spill over to equivalent takeoffs. Lookup
    // stays O(1) per planner edge. Restrict to the same deck and direction.
    for (int i=0;i<g_nav_special_count;i++) {
        const auto &alt=g_nav_special[i];
        if (&alt==e || alt.kind!=e->kind || alt.from!=from || alt.to==to ||
            fabsf(alt.land.z-e->land.z)>.3f || fabsf(alt.takeoff.z-e->takeoff.z)>.3f ||
            vec_dist_sq(alt.takeoff,e->takeoff)>=.64f || vec_dist_sq(alt.land,e->land)>=1.44f)
            continue;
        auto &other=g_leg_history[side][i];
        if (!leg_current(other,alt,now) || other.nearby)
            other={(int)now,alt.from,alt.to,1,(unsigned char)slot,alt.kind,1};
    }
}
