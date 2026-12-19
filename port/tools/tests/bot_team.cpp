// Standalone test of the same allocator and task binding used by mp_bots.cpp.
// No collision, combat or movement model is inferred from a role assignment.
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
struct real_point3d { float x, y, z; };
struct real_vector3d { float i, j, k; };
struct c_area {};
static constexpr long NONE = -1;
static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static float vec_dist_sq(real_point3d a, real_point3d b) {
    return (a.x-b.x)*(a.x-b.x)+(a.y-b.y)*(a.y-b.y)+(a.z-b.z)*(a.z-b.z);
}
static float vec_dist(real_point3d a, real_point3d b) { return std::sqrt(vec_dist_sq(a,b)); }
#include "../../sdk/online/mp_bots_task.inl"
#include "../../sdk/online/mp_bots_director_policy.inl"
#include "../../sdk/online/mp_bots_team_policy.inl"
#include "../../sdk/online/mp_bots_team_task.inl"

static s_team_frame make_frame(int n) {
    s_team_frame f = {};
    f.now = 300;
    f.base = f.delivery = f.need_home = true;
    f.enemy = -1;
    f.time_left = f.remaining = -1;
    f.threat_object = 900;
    f.home = {-30, 0, 0};
    f.escape = {30, 0, 0};
    f.item = {1, -1, 901, {30,0,0}, f.home};
    for (int p = 0; p < n; ++p) {
        auto &m = f.view.allies[p];
        m.live = m.bot = true;
        m.pos.x = static_cast<float>(p * 2 - 9);
        m.unit = 100 + p;
        f.player[p].fitness = 1.0f;
        f.player[p].opponent = -1;
    }
    return f;
}

static void decide(s_team_plan &s, const s_team_frame &f) {
    team_assign(s, f, [&](int p, real_point3d target) {
        return 10.0f * vec_dist(f.view.allies[p].pos, target);
    });
}

static int count(const s_team_plan &s, int role) {
    int n = 0;
    for (const auto &j : s.jobs) n += j.order.role == role;
    return n;
}

static int who(const s_team_plan &s, int role) {
    for (int i = 0; i < 16; ++i) if (s.jobs[i].order.role == role) return i;
    return -1;
}

static const c_area goal = {};
static int task_for(const s_team_job &j) {
    s_bot_task t;
    if (!team_bind(j, &goal, {30,0,0}, 700, t)) {
        assert(j.order.role == _dir_carry || j.order.role == _dir_free);
        return j.order.role == _dir_carry ? _bot_task_carry : _bot_task_none;
    }
    assert(t.directed && t.key >= 300 && t.weight >= 1);
    if (t.kind == _bot_task_stand) {
        assert((j.order.role == _dir_defuse) == (t.area == &goal));
        assert(t.object_index == j.object && t.radius > 0.0f);
    }
    if (t.kind == _bot_task_hunt) assert(t.has_dest && t.player_abs == j.subject && t.object_index == 700);
    if (t.kind == _bot_task_escort) assert(t.has_dest && t.radius >= 3.0f);
    return t.kind;
}

static int tasks(const s_team_plan &s, int kind) {
    int total = 0;
    for (const auto &j : s.jobs) total += task_for(j) == kind;
    return total;
}

static void flags_and_handoffs() {
    // Both sides at Rat's Nest. Neither team may lose every runner to a drop.
    for (int n : {3, 7, 8}) {
        auto f = make_frame(n);
        f.danger = _team_drop;
        s_team_plan s = {};
        decide(s, f);
        assert(count(s, _dir_return) == 1 && tasks(s, _bot_task_stand) == 1);
        assert(count(s, _dir_recover) == 1 && tasks(s, _bot_task_take) == 1);
        assert(s.runners && s.defenders && s.runners+s.defenders == n);
        int first = who(s, _dir_return);
        f.now += 6;
        f.view.allies[first].live = false;
        decide(s, f);
        assert(who(s, _dir_return) >= 0 && who(s, _dir_return) != first);
        assert(!s.jobs[first].order.role && count(s, _dir_recover) == 1);
    }

    auto f = make_frame(4);
    f.danger = _team_drop;
    f.item.carrier = 3;
    f.item.pos = f.view.allies[3].pos = {15,0,0};
    s_team_plan s = {};
    decide(s, f);
    assert(count(s, _dir_carry) == 1 && count(s, _dir_return) == 1);
    assert(count(s, _dir_support) == 1 && tasks(s, _bot_task_escort) >= 1);
    assert(s.jobs[3].order.role == _dir_carry);
    // Actual walking time, not raw distance, must win the return.
    const int primary = who(s, _dir_return);
    f.now += 6;
    team_assign(s, f, [=](int p, real_point3d) { return p == primary ? 500.f : 30.f; });
    assert(who(s, _dir_return) != primary && count(s, _dir_support) == 1);
    // The teammate inside the actual interaction takes over instantly.
    f.now += 6;
    f.player[primary].at_site = true;
    decide(s, f);
    assert(who(s, _dir_return) == primary);
    f.view.allies[primary].bot = false;
    f.now += 6;
    decide(s, f);
    assert(s.covered && s.humans == 1 && !count(s, _dir_return));
    assert(count(s, _dir_support) == 1 && count(s, _dir_cover) == 1);
    f.player[primary].at_site = false;
    f.now += 6;
    decide(s, f);
    assert(count(s, _dir_return) == 1 && who(s, _dir_return) != primary);
    f.danger = _team_deny;
    f.now += 6;
    decide(s, f);
    assert(!tasks(s, _bot_task_stand) && count(s, _dir_cover));
    // Ground reset beats the touch timer. Keep up the attack.
    f.danger = _team_drop;
    f.remaining = 18;
    f.work = 25;
    f.now += 6;
    decide(s, f);
    assert(!tasks(s, _bot_task_stand) && count(s, _dir_support) == 1);
}

