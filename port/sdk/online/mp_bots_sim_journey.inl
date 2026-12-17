// Offline only. Supply destinations, never launch coordinates, lane IDs,
// actor transforms, weapon inputs or velocities. A death breaks the chain.
// The first destination after spawn is a positioning leg and cannot score.
struct s_sim_journey {
    struct s_runner {
        long unit, last, start;
        int next, grounded, serial;
        bool active, positioned;
    } runner[16];
    real_point3d goal[16];
    int count, row;
    bool checked, combat, profile;
};
static s_sim_journey g_sim_journey;

static bool sim_journey_enabled()
{
    if (!bot_sim_enabled())
        return false;
    auto &j = g_sim_journey;
    if (!j.checked) {
        j.checked = true;
        const char *p = getenv("HALO3_BOT_SIM_JOURNEY");
        if (!p || !*p)
            return false;
        int n = 0;
        for (;;) {
            if (n == 16)
                return false;
            int cm[3] = {};
            for (int i = 0; i < 3; ++i) {
                const bool minus = *p == '-';
                if (minus) ++p;
                if (*p < '0' || *p > '9')
                    return false;
                while (*p >= '0' && *p <= '9') {
                    if (cm[i] >= 100000)
                        return false;
                    cm[i] = cm[i]*10 + (*p++ - '0');
                }
                if (minus) cm[i] = -cm[i];
                if (i < 2 && *p++ != ',')
                    return false;
            }
            j.goal[n++] = {cm[0]*.01f, cm[1]*.01f, cm[2]*.01f};
            if (!*p) break;
            if (*p++ != ';' || !*p)
                return false;
        }
        const char *combat = getenv("HALO3_BOT_SIM_JOURNEY_COMBAT");
        j.combat = combat && combat[0] == '1';
        j.profile = getenv("HALO3_BOT_SIM_JOURNEY_PROFILE") != nullptr;
        j.count = n;
    }
    return j.count >= 2;
}

// An observer, never a source of navigation data. One narrow slice per
// tick between the first two destinations. Report highest visible surface
// in a vertical window, including railings. Empty rays have no height.
static void sim_journey_profile()
{
    auto &j = g_sim_journey;
    if (!sim_journey_enabled() || !j.profile || !g_surf.ready || j.row > 160)
        return;
    const auto &a = j.goal[0];
    const auto &b = j.goal[1];
    const float span = vec_dist_2d(a,b);
    if (span < .5f || .1f*j.row > span)
        return;
    const float dx = (b.x-a.x)/span, dy = (b.y-a.y)/span;
    const float h = a.z + (b.z-a.z)*(.1f*j.row/span);
    for (int k=-22; k<=22; ++k) {
        real_point3d top = {a.x+dx*.1f*j.row-dy*.1f*k, a.y+dy*.1f*j.row+dx*.1f*k, h+1.45f};
        float t, slope;
        if (!bot_ray_static(top,{0.f,0.f,-2.1f},&t,&slope))
            continue;
        char line[142];
        csnzprintf(line,sizeof(line),"botsim JF i=%d j=%d x=%d y=%d z=%d normal=%d\n",
            j.row,k,(int)(100*top.x),(int)(100*top.y),(int)(100*(top.z-2.1f*t)),(int)(100*slope));
        bot_tele_out(line);
    }
    ++j.row;
}

static void sim_journey_log(int slot, long tick, const real_point3d &p, const char *what)
{
    const auto &r = g_sim_journey.runner[slot];
    const auto &dest = g_sim_journey.goal[r.next];
    char line[224];
    csnzprintf(line, sizeof(line),
        "botsim JR t=%ld p=%d u=%ld ev=%s trip=%d goal=%d x=%d y=%d z=%d gx=%d gy=%d gz=%d dt=%ld ready=%d\n",
        tick,slot,r.unit,what,r.serial,r.next,(int)(100*p.x),(int)(100*p.y),(int)(100*p.z),
        (int)(100*dest.x),(int)(100*dest.y),(int)(100*dest.z),tick-r.start,(int)g_nav_lanes.complete);
    bot_tele_out(line);
}

static real_point3d sim_journey_goal(int slot, long unit, long tick, const real_point3d &p, bool airborne)
{
    auto &j = g_sim_journey;
    auto &r = j.runner[slot];
    if (!r.active || unit != r.unit || tick < r.last || tick-r.last > 30) {
        if (r.active)
            sim_journey_log(slot,tick,p,"reset");
        r = {};
        r.unit = unit;
        r.active = true;
        r.start = tick;
        r.next = slot % j.count;
        sim_journey_log(slot,tick,p,"spawn");
    }
    r.last = tick;
    const auto &dest = j.goal[r.next];
    if (!airborne && vec_dist_2d(p,dest) < .45f && fabsf(p.z-dest.z) < .32f &&
        bot_ray_solid({p.x,p.y,p.z+.12f},{0.f,0.f,-.26f},unit,nullptr))
        ++r.grounded;
    else
        r.grounded = 0;
    if (r.grounded >= 3 && g_nav_lanes.complete) {
        sim_journey_log(slot,tick,p,r.positioned ? "arrive" : "position");
        r.positioned = true;
        ++r.serial;
        r.next = (r.next+1) % j.count;
        r.grounded = 0;
        r.start = tick;
        sim_journey_log(slot,tick,p,"start");
    }
    return j.goal[r.next];
}

static void sim_journey_control(int slot, long tick, const real_point3d &p, const real_point3d &aim,
    int from, int to, int lane, float forward, float left, bool jump, bool ground)
{
    // Offline destination trials record every input. Sampling every third
    // tick could miss the ground transition that advances a route.
    const auto &tx = *motion_tx_get(slot);
    const auto &r = g_sim_journey.runner[slot];
    char line[300];
    csnzprintf(line, sizeof(line),
        "botsim JC t=%ld p=%d trip=%d goal=%d x=%d y=%d z=%d ax=%d ay=%d az=%d a=%d b=%d lane=%d phase=%d fwd=%d left=%d jump=%d ground=%d scan=%d\n",
        tick,slot,r.serial,r.next,(int)(100*p.x),(int)(100*p.y),(int)(100*p.z),
        (int)(100*aim.x),(int)(100*aim.y),(int)(100*aim.z),from,to,lane,(int)tx.phase,
        (int)(forward*100),(int)(left*100),(int)jump,(int)ground,g_nd.rect_idx);
    bot_tele_out(line);
}
