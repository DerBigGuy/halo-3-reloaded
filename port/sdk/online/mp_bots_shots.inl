// port/sdk/online/mp_bots_shots.inl: what every player in a match fires, and what lands.
//
// The game numbers each shot a player's weapon fires (game_engine_notify_shot_fired) and keeps the last eight on
// the player, with the kind of shot. The damage a shot does carries its number, and the game's damage code tells
// this file when one lands on a player (port_bot_shot_landed, called from objects/damage.cpp). Reading only:
// nothing here changes the game. Kept on the machine hosting the match (elsewhere not every shot is made), for
//   - the play recorder: one record a shot (who, with what, at whom, how far, how far off, whether it landed),
//   - the telemetry summary: shots and hits by kind of weapon, for the player and for the bots,
//   - the bots themselves: a bot's own recent hit rate, which its aim is held under (bot_hand_* in mp_bots.cpp).

#define BOT_SHOT_OPEN 64          // shots one player can have out at once
#define BOT_SHOT_KINDS 64         // the game's kinds of shot (damage reporting types)
#define BOT_SHOT_OPEN_TICKS 60    // a shot that has landed on nobody two seconds on has missed

#pragma pack(push, 1)
struct s_rec_shot {               // type 5: a shot from a player's weapon, written once it has landed or missed
    unsigned char type;
    unsigned char abs;            // who fired
    unsigned char state;          // 1 landed on a player, 2 that player was an enemy, 4 the firer is a bot,
                                  // 8 zoomed, 16 in a vehicle, 32 enemy in sight, 64 crouched, 128 incomplete
    signed char victim;           // who it landed on (-1: nobody)
    long tick;                    // when it was fired
    unsigned short weapon_def;    // what the firer held (0xFFFF none)
    unsigned char kind;           // the game's own number for the kind of shot (its damage reporting type)
    signed char target;           // the enemy nearest the firer's crosshair then (-1: none within 25 degrees)
    unsigned short dist;          // to that enemy, 1/50 world unit (0xFFFF none)
    unsigned char err;            // crosshair to that enemy's chest, 1/10 degree (255 none)
    unsigned char target_speed;   // that enemy's movement across the firer's view, 1/20 world unit a second
    unsigned char firer_speed;    // 1/20 world unit a second
    unsigned char landed_after;   // ticks from firing to landing
};
#pragma pack(pop)

struct s_bot_shot {
    bool open;
    unsigned short id;
    s_rec_shot rec;
};

// A shot that landed in the very tick it was fired, before the once-a-tick look at the players' shots had met it.
#define BOT_SHOT_EARLY 16
struct s_bot_shot_early {
    bool waiting;
    unsigned short id;
    signed char victim;
    bool enemy;
    long tick;
};

struct s_bot_shots {
    bool active;                  // a round is being counted
    bool valid;                   // the counts below are of the last round counted (kept after it ends)
    long last_tick;
    long seen_time[16];           // the newest shot of each player already counted
    bool bot[16];
    int next[16];
    s_bot_shot open[16][BOT_SHOT_OPEN];
    s_bot_shot_early early[16][BOT_SHOT_EARLY];
    int early_next[16];
    unsigned long fired[16][BOT_SHOT_KINDS];
    unsigned long landed[16][BOT_SHOT_KINDS]; // on an enemy
    unsigned long fired_all[16], landed_all[16];
    unsigned long fired_aimed[16], landed_aimed[16]; // those fired with an enemy in sight near the crosshair
    long log_tick;
};
static s_bot_shots g_shots;

// (The play recorder's side, further down this file's includer.)
static void rec_shot_weapon(long weapon_index);
static void rec_shot_write(const s_rec_shot &rec);