static void clocks() {
    auto f = make_frame(2);
    team_flag_clock(f, -1, -1, 15, 5, 30);
    assert(f.danger == _team_deny && f.remaining == 280 && f.work == 0);
    team_flag_clock(f, 3, 55, 0, -1, 30);
    assert(f.danger == _team_drop && f.remaining == -1 && f.work == 35);
    assert(team_finish(f, 10) == 55 && team_finish(f, 100) == 190);
    team_bomb_clock(f, 5, 2, 2, 3, 17, 30);
    assert(f.remaining == 90 && f.work == 18 && f.full_work == 91);
    assert(team_finish(f, 25) == 68);
    s_team_plan s = {};
    f.delivery = false;
    team_assign(s, f, [](int, real_point3d) { return 50.0f; });
    assert(!count(s, _dir_defuse));
    f.now += 6;
    team_assign(s, f, [](int, real_point3d) { return 25.0f; });
    assert(count(s, _dir_defuse) == 1);
    team_bomb_clock(f, 10, -1, -1, 0, 0, 30);
    assert(f.work == 1 && f.remaining == 341);
}

static void defusal() {
    auto f = make_frame(8);
    f.danger = _team_armed;
    f.site = {-0.03f,22.51f,-23.64f};
    f.time_left = 114 * 30;
    f.remaining = 150;
    f.work = 90;
    f.delivery = false;
    for (int p = 0; p < 8; ++p) {
        f.view.allies[p].pos = f.site;
        f.view.allies[p].pos.x += static_cast<float>(p+1);
    }
    s_team_plan s = {};
    decide(s, f);
    assert(tasks(s,_bot_task_stand) == 1 && count(s,_dir_defuse) == 1);
    assert(count(s,_dir_cover) + count(s,_dir_cutoff) == 7 && count(s,_dir_cutoff) >= 2);
    assert(who(s,_dir_defuse) == 0);
    s_bot_task bad = {};
    assert(!team_bind(s.jobs[0], nullptr, {}, 0, bad));
    f.now += 6;
    f.view.allies[0].live = false;
    f.remaining = 144;
    decide(s, f);
    assert(who(s,_dir_defuse) == 1);
    f.now += 6;
    f.remaining = 28;
    decide(s, f);
    assert(!count(s,_dir_defuse));
    for (const auto &j : s.jobs)
        if (j.order.role) assert(vec_dist(j.order.target,f.site) > 8.0f);
    f.remaining = 130;
    f.player[1].at_site = true;
    f.view.allies[1].bot = false;
    f.now += 6;
    decide(s, f);
    assert(!count(s,_dir_defuse) && s.covered);
    // Two armed sites: disarm ours, protect the other plant.
    f.delivery = f.planted = true;
    f.view.allies[1].bot = true;
    f.now += 6;
    decide(s, f);
    assert(s.runners > 0 && s.defenders > 0 && count(s, _dir_defuse) == 1);
    assert(!count(s,_dir_recover));
}
static void humans_and_commitment() {
    auto f = make_frame(4);
    auto &human = f.view.allies[3];
    human.bot = false;
    human.pos = {27,0,0};
    human.velocity = {2,0,0};
    s_team_plan s = {};
    decide(s, f);
    assert(s.collecting && !count(s, _dir_recover));
    f.now += 78;
    human.pos = {30,0,0};
    human.velocity = {};
    decide(s, f);
    assert(!s.collecting && count(s, _dir_recover) == 1);
    f.now += 6;
    human.pos = f.home;
    decide(s, f);
    assert(!count(s, _dir_anchor));
    f.now += 6;
    human.pos = {0,0,0};
    decide(s, f);
    assert(count(s, _dir_anchor) == 1);
    f.now += 6;
    f.player[1].regrab = true;
    f.view.allies[1].pos.x = 22;
    decide(s, f);
    assert(who(s, _dir_recover) == 1);
    f.player[1].regrab = false;
    f.player[1].reserved = true;
    f.now += 6;
    decide(s, f);
    assert(s.available == 2 && !s.jobs[1].order.role && who(s, _dir_recover) != 1);
    // Similar ETAs retain the holder. A stalled incumbent loses the lease.
    f = make_frame(3);
    s = {};
    f.danger = _team_drop;
    f.site.x = -24;
    decide(s, f);
    int old = who(s, _dir_return);
    f.view.allies[old].pos.x += 3;
    f.now += 6;
    decide(s, f);
    assert(old == who(s, _dir_return));
    f.now += 138;
    f.view.allies[old].delayed = true;
    decide(s, f);
    assert(old != who(s, _dir_return) && s.relief[old].role == _dir_return);
    assert(s.relief[2].role == _dir_recover);
    f.now += 6;
    f.view.allies[old].delayed = false;
    decide(s, f);
    assert(old != who(s, _dir_return));
    // A new unit at the same roster slot never inherits old commitment.
    const int slot = who(s,_dir_return);
    f.view.allies[slot].unit += 1000;
    f.now += 6;
    decide(s, f);
    assert(s.jobs[slot].since == f.now && s.jobs[slot].unit == f.view.allies[slot].unit);
}

