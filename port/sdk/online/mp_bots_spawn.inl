// One-way connectors from a player start to the existing survey. Both the
// live controller and the offline BSP audit run these same probes. No graph
// edits, no map IDs and no inference that the reverse journey is possible.
enum e_spawn_path { _spawn_unresolved, _spawn_mapped, _spawn_walk, _spawn_drop, _spawn_jump };
struct s_spawn_exit {
    int kind, owner;
    real_point3d start, takeoff, land;
    float x, y, speed;
};
static constexpr int k_spawn_headings = 28;

static int spawn_owner(const real_point3d &p)
{
    const int r = surf_find_support(p,0.14f,0.38f,0.38f);
    if (r < 0) return -1;
    const int n = g_surf.rects[r].owner;
    if (n < 0 || n >= g_nav.count) return -1;
    const auto &a = g_nav.nodes[n];
    const auto &rect = g_surf.rects[r];
    if (a.kind == 5 || a.kind == 7 || a.pos.z < rect.zlo-0.65f || a.pos.z > rect.zhi+0.65f)
        return -1;
    for (int k = 0; k < a.neighbor_count; ++k) {
        int b = a.neighbors[k];
        if (b >= 0 && b < g_nav.count && b != n && g_nav.nodes[b].kind != 5) return n;
    }
    return -1;
}

static bool spawn_floor(real_point3d &pos, float up, float down)
{
    float t = 0.0f, normal = 0.0f;
    if (!bot_ray_static({pos.x,pos.y,pos.z+up},{0,0,-(up+down)},&t,&normal) ||
        normal < g_phys.walk_k) return false;
    pos.z += up-(up+down)*t;
    return true;
}

static bool spawn_body(const real_point3d &feet)
{
    const float r = g_phys.radius;
    return !bot_out_of_bounds(feet) &&
        !nav_body_blocked({feet.x,feet.y,feet.z+r+0.05f},r) &&
        !nav_body_blocked({feet.x,feet.y,feet.z+g_phys.stand_height-r},r);
}

static bool spawn_landing(s_spawn_exit &out, const real_point3d &pos, int kind)
{
    const int owner = spawn_owner(pos);
    if (owner < 0 || !spawn_body(pos)) return false;
    // Require a footprint and space to keep moving after touchdown.
    for (int i = -1; i <= 1; ++i) {
        const float step = i ? 0.0f : 0.40f;
        float side = i*g_phys.radius;
        real_point3d q = {pos.x+out.x*step-out.y*side,pos.y+out.y*step+out.x*side,pos.z};
        if (!spawn_floor(q,0.18f,0.20f) || bot_out_of_bounds(q) ||
            (!i && (!spawn_body(q) || spawn_owner(q) < 0))) return false;
    }
    out.owner = owner;
    out.land = pos;
    out.kind = kind;
    return true;
}

static bool spawn_arc(s_spawn_exit &out, const real_point3d &lip, const s_motion_tx_phys &phys, bool jump)
{
    // Trace the feet, head and width along the actual arc. End at the first
    // collision, even when a better landing lies beyond the obstacle.
    const float launch = jump ? phys.jump_velocity : 0.0f;
    const float rise = launch*launch/(2.0f*phys.gravity);
    const float safe = g_phys.safe_fall*clampf(g_phys.gravity/phys.gravity,0.25f,1.0f);
    const float dt = clampf(0.20f/phys.run_speed,0.025f,0.075f);
    auto prev = lip;
    for (int i = 1; i <= 76; ++i) {
        const float t = i*dt, d = phys.run_speed*t;
        real_point3d p = {lip.x+out.x*d,lip.y+out.y*d,lip.z+launch*t-0.5f*phys.gravity*t*t};
        if (d > 10.0f || t > 3.2f || bot_line_out_of_bounds(prev,p)) return false;
        real_vector3d delta = {p.x-prev.x,p.y-prev.y,p.z-prev.z};
        float fraction = 0.0f, normal = 0.0f;
        if (bot_ray_static({prev.x,prev.y,prev.z+0.04f},delta,&fraction,&normal)) {
            real_point3d q = {prev.x+fraction*delta.i,prev.y+fraction*delta.j,prev.z+0.04f+fraction*delta.k};
            if (delta.k >= 0.0f || normal < g_phys.walk_k || vec_dist_2d(lip,q) < 0.6f ||
                lip.z+rise-q.z > safe+0.001f) return false;
            out.takeoff = lip;
            return spawn_landing(out,q,jump ? _spawn_jump : _spawn_drop);
        }
        if (lip.z+rise-p.z > safe+0.1f || !spawn_body(p)) return false;
        prev = p;
    }
    return false;
}

