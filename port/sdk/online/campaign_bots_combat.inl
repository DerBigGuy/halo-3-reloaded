// port/sdk/online/campaign_bots_combat.inl: grenades, weapons and aim assist (included by campaign_bots.cpp).
// Brought over from Halo 3 Reloaded's bots (mp_bots_combat.inl, mp_bots.cpp), turned from other players to the
// Covenant.

// ---------------------------------------------------------------------------------------------------------------------
// Grenades: what each kind does, read from its tags (Halo 3 Reloaded's bot_grenade_info)

enum e_bot_grenade_kind {
    _bot_grenade_frag,
    _bot_grenade_plasma,
};

struct s_bot_grenade_info {
    bool valid;
    int kind;
    float speed;
    float gravity_scale;
    float radius;      // its blast
    bool sticky;
};

static s_bot_grenade_info bot_grenade_info(short slot)
{
    s_bot_grenade_info info;
    memset(&info, 0, sizeof(info));
    info.kind = _bot_grenade_frag;
    info.speed = 8.2f;
    info.gravity_scale = 1.0f;
    info.radius = 2.6f;
    if (slot < 0 || slot >= 4 || !global_game_globals || slot >= global_game_globals->grenades.count())
        return info;
    const s_grenade_definition *grenade = &((const s_grenade_definition *)global_game_globals->grenades.address)[slot];
    if (grenade->projectile.index == NONE)
        return info;
    const projectile_definition *projectile = (const projectile_definition *)tag_get('proj', grenade->projectile.index);
    if (!projectile)
        return info;
    info.valid = true;
    float speed = projectile->initial_velocity;
    if (!(speed > 0.5f && speed < 100.0f))
        speed = projectile->single_player_velocity;
    info.speed = clampf(speed > 0.5f && speed < 100.0f ? speed : 8.2f, 5.5f, 14.0f);
    info.gravity_scale = (projectile->air_gravity_scale > 0.05f && projectile->air_gravity_scale < 5.0f)
        ? projectile->air_gravity_scale : 1.0f;
    if (projectile->detonation_damage.index != NONE) {
        const s_damage_effect_definition *damage =
            (const s_damage_effect_definition *)tag_get('jpt!', projectile->detonation_damage.index);
        if (damage && damage->radius.upper > 0.5f && damage->radius.upper < 15.0f)
            info.radius = damage->radius.upper;
    }
    // A plasma grenade sticks (its material responses attach it: response 3).
    if (projectile->responses.count > 0 && projectile->responses.address) {
        long count = projectile->responses.count < 128 ? projectile->responses.count : 128;
        const unsigned char *base = (const unsigned char *)projectile->responses.address;
        for (long i = 0; i < count; i++) {
            const s_projectile_material_response_definition *response =
                (const s_projectile_material_response_definition *)(base + i * 64);
            if (response->response == 3 || response->potential_response == 3)
                info.sticky = true;
        }
    }
    if (info.sticky)
        info.kind = _bot_grenade_plasma;
    return info;
}

// The grenade slot to use: a plasma to stick a big one, a frag otherwise (it bounces into cover and groups).
static short bot_pick_grenade(const unit_datum *me, bool want_sticky, s_bot_grenade_info *info_out)
{
    short best = -1;
    int best_rank = 99;
    for (short slot = 0; slot < 4; slot++) {
        if (me->unit.grenade_counts[slot] <= 0)
            continue;
        s_bot_grenade_info info = bot_grenade_info(slot);
        int rank = (info.sticky == want_sticky) ? 0 : 1;
        if (rank < best_rank) {
            best_rank = rank;
            best = slot;
            *info_out = info;
        }
    }
    return best;
}

// A real throw: the arc the game itself works out for a thrown projectile (projectile_aim_ballistic).
static bool bot_grenade_arc(const s_bot_grenade_info &info, const real_point3d &origin, const real_point3d &target,
    long my_unit, float *yaw_out, float *pitch_out)
{
    real_vector3d aim = { 1.0f, 0.0f, 0.0f };
    float minimum_speed = 0.0f, speed = 0.0f, time = 0.0f;
    bool ok = projectile_aim_ballistic(info.speed, info.gravity_scale, &origin, &target, &minimum_speed, 0, 0, false, &aim,
        &speed, &time, 0, 0, 0);
    if (!ok && minimum_speed > 0.5f && minimum_speed <= info.speed * 1.12f)
        ok = projectile_aim_ballistic(minimum_speed + 0.05f, info.gravity_scale, &origin, &target, 0, 0, 0, false, &aim,
            &speed, &time, 0, 0, 0);
    if (!ok)
        return false;
    float horizontal = sqrtf(aim.i * aim.i + aim.j * aim.j);
    if (horizontal < 0.001f)
        return false;
    float pitch = atan2f(aim.k, horizontal);
    if (pitch < -1.15f || pitch > 1.15f)
        return false;
    // The arc must be open most of the way (as the AI checks its throws): one that meets the cover in front of it
    // comes back down at its own feet.
    if (time > 0.0f && speed > 0.0f) {
        float gravity = global_gravity_get() * info.gravity_scale;
        real_point3d last = origin;
        for (int i = 1; i <= 6; i++) {
            float t = time * 0.85f * (float)i / 6.0f;
            real_point3d at = { origin.x + aim.i * speed * t, origin.y + aim.j * speed * t,
                origin.z + aim.k * speed * t - 0.5f * gravity * t * t };
            if (!bot_clear_line(last, at, my_unit, NONE))
                return false;
            last = at;
        }
    }
    *yaw_out = wrap_yaw(atan2f(aim.j, aim.i));
    *pitch_out = pitch;
    return true;
}