static void pairs_and_throws() {
    auto f = make_frame(4);
    s_team_plan s = {};
    decide(s, f);
    int lead = who(s, _dir_recover), screen = who(s, _dir_screen);
    assert(lead >= 0 && screen >= 0 && s.jobs[screen].subject == lead);
    assert(vec_dist(s.jobs[screen].order.target,f.view.allies[lead].pos) < 5.0f);
    assert(vec_dist(s.jobs[screen].order.target,f.item.pos) > 20.0f);

    // Entering the next room makes the path estimate jump even as the pair
    // physically closes. An already projected post is not a new request.
    long since = s.jobs[lead].since;
    for (int t = 1; t <= 20; ++t) {
        f.now += 6;
        f.view.allies[lead].pos.x += 0.35f;
        f.view.allies[screen].pos.x += 0.35f;
        s.jobs[screen].order.target.y += 5.0f;
        team_assign(s, f, [&](int p, real_point3d target) {
            float extra = (p == lead && t%2) ? 80.0f : 0.0f;
            return extra + vec_dist(f.view.allies[p].pos, target)*10.0f;
        });
        assert(who(s,_dir_recover) == lead && who(s,_dir_screen) == screen);
    }
    assert(s.jobs[lead].since == since && s.jobs[lead].progress > since);
    const int anchor = who(s,_dir_anchor);
    assert(anchor >= 0);
    auto &holder = f.view.allies[lead];
    holder.pos = f.item.pos;
    f.view.allies[screen].pos = {26,1,0};
    f.view.allies[anchor].pos = f.home;
    f.item.carrier = lead;
    f.now += 6;
    decide(s,f);
    assert(who(s,_dir_support) == screen);
    const auto carried = s;
    const long grab = f.now;
    f.item.carrier = -1;
    f.item.pos.x -= 1.5f;
    for (int t = 6; t <= 36; t += 6) {
        f.now = grab + t;
        decide(s,f);
        assert(!count(s,_dir_carry) && who(s,_dir_recover) == lead);
        assert(who(s,_dir_support) == screen && s.jobs[screen].since == grab);
        assert(s.jobs[screen].subject == lead && s.held_at == grab);
    }
    f.now += 6;
    decide(s,f);
    assert(!s.last_runner && !count(s,_dir_support));
    f.now = grab + 6;
    s = carried;
    holder.live = false;
    decide(s,f);
    assert(!s.last_runner && who(s,_dir_recover) >= 0 && !s.jobs[lead].order.role);
    s = carried;
    holder.live = true;
    holder.unit += 100;
    decide(s,f);
    assert(!s.last_runner && !count(s,_dir_support));
    holder.unit -= 100;
    s = carried;
    ++f.item.object;
    decide(s,f);
    assert(!s.last_runner && !count(s,_dir_support));
    --f.item.object;
    s = carried;
    f.item.pos.x -= 8.0f;
    decide(s,f);
    assert(!s.last_runner && !count(s,_dir_support));

    // A distant escort taking sustained cover can be relieved, but don't
    // bounce the pair straight back when their shields have recovered.
    s = carried;
    f.item.carrier = lead;
    f.item.pos = holder.pos;
    int relief = who(s,_dir_screen);
    assert(relief >= 0 && relief != screen);
    f.view.allies[screen].pos.x = 18.0f;
    f.view.allies[relief].pos.x = 17.0f;
    f.player[screen].recovering = true;
    decide(s,f);
    assert(who(s,_dir_support) == relief);
    f.player[screen].recovering = false;
    f.now += 6;
    decide(s,f);
    assert(who(s,_dir_support) == relief);

    // A short human handoff keeps the escort without issuing the human
    // a bot command. Occupation and urgent work still outrank the pairing.
    s = carried;
    f.item.carrier = -1;
    f.view.allies[screen].pos.x = 26.0f;
    f.view.allies[relief].pos.x = 0.0f;
    f.item.pos = holder.pos;
    holder.bot = false;
    f.danger = _team_drop;
    f.site = f.home;
    f.player[anchor].at_site = true;
    f.player[anchor].recovering = true;
    decide(s,f);
    assert(s.collecting && !s.jobs[lead].order.role && !count(s,_dir_recover));
    assert(who(s,_dir_support) == screen && who(s,_dir_return) == anchor);
}

