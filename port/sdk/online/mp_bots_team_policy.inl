// One decision per side. The adapter supplies only friendly state, public rules,
// shared reports and travel estimates. No world lookups, randomness or game writes.
enum e_team_danger {
    _team_quiet, _team_drop, _team_deny, _team_runner, _team_missing, _team_armed
};

struct s_team_player {
    float fitness, range, bold, patient, team, flank, objective;
    bool reserved, at_site, regrab, fighting, recovering;
    int opponent;
    real_point3d contact;
};

struct s_team_frame {
    s_director_view view;
    s_team_player player[16];
    long now, time_left;
    int lost, returning, won;    // recent losses, imminent respawns, observed fights won
    bool trailing, leading, base, delivery, planted, need_home;
    bool flag_route, last_call; // our missing flag has a public enemy goal
    real_point3d home;
    s_director_item item;       // loose pickup, friendly carrier or friendly plant
    int danger, enemy;          // -1 unless a current team contact
    long threat_object;
    real_point3d site, escape;  // reported threat or site, carrier's likely destination
    real_point3d approach;      // extrapolated from dated team reports only
    float confidence;
    long remaining, work, full_work;       // deadline and interaction still required, in ticks
};

// Retail increments the subsecond counter from -1 to ticks_per_second,
// then resets it to -1. Both reset and fuse counters also start at -1.
// If the partial second is unavailable, budget the earliest possible reset.
static long team_deadline(long seconds, long elapsed, long sub, long rate)
{
    if (seconds <= elapsed) return 0;
    return (seconds-elapsed)*(rate+1) - (sub+1);
}

static void team_flag_clock(s_team_frame &f, long touch, long progress, long timeout, long elapsed, long rate)
{
    f.danger = touch < 0 ? _team_deny : _team_drop;
    f.remaining = timeout > 0 ? team_deadline(timeout, elapsed, rate-1, rate) : -1;
    if (touch < 0) { f.work = f.full_work = 0; return; }
    f.full_work = touch*rate;
    f.work = f.full_work > progress ? f.full_work-progress : 0;
}

static void team_bomb_clock(s_team_frame &f, long fuse, long elapsed, long sub, long disarm, long left, long rate)
{
    f.danger = _team_armed;
    f.remaining = team_deadline(fuse, elapsed, sub, rate);
    // A zero disarm counter resolves on the next tick on the post.
    f.work = left > 0 ? left+1 : 1;
    f.full_work = disarm*rate+1;
}

static float team_finish(const s_team_frame &f, float eta)
{
    // If the previous player leaves, progress runs backwards for every
    // uncovered tick on both game types, to the cap for this variant.
    float decay = clampf((float)(f.full_work-f.work), 0.0f, eta);
    return eta + (float)f.work + decay;
}

struct s_team_job {
    s_director_order order;
    long object, unit, since, progress;
    int subject;
    float best, eta, odds;
    // Keep the unprojected request and the last point of progress separate
    // from the local firing position chosen by the map adapter.
    real_point3d requested, origin;
};

// A search survives handoffs and a brief drop. Its progress clock is based
// on movement towards the area, independent of changing job keys and ETAs.
struct s_team_search {
    bool active;
    long object, started, progress, arrived;
    int sector, rotations;
    float closest;
    real_point3d goal;
};

struct s_team_plan {
    s_team_search search;
    struct s_attack {
        bool active;
        long object, progress, change_until;
        real_point3d goal;
        float best;
    } attack;
    s_team_job jobs[16];
    bool active;
    int phase, available, humans, runners, defenders, helpers;
    bool covered, collecting, push;
    float wing;
    long wing_since, group_until, group_retry, group_object;
    long claimant_unit, claim_object, claim_since;
    int last_runner; // slot+1, zero when there is no live handoff
    long runner_unit, runner_item, held_at;
    long deadline, work;
    struct s_relief { int role; long unit, object, until; } relief[16];
};

static bool team_primary(int role)
{
    return role == _dir_return || role == _dir_defuse || role == _dir_recover || role == _dir_intercept;
}

static bool team_post(int role)
{
    return role == _dir_cover || role == _dir_anchor || role == _dir_cutoff ||
        role == _dir_regroup || role == _dir_help || role == _dir_search;
}

// Relative strength is a bounded estimate, not an observed win rate. A stale
// sighting contributes less than a fresh one. An ally on another deck or
// unable to fire should not make a losing fight look safe.
static float team_presence(const real_point3d &p, const real_point3d &at)
{
    if (fabsf(at.z - p.z) > 3.0f) return 0.0f;
    return clampf(1.25f - vec_dist_sq(p, at) / 144.0f, 0.0f, 1.0f);
}

static float team_strength(const s_director_view &v, const s_team_player *players,
    const real_point3d &at, int except)
{
    float sum = 0.0f;
    for (int p = 0; p < 16; ++p) {
        const auto &a = v.allies[p];
        if (p == except || !a.live) continue;
        real_point3d soon = {a.pos.x + a.velocity.i * 0.8f, a.pos.y + a.velocity.j * 0.8f, a.pos.z};
        float here = team_presence(a.pos, at), ahead = team_presence(soon, at);
        sum += (0.65f * here + 0.35f * ahead) * players[p].fitness *
            (a.delayed || players[p].recovering ? 0.5f : 1.0f);
    }
    return sum;
}

static float team_odds(float force, float danger)
{
    return (force + 0.35f) / (force + danger + 0.70f);
}

// Marginal improvement from sending one more gun. Do not send a second
// responder to an easy fight, or someone who will arrive far too late.
static float team_help_value(const s_director_view &v, const s_team_player *a,
    int caller, long now, bool important)
{
    if (!a[caller].fighting || !v.allies[caller].live) return 0.0f;
    const float friends = team_strength(v, a, v.allies[caller].pos, -1);
    float danger = director_risk(v, a[caller].contact, now);
    if (danger < 0.8f) danger = 0.8f;
    const float chance = team_odds(friends, danger);
    if (chance >= 0.65f) return 0.0f;
    return (team_odds(friends + 1.0f, danger) - chance) *
        (1.55f - a[caller].fitness*0.55f + (important ? 0.5f : 0.0f));
}

