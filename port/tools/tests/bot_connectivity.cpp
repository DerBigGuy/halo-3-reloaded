#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#define BOT_MAX_WAYPOINTS 4096
struct s_bot_waypoint { short neighbors[14]; unsigned char neighbor_count, kind; };
static struct { int count; s_bot_waypoint nodes[BOT_MAX_WAYPOINTS]; } g_nav;
static int banned_from = -1, banned_to = -1;
#include "../../sdk/online/mp_bots_connectivity.inl"
static float bot_portal_edge_cost(int from, int to, float cost) {
    return from == banned_from && to == banned_to ? 1e6f : cost;
}
static void links(int from, std::initializer_list<int> to) {
    auto &w = g_nav.nodes[from];
    w.neighbor_count = 0;
    for (int n : to) w.neighbors[w.neighbor_count++] = (short)n;
}
int main() {
    // Lower deck 0-4, upper deck 5-6. One jump up (0 -> 5), drops back down. The take-off has five links, so
    // counting them says nothing about whether the upper deck can be lost.
    g_nav.count = 8;
    links(0, {1, 2, 3, 4, 5});
    for (int i = 1; i <= 4; i++) links(i, {0, i % 4 + 1});
    links(5, {6, 0});
    links(6, {5, 2});
    assert(!nav_has_way_round(0, 5)); // the only way up
    assert(nav_has_way_round(0, 1));  // round by the rest of the deck
    assert(nav_has_way_round(5, 0));  // down by the other drop
    assert(!nav_has_way_round(5, 6));

    // A second way up, by waypoint 7.
    links(3, {0, 4, 7});
    links(7, {6});
    assert(nav_has_way_round(0, 5));
    // With the first closed, the second is the only one left.
    links(0, {1, 2, 3, 4});
    assert(!nav_has_way_round(7, 6));
    links(0, {1, 2, 3, 4, 5});
    // Not over a dead waypoint, nor a portal given up on.
    g_nav.nodes[7].kind = 5;
    assert(!nav_has_way_round(0, 5));
    g_nav.nodes[7].kind = 0;
    banned_from = 7, banned_to = 6;
    assert(!nav_has_way_round(0, 5));
    banned_from = banned_to = -1;

    assert(!nav_has_way_round(-1, 5) && !nav_has_way_round(0, 8));

    // The largest map there can be: one long ring.
    g_nav.count = BOT_MAX_WAYPOINTS;
    for (int i = 0; i < g_nav.count; i++) {
        g_nav.nodes[i].kind = 0;
        links(i, {(i + 1) % g_nav.count, (i + g_nav.count - 1) % g_nav.count});
    }
    assert(nav_has_way_round(0, 1));
    links(2, {3});
    assert(!nav_has_way_round(0, 1));
    puts("Bot connectivity checks passed");
}