// Enemies within `radius` of a point (the ones a grenade there would catch).
static int bot_enemies_near(const real_point3d &point, float radius, e_game_team my_team)
{
    int count = 0;
    c_object_iterator<unit_datum> iterator;
    iterator.begin(_object_mask_unit, 0);
    while (iterator.next()) {
        unit_datum *unit = iterator.get_datum();
        if (!bot_unit_alive(unit) || unit->unit.player_index != NONE || unit->object.parent_object_index != NONE ||
            !bot_is_enemy_team(my_team, unit->unit.team))
            continue;
        if (dist3(unit->object.position, point) < radius)
            count++;
    }
    return count;
}

// No friend (a player, or the bot itself) where a grenade would go off.
static bool bot_grenade_safe(const real_point3d &land, float radius)
{
    c_player_in_game_iterator iterator;
    iterator.begin();
    while (iterator.next()) {
        player_datum *player = iterator.get_datum();
        unit_datum *unit = bot_unit(player->unit_index);
        if (bot_unit_alive(unit) && dist3(unit->object.position, land) < radius + 1.5f)
            return false;
    }
    return true;
}

// A big one: worth a sticky (a Brute chieftain, a Hunter, anything with that much to it, or a vehicle).
static bool bot_unit_is_big(const unit_datum *unit)
{
    if (unit->object.object_type == _object_type_vehicle)
        return true;
    return unit->object.maximum_body_vitality + unit->object.maximum_shield_vitality >= 300.0f;
}

// ---------------------------------------------------------------------------------------------------------------------
// Weapons: how much one is worth, and how full it is

static float bot_weapon_fullness(const weapon_datum *weapon)
{
    const weapon_definition *wd = (const weapon_definition *)tag_get('weap', weapon->item.object.definition_index);
    if (!wd)
        return 0.0f;
    if (wd->magazines.count() > 0) {
        const s_weapon_magazine_definition *magazine = wd->magazines.begin();
        float most = (float)(magazine->rounds_loaded_maximum + magazine->rounds_inventory_maximum);
        if (most < 1.0f)
            return 1.0f;
        return clampf((float)(weapon->magazines[0].rounds_loaded + weapon->magazines[0].rounds_inventory) / most, 0.0f, 1.0f);
    }
    // A Covenant energy weapon: its battery.
    return clampf(1.0f - weapon->age, 0.0f, 1.0f);
}

// What a weapon is worth to a bot, 0..1: its kind (a scope and a blast count for most) and how full it is.
static float bot_weapon_worth(long definition_index, float fullness)
{
    s_bot_weapon use;
    bot_weapon_read(definition_index, &use);
    if (!use.valid)
        return 0.0f;
    float worth = 0.45f;
    if (use.zoomed)
        worth += 0.15f;
    if (use.explosive)
        worth += 0.25f;
    if (use.automatic)
        worth += 0.05f;
    // A weapon that is nearly out is worth what is left of it.
    return worth * (0.25f + 0.75f * clampf(fullness * 1.5f, 0.0f, 1.0f));
}

// The bot's two weapons: in hand, and the other (slot NONE when it has one).
struct s_bot_arms {
    long held_index, other_index;
    short held_slot, other_slot;
    float held_full, other_full;
};

static void bot_arms_read(const unit_datum *me, s_bot_arms *arms)
{
    arms->held_index = arms->other_index = NONE;
    arms->held_slot = arms->other_slot = -1;
    arms->held_full = arms->other_full = 0.0f;
    short held = me->unit.current_weapon_index;
    for (short slot = 0; slot < 4; slot++) {
        long index = me->unit.weapon_object_indices[slot];
        if (index == NONE)
            continue;
        weapon_datum *weapon = (weapon_datum *)object_get(index);
        if (!weapon)
            continue;
        if (slot == held) {
            arms->held_index = index;
            arms->held_slot = slot;
            arms->held_full = bot_weapon_fullness(weapon);
        } else if (arms->other_index == NONE) {
            arms->other_index = index;
            arms->other_slot = slot;
            arms->other_full = bot_weapon_fullness(weapon);
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Aim assist: the game's own, for the way the bot is looking, as any player aiming there would have it

static void bot_aim_assist(long user_index, long player_index, float yaw, float pitch, short zoom,
    s_aim_assist_targeting_result *out)
{
    real_euler_angles2d facing;
    facing.yaw = yaw;
    facing.pitch = pitch;
    real_vector3d aiming;
    player_build_aiming_vector_from_facing(player_index, &facing, &aiming);
    c_aim_assist_flags flags;
    flags.clear();
    real_euler_angles2d angles[2]; // (the stick's pull toward the target, which a bot's hand stands in for)
    aim_assist_compute_control(user_index, flags, &aiming, zoom, angles, out);
}
