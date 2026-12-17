// Connectivity of the bots' map. Included by mp_bots.cpp ahead of nav_strike_edge.

static float bot_portal_edge_cost(int from_wp, int to_wp, float default_cost); // (mp_bots_lifts.inl)

// Is there another way from a to b, over the map as it is now, than the link a -> b itself? Links are one-way: a drop
// back down is no way up. When there is, every route that used the link still exists without it, so closing the link
// cuts nothing off. When there is not, closing it takes everything beyond it off every bot's map.
static bool nav_has_way_round(int a, int b)
{
    if (a < 0 || b < 0 || a >= g_nav.count || b >= g_nav.count)
        return false;
    static unsigned char seen[BOT_MAX_WAYPOINTS];
    static short queue[BOT_MAX_WAYPOINTS];
    memset(seen, 0, (size_t)g_nav.count);
    int head = 0, tail = 0;
    queue[tail++] = (short)a;
    seen[a] = 1;
    while (head < tail) {
        int cur = queue[head++];
        const s_bot_waypoint &wp = g_nav.nodes[cur];
        for (int k = 0; k < wp.neighbor_count; k++) {
            int nb = wp.neighbors[k];
            if (nb < 0 || nb >= g_nav.count || seen[nb] || g_nav.nodes[nb].kind == 5 || (cur == a && nb == b))
                continue;
            if (bot_portal_edge_cost(cur, nb, 0.0f) >= 1e6f)
                continue; // a lift, cannon or teleporter given up on for now
            if (nb == b)
                return true;
            seen[nb] = 1;
            queue[tail++] = (short)nb;
        }
    }
    return false;
}