// Low four bits are the match slot. Retain the game's 16-bit shot identifier even
// when the projectile and the damage credit arrive on different updates.
static inline int bot_shot_diag_id(const s_bot_shot &shot)
{
    // Visibility alone can describe an enemy up to 25 degrees away. The error
    // byte is rounded down, so 10 includes observations outside one degree.
    const bool near_aim = shot.rec.target >= 0 && (shot.rec.state & 32) && shot.rec.err < 10;
    return (1 << 24) | ((int)shot.id << 8) | (near_aim ? 32 : 0) |
           ((shot.rec.state & 4) ? 16 : 0) | (shot.rec.abs & 15);
}

static void bot_shot_close(s_bot_shot &shot)
{
    if (!shot.open)
        return;
    shot.open = false;
    auto r = shot.rec;
    // A round can end (or the bounded open list can wrap) while a projectile is
    // still in flight. Preserve this as an incomplete observation, never a miss.
    if (!(r.state & 1) && g_shots.last_tick - r.tick < BOT_SHOT_OPEN_TICKS)
        r.state |= 128;
    PD_EVENT(PD_RESOLUTION, bot_shot_diag_id(shot), r.kind, r.state, r.victim);
    if (!(r.state & 4) && (r.kind == 11 || r.kind == 12 || r.kind == 14 || r.kind == 15))
        hit_evidence::record(10, r.tick, (short)shot.id, -1, hit_evidence::resolution{
            r.abs, r.kind, r.victim, r.state, r.landed_after});
    rec_shot_write(r);
}

static void bot_shots_close_all(void)
{
    for (int a = 0; a < 16; a++)
        for (int i = 0; i < BOT_SHOT_OPEN; i++)
            bot_shot_close(g_shots.open[a][i]);
}

// "botsim ACC p=<player> bot=<0|1> k=<kind>:<fired>/<landed> ...": every player's count so far.
static void bot_shots_log(long now_tick)
{
    for (int a = 0; a < 16; a++) {
        if (g_shots.fired_all[a] == 0)
            continue;
        char line[400];
        csnzprintf(line, sizeof(line), "botsim ACC t=%ld p=%d bot=%d all=%lu/%lu k=", now_tick, a,
            g_shots.bot[a] ? 1 : 0, g_shots.fired_all[a], g_shots.landed_all[a]);
        unsigned int len = (unsigned int)strlen(line);
        for (int k = 0; k < BOT_SHOT_KINDS && len + 40 < sizeof(line); k++) {
            if (g_shots.fired[a][k] == 0)
                continue;
            csnzprintf(line + len, (unsigned int)sizeof(line) - len, "%d:%lu/%lu,", k, g_shots.fired[a][k],
                g_shots.landed[a][k]);
            len += (unsigned int)strlen(line + len);
        }
        if (len + 2 <= sizeof(line)) {
            line[len] = '\n';
            line[len + 1] = 0;
            bot_tele_out(line);
        }
    }
}

// A shot has done damage to a player: mark it, count it, and write it out.
static void bot_shot_mark_landed(s_bot_shot &shot, long victim_abs, bool enemy, long landed_tick)
{
    shot.rec.state |= (unsigned char)(1 | (enemy ? 2 : 0));
    shot.rec.victim = (signed char)victim_abs;
    shot.rec.landed_after = (unsigned char)clampf((float)(landed_tick - shot.rec.tick), 0.0f, 255.0f);
    PD_ADD(PM_HITS, 1);
    PD_EVENT(PD_DAMAGE, bot_shot_diag_id(shot), victim_abs, shot.rec.kind, shot.rec.landed_after);
    if (enemy) {
        g_shots.landed[shot.rec.abs & 15][shot.rec.kind & (BOT_SHOT_KINDS - 1)]++;
        g_shots.landed_all[shot.rec.abs & 15]++;
        if (shot.rec.state & 32)
            g_shots.landed_aimed[shot.rec.abs & 15]++;
    }
    bot_shot_close(shot);
}

static void bot_shot_context(s_bot_shot &shot, s_data_array *players, player_datum *pl, bool team_game);

