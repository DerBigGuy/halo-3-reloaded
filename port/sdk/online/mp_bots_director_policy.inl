// Pure assignment policy. Its inputs contain friendly players, a team objective
// and dated reports only. No object handles for opponents or world lookups.
enum e_director_role {
    _dir_free, _dir_recover, _dir_carry, _dir_screen, _dir_support, _dir_flank, _dir_advance,
    _dir_check, _dir_exit, _dir_help, _dir_watch, _dir_sweep,
    _dir_return, _dir_defuse, _dir_intercept, _dir_anchor, _dir_cover, _dir_cutoff, _dir_regroup, _dir_search
};

struct s_director_member {
    real_point3d pos;
    real_vector3d velocity;
    long unit;
    bool live, bot, riding, delayed;
};

struct s_director_report {
    real_point3d pos;
    long tick;
    int source;
};

struct s_director_view {
    s_director_member allies[16];
    s_director_report reports[16];
};

struct s_director_item {
    int id, carrier;
    long object;
    real_point3d pos, goal;
};

struct s_director_order {
    int role, slot;
    real_point3d target;
};

struct s_director_team {
    int item_key, runner; // runner is slot + 1, zero when nobody is carrying
    long runner_unit, last_held, since;
    int collector, replaced;
    long retry;
    float remaining;
    real_point3d anchor;
    float open;      // the side the close support keeps to: 1 left, -1 right, zero before the first choice
    long open_since;
    s_director_order orders[16];
};

static bool director_fresh(long now, long tick, long life)
{
    return tick > 0 && now >= tick && now - tick <= life;
}

static s_director_report director_report(long now, s_director_report own, s_director_report told, bool share)
{
    if (!director_fresh(now, own.tick, own.source >= 3 ? 42 : 90))
        own = {};
    if (share && director_fresh(now, told.tick, 90) && told.tick > own.tick)
        return told;
    return own;
}

// Keep the evidence separate from the destination inferred from it. Only
// director_report can turn an observation into a current contact.
enum { _dir_marker = 5, _dir_drop = 6 };
struct s_director_trace {
    s_director_report last, previous;
};

static void director_remember(s_director_trace &trace, s_director_report r)
{
    if (!r.tick || r.tick < trace.last.tick)
        return;
    if (r.source >= 3 && trace.last.source == 1 && director_fresh(r.tick, trace.last.tick, 30))
        return;
    // Closely spaced sightings are often a fraction of a unit apart.
    // Keep a baseline long enough to measure a change in direction.
    if (trace.last.tick && r.tick > trace.last.tick &&
        (!trace.previous.tick || r.tick - trace.previous.tick > 24))
        trace.previous = trace.last;
    trace.last = r;
}

static int director_memory_ticks(int source)
{
    return source == 3 || source == 4 ? 240 : source == _dir_drop ? 360 : 540;
}

// A call for help goes to just one available teammate. Prefer a short
// walk and keep an incumbent unless another player is substantially closer.
static int director_responder(const s_director_view &v, int caller, const float *walk,
    const bool *busy, int incumbent)
{
    float best = 1e28f;
    int chosen = -1;
    for (int p = 0; p < 16; ++p) {
        const auto &m = v.allies[p];
        if (!m.live || !m.bot || m.riding || p == caller || busy[p])
            continue;
        float cost = walk[p] + (m.delayed ? 10.0f : p == incumbent ? -4.0f : 0.0f);
        if (cost < best) {
            best = cost;
            chosen = p;
        }
    }
    return chosen;
}

struct s_director_option {
    float travel, from_report, ahead, heat, exposure;
    int exits;
    bool claimed, visited, blocked, occupied, same_room;
};

