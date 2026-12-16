// Short, interruptible movement decisions shared by all on-foot tasks.
// World-space choices survive a look change. Only the player's stick is driven.
static real_point3d travel_escort(int self, const s_bot_task &task, const real_point3d &at, long now)
{
    real_point3d lead = task.dest;
    float ahead = 7.0f;
    // Follow a bot carrier's actual next bend rather than projecting through
    // a wall. A human has no route in the planner, so use the scoring direction.
    for (int i = 0; i < 16; ++i) {
        const auto &p = g_obj_players[i];
        const auto &b = g_brains[i];
        if (!p.alive || !p.bot || p.unit != task.object_index || !b.task_carrying ||
            b.route_tick <= 0 || now - b.route_tick > 60)
            continue;
        for (int j = b.route_idx; j >= 0 && j < b.route_len && j < 12; ++j) {
            int n = b.route_nodes[j];
            if (n < 0 || n >= g_nav.count || g_nav.nodes[n].kind == 5)
                break;
            const auto &q = g_nav.nodes[n].pos;
            float d = vec_dist_2d(at, q);
            if (d >= 4.0f && d <= 12.0f && vec_dist_2d(q, task.dest) < vec_dist_2d(at, task.dest) + 2.0f) {
                lead = q;
                ahead = d;
                break;
            }
        }
        break;
    }
    return bot_obj_lead_point(self, at, lead, ahead);
}

static void travel_pressure(s_bot_brain &brain, int self, long now, const real_point3d &pos,
    const real_point3d &goal, const real_point3d &danger, bool team, bool hurt)
{
    auto &r = brain.motion.response;
    bool changed = now >= r.exposed_until || vec_dist_sq(r.danger, danger) > 25.0f;
    r.exposed_until = now + (hurt ? 75 : 45);
    r.last_contact = now;
    if (changed && now >= r.next_replan) {
        brain.route_tick = 0;
        brain.surf_tick = 0;
        r.next_replan = now + 36;
    }
    if (!changed && (now + self) % 6)
        return;
    r.danger = danger;
    r.supported = r.ahead = false;
    if (!team)
        return;
    float best = 1e9f;
    for (int i = 0; i < 16; ++i) {
        const auto &p = g_obj_players[i];
        if (i == self || !p.present || !p.alive || p.side != g_obj_players[self].side ||
            fabsf(p.pos.z - pos.z) > 2.0f)
            continue;
        float d = vec_dist_sq(pos, p.pos);
        if (d > 12.0f * 12.0f)
            continue;
        bool ahead = (p.pos.x - pos.x) * (goal.x - pos.x) + (p.pos.y - pos.y) * (goal.y - pos.y) > 0.0f;
        float score = d + (ahead ? 0.0f : 150.0f);
        if (score < best) {
            best = score;
            r.ahead = ahead;
            r.supported = true;
            r.support = p.pos;
        }
    }
}

// A carrier can buy a beat for a trailing teammate at a corner. Only after
// breaking actual contact, with a teammate close enough to make a difference.
static bool travel_wait_for_screen(s_bot_brain &brain, int self, long now, const real_point3d &pos)
{
    auto &r = brain.motion.response;
    bool waiting = now < r.wait_until;
    if (!waiting && (now < r.next_wait || now - r.last_contact > 8 || !r.supported || r.ahead ||
        vec_dist_sq(pos, r.support) > 7.5f * 7.5f))
        return false;
    bool catching_up = false;
    for (int i = 0; i < 16; ++i) {
        const auto &p = g_obj_players[i];
        if (i == self || !p.present || !p.alive || p.side != g_obj_players[self].side ||
            fabsf(p.pos.z - pos.z) > 1.25f || vec_dist_sq(p.pos, pos) > 7.5f * 7.5f)
            continue;
        if (vec_dist_sq(p.pos, pos) <= 2.25f * 2.25f)
            return false;
        if (vec_dist_sq(p.pos, r.support) < 3.5f * 3.5f)
            catching_up = true;
    }
    real_point3d eye = { pos.x, pos.y, pos.z + 0.55f };
    real_vector3d line = { r.danger.x - pos.x, r.danger.y - pos.y, r.danger.z - pos.z };
    if (!catching_up || !bot_ray_static(eye, line, 0))
        return false;
    if (!waiting) {
        // (Half a second or so: a patient carrier gives a teammate a little longer.)
        s_bot_temper t;
        bot_char_temper(self, &t);
        const long beat = 14 + (long)(6.0f * t.patient);
        r.move_until = 0;
        r.wait_until = now + beat;
        r.next_wait = now + 180;
        tele_event(now, self, "screenwait", beat, 0);
    }
    return true;
}