static void awareness() {
    auto f = make_frame(5);
    s_team_plan s = {};
    f.danger = _team_missing;
    f.site = f.home;
    decide(s,f);
    assert(count(s, _dir_cutoff) == 1 && !tasks(s,_bot_task_hunt));
    f.danger = _team_runner;
    f.site.x = -5;
    f.enemy = 12;
    f.now += 6;
    decide(s,f);
    assert(tasks(s,_bot_task_hunt) == 1 && count(s,_dir_cutoff) == 1 && count(s,_dir_recover) == 1);
    const auto &hunter = s.jobs[who(s,_dir_intercept)];
    s_bot_task t = {};
    assert(!team_bind(hunter,nullptr,{},NONE,t));

    f = make_frame(5);
    f.view.allies[4].bot = false;
    f.view.allies[4].pos = {8,0,0};
    f.player[4].fitness = 0.55f;
    f.player[4].fighting = true;
    f.player[4].opponent = 14;
    f.player[4].contact = {9,1,0};
    f.view.reports[14] = {{9,1,0},f.now,2};
    f.view.reports[15] = {{10,-1,0},f.now,2};
    f.view.allies[3].pos = {29,0,0};
    f.view.allies[2].pos = {2,0,0};
    f.view.allies[0].pos = f.home;
    s = {};
    decide(s,f);
    assert(count(s,_dir_help) == 1 && count(s,_dir_anchor) == 1 && count(s,_dir_recover) == 1);
    assert(s.jobs[who(s,_dir_help)].subject == 4);
    f.now += 6;
    f.view.allies[4].pos = {50,20,0};
    decide(s,f);
    assert(!count(s,_dir_help));
    f.view.allies[4].pos = {0,0,0};
    f.view.allies[1].pos = {1,0,0};
    f.now += 150;
    decide(s,f);
    assert(!count(s,_dir_help)); // already covered, sightings expired
    // Losses, reinforcements, clock, a win and defenders leaving the base.
    f = make_frame(1);
    f.lost = 2;
    f.returning = 1;
    f.view.reports[12] = {f.item.pos,f.now,2};
    f.view.reports[13] = {f.item.pos,f.now,2};
    s = {};
    decide(s,f);
    assert(count(s,_dir_regroup) == 1 && !count(s,_dir_recover));
    f.now += 90;
    f.view.reports[12].tick = f.view.reports[13].tick = f.now;
    decide(s,f);
    assert(!count(s,_dir_regroup) && count(s,_dir_recover));
    f.time_left = 240;
    f.trailing = true;
    s = {};
    decide(s,f);
    assert(s.push && !count(s,_dir_regroup));
    f = make_frame(3);
    s = {};
    decide(s,f);
    assert(!s.push && count(s,_dir_anchor) == 1);
    f.won = 1;
    f.now += 6;
    decide(s,f);
    assert(s.push && !count(s,_dir_anchor));
    f.now += 6;
    f.view.reports[12] = {f.home,f.now,2};
    decide(s,f);
    assert(count(s,_dir_anchor) == 1);
    // Equipment, reporting, allies, distance and individual temperament.
    f = make_frame(2);
    for (int i = 0; i < 2; ++i) f.view.allies[i].pos = {};
    auto odds = [&f](float hp, float bold, bool empty) {
        return team_fight_odds(f.view,f.player,0,{}, {6,0,0},f.now,1,hp,1,1,10,6,empty,bold);
    };
    const float pair = odds(1,0,false);
    f.view.allies[1].pos.z = 8;
    const float solo = odds(1,0,false);
    assert(pair > solo && solo > odds(1,0,true) && solo > odds(0.1f,0,false));
    assert(odds(1,1,false) > odds(1,-1,false));
    f.view.reports[14] = f.view.reports[15] = {{6,0,0},f.now,2};
    assert(odds(1,0,false) < k_team_underdog);
    assert(odds(1,1,false) > k_team_underdog);
    f.now += 91;
    assert(odds(1,0,false) == solo);
    // Equal walk, different personalities. Traits never defeat real feasibility.
    f = make_frame(2);
    f.view.allies[1].pos = f.view.allies[0].pos;
    f.player[1].objective = 1;
    s = {};
    decide(s,f);
    assert(who(s,_dir_recover) == 1);
    f.now += 6;
    f.view.allies[1].pos.x = -30;
    decide(s,f);
    assert(who(s,_dir_recover) == 0);
}
static void points_and_routes() {
    auto f = make_frame(5);
    auto &v = f.view;
    float travel[16] = {42, 100, 50, 60, 62};
    bool inside[16] = {};
    auto seats = [&](int n, int subject) {
        int mask = 0;
        for (int i = 0; i < 5; ++i)
            if (v.allies[i].bot && team_take_seat(i,n,subject,v,f.player,inside,travel)) mask |= 1<<i;
        return mask;
    };
    assert(team_area_needed(_team_hill, false, 0, 5) == 1);
    assert(team_area_needed(_team_hill, true, 2.0f, 6) == 3);
    assert(team_area_needed(_team_territory, true, 0, 5) == 2);
    assert(team_area_needed(_team_hunter, false, 2.5f, 8) == 3);
    assert(team_area_needed(_team_loose, false, 0.0f, 8) == 1);
    assert(team_area_needed(_team_protect, false, 0, 5) == 2);
    assert(seats(1,-1) == 1);
    inside[1] = true;
    assert(seats(1,-1) == 2);
    v.allies[1].bot = false;
    assert(seats(1,-1) == 0 && seats(2,-1) == 1);
    assert(seats(1,1) == 1); // the VIP does not count as a bodyguard
    // One human and another bidder do not yet cover a two-player capture.
    // The last backup can rotate once that second ally is actually inside.
    bool covered = true;
    assert(!team_take_seat(3,2,-1,v,f.player,inside,travel,&covered) && !covered);
    inside[0] = true;
    assert(!team_take_seat(3,2,-1,v,f.player,inside,travel,&covered) && covered);
    assert(team_take_seat(0,2,-1,v,f.player,inside,travel,&covered) && !covered);
    inside[0] = false;
    // Alternating team slots must produce distinct flanks. A human in a
    // lower slot does not consume one of the spare bots' patrol sectors.
    auto alternating = make_frame(8).view;
    for (int i = 1; i < 8; i += 2) alternating.allies[i].live = false;
    real_point3d posts[4];
    for (int i = 0; i < 4; ++i) {
        posts[i] = team_sector(i*2,alternating,f.home,f.escape);
        assert(vec_dist(f.home,posts[i]) > 5.0f);
        for (int j = 0; j < i; ++j) assert(vec_dist(posts[j],posts[i]) > 6.0f);
    }
    alternating.allies[0].bot = false;
    assert(vec_dist_sq(team_sector(2,alternating,f.home,f.escape),posts[0]) < 0.01f);
    v.allies[0].live = false;
    assert(seats(2,-1) == 4);
    f.player[2].reserved = true;
    assert(seats(2,-1) == 8);
    v.allies[3].delayed = true;
    assert(seats(2,-1) == 16);

    s_team_post_option post = {};
    post.distance2 = post.separation2 = 25;
    post.sight = 1.0f;
    const float good = team_post_cost(_dir_cover,post,f.player[0]);
    post.lane_taken = true;
    assert(team_post_cost(_dir_cover,post,f.player[0]) > good);
    post.lane_taken = false;
    post.separation2 = 0;
    assert(team_post_cost(_dir_cover,post,f.player[0]) > good + 20);
    post.separation2 = 25;
    post.sight = 0;
    assert(team_post_cost(_dir_cover,post,f.player[0]) > good);
    post.sight = 1;
    post.heat = 4.0f;
    assert(team_post_cost(_dir_flank,post,f.player[0]) > good);
    assert(team_post_cost(_dir_cover,post,f.player[0]) < good);

    f = make_frame(4);
    f.danger = _team_drop;
    f.view.allies[0].riding = true;
    s_team_plan plan = {};
    decide(plan,f);
    assert(plan.jobs[0].order.role == _dir_advance);
    assert(who(plan,_dir_return) > 0 && who(plan,_dir_recover) > 0);
    f.item.carrier = 1;
    f.item.pos = f.site;
    f.player[1].at_site = true;
    f.now += 6;
    decide(plan,f);
    assert(!count(plan,_dir_return) && plan.covered && count(plan,_dir_support) == 1);
    f = make_frame(6);
    f.view.reports[14] = f.view.reports[15] = {f.home,f.now,2};
    plan = {};
    decide(plan,f);
    assert(plan.defenders >= 2 && plan.runners > 0);
    f.now += 150;
    decide(plan,f);
    assert(plan.defenders == 1 && plan.runners == 5);
    // A fresh screen will not change sides on the next tick. Sustained risk can move it.
    plan = {};
    decide(plan,f);
    const float first = plan.wing;
    f.view.reports[14] = {team_offset(f.item.pos,f.home,4.0f,-4.0f*first),f.now,2};
    f.now += 6;
    decide(plan,f);
    assert(plan.wing == first);
    f.now += 78;
    f.view.reports[14].tick = f.now;
    decide(plan,f);
    assert(plan.wing != first);
}