// All distances are along directed connections between rooms. Expanding
// uncertainty changes which exits are plausible, never the actual report.
static float director_room_score(const s_director_option &r, int role, long age)
{
    if (r.blocked || r.claimed || r.travel >= 1e28f || r.from_report >= 1e28f)
        return -1e30f;
    float score = -0.23f * r.travel - (r.occupied ? 7.0f : 0.0f);
    if (role == _dir_sweep)
        return score + 2.0f * r.heat + 0.6f * clampf((float)r.exits, 0, 4) -
            (r.visited ? 12.0f : 0.0f) - 2.0f * r.exposure;
    if (role == _dir_check || role == _dir_help) {
        if (r.same_room && !r.visited)
            score += 12.0f;
        score -= r.from_report * 0.55f;
    } else {
        if (r.same_room)
            return -1e30f;
        float radius = role == _dir_watch ? 8.0f : clampf(4.0f + age * 0.035f, 5.0f, 15.0f);
        score -= 0.65f * fabsf(r.from_report - radius);
        score += 0.7f * clampf((float)r.exits, 0, 4) + 1.7f * r.ahead;
    }
    return score - (r.visited ? 15.0f : 0.0f);
}

// The boundary between the world snapshot and the planner. A slot from
// another side contributes no position, velocity, status, unit or route.
static void director_friends(s_director_view &out, int self, bool share, const int *sides,
    const s_director_member *members)
{
    out = {};
    for (int p = 0; p < 16; ++p) {
        if (members[p].live && (p == self || (share && sides[p] == sides[self])))
            out.allies[p] = members[p];
    }
}

static float director_risk(const s_director_view &v, const real_point3d &p, long now)
{
    float risk = 0.0f;
    for (const auto &r : v.reports) {
        if (!director_fresh(now, r.tick, 90) || fabsf(p.z - r.pos.z) > 2.4f)
            continue;
        float d = vec_dist_sq(p, r.pos);
        if (d < 100.0f)
            risk += (1.0f - d / 100.0f) * (1.0f - (now - r.tick) / 90.0f);
    }
    return risk;
}