static float team_help_window(const s_team_player &ally)
{
    // The estimate includes time to reach cover or to trade a kill.
    return 52.0f + 94.0f*ally.fitness;
}

// One healthy bot against two fresh contacts is about 0.365 before
// personality. A nearby healthy teammate makes that an even fight.
static constexpr float k_team_underdog = 0.39f;

// This estimate is private to the shooter. A radar contact may discourage
// a reckless push without turning into a team order or an aiming target.
static float team_fight_odds(const s_director_view &v, const s_team_player *players, int self,
    const real_point3d &at, const real_point3d &enemy, long now, int seen, float vitality,
    float opponent, float threat, float reach, float distance, bool empty, float bold)
{
    float assistance = team_strength(v, players, at, self);
    float strength = clampf(0.30f + 0.70f*vitality, 0.25f, 1.0f);
    if (empty) strength *= 0.4f;
    else if (reach > 0.0f && distance > reach) strength *= 0.7f;
    float count = director_risk(v, enemy, now);
    if (count < (float)seen) count = (float)seen;
    if (count < 1.0f) count = 1.0f;
    float risk = count - 1.0f + clampf(0.40f + 0.60f*opponent, 0.4f, 1.0f) *
        clampf(threat, 0.7f, 2.2f);
    return clampf(team_odds(strength + assistance*0.75f, risk) + 0.055f*bold, 0.05f, 0.95f);
}

// A job rotates only if the incumbent is unavailable, another bot can
// materially improve the outcome, or the incumbent has stopped making progress.
static bool team_same(const s_team_job &old, int role, int slot, int subject, long object, long unit)
{
    return old.order.role == role && old.order.slot == slot && old.subject == subject &&
        old.object == object && old.unit == unit;
}

static bool team_in_position(int role, const s_team_player &a, float d2)
{
    if (role == _dir_return || role == _dir_defuse) return a.at_site;
    if (role == _dir_recover) return false; // near a pickup does not mean it was taken
    if (role == _dir_anchor) return d2 < 49.0f;
    if (role == _dir_support || role == _dir_screen) return d2 < 25.0f;
    return d2 < 20.25f;
}

static real_point3d team_offset(const real_point3d &at, const real_point3d &toward, float lead, float side)
{
    float x = toward.x - at.x, y = toward.y - at.y;
    float d = sqrtf(x*x + y*y);
    if (d > 0.1f) { x /= d; y /= d; }
    else { x = 1.0f; y = 0.0f; }
    float z = d > 0.1f ? clampf((toward.z-at.z) * lead/d, -1.4f, 1.4f) : 0.0f;
    return {at.x + lead*x - side*y, at.y + lead*y + side*x, at.z + z};
}

static bool team_approaching(const s_director_member &m, const real_point3d &pos, float distance)
{
    if (fabsf(m.pos.z - pos.z) > 1.6f || distance > 7.0f) return false;
    return distance < 1.25f || (pos.x - m.pos.x)*m.velocity.i + (pos.y - m.pos.y)*m.velocity.j > 0.85f*distance;
}

static float team_fit(const s_team_player &a, int role)
{
    switch (role) {
    case _dir_return: case _dir_defuse: case _dir_recover: return a.objective + 0.45f*a.bold;
    case _dir_intercept: case _dir_screen: return a.bold + 0.35f*a.team;
    case _dir_help: case _dir_support: return a.team + 0.35f*a.objective;
    case _dir_search: return a.objective + 0.45f*a.flank + 0.35f*a.team;
    case _dir_cutoff: case _dir_flank: return a.flank + 0.25f*a.bold;
    case _dir_cover: case _dir_anchor: return a.patient + 0.65f*a.range;
    default: return 0.55f*a.bold;
    }
}

// Hill scorers, territory responders, ball hunters and VIP escorts use
// the same marginal test. People already doing the job consume a place.
// The subject (e.g. the VIP) cannot count as their own escort.
static int team_area_needed(int engine, bool contested, float reports, int strength)
{
    int seats = 1;
    if (engine == _team_hill && (contested || reports > 0.8f || strength >= 7)) ++seats;
    if (engine == _team_territory || engine == _team_hunter) {
        if (strength >= 4 || reports > 0.9f) ++seats;
        if (strength >= 6 && reports >= 1.8f) ++seats;
    }
    if (engine == _team_protect && (strength >= 5 || reports > 1.25f)) ++seats;
    if (engine == _team_hill && strength >= 6 && contested && reports > 1.6f) ++seats;
    return seats;
}

static bool team_take_seat(int self, int seats, int exclude, const s_director_view &v,
    const s_team_player *players, const bool *inside, const float *arrival, bool *covered = nullptr)
{
    if (covered) *covered = false;
    auto cost = [&](int p) {
        const auto &m = v.allies[p];
        const auto &a = players[p];
        float score = arrival[p] + (1.0f-a.fitness)*20.0f - a.objective*11.0f - a.team*4.0f;
        if (m.delayed) score += 30.0f;
        if (a.recovering && !inside[p]) score += 45.0f;
        if (inside[p]) score -= 300.0f;
        return score;
    };
    if (self == exclude || !v.allies[self].live || players[self].reserved) return false;
    const float mine = cost(self);
    int present = 0;
    const int needed = seats;
    for (int i = 0; i < 16; ++i) {
        const auto &m = v.allies[i];
        if (i == self || i == exclude || !m.live) continue;
        if (inside[i]) ++present;
        if (!m.bot || players[i].reserved) {
            if (inside[i]) --seats;
        } else {
            const float other = cost(i);
            if (other < mine || (other == mine && i < self)) --seats;
        }
    }
    // A bidder may turn out to be needed at another point. Only let
    // actual occupants release the last backup from a capture.
    if (covered) *covered = seats <= 0 && present >= needed;
    return seats > 0;
}