static void rotating_attack() {
    auto f = make_frame(5);
    s_team_plan plan = {};
    decide(plan,f);
    const float first = plan.wing;
    for (int i=0; i<49; ++i) { f.now += 6; decide(plan,f); }
    assert(plan.wing == first && !plan.attack.change_until);
    f.now += 6;
    decide(plan,f);
    assert(plan.wing != first && plan.attack.change_until > f.now);
    assert(count(plan,_dir_advance) && count(plan,_dir_anchor) && count(plan,_dir_recover)==1);
    plan = {};
    for (int i=0; i<60; ++i) {
        f.now += 6;
        f.view.allies[4].pos.x += 0.20f;
        decide(plan,f);
    }
    assert(!plan.attack.change_until); // no reshuffle during a steady advance
    f.view.allies[4].bot = false;
    f.view.allies[4].pos = {22,2,0};
    f.now += 6;
    decide(plan,f);
    int helper = who(plan,_dir_help);
    assert(helper >= 0 && plan.jobs[helper].subject == 4 && !f.player[4].fighting);
    f.view.allies[helper].pos = plan.jobs[helper].order.target;
    f.now += 6;
    decide(plan,f);
    // If the helper is now closest they can take the flag themselves.
    // In either case they must keep pushing rather than recall to base.
    assert(who(plan,_dir_help) == helper || who(plan,_dir_recover) == helper);
    assert(plan.jobs[helper].order.target.x > 18.0f);
    f.danger = _team_armed;
    f.remaining = 200;
    f.now += 6;
    decide(plan,f);
    assert(!plan.attack.active && count(plan,_dir_defuse)==1);
}

