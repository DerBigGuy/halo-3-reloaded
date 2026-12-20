// port/sdk/online/campaign_bots_posts.inl: where a bot stands (included by campaign_bots.cpp).
//
// A bot picks a post the way the Covenant AI picks a firing position (actor_firing_position.cpp), from the same
// positions: near its squad (the AI's leader-distance term), at its weapon's distance from the fight, apart from its
// squadmates (no post a teammate stands on or has taken, the AI's ownership rule), and by cover against the enemies
// the squad knows of, tested the AI's way (ai_test_line_of_sight from the spot to each enemy, its head estimated
// standing and crouched there, as firing_position_compute_line_of_sight does):
//   - peek: hidden crouched, in sight standing (the post to fight from: duck to reload and recharge, up to shoot);
//   - hidden: hidden either way (the post to recover at);
//   - open: in sight crouched too.
// It keeps its post a while (a few seconds, longer for a patient one) and re-picks when the fight moves, the squad
// moves on, it is hit there, or it cannot get there.

enum e_bot_cover {
    _bot_cover_open,
    _bot_cover_peek,
    _bot_cover_hidden,
};

struct s_bot_threat {
    real_point3d head;
    long unit_index;
};

// The AI's answer to "can someone at `from` see `to`": 0 clear, 1 nearly (a near miss either side), 2..4 blocked
// (2 right in front of `from`, 3 near `to`, 4 elsewhere).
static short bot_sight_class(const real_point3d &from, const real_point3d &to, long ignore_a, long ignore_b)
{
    s_cluster_reference none;
    none.bsp_index = -1;
    none.cluster_index = 0xff;
    return ai_test_line_of_sight(&from, none, &to, none, 0, true, ignore_a, ignore_b, false, true, 0, 0);
}

// The bot's eye standing (crouched false) or crouched at a spot on the ground, as the AI estimates it.
static void bot_eye_at(long unit_index, const real_point3d &spot, bool crouched, real_point3d *eye)
{
    biped_estimate_camera_position(unit_index, crouched ? 2 : 1, false, &spot, 0, 0, 0, eye);
}

// How a spot stands against the threats: the cover class against the main one (threats[0]), and how many of the
// others can see it standing.
static int bot_post_cover(long my_unit, const real_point3d &spot, const s_bot_threat *threats, int threat_count,
    int *exposed_to_others, bool *sees_main)
{
    *exposed_to_others = 0;
    *sees_main = false;
    if (threat_count <= 0)
        return _bot_cover_open;
    real_point3d stand, crouch;
    bot_eye_at(my_unit, spot, false, &stand);
    bot_eye_at(my_unit, spot, true, &crouch);
    int cover = _bot_cover_open;
    for (int i = 0; i < threat_count; i++) {
        short standing = bot_sight_class(stand, threats[i].head, my_unit, threats[i].unit_index);
        if (i == 0) {
            *sees_main = standing <= 1;
            short crouching = bot_sight_class(crouch, threats[i].head, my_unit, threats[i].unit_index);
            if (crouching >= 2)
                cover = standing <= 1 ? _bot_cover_peek : _bot_cover_hidden;
        } else if (standing <= 1) {
            (*exposed_to_others)++;
        }
    }
    return cover;
}

// Whether a squadmate stands on or has taken a spot (or is on its way to one close to it).
static bool bot_post_taken(long user_index, long my_unit, const real_point3d &spot, float radius)
{
    for (long other = 0; other < 4; other++) {
        if (other == user_index || !g_brains[other].active || !g_brains[other].post_valid ||
            g_brains[other].unit_index == NONE)
            continue;
        if (dist3(g_brains[other].post_pos, spot) < radius)
            return true;
    }
    c_player_in_game_iterator iterator;
    iterator.begin();
    while (iterator.next()) {
        player_datum *player = iterator.get_datum();
        if (player->unit_index == NONE || player->unit_index == my_unit)
            continue;
        unit_datum *unit = bot_unit(player->unit_index);
        if (bot_unit_alive(unit) && dist3(unit->object.position, spot) < radius * 0.8f)
            return true;
    }
    return false;
}

static bool bot_post_discarded(const s_bot_brain &brain, const real_point3d &spot, long now)
{
    for (int i = 0; i < BOT_DISCARD_MAX; i++)
        if (now < brain.discard_until[i] && dist3(brain.discard_pos[i], spot) < 1.0f)
            return true;
    return false;
}

static void bot_post_discard(s_bot_brain &brain, const real_point3d &spot, long now, long ticks)
{
    int slot = brain.discard_head;
    brain.discard_head = (brain.discard_head + 1) % BOT_DISCARD_MAX;
    brain.discard_pos[slot] = spot;
    brain.discard_until[slot] = now + ticks;
}

// What the bot wants of a post.
struct s_bot_post_wish {
    int mode;                 // e_bot_mode
    real_point3d anchor;      // where it looks for a post from (where it is)
    float leash;              // how far from the anchor it may go for one
    bool has_squad;           // somebody to keep within reach of (the human leader)
    real_point3d squad;       // where they are
    float squad_far;          // further from them than this costs (it may still go, for a good enough post)
    int flank;                // -1/1 to take opposite sides of the squad firing line
    float crowd;              // how near them it should not stand (their own space)
    bool has_focus;           // a fight to be at a distance from
    real_point3d focus;       // where the fight is (the main threat)
    float ideal;              // the distance from it to stand at
    float near_limit;         // nearer than this to it is too near
};