// Give spare players different approaches. Use a side-local ordinal so
// alternating red/blue slots do not send a whole team to one wing.
static real_point3d team_sector(int self, const s_director_view &v,
    const real_point3d &centre, const real_point3d &front)
{
    int ordinal = 0;
    for (int i = 0; i < self; ++i)
        if (v.allies[i].live && v.allies[i].bot) ++ordinal;
    float lead = (ordinal & 2) ? -4.0f : 4.0f;
    float side = (ordinal & 1) ? -4.5f : 4.5f;
    if (ordinal & 4) { lead *= 0.25f; side *= 1.65f; }
    if (ordinal & 8) { lead *= 1.7f; side *= 1.25f; }
    return team_offset(centre,front,lead,side);
}

// Posts at different elevations can share the same XY. Reward actual
// coverage of the site and a free line of approach over an empty offset.
struct s_team_post_option {
    float error2, separation2, distance2, sight, heat, exposure, risk, vantage;
    bool lane_taken, held;
};

static float team_post_cost(int role, const s_team_post_option &a, const s_team_player &player)
{
    const bool guard = role == _dir_cover || role == _dir_anchor || role == _dir_cutoff || role == _dir_search;
    const bool wing = role == _dir_flank || role == _dir_advance;
    float score = a.error2;
    if (a.distance2 < 4.0f) score += 48.0f;
    if (a.separation2 < 6.25f) score += 6.0f*(6.25f-a.separation2);
    if (a.lane_taken) score += wing ? 15.0f : 10.0f;
    if (guard || role == _dir_support || role == _dir_help)
        score += 9.0f * (1.0f-a.sight);
    if (guard) {
        score -= clampf(a.vantage, 0.0f, 3.0f)*(1.0f + player.range*0.4f);
        score -= 0.9f*a.heat;
    }
    if (wing) score += (2.0f + player.flank)*a.heat + a.risk * 5.0f;
    score += clampf(1.0f-player.bold,0.2f,2.0f) * (a.exposure*3.0f + a.risk);
    if (a.held) score -= 3.0f;
    return score;
}

// A stand and a dated report are navigation goals. Neither is an observation
// of an opponent. Use the line between stands on arbitrary map orientations.
static float team_field_fraction(const real_point3d &p, const real_point3d &home,
    const real_point3d &goal)
{
    float x = goal.x-home.x, y = goal.y-home.y;
    float len2 = x*x+y*y;
    return len2 < 1.0f ? 0.0f : ((p.x-home.x)*x+(p.y-home.y)*y)/len2;
}

static void team_search_update(s_team_search &s, const s_team_plan &old,
    const s_team_frame &f, int runner)
{
    const bool loose = f.danger == _team_drop || f.danger == _team_deny;
    const bool previous = old.search.active && old.search.object == f.threat_object &&
        f.now >= old.search.started;
    // Preserve the clock across a dropped flag. Until the next pickup the
    // actual return/deny site is always more important than a prediction.
    if (loose && previous) { s = old.search; return; }
    if (!f.flag_route || (f.danger != _team_missing && f.danger != _team_runner) ||
        team_field_fraction(f.escape, f.home, f.escape) < 0.5f) return;
    if (previous && vec_dist_sq(old.search.goal, f.escape) < 4.0f) s = old.search;
    else {
        s.active = true;
        s.object = f.threat_object;
        s.goal = f.escape;
        s.started = s.progress = f.now;
        s.closest = 1e20f;
    }
    if (f.danger == _team_runner) {
        s.progress = f.now;
        s.arrived = 0;
        s.closest = 1e20f;
        return;
    }
    bool reached = false;
    for (int p = 0; p < 16; ++p) {
        const auto &m = f.view.allies[p];
        const auto &j = old.jobs[p];
        if (!m.live || !m.bot || m.riding || p == runner || m.unit != j.unit ||
            j.object != f.threat_object || j.order.role != _dir_search) continue;
        const float d = vec_dist(m.pos, s.goal);
        if (d + 1.0f < s.closest) { s.closest = d; s.progress = f.now; }
        if (vec_dist_sq(m.pos,j.order.target) <= 12.25f &&
            fabsf(m.pos.z-j.order.target.z) < 1.8f) reached = true;
    }
    if (!reached) s.arrived = 0;
    else if (!s.arrived) s.arrived = f.now;
    // Clear a checked sector, or break a failed approach. Changing the
    // auction winner alone cannot keep a failed search alive indefinitely.
    if ((s.arrived && f.now-s.arrived >= 90) || f.now-s.progress >= 240) {
        ++s.rotations;
        s.sector = s.rotations % 4;
        s.progress = f.now;
        s.closest = 1e20f;
        s.arrived = 0;
    }
}

static real_point3d team_search_point(const s_team_frame &f, const s_team_search &s,
    bool partner)
{
    // Approach the stand first, then clear opposite wings and the way out.
    // Keep the scale proportional on compact layouts.
    const float scale = clampf(vec_dist(f.home, s.goal)*0.04f, 0.25f, 1.0f);
    const float lead[] = {1.0f, 2.0f, 3.5f, 7.0f};
    const float wing[] = {0.0f, 7.0f, -7.0f, 2.5f};
    float side = wing[s.sector], depth = lead[s.sector];
    if (partner) {
        side = side > 0.0f ? -4.8f : 4.8f;
        depth = 4.0f;
    }
    // A recent call on this half of the search is worth checking. Keep the
    // other player heading for the scoring stand when that call goes stale.
    if (partner && f.last_call && team_field_fraction(f.site, f.home, s.goal) > 0.52f &&
        vec_dist_sq(f.site,s.goal) > 36.0f) return f.site;
    return team_offset(s.goal, f.home, depth*scale, side*scale);
}