static void recovery_party() {
    auto f = make_frame(5);
    // The Pit at 8:06. Everyone except the human starts on the home half.
    f.home = {17,-5,0};
    f.escape = {-17,-5,0};
    f.site = f.home;
    f.danger = _team_missing;
    f.flag_route = true;
    f.item.carrier = 3;
    f.item.pos = f.item.goal = f.home;
    f.view.allies[0].bot = false;
    f.view.allies[0].pos = {-17,10,2.4f};
    for (int p = 1; p < 5; ++p) f.view.allies[p].pos = f.home;
    f.view.allies[1].pos.x = 7.5f;
    f.view.allies[4].delayed = true;
    s_team_plan s = {};
    decide(s,f);
    assert(s.search.active && count(s,_dir_search) == 2 && count(s,_dir_support) == 1);
    assert(!tasks(s,_bot_task_hunt) && !s.jobs[0].order.role);
    int wing = -1, lead = -1;
    for (int p = 0; p < 5; ++p) {
        const auto &job = s.jobs[p];
        if (job.order.role != _dir_search) continue;
        if (job.order.slot == 1) wing = p;
        else lead = p;
        assert(job.order.target.x < -8.0f);
        s_bot_task task = {};
        assert(team_bind(job,nullptr,{},NONE,task) && task.kind == _bot_task_guard &&
               task.weight == 2 && task.player_abs == -1 && team_post(job.order.role));
    }
    assert(lead > 0 && wing > 0 && lead != wing && lead != 4 && wing != 4);
    assert(s.jobs[wing].subject == 0 && vec_dist(s.jobs[wing].order.target,f.view.allies[0].pos) < 4.0f);
    f.view.allies[wing].pos = s.jobs[wing].order.target;
    f.now += 6;
    decide(s,f);
    assert(s.jobs[wing].subject == 0);
    // A fresh report permits exactly one pursuit. A human on the flag
    // needs cover immediately. They cannot be ordered to stay there.
    f.now += 6;
    f.danger = _team_runner;
    f.enemy = 12;
    f.site = {-16,9,2};
    decide(s,f);
    assert(tasks(s,_bot_task_hunt) == 1 && count(s,_dir_search) == 1);
    f.now += 6;
    f.danger = _team_drop;
    f.enemy = -1;
    f.site = f.view.allies[0].pos;
    f.player[0].at_site = true;
    decide(s,f);
    assert(s.covered && count(s,_dir_cover) == 1 && !count(s,_dir_return));
    assert(!count(s,_dir_search) && s.search.started == 300);
    assert(s.jobs[who(s,_dir_cover)].order.target.x < -8.0f);
    f.player[0].at_site = false;
    f.view.allies[0].live = false;
    f.now += 6;
    decide(s,f);
    assert(count(s,_dir_return) == 1 && count(s,_dir_support) == 1);
    f.now += 6;
    f.danger = _team_missing;
    f.site = f.home;
    decide(s,f);
    assert(s.search.started == 300 && !tasks(s,_bot_task_hunt));
    f.danger = _team_quiet;
    decide(s,f);
    assert(!s.search.active && !count(s,_dir_search));

    // A static formation never gets credit for changing targets in place.
    f = make_frame(5);
    f.danger = _team_missing;
    f.flag_route = true;
    f.site = f.home;
    f.item.carrier = 0;
    f.item.pos = f.home;
    for (auto &m : f.view.allies) m.pos = f.home;
    s = {};
    decide(s,f);
    assert(count(s,_dir_search) == 2 && count(s,_dir_support) == 1);
    auto first = s.jobs[who(s,_dir_search)].order.target;
    for (int i=0; i<61; ++i) { f.now += 6; decide(s,f); }
    assert(s.search.rotations == 1 && s.search.sector == 1);
    assert(count(s,_dir_search) == 3 && count(s,_dir_support) == 1);
    for (int p=0; p<5; ++p) if (s.jobs[p].order.role == _dir_search) {
        assert(s.jobs[p].order.target.x > 0.0f);
        if (!s.jobs[p].order.slot) assert(vec_dist(first,s.jobs[p].order.target) > 5.0f);
        f.view.allies[p].pos = s.jobs[p].order.target;
    }
    for (int i=0; i<17; ++i) { f.now += 6; decide(s,f); }
    assert(s.search.rotations == 2);
    ++f.threat_object;
    decide(s,f);
    assert(s.search.rotations == 0 && s.search.started == f.now);
    f.flag_route = false; // no known enemy stand, including Assault
    decide(s,f);
    assert(!s.search.active && !count(s,_dir_search));
    f.flag_route = true;
    f.view.allies[1].riding = true;
    f.player[2].reserved = true;
    f.view.allies[3].live = false;
    decide(s,f);
    assert(count(s,_dir_search) == 1 && s.jobs[4].order.role == _dir_search);
    f.view.reports[9] = {f.item.pos,f.now,2};
    f.view.reports[10] = {f.item.pos,f.now,2};
    decide(s,f);
    assert(count(s,_dir_support) == 1 && !count(s,_dir_search));
}