// Test one bearing per call, alternating either side of the preferred path.
// Stop at the first step or gap. A jump requires room to gain speed first.
static bool spawn_probe(s_spawn_exit &out, const real_point3d &start, const real_point3d &goal,
    const s_motion_tx_phys &phys, int heading)
{
    if (!g_surf.ready || !g_phys.read || !(phys.run_speed > 0.1f && phys.gravity > 0.1f)) return false;
    const float base = atan2f(goal.y-start.y,goal.x-start.x);
    // Include exact axes. A small heading error at the end of a long
    // corridor can turn a clear doorway into a solid wall.
    const int id = heading > 4 ? heading-4 : heading;
    const int turn = (id & 1) ? (id+1)/2 : -id/2;
    const float quarter = 1.570796327f;
    const float angle = heading && heading <= 4 ?
        (floorf(base/quarter+0.5f)+(heading-1))*quarter : base+turn*(quarter/6.0f);
    const float x = cosf(angle), y = sinf(angle);
    out = {_spawn_unresolved,-1,start,start,start,x,y,phys.run_speed};
    // Catch trim immediately beside the spawn before taking a full stride.
    for (int k = 1; k <= 2; ++k) {
        real_point3d q = {start.x+x*k*0.06f,start.y+y*k*0.06f,start.z};
        if (!spawn_floor(q,0.12f,0.12f) || !spawn_body(q)) return false;
    }
    real_point3d prev = start;
    for (int i = 1; i <= 22; ++i) {
        const float d = i*0.30f;
        real_point3d p = {start.x+x*d,start.y+y*d,prev.z};
        const bool step = spawn_floor(p,0.22f,0.26f);
        if (!step || !spawn_body(p) || bot_line_out_of_bounds(prev,p) ||
            bot_ray_static({prev.x,prev.y,prev.z+0.32f},{p.x-prev.x,p.y-prev.y,p.z-prev.z},nullptr)) {
            // Leave a margin between the launch and an obstacle. A faster
            // or slower player gets a separately checked flight.
            if (i >= 4 && !step) {
                // Locate the lip within the stride. Starting the fall early
                // can put the predicted touchdown on the wrong platform.
                auto lip = prev;
                for (int j = 1; j <= 2; ++j) {
                    real_point3d q = {prev.x+x*j*0.10f,prev.y+y*j*0.10f,prev.z};
                    if (!spawn_floor(q,0.11f,0.11f) || !spawn_body(q)) break;
                    lip = q;
                }
                if (spawn_arc(out,lip,phys,false)) return true;
            }
            if (i < 5) return false;
            auto takeoff = prev;
            takeoff.x -= x*0.30f;
            takeoff.y -= y*0.30f;
            return spawn_floor(takeoff,0.23f,0.28f) && spawn_arc(out,takeoff,phys,true);
        }
        if (i >= 2 && spawn_landing(out,p,_spawn_walk)) return true;
        prev = p;
    }
    return false;
}

static real_point3d spawn_centre()
{
    const auto &h = g_surf.h;
    return {h.x0+h.w*h.cell*0.5f,h.y0+h.h*h.cell*0.5f,0.0f};
}

static bool spawn_origin(real_point3d &marker)
{
    if (!g_surf.ready || !g_phys.read) return false;
    auto at = marker;
    if (!spawn_floor(at,0.24f,2.0f) || !spawn_body(at)) return false;
    marker = at;
    return true;
}

// Markers can be slightly inside trim. A real biped also spawns at an
// offset when another player occupies its marker. Look within one diameter
// for clearance, without passing through a partition or changing storeys.
static bool spawn_start(const real_point3d &at, real_point3d &origin, bool grounded = false)
{
    origin = at;
    // A marker may float over its floor. A grounded player may instead be
    // standing on a vehicle or other object absent from the static survey.
    // Never steer on the assumption that the floor underneath is their deck.
    if (spawn_origin(origin) && (!grounded || fabsf(origin.z-at.z) <= 0.30f)) return true;
    if (!g_phys.read || !g_surf.ready) return false;
    for (int i = 0; i < 8; ++i) {
        float a = i*0.785398163f;
        real_point3d q = {at.x+2*g_phys.radius*cosf(a),at.y+2*g_phys.radius*sinf(a),at.z};
        if (!spawn_origin(q) || fabsf(q.z-at.z) > 0.3f || bot_line_out_of_bounds(at,q) ||
            bot_ray_static({at.x,at.y,at.z+0.32f},{q.x-at.x,q.y-at.y,q.z-at.z},nullptr)) continue;
        origin = q;
        return true;
    }
    return false;
}