static void bot_shot_fired(s_data_array *players, player_datum *pl, long abs, const s_player_shot_info &info, bool team_game)
{
    unsigned char kind = (unsigned char)((info.flags >> 2) & (BOT_SHOT_KINDS - 1));
    bool is_bot = port_is_virtual_bot_player_id(&pl->player_identifier);
    g_shots.bot[abs] = is_bot;
    g_shots.fired[abs][kind]++;
    g_shots.fired_all[abs]++;

    s_bot_shot &shot = g_shots.open[abs][g_shots.next[abs]];
    g_shots.next[abs] = (g_shots.next[abs] + 1) % BOT_SHOT_OPEN;
    bot_shot_close(shot); // The older observation may still be in flight.
    memset(&shot, 0, sizeof(shot));
    shot.open = true;
    shot.id = info.identifier;
    s_rec_shot &rec = shot.rec;
    rec.type = 5;
    rec.abs = (unsigned char)abs;
    rec.state = (unsigned char)(is_bot ? 4 : 0);
    rec.victim = -1;
    rec.tick = info.time;
    rec.weapon_def = 0xFFFF;
    rec.kind = kind;
    rec.target = -1;
    rec.dist = 0xFFFF;
    rec.err = 255;
    bot_shot_context(shot, players, pl, team_game);
    PD_ADD(PM_SHOTS, 1);
    PD_EVENT(PD_WEAPON, bot_shot_diag_id(shot), kind, rec.target, rec.err);
    for (int i = 0; i < BOT_SHOT_EARLY; i++) {
        s_bot_shot_early &early = g_shots.early[abs][i];
        if (early.waiting && early.id == shot.id && info.time - early.tick <= 2 && early.tick - info.time <= 2) {
            early.waiting = false;
            bot_shot_mark_landed(shot, early.victim, early.enemy, early.tick);
            break;
        }
    }
}

