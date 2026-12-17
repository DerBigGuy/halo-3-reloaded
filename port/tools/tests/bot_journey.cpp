// Standalone decision checks. No engine, renderer or network dependencies.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <cmath>
struct real_point3d { float x, y, z; };
static float vec_dist_sq(real_point3d a, real_point3d b) {
    return (a.x-b.x)*(a.x-b.x)+(a.y-b.y)*(a.y-b.y)+(a.z-b.z)*(a.z-b.z);
}
#include "../../sdk/online/mp_bots_journey.inl"

// A tiny directed map. No private opponent positions exist in this fixture.
enum { NONE = -1, PLACE_MAX = 4, PLACE_MAX_LINKS = 3,
       _pic_seen = 1, _pic_told, _pic_heard, _pic_tracker };
struct s_place { real_point3d centre; float open; int link_count, links[PLACE_MAX_LINKS]; };
struct s_obj_player { bool present, alive, bot; long handle; int side; };
struct s_pic_know { int place, how; long tick; };
struct s_bot_temper { float patient, flank, team; };
static struct {
    int count, built_tick;
    s_place p[PLACE_MAX];
    float walk[PLACE_MAX][PLACE_MAX];
    unsigned char sees[PLACE_MAX][PLACE_MAX];
} g_places;
static struct { float yaw; } g_brains[16];
static s_obj_player g_obj_players[16];
static s_pic_know g_pic_know[16][16];
static int g_pic_player_place[16];
static long g_pic_tick, g_pic_places_built;
static bool places_ready() { return g_places.count > 1; }
static float angle_diff(float a, float b) { return a - b; }
static float clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
#include "../../sdk/online/mp_bots_patterns.inl"

static void check_openings() {
    s_pat_focus f = {};
    s_bot_temper style = {};
    int play;
    f.enemy = -1;
    f.inflow[1] = 0.8f;
    g_places.sees[0][1] = 255;
    auto choose = [&](bool team) {
        return pattern_opening(0,0,3,100,team,style,f,&play);
    };
    float normal = choose(false);
    assert(normal > 0 && play == _pat_ambush);
    style.patient = 1;
    assert(choose(false) > normal);
    f.inflow[1] = 0;
    f.enemy = 1;
    f.place = 1;
    f.conf = 1;
    f.next = 0;
    f.next_conf = 1;
    assert(choose(false) > 0 && play == _pat_intercept);
    f.next = -1;
    f.mate_on_him = true;
    g_places.p[1].links[0] = 0;
    g_places.p[1].link_count = 1;
    assert(choose(false) == 0 && play == _pat_none);
    assert(choose(true) > 0 && play == _pat_contain);
    g_places.walk[3][1] = 12;
    g_places.p[3].centre.x = 12;
    g_places.p[0].centre.x = -5;
    f.mate_on_him = false;
    style.flank = 1;
    assert(choose(false) > 0 && play == _pat_flank);
    g_places.sees[1][0] = 255;
    assert(choose(false) == 0);
}

static void check_memory() {
    g_places.count = 4;
    g_places.p[0].link_count = 2;
    g_places.p[0].links[1] = 2;
    g_places.p[0].links[0] = 1;
    g_obj_players[0] = {true,true,true,10,0};
    g_obj_players[1] = {true,true,false,11,1};
    pattern_reset();
    pattern_shared_tick(1);
    auto observe = [](int room, long tick, int how) {
        g_pic_tick = tick;
        g_pic_know[0][1] = {room,how,tick};
        pattern_note(0,1,room,tick,how);
    };
    observe(0,10,_pic_seen);
    observe(0,11,_pic_told);
    assert(g_pat_activity[0][0] == 1);
    observe(1,30,_pic_seen);
    assert(pattern_lean(0,1,0,1,30) == 0);
    observe(0,400,_pic_seen);
    observe(1,420,_pic_seen);
    float known = pattern_lean(0,1,0,1,420);
    assert(known > 0 && bot_pattern_cost(0,1,600) > 0);
    assert(bot_pattern_cost(2,1,600) == 0);
    observe(0,430,_pic_tracker);
    assert(pattern_lean(0,1,0,1,430) < known);
    float hot = bot_pattern_cost(0,1,610);
    pattern_found_empty(0,1,610);
    assert(bot_pattern_cost(0,1,610) < hot);
    for (long tick = 630; tick < 3400; tick += 30) {
        pattern_shared_tick(tick);
        if (tick >= 2700 && tick % 210 == 0)
            observe(2,tick,_pic_seen);
    }
    assert(bot_pattern_cost(0,1,3400) == 0 && bot_pattern_cost(0,2,3400) > hot);
    g_obj_players[1].handle++;
    pattern_shared_tick(3401);
    assert(g_pat_track[0][1].habits[0].weight == 0);
    pattern_reset();
    assert(bot_pattern_cost(0,2,3402) == 0);
}

