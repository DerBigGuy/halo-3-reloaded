// Foot travel. Included by mp_bots.cpp after the survey, walkable surface and places.
// Distances are in world units, times in simulation ticks.

// Escalate from a small step to a survivable drop, using this variant's physics.
// Selection, steering and the final foot probes must agree on the same limit.
static float motion_escape_drop(int streak)
{
    float safe = g_phys.safe_fall > 0.5f ? g_phys.safe_fall : 4.0f;
    float limit = streak >= 3 ? 8.0f : streak == 2 ? 3.4f : 1.6f;
    return safe < limit ? safe : limit;
}

// Trouble coming through a door from one side says little about its other approaches.
// Charge a detour for a few seconds, keeping the link available if it is the only way.
static void motion_delay_leg(s_bot_motion &m, int from, int to, long now)
{
    if (from < 0 || to < 0 || from == to || from >= g_nav.count || to >= g_nav.count)
        return;
    s_bot_motion::s_delay *oldest = &m.delay[0];
    for (auto &d : m.delay) {
        if (d.from == from && d.to == to) {
            oldest = &d;
            break;
        }
        if (d.until < oldest->until)
            oldest = &d;
    }
    oldest->from = (short)from;
    oldest->to = (short)to;
    oldest->until = now + 300;
}

static float motion_delay(const s_bot_motion &m, int from, int to, long now)
{
    for (const auto &d : m.delay)
        if (d.until > now && d.from == from && d.to == to)
            return (float)(d.until - now) * (12.0f / 300.0f);
    return 0.0f;
}

// A floor path can cut across several graph legs. Remember just the next crossing
// on the actual path, and only when we can place the bot on that floor precisely.
static void motion_delay_crossing(s_bot_brain &b, const real_point3d &pos, long now)
{
    if (!b.surf_on || !g_surf.ready || b.surf_rect_count < 2)
        return;
    int rect = surf_find_support(pos, 0.30f, 0.45f, 0.65f);
    if (rect < 0)
        rect = surf_find(pos, 1, 0.75f);
    if (rect < 0)
        return;
    for (int i = 0; i + 1 < b.surf_rect_count; ++i) {
        if (b.surf_rects[i] != rect)
            continue;
        b.motion.crossing = { (short)rect, b.surf_rects[i + 1], now + 180 };
        b.surf_pt_count = 0; // force a new floor path even if the destination stays the same
        break;
    }
}

// Keep a way back out of tight spaces. A discontinuity (e.g. a teleporter) breaks the trail.
static void motion_footing(s_bot_motion &m, const real_point3d &pos)
{
    float d2 = vec_dist_sq(pos, m.foothold);
    if (!m.have_foothold || d2 > 16.0f || fabsf(pos.z - m.foothold.z) > 0.9f) {
        m.have_previous = false;
    } else {
        if (d2 < 1.25f * 1.25f)
            return;
        m.previous = m.foothold;
        m.have_previous = true;
    }
    m.foothold = pos;
    m.have_foothold = true;
}

// Count ticks spent trying to travel, independent of corner, goal and intent changes.
// Brief interruptions pause the window. Holds, teleports and changing vehicles discard it.
static bool motion_loop(s_motion_progress &m, long now, bool travelling, const real_point3d &pos,
    const real_point3d &destination, bool driving)
{
    if (!travelling)
        return false;
    float discontinuity = driving ? 8.0f : 3.0f;
    float z_jump = driving ? 3.5f : 1.5f;
    float goal_shift = driving ? 6.0f : 3.0f;
    if (!m.last_tick || now < m.last_tick || now - m.last_tick > 15 ||
        vec_dist_sq(pos, m.sample) > discontinuity * discontinuity ||
        fabsf(pos.z - m.sample.z) > z_jump ||
        vec_dist_sq(destination, m.destination) > goal_shift * goal_shift) {
        m.last_tick = m.sample_tick = now;
        m.active_ticks = 0;
        m.start = m.sample = pos;
        m.destination = destination;
        m.walked = 0.0f;
        return false;
    }
    if (now == m.last_tick)
        return false;
    m.last_tick = now;
    m.active_ticks++;
    if (now - m.sample_tick < 3)
        return false;
    m.walked += vec_dist_2d(pos, m.sample);
    m.sample = pos;
    m.sample_tick = now;
    if (m.active_ticks < 90)
        return false;
    m.last_tick = 0;
    float net = vec_dist(pos, m.start);
    float scale = driving ? 1.8f : 1.0f;
    bool stalled = net < 0.65f * scale;
    bool circling = net < 2.1f * scale && net < m.walked * 0.40f;
    return (stalled || circling) && fabsf(pos.z - m.start.z) < 0.5f * scale &&
        vec_dist(pos, m.destination) > vec_dist(m.start, m.destination) - 0.55f * scale;
}