struct s_bot_post_candidate {
    long index;
    float score;
};

// Picks a post (or none). Returns its index in g_posts and its cover class, NONE when nothing suits.
static long bot_post_choose(long user_index, s_bot_brain &brain, long my_unit, const real_point3d &my_pos,
    const s_bot_post_wish &wish, const s_bot_threat *threats, int threat_count, long now, int *cover_out)
{
    // 1. A cheap score for every post in reach: the distances alone.
    enum { k_candidates = 14 };
    s_bot_post_candidate list[k_candidates];
    int list_count = 0;
    const float reach = wish.leash + 6.0f;
    for (long i = 0; i < g_post_count; i++) {
        const real_point3d &p = g_posts[i].point;
        float from_anchor = dist3(p, wish.anchor);
        if (from_anchor > reach)
            continue;
        if (fabsf(p.z - wish.anchor.z) > 6.0f && fabsf(p.z - my_pos.z) > 6.0f)
            continue;
        float score = 0.0f;
        if (from_anchor > wish.leash)
            score += (from_anchor - wish.leash) * 3.0f;
        // Within reach of the squad, but not in the leader's space (the AI's leader distance).
        if (wish.has_squad) {
            float from_squad = dist3(p, wish.squad);
            if (wish.flank && wish.has_focus) {
                const float x = wish.focus.x - wish.squad.x, y = wish.focus.y - wish.squad.y;
                const float length = sqrtf(x*x + y*y);
                if (length > 3.0f) {
                    const float side = (x*(p.y - wish.squad.y) - y*(p.x - wish.squad.x)) / length;
                    score += fabsf(side - wish.flank * 5.0f) * 0.9f;
                }
            }
            if (from_squad > wish.squad_far)
                score += (from_squad - wish.squad_far) * 0.8f;
            else if (from_squad < wish.crowd)
                score += (wish.crowd - from_squad) * 2.0f;
        }
        // A walk to get there.
        float walk = dist3(p, my_pos);
        score += walk * (wish.mode == _bot_mode_recover ? 0.6f : 0.25f);
        if (wish.has_focus) {
            float d = dist3(p, wish.focus);
            if (wish.mode == _bot_mode_recover)
                score -= clampf(d, 0.0f, 25.0f) * 0.25f; // away from it
            else
                score += fabsf(d - wish.ideal) * 0.35f;
            if (d < wish.near_limit)
                score += (wish.near_limit - d) * 4.0f;
        }
        // The one it has: changing costs something.
        if (brain.post_valid && brain.post_index == i)
            score -= 3.0f;
        // Room around it (a firing position only takes one).
        if (list_count == k_candidates) {
            int worst = 0;
            for (int c = 1; c < k_candidates; c++)
                if (list[c].score > list[worst].score)
                    worst = c;
            if (score >= list[worst].score)
                continue;
            list[worst].index = i;
            list[worst].score = score;
        } else {
            list[list_count].index = i;
            list[list_count].score = score;
            list_count++;
        }
    }
    // 2. The best few by cover (the costly part), skipping the taken, the discarded and the dangerous.
    long best = NONE;
    float best_score = 1e30f;
    int best_cover = _bot_cover_open;
    int tested = 0;
    for (int pass = 0; pass < list_count && tested < 8; pass++) {
        int pick = -1;
        for (int c = 0; c < list_count; c++)
            if (list[c].index != NONE && (pick < 0 || list[c].score < list[pick].score))
                pick = c;
        if (pick < 0)
            break;
        long index = list[pick].index;
        float score = list[pick].score;
        list[pick].index = NONE;
        const real_point3d &p = g_posts[index].point;
        if (bot_post_taken(user_index, my_unit, p, 2.5f) || bot_post_discarded(brain, p, now))
            continue;
        bool in_danger = false;
        for (int h = 0; h < g_hazard_count; h++)
            if (dist2d(g_hazards[h].pos, p) < g_hazards[h].radius + 0.5f)
                in_danger = true;
        if (in_danger)
            continue;
        tested++;
        int others = 0;
        bool sees_main = false;
        int cover = bot_post_cover(my_unit, p, threats, threat_count, &others, &sees_main);
        if (threat_count > 0) {
            switch (wish.mode) {
            case _bot_mode_recover:
                score += cover == _bot_cover_hidden ? -12.0f : (cover == _bot_cover_peek ? -7.0f : 10.0f);
                score += others * 4.0f;
                break;
            case _bot_mode_fight:
                // To fight from: in sight of the target standing, hidden crouched best of all.
                if (cover == _bot_cover_peek)
                    score -= 10.0f + brain.character.patient * 2.0f;
                else if (sees_main)
                    score -= 4.0f + brain.character.bold * 2.0f;
                else
                    score += 6.0f; // no shot from there
                score += others * 2.5f;
                break;
            default:
                // Holding: cover from where they are coming from.
                if (cover == _bot_cover_peek)
                    score -= 6.0f;
                else if (cover == _bot_cover_hidden)
                    score -= 2.0f;
                score += others * 1.5f;
                break;
            }
        }
        if (score < best_score) {
            best_score = score;
            best = index;
            best_cover = cover;
        }
    }
    *cover_out = best_cover;
    return best;
}