static void roster_matrix() {
    for (int n = 1; n <= 16; ++n) for (int phase = _team_quiet; phase <= _team_armed; ++phase)
    for (int item = 0; item < 4; ++item) for (int reserve = 0; reserve <= 1; ++reserve) {
        auto f = make_frame(n);
        f.danger = phase;
        f.enemy = phase == _team_runner ? 15 : -1;
        if (phase == _team_runner && n == 16) continue;
        f.delivery = item > 0;
        f.planted = item == 3;
        if (item == 2) f.item.carrier = 0;
        if (reserve && n > 2) {
            f.player[1].reserved = true;
            f.view.allies[2].bot = false;
        }
        s_team_plan s = {}, repeat = {};
        decide(s,f);
        decide(repeat,f);
        assert(count(s, _dir_return) + count(s, _dir_defuse) + count(s, _dir_intercept) <= 1);
        assert(count(s, _dir_recover) <= 1 && count(s, _dir_support) <= 1);
        if (item >= 2 || !item) assert(!count(s, _dir_recover));
        if (phase != _team_armed && phase != _team_drop) assert(!tasks(s, _bot_task_stand));
        if (phase == _team_armed && s.available > 0) assert(count(s, _dir_defuse) == 1);
        if (phase == _team_drop && s.available > 1) assert(count(s, _dir_return) == 1);
        if (item == 2 && s.available > 1) assert(count(s, _dir_support) == 1);
        for (int p = 0; p < 16; ++p) {
            const auto &job = s.jobs[p], &other = repeat.jobs[p];
            const auto &a = f.view.allies[p];
            bool allowed = a.live && a.bot && !a.riding && !f.player[p].reserved;
            assert((job.order.role != 0) == allowed);
            assert(job.order.role == other.order.role && job.order.slot == other.order.slot);
            assert(vec_dist_sq(job.order.target,other.order.target) == 0.0f);
            assert(job.odds >= 0.0f && job.odds <= 1.0f);
            assert(task_for(job) == task_for(other));
        }
    }
}