// Test a short step at body width, including the floor at its far end.
// The ordinary cliff and momentum guards still run after these choices.
static bool travel_step(const real_point3d &pos, long unit, float yaw, float distance, real_point3d *out)
{
    float x = cosf(yaw), y = sinf(yaw);
    real_point3d p = { pos.x + x * distance, pos.y + y * distance, pos.z + 0.5f };
    real_vector3d down = { 0.0f, 0.0f, -1.05f };
    float t, level;
    if (!bot_ray_solid(p, down, unit, &t, &level) || level < k_bot_steep)
        return false;
    p.z += t * down.k;
    if (bot_line_out_of_bounds(pos, p))
        return false;
    real_vector3d delta = { p.x - pos.x, p.y - pos.y, p.z - pos.z };
    for (int k = -1; k <= 1; ++k) {
        real_point3d from = { pos.x - y * 0.19f * k, pos.y + x * 0.19f * k, pos.z + (k ? 0.51f : 0.23f) };
        if (bot_ray_solid(from, delta, unit, 0))
            return false;
    }
    if (!bot_ground_between(pos, p, unit, 0.45f))
        return false;
    *out = p;
    return true;
}

// Predict closest approach in the moving player's frame. Ignore passing
// traffic, traffic behind a wall, and crossings on a different storey.
static float travel_intercept(const s_bot_vehicle &v, float age, const real_point3d &pos,
    const real_vector3d &velocity, float *miss)
{
    if (v.speed < 2.8f || v.radius > 5.0f)
        return -1.0f;
    float x = pos.x - v.pos.x - age * v.vel.i, y = pos.y - v.pos.y - age * v.vel.j;
    float z = pos.z + 0.35f - v.pos.z - age * v.vel.k;
    if (x*x + y*y > 18.0f * 18.0f || x*v.vel.i + y*v.vel.j <= 0.0f || fabsf(z) > 2.0f)
        return -1.0f;
    float vx = v.vel.i - velocity.i, vy = v.vel.j - velocity.j;
    float speed_sq = vx*vx + vy*vy;
    if (speed_sq < 4.0f)
        return -1.0f;
    float eta = (x*vx + y*vy) / speed_sq;
    if (eta <= 0.0f || eta > 0.95f || fabsf(z + (velocity.k - v.vel.k) * eta) > 1.25f)
        return -1.0f;
    float radius = clampf(v.radius * 0.65f + 0.35f, 0.8f, 1.85f);
    float dx = x - vx * eta, dy = y - vy * eta;
    if (dx*dx + dy*dy > radius * radius)
        return -1.0f;
    *miss = (y * v.vel.i - x * v.vel.j) / v.speed;
    return eta;
}

static bool travel_avoid_vehicle(s_bot_brain &brain, int self, long now, long unit,
    const real_point3d &pos, const real_vector3d &velocity)
{
    auto &r = brain.motion.response;
    bool committed = now < r.sidestep_until;
    if (now < r.next_scan)
        return committed;
    r.next_scan = now + 3;
    const s_bot_vehicle *risk = 0;
    float age = clampf((now - g_vehicle_tick) / 30.0f, 0.0f, 0.2f);
    float soonest = 1.0f, miss = 0.0f;
    for (int i = 0; i < g_vehicle_count; ++i) {
        const auto &v = g_vehicles[i];
        float lateral = 0.0f;
        float eta = travel_intercept(v, age, pos, velocity, &lateral);
        if (eta < 0.0f || eta >= soonest)
            continue;
        real_point3d eye = { pos.x, pos.y, pos.z + 0.55f };
        real_vector3d ray = { v.pos.x + v.vel.i * age - eye.x, v.pos.y + v.vel.j * age - eye.y,
            v.pos.z + v.vel.k * age + 0.3f - eye.z };
        // Nearby engines also give warning from behind.
        if (ray.i * cosf(brain.yaw) + ray.j * sinf(brain.yaw) < 0.0f &&
            ray.i * ray.i + ray.j * ray.j > 6.0f * 6.0f)
            continue;
        if (bot_ray_static(eye, ray, 0))
            continue;
        soonest = eta;
        miss = lateral;
        risk = &v;
    }
    real_point3d step;
    if (committed && (!risk || risk->index == r.vehicle) &&
        travel_step(pos, unit, r.sidestep_yaw, 0.72f, &step))
        return true;
    r.sidestep_until = 0;
    if (!risk)
        return false;
    float track = atan2f(risk->vel.j, risk->vel.i);
    float choice = fabsf(miss) > 0.12f ? (miss > 0.0f ? 1.0f : -1.0f)
        : ((self + g_bot_lives[self]) & 1 ? 1.0f : -1.0f);
    // Prefer the near edge of its swept path. Try an angled escape before
    // cutting across its nose, and never sidestep blindly over a drop.
    for (int k = 0; k < 6; ++k) {
        float side = k < 3 ? choice : -choice;
        float yaw = track + side * (k % 3 == 0 ? 1.571f : k % 3 == 1 ? 1.04f : 2.06f);
        if (!travel_step(pos, unit, yaw, 1.18f, &step))
            continue;
        r.vehicle = risk->index;
        r.sidestep_yaw = yaw;
        r.sidestep_until = now + (long)clampf(soonest * 30.0f + 3.0f, 9.0f, 19.0f);
        r.move_until = 0;
        brain.stuck_escape_ticks = 0;
        brain.route_tick = 0;
        tele_event(now, self, "vevade", (long)(soonest * 1000.0f), (long)(side * 100));
        return true;
    }
    return false;
}