// At a bend the shortest line touches the inside corner. At running speed the body
// carries on past it. Ease off as the predicted travel reaches the turn, leaving the
// steering direction alone so it cannot cut through the wall or across a gap.
static float motion_corner_speed(const s_bot_brain &b, const real_point3d &pos,
    const real_vector3d &moved, float dt)
{
    if (!b.surf_on || b.surf_pt_count < 2)
        return 1.0f;
    const real_point3d &turn = b.surf_pts[0], &next = b.surf_pts[1];
    float x = turn.x - pos.x, y = turn.y - pos.y;
    float dx = next.x - turn.x, dy = next.y - turn.y;
    float dist = sqrtf(x * x + y * y), out = sqrtf(dx * dx + dy * dy);
    if (dist < 0.05f || out < 0.05f)
        return 1.0f;
    float closing = (x * moved.i + y * moved.j) / (dist * dt);
    float radius = g_phys.radius > 0.0f ? g_phys.radius : 0.2f;
    float ahead = clampf(closing * 0.30f, 0.0f, 1.3f);
    real_point3d overshoot = { turn.x + (x / dist) * 0.65f, turn.y + (y / dist) * 0.65f, turn.z };
    bool exposed = g_surf.ready && surf_find_support(overshoot, 0.22f, 0.45f, 0.55f) < 0;
    float lead = exposed ? 0.72f : 0.55f;
    float brake_max = exposed ? 0.64f : 0.42f;
    float near_turn = clampf((lead + radius + ahead - dist) / (radius + 0.45f), 0.0f, 1.0f);
    float bend = clampf(1.0f - (x * dx + y * dy) / (dist * out), 0.0f, 1.0f);
    return 1.0f - brake_max * near_turn * bend;
}

// Only rank directions that have already passed the live floor and obstruction tests.
// Prefer the way back to a known foothold or a mapped exit with onward connections.
static float motion_escape_score(const s_bot_brain &b, const real_point3d &pos, float yaw)
{
    float x = cosf(yaw), y = sinf(yaw);
    float score = 0.0f;
    if (b.motion.have_previous) {
        const real_point3d &back = b.motion.previous;
        float dist = vec_dist_2d(pos, back);
        if (dist > 0.35f && dist < 3.0f && fabsf(back.z - pos.z) < 0.75f)
            score += 0.45f * ((back.x - pos.x) * x + (back.y - pos.y) * y) / dist;
    }
    if (b.stuck_streak > 1 && cosf(yaw - b.stuck_escape_yaw) > 0.7f)
        score -= 0.85f;
    if (g_surf.ready) {
        real_point3d exit = { pos.x + 1.2f * x, pos.y + 1.2f * y, pos.z };
        int rect = surf_find_support(exit, 0.20f, 0.45f, 0.55f);
        if (rect >= 0) {
            score += 0.35f;
            int place = place_of_node(g_surf.rects[rect].owner);
            if (place >= 0 && g_places.p[place].link_count > 1)
                score += 0.15f;
        }
    }
    return score;
}

#include "mp_bots_crossing.inl"