// Retain an uninterrupted push across a brief toss. Death, respawn, a
// different carrier or item, or separation from the drop ends that grace.
static void director_assign(s_director_team &state, const s_director_view &v,
    const s_director_item &item, long now)
{
    if (state.item_key != item.id + 1) {
        state = {};
        state.item_key = item.id + 1;
    }
    if (item.carrier >= 0) {
        state.runner = item.carrier + 1;
        state.runner_unit = v.allies[item.carrier].unit;
        state.last_held = now;
    } else if (state.runner) {
        const auto &prev = v.allies[state.runner - 1];
        if (!prev.live || prev.unit != state.runner_unit || now - state.last_held > 36 ||
            vec_dist_sq(prev.pos, item.pos) > 5.0f * 5.0f)
            state.runner = 0;
    }

    int runner = state.runner - 1;
    const bool loose = runner < 0;
    const real_point3d anchor = loose ? item.pos : v.allies[runner].pos;
    float x = item.goal.x - anchor.x, y = item.goal.y - anchor.y;
    float length = sqrtf(x*x + y*y);
    if (length > 0.1f) { x /= length; y /= length; }
    else { x = 1.0f; y = 0.0f; }
    // Carry some of the runner's actual heading through a bend. Never
    // extrapolate a spawn jump, a backward step, or through an entire floor.
    if (!loose) {
        const auto &vel = v.allies[runner].velocity;
        float speed = sqrtf(vel.i*vel.i + vel.j*vel.j);
        if (speed > 0.7f && vel.i*x + vel.j*y > 0.0f && length > 8.0f) {
            x += 0.65f * vel.i / speed;
            y += 0.65f * vel.j / speed;
            float n = sqrtf(x*x + y*y);
            x /= n; y /= n;
        }
    }
    auto point = [&](float lead, float offset) -> real_point3d {
        lead = clampf(lead, 0.0f, length);
        float z = (item.goal.z - anchor.z) * lead / (length > 0.1f ? length : 0.1f);
        return { anchor.x + x*lead - y*offset, anchor.y + y*lead + x*offset,
            anchor.z + clampf(z, -1.6f, 1.6f) };
    };
    s_director_order next[16] = {};
    if (!loose)
        next[runner] = { item.carrier < 0 ? _dir_recover : _dir_carry, 0, item.carrier < 0 ? item.pos : item.goal };

    // Reserve one pickup. Give an unsuccessful collector a replacement so
    // a difficult entrance cannot occupy the whole team indefinitely.
    if (loose) {
        int best = -1;
        float cost = 1e9f;
        for (int p = 0; p < 16; ++p) {
            const auto &m = v.allies[p];
            if (!m.live || !m.bot || m.riding)
                continue;
            float distance = vec_dist(m.pos, anchor);
            float c = distance + 1.5f * fabsf(m.pos.z - anchor.z);
            if (state.replaced == p + 1 && now < state.retry)
                c += 12.0f;
            if (state.collector == p + 1) {
                if (distance + 1.0f < state.remaining) {
                    state.since = now;
                    state.remaining = distance;
                }
                long age = now - state.since;
                c += age > 300 || (m.delayed && age > 90) ? 12.0f : -3.0f;
            }
            if (m.delayed)
                c += 3.0f;
            if (c < cost) { best = p; cost = c; }
        }
        if (state.collector != best + 1) {
            if (state.collector && now - state.since > 90) {
                state.replaced = state.collector;
                state.retry = now + 150;
            }
            state.since = now;
            state.remaining = best >= 0 ? vec_dist(v.allies[best].pos, anchor) : 0.0f;
        }
        state.collector = best + 1;
        if (best >= 0)
            next[best] = { _dir_recover, 0, item.pos };
    } else {
        state.collector = 0;
        state.replaced = 0;
    }

    // Choose the first screen from those already ahead. One close support,
    // another screen, then distinct flanks and deeper lanes. A teammate
    // falling behind loses the role to someone who can actually fill it.
    float span = clampf(length * 0.22f, 1.3f, 6.5f);
    float left = director_risk(v, point(8.0f, span), now);
    float right = director_risk(v, point(8.0f, -span), now);
    // Keep to one side until the other is clearly safer. Two reports of much
    // the same weight must not swap the whole formation back and forth.
    float clearer = left <= right ? 1.0f : -1.0f;
    if (state.open == 0.0f || (clearer != state.open && fabsf(left - right) > 0.25f &&
        now - state.open_since >= 90)) {
        state.open = clearer;
        state.open_since = now;
    }
    const float open = state.open;
    for (int slot = 0; slot < 15; ++slot) {
        int role = slot == 1 ? _dir_support : slot < 3 ? _dir_screen : slot < 5 ? _dir_flank : _dir_advance;
        // The first screen and the first flank take the side with more reported
        // trouble, so a small team covers that before the quiet one.
        float side = slot == 1 ? 0.0f : (slot == 0 || slot == 3 || (slot >= 5 && (slot & 1))) ? -open : open;
        float lead = role == _dir_support ? (loose ? 4.0f : 2.0f) : role == _dir_screen ?
            (loose ? 10.0f : 7.0f) : role == _dir_flank ? 13.0f : 18.0f + (slot - 5) * 2.5f;
        float off = role == _dir_support ? -1.6f * open : side * span * (role == _dir_flank ? 1.0f : role == _dir_screen ? 0.37f : 0.6f);
        if (role == _dir_screen && length < 8.0f)
            lead = length * 0.65f;
        real_point3d target = point(lead, off);
        int best = -1;
        float cost = 1e9f;
        for (int p = 0; p < 16; ++p) {
            const auto &m = v.allies[p];
            if (!m.live || !m.bot || m.riding || next[p].role != _dir_free)
                continue;
            float c = vec_dist(m.pos, target);
            if (state.orders[p].role == role && state.orders[p].slot == slot && !m.delayed)
                c -= 4.0f;
            if (role == _dir_screen && m.delayed)
                c += 8.0f;
            if (role == _dir_support)
                c += 0.6f * vec_dist(m.pos, anchor);
            if (c < cost) { best = p; cost = c; }
        }
        if (best < 0)
            break;
        next[best] = { role, slot, target };
    }
    state.anchor = anchor;
    for (int i = 0; i < 16; ++i)
        state.orders[i] = next[i];
}