// Look for a teammate already pressing the far side without a second gun.
// Anticipate a return attempt even before an exchange of fire is reported.
// The team's own carrier must never count as the forward scout.
static int team_isolated_push(const s_team_frame &f, const s_team_search &s, const s_team_plan &old, int runner)
{
    int winner = -1;
    float best = 0.0f;
    for (int p = 0; p < 16; ++p) {
        const auto &m = f.view.allies[p];
        if (p == runner || !m.live || m.riding || m.delayed ||
            (m.bot && !f.player[p].reserved && !f.player[p].fighting)) continue;
        const float depth = team_field_fraction(m.pos, f.home, s.goal);
        if (depth < 0.55f) continue;
        float danger = director_risk(f.view,m.pos,f.now);
        float allies = team_strength(f.view,f.player,m.pos,p);
        // Arrival of our own reinforcement is success. Don't recall it for
        // eliminating the very numerical deficit that brought it here.
        for (int q = 0; q < 16; ++q) {
            const auto &old_help = old.jobs[q];
            const auto &helper = f.view.allies[q];
            if (old_help.order.role == _dir_search && old_help.subject == p &&
                helper.live && helper.unit == old_help.unit && old_help.object == f.threat_object)
                allies -= team_presence(helper.pos,m.pos)*f.player[q].fitness;
        }
        if (allies < 0.0f) allies = 0.0f;
        if (allies >= 0.7f && allies+0.4f >= danger) continue;
        const float gain = clampf(depth,0.55f,1.0f) + 0.35f*danger - 0.4f*allies +
            (f.player[p].fighting ? 0.5f : 0.0f);
        if (gain > best) { best = gain; winner = p; }
    }
    return winner;
}