// Pick one reachable, short-lived diversion from the route. Vary the angle
// against a watching opponent, or break sight when hurt or isolated. A single
// sideways/backward beat is followed by forward progress before another try.
static bool travel_manoeuvre(s_bot_brain &brain, int self, long now, long unit,
    const real_point3d &pos, const real_point3d &next, bool vulnerable, bool hurry, float *yaw)
{
    auto &r = brain.motion.response;
    if (now < r.move_until && !(hurry && r.move_kind != 1)) {
        if (vec_dist_2d(pos, r.step) > 0.28f) {
            *yaw = atan2f(r.step.y - pos.y, r.step.x - pos.x);
            return true;
        }
        r.move_until = 0;
    }
    if (now < r.next_move || now - r.last_contact > 9 || now >= r.exposed_until)
        return false;
    float length = vec_dist_2d(pos, next);
    if (length < 0.85f)
        return false;
    float forward = atan2f(next.y - pos.y, next.x - pos.x);
    float toward = atan2f(r.danger.y - pos.y, r.danger.x - pos.x);
    float dist = vec_dist_2d(pos, r.danger);
    if (dist < 1.3f || dist > 32.0f)
        return false;
    // Don't weave into an enemy off to the side when already crossing their view.
    float facing = cosf(toward - forward);
    if (facing < 0.45f && !vulnerable)
        return false;
    bool peel = vulnerable && !hurry && (r.move_kind != 2 && r.move_kind != 3);
    unsigned long seed = (unsigned long)(self + 1) * 2654435761ul +
        (unsigned long)(now / 12) * 40503ul + g_bot_lives[self] * 137ul;
    // After showing one side on a pullback, break the other way on
    // re-entry when clear. A blocked exit still wins over the feint.
    int prefer = r.side && (r.move_kind >= 2 || ((seed >> 5) & 3)) ? -r.side : ((seed & 1) ? 1 : -1);
    float best = -1e6f;
    int kind = 0, side = 0;
    real_point3d choice = pos;
    s_bot_temper temper;
    bot_char_temper(self, &temper);
    // The showy cut wider. The bold would sooner go through than give ground.
    float angle = hurry ? 0.43f : (0.61f + 0.10f * (float)((seed >> 3) & 3)) * (1.0f + 0.15f * temper.flair);
    for (int i = 0; i < (peel ? 4 : 2); ++i) {
        int sign = (i & 1) ? -prefer : prefer;
        float dir = i < 2 ? forward + sign * angle : toward + sign * 1.91f;
        float progress = cosf(dir - forward);
        if (progress < -0.65f || (i >= 2 && progress > 0.6f))
            continue;
        real_point3d q;
        if (!travel_step(pos, unit, dir, i < 2 ? 1.5f : 1.05f, &q))
            continue;
        real_point3d eye = { q.x, q.y, q.z + 0.53f };
        real_vector3d sight = { r.danger.x - q.x, r.danger.y - q.y, r.danger.z - q.z };
        bool sheltered = bot_ray_static(eye, sight, 0);
        float score = progress + (sheltered ? 3.5f : 0.0f) + (sign == prefer ? 0.36f : 0.0f);
        score += (vec_dist_2d(q, r.danger) - dist) * (peel ? 0.95f : 0.35f);
        if (i >= 2)
            score -= 0.45f * temper.bold;
        if (r.supported)
            score += 0.48f * (vec_dist_2d(pos, r.support) - vec_dist_2d(q, r.support));
        if (score > best) {
            best = score;
            choice = q;
            side = sign;
            kind = i < 2 ? 1 : (sheltered ? 2 : 3);
        }
    }
    r.next_move = now + 9;
    if (!kind)
        return false;
    r.step = choice;
    r.side = side;
    r.move_kind = kind;
    r.move_until = now + (kind == 1 ? 15 : 12);
    r.next_move = r.move_until + (kind == 1 ? 6 + (long)((seed >> 9) % 10) : 3);
    *yaw = atan2f(choice.y - pos.y, choice.x - pos.x);
    tele_event(now, self, "manoeuvre", kind * side, (r.supported ? 1 : 0) + (r.ahead ? 2 : 0));
    return true;
}

// A small scoring volume can fall between samples. Find actual standing
// ground inside it, not just the nearest graph node or the volume's centre.
static bool travel_enter_area(const real_point3d &pos, long unit, const s_bot_task &task, real_point3d *out)
{
    float d = vec_dist_2d(pos, task.pos);
    if (!task.area || d > 4.0f || fabsf(pos.z - task.pos.z) > 1.5f)
        return false;
    float yaw = atan2f(task.pos.y - pos.y, task.pos.x - pos.x);
    for (int i = 0; i < 3; ++i) {
        real_point3d q;
        float offset = i == 0 ? 0.0f : (i == 1 ? 0.42f : -0.42f);
        if (travel_step(pos, unit, yaw + atan2f(offset, d), sqrtf(d*d + offset*offset), &q) &&
            obj_in_area(task.area, q)) {
            *out = q;
            return true;
        }
    }
    return false;
}
