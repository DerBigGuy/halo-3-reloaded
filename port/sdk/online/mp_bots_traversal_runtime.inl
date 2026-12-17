// A collision sweep for the particular lane a bot is about to use. This
// includes placed objects and vehicles, not other players. Re-test on the
// next approach after a short block. Never rewrite the static graph.
static bool nav_lane_probe(const s_nav_lane &lane, const s_motion_tx_phys &phys, long unit, int *why)
{
    const auto &a = lane.edge.takeoff;
    const auto &b = lane.edge.land;
    const float span = vec_dist_2d(a, b);
    const float speed = nav_lane_speed(lane, phys.gravity, phys.jump_velocity, phys.tuck_height);
    *why = 1;
    if (speed <= 0.f || span < .35f ||
        !nav_lane_fits(lane, phys.gravity, phys.jump_velocity, phys.run_speed, phys.tuck_height))
        return false;
    *why = 2;
    if (bot_out_of_bounds(a) || bot_out_of_bounds(b))
        return false;
    const float dt = nav_lane_flight(lane, phys.gravity, phys.jump_velocity, phys.tuck_height);
    // An altered gravity trait changes the apex even if the takeoff
    // and landing are unchanged. Check the swept path against kill zones.
    *why = 4;
    const float apex_time = phys.jump_velocity / phys.gravity;
    const float u = clampf(apex_time / dt, 0.f, 1.f);
    const real_point3d apex = {a.x + (b.x - a.x) * u, a.y + (b.y - a.y) * u,
        a.z + .5f * phys.jump_velocity * apex_time};
    if (bot_line_out_of_bounds(a, apex) || bot_line_out_of_bounds(apex, b))
        return false;
    *why = nav_lane_clearance(a,b,lane.runway,g_phys.radius*.85f,g_phys.stand_height,
        dt,phys.jump_velocity,phys.gravity,lane.crouch ? .8f*phys.tuck_height : 0.f,
        [unit](real_point3d p,real_vector3d d,float *t) {return bot_ray_solid(p,d,unit,t);});
    return *why == 0;
}

static bool nav_lane_ready(int slot, int id, long unit, long now, const s_motion_tx_phys &phys, bool inspect)
{
    auto &lane = g_nav_lanes.lanes[id];
    int why = 0;
    if (!nav_lane_vetoed(slot, lane, now) &&
        nav_lane_usable(lane, now, phys.gravity, phys.jump_velocity, phys.run_speed, phys.tuck_height) &&
        (!inspect || nav_lane_probe(lane, phys, unit, &why)))
        return true;
    if (why == 4)
        nav_lane_veto(slot, id, now);
    else if (why == 2 || why == 3)
        lane.blocked_until = (int)now + 38;
    tele_event(now, slot, "laneblock", id, why);
    return false;
}

// Only in the existing local play log or simulator. A lane ID by itself
// means little after the match. Record its geometry once, on first use.
static void nav_lane_log_once(int i, long now)
{
    if (!bot_tele_on() || i < 1 || i > g_nav_lanes.count)
        return;
    auto &l = g_nav_lanes.lanes[i];
    if (l.logged)
        return;
    l.logged = true;
    const auto &e = l.edge;
    char line[260];
    csnzprintf(line, sizeof(line),
        "botsim LANE t=%ld id=%d from=%d to=%d x=%d y=%d z=%d tx=%d ty=%d tz=%d runway=%d width=%d speed=%d tuck=%d obstructed=%d\n",
        now, i, (int)e.from, (int)e.to, (int)(100*e.takeoff.x), (int)(100*e.takeoff.y),
        (int)(100*e.takeoff.z), (int)(100*e.land.x), (int)(100*e.land.y), (int)(100*e.land.z),
        (int)(100*l.runway), (int)(100*l.width), (int)(100*l.min_speed), (int)l.crouch, (int)l.walk_obstructed);
    bot_tele_out(line);
}

static void nav_lane_observation(int slot, long tick, int id, long unit, const real_point3d &pos, const char *event,
    const char *reason = "none")
{
    if (!id || !bot_tele_on())
        return;
    nav_lane_log_once(id, tick);
    char line[196];
    csnzprintf(line, sizeof(line), "botsim LX t=%ld p=%d ev=%s lane=%d u=%ld x=%d y=%d z=%d why=%s\n",
        tick, slot, event, id, unit, (int)(100*pos.x), (int)(100*pos.y), (int)(100*pos.z), reason);
    bot_tele_out(line);
}

static void nav_lanes_tick(long now)
{
    g_nav_lanes.now = now;
    if (!g_surf.ready || !g_nav.flood_done || !g_phys.read || g_nav.count < 2)
        return;
    g_nav_lanes.safe_impact_sq = 1.8f * nd_effective_gravity() * nd_safe_fall();
    if (!g_nav_lanes.complete) {
        // Discovery is shared by all bots, once per game tick. Use the same
        // deterministic budget on every machine, independent of wall time.
        const int previous = g_nav_lanes.count;
        const bool done = nav_discovery_step((bot_nav_bake_enabled() || (bot_sim_enabled() && getenv("HALO3_BOT_SIM_JOURNEY"))) ? 12000 : k_nd_live_budget);
        if (bot_sim_enabled() && bot_log_enabled()) {
            for (int i = previous + 1; i <= g_nav_lanes.count; ++i) {
                nav_lane_log_once(i, now);
            }
        }
        if (!done)
            return;
        g_nav_lanes.complete = true;
        g_map_memory.dirty = true;
        if (bot_tele_on()) {
            const auto &s = g_nd.stats;
            char line[420];
            csnzprintf(line, sizeof(line), "botsim LANE_SCAN rects=%ld anchors=%ld candidates=%ld wall=%ld floor=%ld owner=%ld access=%ld reanchored=%ld width=%ld runup=%ld physics=%ld landing=%ld exit=%ld arc=%ld rays=%ld spheres=%ld ticks=%ld peak=%ld\n",
                s.rects_scanned, s.anchors_tested, s.candidates_tested, s.rej_wall, s.rej_no_floor, s.rej_owner,
                s.rej_access, s.reanchored, s.rej_width, s.rej_runup, s.rej_physics, s.rej_landing, s.rej_exit, s.rej_arc, s.rays, s.spheres, s.ticks, s.peak_work);
            bot_tele_out(line);
        }
        if (bot_tele_on()) {
            char line[180];
            csnzprintf(line, sizeof(line), "botsim LANES t=%ld map=%ld count=%d duplicate=%d rejected=%d full=%d\n",
                now, g_map_memory.map_id, g_nav_lanes.count, g_nav_lanes.duplicate,
                g_nav_lanes.rejected, g_nav_lanes.full);
            bot_tele_out(line);
        }
    }
}