// Whitespace-delimited input from botsim/team_replay.py. A replay sends
// one team's information, never the other side's live coordinates.
static int replay(bool goals) {
    s_team_plan plan[2] = {};
    long last[2] = {};
    int side, reset, phase, pickup, runner, enemy, allies, reports;
    long tick, left;
    while (std::cin >> side) {
        if (!(std::cin >> reset >> tick >> left >> phase >> pickup >> runner >> enemy >> allies >> reports)
            || side < 0 || side > 1 || allies < 1 || allies > 16 || reports < 0 || reports > 16 ||
            runner < -1 || runner >= 16 || enemy < -1 || enemy >= 16 ||
            phase < _team_quiet || phase > _team_armed || tick < 0 || (!reset && tick <= last[side])) return 2;
        last[side] = tick;
        if (reset) plan[side] = {};
        auto f = make_frame(0);
        f.now = tick+1;
        f.time_left = left;
        f.danger = phase;
        f.enemy = enemy;
        f.delivery = pickup != 0;
        f.flag_route = f.delivery && (phase == _team_missing || phase == _team_runner);
        f.item.carrier = runner;
        auto xyz = [](real_point3d &at) {
            if (!(std::cin >> at.x >> at.y >> at.z)) return false;
            at.x *= 0.01f; at.y *= 0.01f; at.z *= 0.01f;
            return std::isfinite(at.x) && std::isfinite(at.y) && std::isfinite(at.z);
        };
        if (!xyz(f.home) || !xyz(f.site) || !xyz(f.escape) || !xyz(f.item.pos)) return 2;
        f.item.goal = f.home;
        for (int i = 0; i < allies; ++i) {
            int p, bot, unit;
            if (!(std::cin >> p >> bot >> unit) || p < 0 || p >= 16 || f.view.allies[p].live) return 2;
            auto &m = f.view.allies[p];
            m.live = true;
            m.bot = bot != 0;
            m.unit = unit;
            if (!xyz(m.pos)) return 2;
            f.player[p].fitness = 1.0f;
            f.player[p].at_site = (phase == _team_drop || phase == _team_armed) &&
                vec_dist_sq(m.pos,f.site) < 0.45f*0.45f;
        }
        for (int i = 0; i < reports; ++i) {
            int p, age;
            if (!(std::cin >> p >> age) || p < 0 || p >= 16 || age < 0 || age > 90 || f.view.allies[p].live)
                return 2;
            auto &r = f.view.reports[p];
            r.tick = f.now - age;
            r.source = 2;
            if (!xyz(r.pos)) return 2;
        }
        if ((runner != -1 && !f.view.allies[runner].live) ||
            (enemy != -1 && f.view.reports[enemy].tick <= 0)) return 2;
        auto &s = plan[side];
        decide(s, f);
        for (const auto &j : s.jobs) std::cout << j.order.role << ' ' << task_for(j) << ' ';
        if (goals) for (const auto &j : s.jobs) {
            const auto &t = j.order.target;
            std::cout << std::lround(t.x*100.0f) << ' ' << std::lround(t.y*100.0f) << ' '
                      << std::lround(t.z*100.0f) << ' ';
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 2;
}

int main(int argc, char **argv) {
    if (argc == 2 && std::strcmp(argv[1],"--replay") == 0) return replay(false);
    if (argc == 2 && std::strcmp(argv[1],"--goals") == 0) return replay(true);
    if (argc != 1) return 2;
    flags_and_handoffs();
    clocks();
    defusal();
    humans_and_commitment();
    pairs_and_throws();
    awareness();
    points_and_routes();
    rotating_attack();
    recovery_party();
    roster_matrix();
    std::puts("Bot team assignment, role rotation and task binding checks passed");
}