// What the firer was doing and who the crosshair was nearest to, as the shot left.
static void bot_shot_context(s_bot_shot &shot, s_data_array *players, player_datum *pl, bool team_game)
{
    s_rec_shot &rec = shot.rec;
    const unit_datum *unit = (pl->unit_index != NONE)
        ? (const unit_datum *)object_try_and_get_unsafe_and_verify_type(pl->unit_index, _object_mask_unit) : 0;
    if (!unit)
        return;
    signed char slot = unit->unit.current_weapon_set.weapon_indices[0];
    long weapon_index = (slot >= 0 && slot < 4) ? unit->unit.weapon_object_indices[slot] : NONE;
    const object_datum *weapon = (weapon_index != NONE)
        ? (const object_datum *)object_try_and_get_unsafe_and_verify_type(weapon_index, _object_mask_weapon) : 0;
    if (weapon) {
        rec.weapon_def = (unsigned short)(weapon->definition_index & 0xFFFF);
        rec_shot_weapon(weapon_index);
    }
    bool riding = (unit->object.parent_object_index != NONE);
    real_point3d pos = unit->object.position;
    if (riding)
        object_get_origin(pl->unit_index, &pos);
    real_point3d eye = { pos.x, pos.y, pos.z + 0.6f };
    const real_vector3d my_vel = unit->object.translational_velocity;
    rec.state |= (unsigned char)((unit->unit.zoom_level >= 0 ? 8 : 0) | (riding ? 16 : 0) |
        (unit->unit.crouch_amount > 0.5f && !riding ? 64 : 0));
    rec.firer_speed = (unsigned char)clampf(sqrtf(my_vel.i * my_vel.i + my_vel.j * my_vel.j + my_vel.k * my_vel.k) * 20.0f,
        0.0f, 255.0f);

    // The enemy the crosshair was nearest to.
    real_vector3d aim = unit->unit.desired_aiming_vector;
    float aim_len = sqrtf(aim.i * aim.i + aim.j * aim.j + aim.k * aim.k);
    if (aim_len < 0.5f)
        return;
    float best_cos = 0.9063f; // 25 degrees
    long best_abs = NONE, best_unit = NONE;
    real_point3d best_chest = pos;
    real_vector3d best_vel = my_vel;
    float best_dist = 0.0f;
    c_data_iterator<player_datum> it;
    it.begin(players);
    while (it.next()) {
        player_datum *other = it.get_datum();
        long other_abs = it.get_index() & 0xFFFF;
        if (!other || other == pl || (other->flags & 2) != 0 || other_abs >= 16 || other->unit_index == NONE ||
            !is_enemy_player(pl, other, team_game))
            continue;
        const unit_datum *eu = (const unit_datum *)object_try_and_get_unsafe_and_verify_type(other->unit_index, _object_mask_unit);
        if (!eu)
            continue;
        real_point3d chest = eu->object.position;
        if (eu->object.parent_object_index != NONE)
            object_get_origin(other->unit_index, &chest);
        chest.z += 0.4f;
        float dx = chest.x - eye.x, dy = chest.y - eye.y, dz = chest.z - eye.z;
        float d = sqrtf(dx * dx + dy * dy + dz * dz);
        if (d < 0.05f)
            continue;
        float c = (dx * aim.i + dy * aim.j + dz * aim.k) / (d * aim_len);
        if (c > best_cos) {
            best_cos = c;
            best_abs = other_abs;
            best_unit = other->unit_index;
            best_chest = chest;
            best_vel = eu->object.translational_velocity;
            best_dist = d;
        }
    }
    if (best_abs == NONE)
        return;
    rec.target = (signed char)best_abs;
    rec.dist = (unsigned short)clampf(best_dist * 50.0f, 0.0f, 65534.0f);
    rec.err = (unsigned char)clampf(acosf(clampf(best_cos, -1.0f, 1.0f)) * (1800.0f / k_pi), 0.0f, 254.0f);
    {
        // How fast they cross the view: their movement against the firer's, less the part along the line between.
        float dx = (best_chest.x - eye.x) / best_dist, dy = (best_chest.y - eye.y) / best_dist, dz = (best_chest.z - eye.z) / best_dist;
        float vx = best_vel.i - my_vel.i, vy = best_vel.j - my_vel.j, vz = best_vel.k - my_vel.k;
        float along = vx * dx + vy * dy + vz * dz;
        vx -= dx * along;
        vy -= dy * along;
        vz -= dz * along;
        rec.target_speed = (unsigned char)clampf(sqrtf(vx * vx + vy * vy + vz * vz) * 20.0f, 0.0f, 255.0f);
    }
    if (bot_has_los(eye, best_chest, pl->unit_index, best_unit)) {
        rec.state |= 32;
        g_shots.fired_aimed[rec.abs & 15]++;
    }
    if (!(rec.state & 4) && (rec.kind == 11 || rec.kind == 12 || rec.kind == 14 || rec.kind == 15)) {
        hit_evidence::record(6, rec.tick, (short)shot.id, -1, hit_evidence::context{
            (int)rec.abs, rec.kind, (int)best_abs, (int)best_unit, rec.state, {eye.x, eye.y, eye.z}, {aim.i, aim.j, aim.k},
            {my_vel.i, my_vel.j, my_vel.k}, {best_chest.x, best_chest.y, best_chest.z},
            {best_vel.i, best_vel.j, best_vel.k}});
    }
}