// Travel returns estimated ticks by the available route. A bounded auction for
// each distinct job lets both a human action and a bot's earlier job remove
// demand before the next bot bids. Ties are stable in roster order.
template<class Travel>
static void team_assign(s_team_plan &plan, const s_team_frame &f, Travel travel)
{
    const auto &v = f.view;
    const long now = f.now;
    s_team_plan next = {};
    next.active = true;
    next.phase = f.danger;
    next.deadline = f.remaining;
    next.work = f.work;
    const int runner = f.delivery ? f.item.carrier : -1;
    const bool carrying = runner >= 0;
    team_search_update(next.search, plan, f, runner);
    const bool pickup = f.delivery && !carrying && !f.planted;
    // Retain the formation during a short flag throw. Only the real holder
    // can get a carry job. A changed life or a distant drop ends this window.
    const int prior = plan.last_runner - 1;
    const bool pass = pickup && prior >= 0 && plan.runner_item == f.item.object &&
        now >= plan.held_at && now - plan.held_at <= 36 && v.allies[prior].live &&
        !v.allies[prior].riding && v.allies[prior].unit == plan.runner_unit &&
        vec_dist_sq(v.allies[prior].pos, f.item.pos) < 25.0f;
    if (carrying || pass) {
        next.last_runner = carrying ? runner + 1 : plan.last_runner;
        next.runner_unit = carrying ? v.allies[runner].unit : plan.runner_unit;
        next.runner_item = f.item.object;
        next.held_at = carrying ? now : plan.held_at;
    }
    const bool handling = f.danger == _team_drop || f.danger == _team_armed;
    const bool pressured = f.danger != _team_quiet;
    const bool chase = f.danger == _team_runner;
    const bool deadline = f.remaining >= 0 && f.remaining <= f.work + 120;
    const bool late = f.time_left >= 0 && f.time_left < 900;
    const bool defend_lead = f.leading && late;
    bool free[16] = {};
    int left = 0, human_cover = 0, close_mates = 0, regrab = -1;
    bool occupied = false, pickup_covered = false, nearby = false;
    float claim_distance = 1e30f;
    int claimant = -1;
    for (int p = 0; p < 16; ++p) {
        const auto &m = v.allies[p];
        const auto &a = f.player[p];
        if (!m.live) continue;
        if (now < plan.relief[p].until && plan.relief[p].unit == m.unit)
            next.relief[p] = plan.relief[p];
        if (!m.bot) ++next.humans;
        if (p == runner) {
            if (handling && a.at_site) occupied = true;
            next.jobs[p].order = {_dir_carry, 0, f.item.goal};
            next.jobs[p].unit = m.unit;
            next.jobs[p].object = f.item.object;
            next.jobs[p].subject = p;
            next.jobs[p].since = team_same(plan.jobs[p], _dir_carry, 0, p, f.item.object, m.unit) ?
                plan.jobs[p].since : now;
            continue;
        }
        if (m.bot && !m.riding && !a.reserved) {
            free[p] = true;
            ++left;
            if (pickup) {
                float d = vec_dist_sq(m.pos, f.item.pos);
                if (d < 25.0f) nearby = true;
                if (a.regrab && d < 100.0f) regrab = p;
            }
        } else if (!m.riding) {
            if (handling && a.at_site) occupied = true;
            const float speed2 = m.velocity.i*m.velocity.i + m.velocity.j*m.velocity.j;
            if (f.base && team_presence(m.pos, f.home) > 0.75f && (speed2 < 1.0f || a.fighting ||
                team_approaching(m, f.home, vec_dist(m.pos, f.home)))) ++human_cover;
            if (carrying && vec_dist_sq(m.pos, f.item.pos) < 25.0f && fabsf(m.pos.z-f.item.pos.z) < 1.8f &&
                a.fitness > 0.5f && !a.fighting && !a.at_site) ++close_mates;
            if (pickup) {
                float distance = vec_dist(m.pos, f.item.pos);
                if (distance < claim_distance && team_approaching(m, f.item.pos, distance)) {
                    claim_distance = distance;
                    claimant = p;
                }
            }
        }
    }
    if (claimant >= 0) {
        // A human passing through the pickup may be ignoring it. Honour an
        // approach briefly, then send a collector if the item is still loose.
        next.claimant_unit = v.allies[claimant].unit;
        next.claim_object = f.item.object;
        next.claim_since = plan.claimant_unit == next.claimant_unit && plan.claim_object == next.claim_object
            && plan.active ? plan.claim_since : now;
        pickup_covered = now - next.claim_since < 75;
    }
    if (pass && free[prior] && !pickup_covered) regrab = prior;
    next.covered = occupied;
    next.collecting = pickup_covered;
    next.available = left;

    auto assign = [&](int role, int slot, const real_point3d &pos, int subject, long object,
                      int only = -1, float max_ticks = 1e25f) -> int {
        if (!left) return -1;
        float danger = director_risk(v, pos, now);
        float friendly = team_strength(v, f.player, pos, -1);
        float best = 1e30f, eta = 0.0f, chance = 0.0f;
        int best_p = -1;
        for (int p = 0; p < 16; ++p) {
            if (!free[p] || (only >= 0 && p != only) || ((role == _dir_help || role == _dir_search) && p == subject)) continue;
            const auto &m = v.allies[p];
            const auto &a = f.player[p];
            const auto &old = plan.jobs[p];
            if (role == _dir_help && (a.fighting || a.recovering || a.fitness < 0.45f)) continue;
            const bool here = (role == _dir_return || role == _dir_defuse) && a.at_site;
            const float ticks = here ? 0.0f : travel(p, pos);
            if (!(ticks >= 0.0f && ticks <= max_ticks && ticks < 1e6f)) continue;
            if ((role == _dir_defuse || role == _dir_return) && !here && f.remaining >= 0 &&
                team_finish(f,ticks) > f.remaining + (role == _dir_defuse ? 8 : 12)) continue;
            const bool same = team_same(old, role, slot, subject, object, m.unit);
            const bool in_place = team_in_position(role, a, vec_dist_sq(pos, m.pos));
            const bool unavailable = !in_place && a.recovering &&
                (team_primary(role) || role == _dir_screen || role == _dir_support || role == _dir_search);
            const bool stuck = same && !in_place && now - old.progress > (m.delayed ? 75 : 135);
            float odds = team_odds(friendly + (1.0f - team_presence(m.pos, pos))*a.fitness, danger);
            float cost = ticks - team_fit(a, role)*14.0f - odds*35.0f +
                (1.0f - a.fitness)*(team_primary(role) ? 32.0f : 19.0f);
            if (here) cost -= 480.0f;
            // Crossing a room boundary can change a travel estimate by
            // several seconds. Keep a moving pair together through that
            // noise. A time-critical save or a nearby replacement still wins.
            const bool urgent = role == _dir_defuse || role == _dir_return || role == _dir_intercept;
            if (unavailable) {
                // Price the lost travel time without forcing someone out of
                // cover. A teammate already at a touch or disarm keeps it.
                cost += 65.0f;
            } else if (same && !stuck) {
                if (urgent) cost -= now - old.since < 84 ? 62.0f : 26.0f;
                else cost -= now - old.since < 150 ? 115.0f : 70.0f;
            } else if (!same && old.unit == m.unit && old.order.role) {
                if (role == _dir_support && old.order.role == _dir_screen && old.subject == subject &&
                    old.object == object && !m.delayed) cost -= 45.0f;
                else if (!urgent && now - old.since < 90) cost += 24.0f;
            }
            if (!here && (stuck || m.delayed)) cost += stuck ? 230.0f : 52.0f;
            // Keep a mobile reserve for the recovery party. A bot repeatedly
            // stuck on a different job cannot rescue a distant teammate.
            if (!here && m.delayed && ticks > 45.0f &&
                (role == _dir_search || role == _dir_intercept || role == _dir_cover))
                cost += 180.0f;
            if (!here && next.relief[p].role == role && next.relief[p].object == object) cost += 95.0f;
            if (a.fighting && !here && ticks > 40.0f) cost += 28.0f;
            if (role == _dir_defuse || role == _dir_return) {
                if (f.remaining >= 0 && team_finish(f,ticks) > f.remaining) cost += 420.0f;
                if (deadline && !here) cost += 1.6f*ticks;
            }
            if (cost < best) { best = cost; best_p = p; eta = ticks; chance = odds; }
        }
        if (best_p < 0) return -1;
        const int p = best_p;
        const auto &old = plan.jobs[p];
        const auto &m = v.allies[p];
        const bool same = team_same(old, role, slot, subject, object, m.unit);
        auto &j = next.jobs[p];
        j.order = {role, slot, pos};
        j.object = object;
        j.subject = subject;
        j.unit = m.unit;
        j.eta = eta;
        j.odds = chance;
        j.since = same ? old.since : now;
        bool progress = !same || eta + 10.0f < old.best ||
            team_in_position(role, f.player[p], vec_dist_sq(pos,m.pos)) ||
            vec_dist_sq(pos, old.requested) > 25.0f ||
            vec_dist(pos, m.pos) + 1.0f < vec_dist(pos, old.origin);
        j.requested = progress ? pos : old.requested;
        j.origin = progress ? m.pos : old.origin;
        j.progress = progress ? now : old.progress;
        j.best = progress ? eta : old.best;
        if (team_primary(role) || role == _dir_search) {
            for (int q = 0; q < 16; ++q) {
                const auto &prior = plan.jobs[q];
                if (q != p && team_same(prior, role, slot, subject, object, v.allies[q].unit) &&
                    now - prior.progress > 75 && prior.eta > 36.0f) {
                    next.relief[q] = {role, prior.unit, object, now + 120};
                }
            }
        }
        free[p] = false;
        --left;
        return p;
    };

    const float site_risk = director_risk(v, f.site, now);
    const float danger = f.delivery ? director_risk(v, f.item.pos, now) : 0.0f;
    const bool red = f.danger == _team_armed;
    const bool must_save = red || (f.danger == _team_drop && f.need_home && carrying) ||
        (chase && vec_dist_sq(f.site, f.escape) < 225.0f);
    // If touch return is off, covering the drop is useful but standing on
    // it does nothing. Never abandon a live attack to race a faster reset.
    const bool can_finish = f.remaining < 0 || f.remaining >= f.work;
    const bool save_first = must_save || !f.delivery || left > 1 || defend_lead ||
        (pressured && !carrying && !(late && f.trailing));
    // Preserve the short handoff window unless it costs the only possible save.
    bool regrabbing = !pickup_covered && regrab >= 0 && (left > 1 || !must_save || occupied || !can_finish) &&
        assign(_dir_recover, 0, f.item.pos, -1, f.item.object, regrab) >= 0;
    const bool search = next.search.active && f.danger == _team_missing;
    const bool duel = next.search.active && (carrying || pass);
    const bool rescue = duel && f.need_home;
    const bool lone_guard = carrying && !close_mates && left == 1 &&
        (danger > 1.2f || (!f.need_home && danger > 0.3f));
    int lead_search = -1;
    if (search && !lone_guard && (save_first || rescue || !f.delivery || left > 1)) {
        lead_search = assign(_dir_search, 0, team_search_point(f,next.search,false), -1, f.threat_object);
        if (lead_search >= 0) ++next.defenders;
    } else if (save_first && handling && !occupied && can_finish) {
        int role = red ? _dir_defuse : _dir_return;
        if (assign(role, 0, f.site, -1, f.threat_object) >= 0) ++next.defenders;
    } else if ((save_first || rescue) && chase && !(duel && lone_guard)) {
        if (assign(_dir_intercept, 0, f.site, f.enemy, f.threat_object) >= 0) ++next.defenders;
    }

    // An observed kill opens a brief window. Conversely, a lone attacker
    // can wait up to three seconds for a second gun after a team wipe.
    const float force = f.delivery ? team_strength(v, f.player, f.item.pos, -1) : 0.0f;
    next.push = pickup && !red && !defend_lead && ((late && f.trailing) ||
        (f.won > f.lost && danger < 1.25f) || (force >= 1.5f && team_odds(force, danger) > 0.62f));
    next.group_retry = plan.group_retry;
    const bool wait = pickup && !pickup_covered && !regrabbing && !nearby && !late &&
        !pressured && !next.push && f.lost >= 2 && (f.returning > 0 || left > 1) &&
        danger > 0.8f && team_odds(force, danger) < 0.45f;
    if (wait && plan.group_object == f.item.object && now < plan.group_until) {
        next.group_until = plan.group_until;
        next.group_object = plan.group_object;
    } else if (wait && now >= plan.group_retry) {
        next.group_object = f.item.object;
        next.group_until = now + 90;
        next.group_retry = now + 360;
    }
    const bool regroup = now < next.group_until;
    bool change_lane = false;
    // The pickup can stay in exactly the same place while a succession
    // of attackers die on the way in. Measure the team's closest approach,
    // so a handoff or a new estimated travel time cannot reset the clock.
    if (pickup && !pressured && f.base && !pass && vec_dist_sq(f.home,f.item.pos) > 144.0f) {
        auto &attack = next.attack;
        if (plan.attack.active && plan.attack.object == f.item.object &&
            vec_dist_sq(plan.attack.goal,f.item.pos) <= 9.0f) attack = plan.attack;
        else {
            attack.active = true;
            attack.object = f.item.object;
            attack.goal = f.item.pos;
            attack.progress = now;
            attack.best = 1e30f;
        }
        float distance = 1e30f;
        for (int p = 0; p < 16; ++p) {
            const auto &m = v.allies[p];
            if (!m.live || m.riding || f.player[p].reserved) continue;
            float d = vec_dist(m.pos,attack.goal);
            if (d < distance) distance = d;
        }
        if (distance+1.25f < attack.best || distance < 2.0f) {
            attack.progress = now;
            attack.best = distance;
        }
        if (!regroup && !nearby && !defend_lead && !pickup_covered && !regrabbing &&
            left >= 2 && now-attack.progress >= (f.lost >= 2 ? 180 : 300)) {
            attack.progress = now;
            attack.best = distance;
            change_lane = true;
            attack.change_until = now+150;
            for (int p = 0; p < 16; ++p) {
                const auto &j = plan.jobs[p];
                if (free[p] && j.order.role == _dir_recover && j.unit == v.allies[p].unit &&
                    now-j.progress > 75) next.relief[p] = {_dir_recover,j.unit,j.object,now+120};
            }
        }
    }
    int collector = regrabbing ? regrab : pickup_covered ? claimant : -1;
    if (pickup && collector < 0 && !regroup)
        collector = assign(_dir_recover, 0, f.item.pos, -1, f.item.object);
    const bool relay = pass && collector == prior;
    const int focus = relay ? prior : runner;
    // A slow teammate near home may still protect the carrier. Let the
    // mobile pair bid first when a defender can be kept in reserve.
    const bool escort = (carrying || relay) && (close_mates == 0 || danger > 0.65f);
    const bool defer = escort && duel && (chase || search) && left >= 2 && danger < 0.65f;
    auto send_escort = [&]() {
        const real_point3d near = team_offset(f.item.pos, f.item.goal, 1.7f, -1.9f);
        assign(_dir_support, 0, near, focus, f.item.object);
    };
    if (escort && !defer) send_escort();

    // Cover the likeliest entrance next to the interaction, not the interaction
    // itself. Only one player advances a return or defuse timer per tick.
    real_point3d front = f.delivery ? f.item.pos : f.home;
    float strongest = 0.0f;
    for (const auto &r : v.reports) {
        if (!director_fresh(now, r.tick, 90)) continue;
        const float risk = team_presence(r.pos, f.site) * (1.0f - (now-r.tick)/90.0f);
        if (risk > strongest) { strongest = risk; front = r.pos; }
    }
    if (strongest < 0.2f && f.confidence > 0.15f) front = f.approach;
    // The second gun meets an isolated forward teammate before the return
    // timer starts. Otherwise split the last call and the scoring stand.
    const bool deep = next.search.active && (chase || search);
    const int scout = left && deep ? team_isolated_push(f,next.search,plan,runner) : -1;
    const bool reinforce = duel && (f.now-next.search.started >= 360 ||
        scout >= 0 || f.trailing || site_risk > 1.0f);
    if (left && deep && (duel || scout >= 0) && (chase || lead_search >= 0)) {
        real_point3d watch = team_search_point(f,next.search,true);
        if (chase) {
            const float run = clampf(vec_dist(f.site,f.escape)*0.40f,0.0f,7.0f);
            watch = team_offset(f.site,f.escape,run,3.0f);
        }
        if (scout >= 0) {
            const auto &mate = v.allies[scout].pos;
            const auto &toward = f.player[scout].fighting ? f.player[scout].contact :
                chase ? f.site : next.search.goal;
            watch = team_offset(mate,toward,1.2f,next.search.sector == 1 ? -3.0f : 3.0f);
        }
        if (assign(_dir_search,1,watch,scout,f.threat_object) >= 0) ++next.defenders;
        else if (scout >= 0 && assign(_dir_search,1,team_search_point(f,next.search,true),
                                         -1,f.threat_object) >= 0) ++next.defenders;
        if (defer) send_escort();
        // Commit another angle if the first approach failed or an ally is
        // in trouble, unless the defence needs that player more urgently.
        if (left && reinforce && danger < 1.25f && (scout >= 0 || site_risk > 0.85f ||
            next.search.rotations > 0 || f.lost >= 2)) {
            const float wing = next.search.sector & 1 ? 1.0f : -1.0f;
            auto cross = team_offset(chase ? f.site : next.search.goal, f.home, 5.0f, wing*6.0f);
            if (vec_dist_sq(cross,watch) < 12.25f)
                cross = team_offset(next.search.goal, f.home, 2.0f,-wing*6.0f);
            if (assign(_dir_search,2,cross,-1,f.threat_object) >= 0) ++next.defenders;
        }
    } else if (defer) send_escort();
    const bool exit_lane = (chase || f.danger == _team_missing) &&
        !(deep && (duel || search || scout >= 0));
    const bool need_cover = red || exit_lane || f.danger == _team_deny ||
        (handling && (site_risk > 0.25f || occupied || next.available >= 4 || !f.delivery));
    if (left && need_cover) {
        if (exit_lane) {
            float lead = clampf(vec_dist(f.site, f.escape)*0.46f, 0.0f, 13.0f);
            real_point3d point = team_offset(f.site, f.escape, lead, 2.2f);
            if (assign(_dir_cutoff, 0, point, f.enemy, f.threat_object) >= 0) ++next.defenders;
        } else {
            real_point3d point = team_offset(f.site, front, red && !can_finish ? 10.0f : 2.8f,
                                             (red && deadline) ? 1.8f : 3.4f);
            if (assign(_dir_cover, 0, point, -1, f.threat_object) >= 0) ++next.defenders;
        }
    }
    const float home_risk = f.base ? director_risk(v, f.home, now) : 0.0f;
    const bool defend = f.base && (!f.delivery || home_risk > 0.40f || defend_lead ||
        (next.available >= (next.push ? 5 : 3) && !(late && f.trailing)));
    if (left && !pressured && defend && (!human_cover || home_risk > 1.1f) && (!regroup || left > 1)) {
        const real_point3d post = team_offset(f.home, front, 3.0f, 2.5f);
        if (assign(_dir_anchor, 0, post, -1, 0) >= 0) ++next.defenders;
    }
    // Shift the balance when several opponents are pushing the base.
    // Keep an outlet for an attack even when defending a narrow lead.
    if (!pressured && f.base && f.delivery && left >= 2 && !regroup &&
        (home_risk > 1.45f + human_cover || (defend_lead && !human_cover))) {
        const auto flank = team_offset(f.home, front, 7.0f, -5.0f);
        if (assign(_dir_cover, 0, flank, -1, 0) >= 0) ++next.defenders;
    }

    // A fresh call from an isolated ally can draw a single flex player.
    // Existing local strength reduces the value of sending one more.
    int caller = -1;
    float benefit = 0.07f;
    real_point3d crossfire = {};
    for (int p = 0; left && !(red && deadline) && !regroup && p < 16; ++p) {
        const float gain = team_help_value(v, f.player, p, now, p == runner);
        if (gain < benefit) continue;
        const auto &mate = f.player[p];
        const auto &at = v.allies[p].pos;
        const float window = team_help_window(mate);
        for (int wing = -1; wing <= 1; wing += 2) {
            // Balance exposure and separation against arriving in time.
            const auto point = team_offset(at, mate.contact, 1.0f, wing*3.4f);
            const float crowd = team_strength(v, f.player, point, p) + director_risk(v, point, now);
            for (int q = 0; q < 16; ++q) {
                if (!free[q] || p == q || f.player[q].fighting || f.player[q].recovering ||
                    f.player[q].fitness < 0.45f) continue;
                const float ticks = travel(q, point);
                if (ticks < 0.0f || ticks > window) continue;
                const float value = gain * (1.0f - 0.55f*ticks/window) / (1.0f + 0.035f*crowd);
                if (value > benefit) { benefit = value; caller = p; crossfire = point; }
            }
        }
    }
    if (caller >= 0)
        assign(_dir_help, 0, crossfire, caller, v.allies[caller].unit, -1, team_help_window(f.player[caller]));
    else if (left >= 2 && next.attack.active && !regroup && !defend_lead && !pickup_covered) {
        // A human or explicitly ordered teammate is already making the
        // approach. Offer cover before waiting for them to take damage.
        int push = -1;
        float nearest = 12.0f;
        for (int p = 0; p < 16; ++p) {
            const auto &m = v.allies[p];
            if (!m.live || m.riding || (m.bot && !f.player[p].reserved) || p == collector ||
                team_field_fraction(m.pos,f.home,f.item.pos) < 0.55f) continue;
            float d = vec_dist(m.pos,f.item.pos);
            if (d >= nearest) continue;
            float extras = team_strength(v,f.player,m.pos,p);
            for (int q = 0; q < 16; ++q) {
                const auto &j = plan.jobs[q];
                if (j.order.role == _dir_help && j.subject == p && j.object == m.unit &&
                    free[q] && j.unit == v.allies[q].unit)
                    extras -= team_presence(v.allies[q].pos,m.pos)*f.player[q].fitness;
            }
            if (extras >= 0.9f+director_risk(v,m.pos,now)) continue;
            nearest = d;
            push = p;
        }
        if (push >= 0) {
            const auto &at = v.allies[push].pos;
            auto post = team_offset(at,f.item.pos,1.5f,plan.wing > 0.0f ? -3.0f : 3.0f);
            assign(_dir_help,0,post,push,v.allies[push].unit);
        }
    }

    // Allocate excess strength to approach lanes. Split simultaneous
    // plants between the disarm and protecting our own countdown.
    const bool hold_site = !f.delivery || (red && !f.planted && !carrying);
    const real_point3d anchor = hold_site ? (pressured ? f.site : f.home) : f.item.pos;
    real_point3d aim = hold_site ? front : f.item.goal;
    if (!hold_site && pickup && !relay && f.base) aim = f.home;
    const float bias = director_risk(v, team_offset(anchor, aim, 4.0f, 4.0f), now) -
        director_risk(v, team_offset(anchor, aim, 4.0f, -4.0f), now);
    // Keep a formation through small differences in fading reports. The
    // screen faces the threat, the next runner takes the less exposed wing.
    const bool hold_wing = plan.wing && (fabsf(bias) < 0.25f || now - plan.wing_since < 75 ||
        now < next.attack.change_until);
    next.wing = hold_wing ? plan.wing : (bias > 0.0f ? 1.0f : -1.0f);
    if (change_lane && plan.wing)
        next.wing = fabsf(bias) > 0.4f ? (bias > 0.0f ? -1.0f : 1.0f) : -plan.wing;
    next.wing_since = next.wing == plan.wing ? plan.wing_since : now;
    const float side = next.wing;
    const int count = left;
    for (int i = 0; i < count && left; ++i) {
        const float sign = (i & 1) ? -side : side;
        if (hold_site || f.planted) {
            const float lead = hold_site && red && !can_finish ? 11.0f : (i % 3 == 0 ? 4.0f : i % 3 == 1 ? -4.0f : 8.0f);
            real_point3d point = team_offset(anchor, aim, lead, sign*(5.0f + (i/3)*2.5f));
            const int role = hold_site && i >= 2 && (i % 3) != 1 ? _dir_cutoff : _dir_cover;
            if (assign(role, i+1, point, -1, hold_site ? f.threat_object : f.item.object) >= 0)
                ++next.defenders;
        } else if (regroup) {
            const float lead = clampf(vec_dist(anchor, aim)*0.5f, 7.0f, 14.0f);
            real_point3d point = team_offset(anchor, aim, lead, sign*(2.0f + (i/2)*2.5f));
            assign(_dir_regroup, i, point, -1, f.item.object);
        } else if (i == 0 && pickup && !relay && collector >= 0) {
            // Pair up before the grab. A fixed post at the far stand can
            // send the runner and their eventual escort down separate routes.
            const auto &at = v.allies[collector].pos;
            float lead = clampf(vec_dist(at, anchor)*0.55f, 0.0f, 4.0f);
            auto point = team_offset(at, anchor, lead, side*2.6f);
            assign(_dir_screen, 1, point, collector, f.item.object);
        } else if (i == 1 && now < next.attack.change_until && collector >= 0) {
            // Cut across the stalled approach instead of adding another
            // follower to the pickup. Keep the outlet on a different lane.
            auto post = team_offset(anchor,aim,6.0f,side*7.0f);
            assign(_dir_advance,i,post,collector,f.item.object);
        } else if (i == 1 && f.base && !next.defenders && !human_cover && !next.push && !(late && f.trailing)) {
            if (assign(_dir_anchor, 0, team_offset(f.home, anchor, 4.0f, -3.0f), -1, 0) >= 0)
                ++next.defenders;
        } else {
            int role = i == 0 ? _dir_screen : i < 3 ? _dir_flank : _dir_advance;
            float lead = i == 0 ? 6.0f : 8.0f + 2.25f*i;
            if (next.push) lead *= 0.60f;
            if (carrying || relay) lead = clampf(lead, 0.0f, vec_dist(anchor, aim)*0.8f);
            real_point3d point = team_offset(anchor, aim, lead, sign*(i == 0 ? 2.7f : 5.0f + i*0.55f));
            assign(role, i+1, point, focus, f.item.object);
        }
    }
    // A mounted ally can support a foot team from a lane, without stealing
    // a pickup or disarm. A fully mounted team retains its dismount logic.
    if (next.available) for (int p = 0; p < 16; ++p) {
        const auto &m = v.allies[p];
        if (!m.live || !m.bot || !m.riding || f.player[p].reserved || p == runner) continue;
        auto &j = next.jobs[p];
        const float offset = p & 1 ? 5.0f : -5.0f;
        const int role = hold_site || f.planted ? _dir_cover : _dir_advance;
        j.order = {role, p, team_offset(anchor, aim, 8.0f, offset)};
        j.unit = m.unit;
        j.subject = runner;
        j.object = hold_site ? f.threat_object : f.item.object;
        j.since = team_same(plan.jobs[p], role, p, runner, j.object, m.unit) ? plan.jobs[p].since : now;
        j.eta = travel(p, j.order.target);
    }
    // Include human and bot carriers. The exact interaction and the
    // human covering it are deliberately accounted for separately.
    next.runners = next.defenders = 0;
    for (const auto &j : next.jobs) {
        const int r = j.order.role;
        if (r == _dir_help) ++next.helpers;
        else if (r == _dir_return || r == _dir_defuse || r == _dir_intercept ||
                 r == _dir_search || r == _dir_cutoff || r == _dir_anchor ||
                 (r == _dir_cover && !(f.planted && j.object == f.item.object))) ++next.defenders;
        else if (r) ++next.runners;
    }
    plan = next;
}
