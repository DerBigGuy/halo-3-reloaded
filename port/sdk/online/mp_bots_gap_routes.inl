// A repeated player jump can join two surveyed decks that the grid did not
// connect. Match the complete original graph and floor before adding a leg.
// Added links exist only for this graph. Never edit the on-disk survey.
struct s_gap_example {
    int map;
    unsigned long long survey;
    short from, to;
    real_point3d takeoff, land;
};

static const s_gap_example k_gap_examples[] = {
#include "mp_bots_gap_examples.inl"
};

static int g_gap_first, g_gap_count;

static void nav_gap_reset()
{
    g_gap_count = 0;
    g_gap_first = 0;
}

static void nav_gap_install(int map, unsigned long long survey)
{
    g_gap_first = g_nav_special_count;
    g_gap_count = 0;
    for (const auto &sample : k_gap_examples) {
        if (sample.map != map || sample.survey != survey || g_nav_special_count >= BOT_MAX_SPECIAL)
            continue;
        const int a = sample.from, b = sample.to;
        if (a < 0 || b < 0 || a == b || a >= g_nav.count || b >= g_nav.count)
            continue;
        auto &src = g_nav.nodes[a];
        const auto &dst = g_nav.nodes[b];
        if (src.kind == 5 || dst.kind == 5 || src.kind == 7 || dst.kind == 7 ||
            src.neighbor_count >= BOT_MAX_NEIGHBORS || nav_special_find(a, b))
            continue;
        bool present = false;
        for (int j = 0; j < src.neighbor_count; ++j)
            present |= src.neighbors[j] == b;
        if (present)
            continue;
        src.neighbors[src.neighbor_count++] = (short)b;
        auto &link = g_nav_special[g_nav_special_count++];
        link = {};
        link.from = (short)a;
        link.to = (short)b;
        link.kind = _nav_special_gap;
        link.takeoff = sample.takeoff;
        link.land = sample.land;
        ++g_gap_count;
        g_train_use_valid = false;
        g_special_indexed = -1;
    }
}

static void nav_gap_strip(s_bot_waypoint *out, int count, long *specials)
{
    if (!g_gap_count || *specials < g_gap_first + g_gap_count)
        return;
    for (int i = 0; i < g_gap_count; ++i) {
        const auto &link = g_nav_special[g_gap_first + i];
        if (link.from < 0 || link.from >= count)
            continue;
        auto &wp = out[link.from];
        for (int j = 0; j < wp.neighbor_count; ++j) {
            if (wp.neighbors[j] != link.to)
                continue;
            --wp.neighbor_count;
            for (; j < wp.neighbor_count; ++j)
                wp.neighbors[j] = wp.neighbors[j + 1];
            wp.neighbors[j] = 0;
            break;
        }
    }
    // Portals are appended later and stripped first.
    *specials = g_gap_first;
}

// A gap starting on a raised lip needs a climb and a second run-up. Charge
// the extra time only when a demonstrated route crosses beside it. Keep the
// original route available when the easier lane is closed.
static float nav_gap_setup_cost(const s_nav_special *sp)
{
    if (!g_gap_count || !sp || (sp->kind != _nav_special_gap && sp->kind != _nav_special_drop) ||
        sp->takeoff.z - g_nav.nodes[sp->from].pos.z < .25f)
        return 0.f;
    for (int i = 0; i < g_gap_count; ++i) {
        const auto &other = g_nav_special[g_gap_first + i];
        // Some edges labelled "drop" actually start on top of a railing.
        // Walking to the opening via the flat deck avoids climbing it first.
        if (sp->kind == _nav_special_drop) {
            if (sp->to == other.from && sp->takeoff.z - other.takeoff.z > .5f &&
                fabsf(sp->land.z - other.takeoff.z) < .3f)
                return 3.f;
            continue;
        }
        if (sp == &other || vec_dist_sq(sp->takeoff, other.takeoff) > 9.f ||
            vec_dist_sq(sp->land, other.land) > 9.f)
            continue;
        float dot = (sp->land.x - sp->takeoff.x) * (other.land.x - other.takeoff.x) +
                    (sp->land.y - sp->takeoff.y) * (other.land.y - other.takeoff.y);
        if (dot > .8f * vec_dist_2d(sp->takeoff, sp->land) * vec_dist_2d(other.takeoff, other.land))
            // Allow one hop plus the trip back and forth for a run-up.
            return 3.f + 2.f * clampf(vec_dist_2d(sp->takeoff, sp->land) * .30f, .45f, .85f);
    }
    return 0.f;
}