// From the game's damage code: the shot `id` of player `owner` has done damage to player `victim`'s body or vehicle.
static void bot_shot_landed(long owner_handle, long victim_handle, unsigned short id)
{
    long owner_abs = owner_handle & 0xFFFF, victim_abs = victim_handle & 0xFFFF;
    if (!g_shots.active || owner_abs >= 16 || victim_abs >= 16 || owner_abs == victim_abs)
        return;
    s_data_array *players = tls_player_data();
    if (!players || !players->data)
        return;
    const player_datum *owner = (const player_datum *)datum_try_and_get_absolute(players, owner_abs);
    const player_datum *victim = (const player_datum *)datum_try_and_get_absolute(players, victim_abs);
    if (!owner || !victim)
        return;
    bool enemy = is_enemy_player(owner, victim, game_engine_has_teams());
    long now_tick = game_time_get();
    for (int i = 0; i < BOT_SHOT_OPEN; i++) {
        s_bot_shot &shot = g_shots.open[owner_abs][i];
        if (shot.open && shot.id == id) {
            bot_shot_mark_landed(shot, victim_abs, enemy, now_tick);
            return;
        }
    }
    // Not met yet: fired this very tick. Keep the landing for when the shot is met (once: a shotgun's pellets
    // share a number).
    bool fresh = false;
    for (int i = 0; i < 8; i++)
        if (owner->shots[i].identifier == id && owner->shots[i].time > g_shots.seen_time[owner_abs])
            fresh = true;
    if (!fresh)
        return;
    for (int i = 0; i < BOT_SHOT_EARLY; i++)
        if (g_shots.early[owner_abs][i].waiting && g_shots.early[owner_abs][i].id == id)
            return;
    s_bot_shot_early &early = g_shots.early[owner_abs][g_shots.early_next[owner_abs]];
    g_shots.early_next[owner_abs] = (g_shots.early_next[owner_abs] + 1) % BOT_SHOT_EARLY;
    early.waiting = true;
    early.id = id;
    early.victim = (signed char)victim_abs;
    early.enemy = enemy;
    early.tick = now_tick;
}

// Once a tick, after the play recorder and the telemetry summary have had theirs.
static void bot_shots_tick(bool authority)
{
    bool playing = authority && !game_is_ui_shell() && tls_game_globals()->options.game_playback == 0 &&
        game_engine_running() && game_engine_in_round() && game_engine_globals;
    s_data_array *players = playing ? tls_player_data() : 0;
    if (!players || !players->data) {
        if (g_shots.active) {
            // Shared diagnostics can run without Full Recording, which otherwise closes these.
            if (port_diag_enabled()) bot_shots_close_all();
            g_shots.active = false;
            if (bot_tele_on())
                bot_shots_log(g_shots.last_tick);
        }
        return;
    }
    long now_tick = game_time_get();
    if (!g_shots.active || now_tick < g_shots.last_tick) {
        memset(&g_shots, 0, sizeof(g_shots));
        g_shots.active = true;
        g_shots.valid = true;
        for (int a = 0; a < 16; a++)
            g_shots.seen_time[a] = now_tick - 1;
        g_shots.log_tick = now_tick + 900;
    } else if (now_tick == g_shots.last_tick) {
        return;
    }
    g_shots.last_tick = now_tick;

    bool team_game = game_engine_has_teams();
    c_data_iterator<player_datum> it;
    it.begin(players);
    while (it.next()) {
        player_datum *pl = it.get_datum();
        long abs = it.get_index() & 0xFFFF;
        if (!pl || abs >= 16 || (pl->flags & 2) != 0)
            continue;
        long newest = g_shots.seen_time[abs];
        for (int i = 0; i < 8; i++) {
            const s_player_shot_info &info = pl->shots[i];
            if (info.identifier == 0xFFFF || info.time <= g_shots.seen_time[abs])
                continue;
            if (info.time > newest)
                newest = info.time;
            bot_shot_fired(players, pl, abs, info, team_game);
        }
        g_shots.seen_time[abs] = newest;
    }
    for (int a = 0; a < 16; a++) {
        for (int i = 0; i < BOT_SHOT_OPEN; i++) {
            s_bot_shot &shot = g_shots.open[a][i];
            if (shot.open && now_tick - shot.rec.tick >= BOT_SHOT_OPEN_TICKS)
                bot_shot_close(shot);
        }
    }
    if (now_tick >= g_shots.log_tick) {
        g_shots.log_tick = now_tick + 900;
        if (bot_tele_on())
            bot_shots_log(now_tick);
    }
}

// ---- The hand (k_bot_hand in mp_bots.cpp): a bot's own count of its shots, and what it does about it ----