static void check_pursuit() {
    const real_point3d corner = {20,0,0};
    s_journey_pursuit s = {};
    auto drive = [&](long now, float objective = 0, float bold = 0) {
        return journey_drive(s, 7, now, objective, bold);
    };
    long t = 1000;
    // A radar dot or a sound cannot start it, and one report repeated is not evidence.
    journey_observe(s, 7, corner, t, false);
    assert(!s.last);
    for (int i = 0; i < 900; ++i)
        journey_observe(s, 7, corner, t, true);
    assert(s.held == 0 && drive(t) == 0);
    // Reports at the HUD's cadence, shuffling about: an ordinary hunt first, then certain.
    for (; t <= 1000 + 120; t += 18)
        journey_observe(s, 7, {20.0f + (t % 4) * 0.5f, 1, 0}, t, true);
    assert(drive(t) == 0);
    for (; t <= 1000 + 240; t += 18)
        journey_observe(s, 7, corner, t, true);
    float some = drive(t);
    assert(some > 0 && some < 1);
    assert(drive(t, 1, 0) > some && drive(t, -1, 0) < some && drive(t, 0, 1) > some);
    for (; t <= 1000 + 68 * 30; t += 18)
        journey_observe(s, 7, corner, t, true);
    assert(drive(t) == 1);
    assert(journey_drive(s, 8, t, 0, 0) == 0);      // someone else, or their next life
    assert(drive(t + 700) == 0 && drive(10) == 0);  // too old, or another match
    // Stepping out for a moment keeps it, walking off ends it.
    s_journey_pursuit settled = s;
    journey_observe(s, 7, {26,0,0}, t, true);
    assert(drive(t) > 0.5f);
    for (int i = 1; i < 8; ++i)
        journey_observe(s, 7, {26,0,0}, t + i * 18, true);
    assert(drive(t + 130) == 0 && s.anchor.x == 26);
    s = settled;
    journey_observe(s, 7, {40,0,0}, t, true);
    assert(drive(t) == 0);
    s = settled;
    journey_observe(s, 7, {20,0,6}, t, true);       // another deck
    assert(drive(t) == 0);
    s = settled;
    journey_observe(s, 7, {20,0,6}, t, false);      // a dot has no floor
    assert(drive(t) == 1);
    // One report after a long silence does not stand for the whole silence.
    s = {};
    journey_observe(s, 7, corner, 100, true);
    journey_observe(s, 7, corner, 1000, true);
    assert(s.held == 45);
    journey_observe(s, 7, corner, 5, true);         // the clock went back
    assert(s.held == 0 && s.last == 5);

    // The end of a long route holds still. Close in, or after a real move, it follows.
    s = settled;
    assert(journey_aim(s, corner, 30).x == 20);
    assert(journey_aim(s, {21,0,0}, 30).x == 20);
    assert(journey_aim(s, {21,0,0}, 4).x == 21);
    assert(journey_aim(s, {24,0,0}, 30).x == 24);

    auto press = [&](float d, float distance, float health, bool hit, bool blocking = false, bool emergency = false,
        float bold = 0) {
        s = settled;
        return journey_press(s, d, 5000, distance, health, hit, blocking, emergency, bold);
    };
    assert(press(1, 12, 0.9f, true) && !press(0, 12, 0.9f, true)); // distant fire: only once they have settled
    assert(press(1, 6.5f, 0.9f, true) && !press(0.2f, 6.5f, 0.9f, true));
    assert(!press(1, 4, 1, false) && !press(1, 4, 1, true));       // at arm's length
    assert(!press(1, 12, 0.3f, true) && !press(1, 12, 0.9f, true, false, true));
    assert(!press(1, 7, 0.9f, true, true) && press(1, 14, 0.9f, true, true)); // in the doorway
    assert(press(1, 12, 0.5f, true, false, false, 1) && !press(1, 12, 0.5f, true, false, false, -1));
    // No dithering at the edge, and a fight once turned to gets its moment.
    s = settled;
    assert(journey_press(s, 1, 100, 6.2f, 1, true, false, false, 0));
    assert(journey_press(s, 1, 101, 5.5f, 1, true, false, false, 0));
    assert(!journey_press(s, 1, 102, 4.0f, 1, true, false, false, 0));
    assert(!journey_press(s, 1, 110, 9.0f, 1, true, false, false, 0));
    assert(journey_press(s, 1, 150, 9.0f, 1, true, false, false, 0));
}

int main() {
    check_pursuit();
    check_memory();
    check_openings();
    const real_point3d here = {}, ball = {10,0,0}, side = {5,4,0};
    assert(journey_pass_contact(here, ball, side, false, false));
    assert(journey_pass_contact(here, ball, {5,0,4}, false, false));
    assert(!journey_pass_contact(here, ball, {5,0,0}, false, false));
    assert(!journey_pass_contact(here, ball, side, true, false));
    assert(!journey_pass_contact(here, ball, side, false, true));
    assert(!journey_pass_contact(here, here, side, false, false));
    const real_point3d landing={4,0,.30f};
    // A holder farther down the route is not blocking this takeoff.
    assert(!journey_pass_contact(here,ball,ball,false,false));
    assert(journey_runup_clear(here,landing,ball,10,1));
    assert(journey_runup_clear(here,landing,side,6,1));
    assert(!journey_runup_clear(here,landing,{4.6f,0,.3f},4.6f,1));
    assert(!journey_runup_clear(here,landing,{0,2,0},2,1));
    assert(!journey_runup_clear(here,landing,side,6,2.4f));
    assert(journey_pressure(1, 1, false, false, false) == 1);
    assert(journey_pressure(0, 1, true, false, true) == 0);
    assert(journey_approach(0, 255, true, false, false) > 0.5f);
    assert(journey_approach(0, 255, true, true, false) == 0);
    assert(journey_approach(0, 255, true, false, true) == 0);
    assert(journey_approach(1, 255, true, false, false) == 1);
    auto cost = [](float history, float distance, float weight, bool urgent = false) {
        return distance * (1 + weight * journey_pressure(0, history, false, urgent, false));
    };
    // Same goal, opposite entrances. An urgent or bold bot can still take the shortcut.
    assert(cost(1, 10, 1) > cost(0, 13, 1));
    assert(cost(0, 10, 1) < cost(1, 13, 1));
    assert(cost(1, 10, 1, true) < cost(0, 13, 1));
    assert(cost(1, 10, 0.1f) < cost(0, 13, 0.1f));
    puts("Journey policy checks passed");
}