// A player may have spawned right at the edge. In that case check the
// approach behind them, allowing the controller to take a short run-up.
static bool spawn_bearing(s_spawn_exit &out, const real_point3d &start,
    const real_point3d &goal, const s_motion_tx_phys &phys, int heading)
{
    if (spawn_probe(out,start,goal,phys,heading)) return true;
    if (heading >= 5 || !g_surf.ready || !g_phys.read) return false;
    if (heading < 2) {
        // A narrow alcove can require a sidestep before the straight run.
        const float x = out.x, y = out.y;
        for (int side = -1; side <= 1; side += 2) {
            auto at = start;
            for (int k = 0; k < 5; ++k) {
                real_point3d q = {at.x - side*y*0.09f, at.y + side*x*0.09f, at.z};
                if (!spawn_floor(q,0.10f,0.10f) || !spawn_body(q) || bot_line_out_of_bounds(at,q)) break;
                at = q;
                if (k == 4 && spawn_probe(out,at,{at.x+x*6,at.y+y*6,at.z},phys,0)) return true;
            }
        }
    }
    real_point3d back = start;
    for (int i = 0; i < 4; ++i) {
        auto q = back;
        q.x -= out.x*0.30f;
        q.y -= out.y*0.30f;
        if (!spawn_floor(q,0.15f,0.15f) || !spawn_body(q) || bot_line_out_of_bounds(back,q) ||
            bot_ray_static({back.x,back.y,back.z+0.32f},{q.x-back.x,q.y-back.y,q.z-back.z},nullptr)) break;
        back = q;
    }
    if (vec_dist_2d(back,start) < 0.25f) return false;
    const real_point3d ahead = {back.x+out.x*6,back.y+out.y*6,back.z};
    return spawn_probe(out,back,ahead,phys,0);
}

// The drive state is private to one life. It cannot mark an exit complete
// from a nominal time of flight or simply by having accepted an order.
struct s_spawn_drive {
    s_spawn_exit path;
    long began, advanced, launched;
    float best;
    bool aligned, airborne;
};
struct s_spawn_input {
    float x, y;
    bool jump;
};
enum e_spawn_result { _spawn_driving, _spawn_arrived, _spawn_retry };

static int spawn_steer(s_spawn_drive &drive, long now, const real_point3d &pos,
    const real_vector3d &vel, bool grounded, s_spawn_input &input)
{
    const auto &e = drive.path;
    const float forward = vel.i*e.x+vel.j*e.y;
    const float lateral = (pos.y-e.start.y)*e.x-(pos.x-e.start.x)*e.y;
    const float run = (e.takeoff.x-pos.x)*e.x+(e.takeoff.y-pos.y)*e.y;
    const float remaining = vec_dist_2d(pos,e.land);
    if (!grounded) drive.airborne = true;
    const bool settled = grounded && (!drive.launched || now-drive.launched > 4);
    if (settled && (drive.airborne || (e.kind == _spawn_walk && remaining < 0.32f &&
                                      spawn_owner(pos) >= 0))) {
        if (spawn_owner(pos) >= 0 && fabsf(pos.z-e.land.z) < 0.65f && remaining < 1.6f)
            return _spawn_arrived;
        return _spawn_retry;
    }
    if (e.kind == _spawn_walk && remaining < 0.04f) return _spawn_retry;
    if (now-drive.began > 210 || (drive.aligned && fabsf(lateral) > 0.85f) ||
        (settled && drive.launched && !drive.airborne)) return _spawn_retry;
    auto aim = [&](real_point3d to) {
        const float d = vec_dist_2d(to,pos);
        if (d > 0.02f) {
            input.x = (to.x-pos.x)/d;
            input.y = (to.y-pos.y)/d;
        }
    };
    if (drive.airborne || drive.launched) {
        // Correct drift without reversing into the lip at the apex.
        aim(e.land);
        if (remaining < 0.35f && pos.z < e.land.z+0.55f) {
            input.x *= remaining*2.0f;
            input.y *= remaining*2.0f;
        }
        return _spawn_driving;
    }
    if (!drive.aligned && vec_dist_2d(pos,e.start) > 0.14f) {
        if (now-drive.began > 40 || vec_dist_2d(pos,e.start) > 1.7f) return _spawn_retry;
        aim(e.start);
        float brake = clampf(vec_dist_2d(pos,e.start)*2.25f,0.25f,1.0f);
        input.x *= brake;
        input.y *= brake;
        return _spawn_driving;
    }
    drive.aligned = true;
    if (remaining+0.18f < drive.best) {
        drive.best = remaining;
        drive.advanced = now;
    }
    if (now-drive.advanced > 24) return _spawn_retry;
    const float drift = clampf(2.2f*lateral+0.16f*(vel.j*e.x-vel.i*e.y),-0.65f,0.65f);
    const float scale = 1.0f/sqrtf(1.0f+drift*drift);
    input.x = (e.x+drift*e.y)*scale;
    input.y = (e.y-drift*e.x)*scale;
    if (e.kind != _spawn_walk && run < 0.10f) {
        // A bump or another player can spoil a run-up. Stop before a blind
        // takeoff, and request a fresh bearing from the new position.
        if (fabsf(lateral) > 0.16f || run < -0.24f || forward < 0.78f*e.speed ||
            forward > 1.22f*e.speed) return _spawn_retry;
        drive.launched = now;
        input.jump = e.kind == _spawn_jump;
    }
    return _spawn_driving;
}