// Which of the hand's classes a weapon falls in (-1: none: explosives, charged shots, shotguns, melee).
static int bot_hand_class(const s_bot_weapon_use &use, bool melee_only)
{
    if (!use.valid || melee_only || use.melee_only || use.explosive || use.charge_kind != 0)
        return -1;
    if (use.headshot_through_shields)
        return _bot_hand_sniper;
    if (use.automatic)
        return _bot_hand_auto;
    return use.headshot_capable ? _bot_hand_rifle : -1;
}

// Roughly bell-shaped, about -2.4..2.4, mostly inside 1.
static float bot_hand_bell(void)
{
    return (bot_rand_signed() + bot_rand_signed() + bot_rand_signed()) * 0.8f;
}

// A bot's count of its own recent shots, kept from one life to the next (its brain is not).
struct s_bot_hand_count {
    float loose[k_bot_hand_classes];   // how much looser or steadier than usual its hand is, by class of weapon
    float fired[k_bot_hand_classes];   // its recent shots with that class, older ones counting for less
    float landed[k_bot_hand_classes];  // ... and those of them that landed on an enemy
    unsigned long seen_fired, seen_landed; // the shot counter's totals already taken in
};
static s_bot_hand_count g_bot_hand_counts[16];

// Take in what the shot counter has for this bot since last tick, and loosen or steady its hand with the weapon
// in its hands: looser while it lands more of its recent shots than its tier's share, steadier while it lands
// well under. Slowly: a few percent a shot. Only shots fired with an enemy in sight near the crosshair count, the
// same shots people's share was measured on. Returns how loose its hand is with this weapon (1: as usual).
static float bot_hand_count(int skill_tier, long abs, int hand_class, const s_bot_hand &hand)
{
    if (abs < 0 || abs >= 16)
        return 1.0f;
    s_bot_hand_count &count = g_bot_hand_counts[abs];
    float *usual = g_bot_hand_usual[skill_tier & 3];
    for (int c = 0; c < k_bot_hand_classes; c++)
        if (count.loose[c] <= 0.0f)
            count.loose[c] = usual[c];
    float loose = (hand_class >= 0) ? count.loose[hand_class] : 1.0f;
    if (!g_shots.active)
        return loose;
    unsigned long fired = g_shots.fired_aimed[abs], landed = g_shots.landed_aimed[abs];
    unsigned long new_fired = fired - count.seen_fired, new_landed = landed - count.seen_landed;
    bool began_again = (fired < count.seen_fired || landed < count.seen_landed || new_fired > 60);
    count.seen_fired = fired;
    count.seen_landed = landed;
    if (began_again || hand_class < 0 || (new_fired == 0 && new_landed == 0))
        return loose;
    count.landed[hand_class] += (float)new_landed;
    for (unsigned long i = 0; i < new_fired; i++) {
        count.fired[hand_class] = count.fired[hand_class] * 0.97f + 1.0f;
        count.landed[hand_class] *= 0.97f;
        if (count.fired[hand_class] < 10.0f)
            continue; // too few shots to say
        float rate = count.landed[hand_class] / count.fired[hand_class];
        // (Each bot's own share is a little over or under its tier's, so that they do not all shoot alike.)
        float own = ((float)((abs * 7) % 5) - 2.0f) * 0.015f;
        // (With a character, its own ability and today's form instead: four hundredths either side at most.)
        if (g_char[abs & 15].set && !bot_ab_off(abs, k_bot_ab_character)) {
            s_bot_temper tp;
            bot_char_temper((int)abs, &tp);
            own = 0.04f * tp.ability;
        }
        float over = clampf(rate - (hand.cap[hand_class] + own - 0.03f), -0.3f, 0.3f);
        count.loose[hand_class] = clampf(count.loose[hand_class] * (1.0f + 0.15f * over),
            k_bot_hand_loose_min, k_bot_hand_loose_max);
        usual[hand_class] += (count.loose[hand_class] - usual[hand_class]) * 0.01f;
    }
    return count.loose[hand_class];
}
