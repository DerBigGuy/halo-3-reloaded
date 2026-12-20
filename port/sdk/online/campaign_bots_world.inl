// port/sdk/online/campaign_bots_world.inl: what the bots read of the level and of the fight, shared by all of them
// (included by campaign_bots.cpp). All of it read only.
//
//   - posts: the firing positions the level's designers placed for the AI (each zone's "firing positions", the spots
//     the Covenant stand and take cover at). Every Campaign level has them all over its play space, since its
//     waves have to fight across it; the bots fight from the same spots.
//   - hazards: live grenades and the like, found the way the AI finds them (a projectile whose tag gives it an
//     "ai radius" is something to get clear of), and enemy vehicles driving at someone.
//   - items: weapons lying about and grenades.
//   - sightings: where the squad's bots last saw or heard each enemy (a squad calls out what it sees).

// ---------------------------------------------------------------------------------------------------------------------
// Posts: the AI's firing positions

struct s_bot_post {
    real_point3d point;
    short flags;  // the firing position's own flags (the AI's: open, partial, closed, mobile, wall lean, perch...)
    short zone;
};

#define BOT_POST_MAX 4096
static s_bot_post g_posts[BOT_POST_MAX];
static long g_post_count;
static const void *g_posts_scenario;
static unsigned long g_posts_bsp_mask;
static long g_posts_zone_count;

static void bot_posts_refresh(void)
{
    const scenario *level = global_scenario;
    if (!level) {
        g_post_count = 0;
        g_posts_scenario = 0;
        return;
    }
    if (level == g_posts_scenario && g_active_structure_bsp_mask == g_posts_bsp_mask &&
        level->zones.count == g_posts_zone_count)
        return;
    g_posts_scenario = level;
    g_posts_bsp_mask = g_active_structure_bsp_mask;
    g_posts_zone_count = level->zones.count;
    g_post_count = 0;
    const zone_definition *zones = (const zone_definition *)level->zones.address;
    for (long z = 0; zones && z < level->zones.count && g_post_count < BOT_POST_MAX; z++) {
        const zone_definition &zone = zones[z];
        const firing_position_definition *positions = (const firing_position_definition *)zone.firing_positions.address;
        for (long i = 0; positions && i < zone.firing_positions.count && g_post_count < BOT_POST_MAX; i++) {
            const firing_position_definition &position = positions[i];
            // As the AI takes them (consider_firing_position): on its map (a cluster and a sector to walk to), in a
            // part of the level that is loaded, and not fixed to something that moves.
            if ((short)position.cluster_index == -1)
                continue;
            const short bsp = position.sector.structure_bsp_index;
            if (bsp < 0 || bsp > 15 || position.sector.sector_index == 0xffff)
                continue;
            if ((g_active_structure_bsp_mask & (1ul << bsp)) == 0)
                continue;
            if (position.attachment_index != -1)
                continue;
            s_bot_post &post = g_posts[g_post_count++];
            ai_point_get_position(&position.point, &post.point);
            post.flags = position.flags;
            post.zone = (short)z;
        }
    }
    bot_log("campaign-bot: %ld posts from the AI's firing positions (%ld zones)", g_post_count, g_posts_zone_count);
}

// ---------------------------------------------------------------------------------------------------------------------
// Hazards

struct s_bot_hazard {
    real_point3d pos;   // where it will go off (or where its path crosses, for a vehicle)
    float radius;       // how far to get from it
    long object_index;
    bool vehicle;
    real_point3d now_pos;   // a grenade's: where it is now, and how it is going
    real_vector3d velocity;
};

#define BOT_HAZARD_MAX 16
static s_bot_hazard g_hazards[BOT_HAZARD_MAX];
static int g_hazard_count;
static long g_hazard_tick = -1;

static void bot_hazards_update(long now)
{
    if (now == g_hazard_tick)
        return;
    g_hazard_tick = now;
    g_hazard_count = 0;
    c_object_iterator<object_datum> projectiles;
    projectiles.begin(_object_mask_projectile, 0);
    while (projectiles.next() && g_hazard_count < BOT_HAZARD_MAX) {
        object_datum *object = projectiles.get_datum();
        const real_vector3d &v = object->translational_velocity;
        // Something one can run from: a thrown or resting grenade, not a rocket in flight.
        if (v.i * v.i + v.j * v.j + v.k * v.k > 16.0f * 16.0f)
            continue;
        const projectile_definition *definition = (const projectile_definition *)tag_get('proj', object->definition_index);
        if (!definition || definition->ai_radius < 0.9f || definition->ai_radius > 12.0f)
            continue;
        real_point3d pos = object->position;
        if (object->parent_object_index != NONE) {
            // Stuck to someone or something: it is wherever that is.
            object_datum *parent = bot_object(object->parent_object_index);
            if (!parent)
                continue;
            pos = parent->position;
        } else {
            pos.x += v.i * 0.33f;
            pos.y += v.j * 0.33f;
        }
        s_bot_hazard &hazard = g_hazards[g_hazard_count++];
        hazard.pos = pos;
        hazard.radius = clampf(definition->ai_radius, 1.6f, 4.0f);
        hazard.object_index = projectiles.get_index();
        hazard.vehicle = false;
        hazard.now_pos = object->position;
        hazard.velocity = v;
    }
    // Enemy vehicles under way (the AI's vehicle danger: moving, and within its size plus a margin).
    c_object_iterator<unit_datum> vehicles;
    vehicles.begin(_object_mask_vehicle, 0);
    while (vehicles.next() && g_hazard_count < BOT_HAZARD_MAX) {
        unit_datum *vehicle = vehicles.get_datum();
        if (!bot_unit_alive(vehicle) || vehicle->unit.driver_object_index == NONE)
            continue;
        const real_vector3d &v = vehicle->object.translational_velocity;
        float speed2 = v.i * v.i + v.j * v.j;
        if (speed2 < 4.0f * 4.0f)
            continue;
        unit_datum *driver = bot_unit(vehicle->unit.driver_object_index);
        if (!driver || driver->unit.player_index != NONE)
            continue;
        s_bot_hazard &hazard = g_hazards[g_hazard_count++];
        // Where it will be in half a second, with room for its size.
        hazard.pos = vehicle->object.position;
        hazard.pos.x += v.i * 0.5f;
        hazard.pos.y += v.j * 0.5f;
        hazard.radius = clampf(vehicle->object.bounding_radius + 1.0f, 2.0f, 6.0f);
        hazard.object_index = vehicles.get_index();
        hazard.vehicle = true;
    }
}

// The hazard this bot most needs to get away from, if it could fairly know of it: seen (in front of it and in the
// clear) or heard (close by). Never one behind it through a wall.
static const s_bot_hazard *bot_hazard_threatening(const real_point3d &my_pos, const real_point3d &my_eye, float my_yaw,
    long my_unit)
{
    const s_bot_hazard *worst = 0;
    float worst_margin = 0.0f;
    for (int i = 0; i < g_hazard_count; i++) {
        const s_bot_hazard &hazard = g_hazards[i];
        if (fabsf(hazard.pos.z - my_pos.z) > 2.0f)
            continue;
        float d = dist2d(my_pos, hazard.pos);
        float margin = hazard.radius - d;
        if (margin <= worst_margin)
            continue;
        if (hazard.vehicle) {
            // Only one coming this way.
            unit_datum *vehicle = bot_unit(hazard.object_index);
            if (!vehicle)
                continue;
            const real_vector3d &v = vehicle->object.translational_velocity;
            float to_me_x = my_pos.x - vehicle->object.position.x, to_me_y = my_pos.y - vehicle->object.position.y;
            if (v.i * to_me_x + v.j * to_me_y <= 0.0f)
                continue;
        } else {
            // A grenade still flying away (one it threw itself, say) is no reason to run yet.
            const real_vector3d &v = hazard.velocity;
            float to_me_x = my_pos.x - hazard.now_pos.x, to_me_y = my_pos.y - hazard.now_pos.y;
            if (v.i * v.i + v.j * v.j > 2.0f * 2.0f && v.i * to_me_x + v.j * to_me_y < 0.0f)
                continue;
        }
        real_point3d mark = { hazard.pos.x, hazard.pos.y, hazard.pos.z + 0.15f };
        bool clear = d < 0.6f || bot_clear_line(my_eye, mark, my_unit, hazard.object_index);
        float yaw_to = atan2f(hazard.pos.y - my_pos.y, hazard.pos.x - my_pos.x);
        bool in_view = fabsf(angle_diff(my_yaw, yaw_to)) <= 1.32f;
        bool perceived = (clear && (in_view || d <= 4.5f)) || d <= 2.2f || (hazard.vehicle && d <= 6.0f);
        if (!perceived)
            continue;
        worst_margin = margin;
        worst = &hazard;
    }
    return worst;
}

// ---------------------------------------------------------------------------------------------------------------------
// Items: weapons lying about, grenades

enum e_bot_item_kind {
    _bot_item_weapon,
    _bot_item_grenade,
    _bot_item_equipment,
};

struct s_bot_item {
    long object_index;
    long definition_index;
    real_point3d pos;
    short kind;
    short grenade_type;   // for a grenade
    float ammo;           // for a weapon: how full it is, 0..1
};

#define BOT_ITEM_MAX 64
static s_bot_item g_items[BOT_ITEM_MAX];
static int g_item_count;
static long g_item_tick = -1000;


static float bot_weapon_fullness(const weapon_datum *weapon);

static void bot_items_update(long now)
{
    if (now - g_item_tick < 15 && now >= g_item_tick)
        return;
    g_item_tick = now;
    g_item_count = 0;
    c_object_iterator<object_datum> items;
    items.begin(_object_mask_item, 0);
    while (items.next() && g_item_count < BOT_ITEM_MAX) {
        object_datum *object = items.get_datum();
        if (object->parent_object_index != NONE)
            continue; // held, or on a rack
        s_bot_item item;
        memset(&item, 0, sizeof(item));
        item.object_index = items.get_index();
        item.definition_index = object->definition_index;
        item.pos = object->position;
        item.grenade_type = -1;
        if (object->object_type == _object_type_weapon) {
            const weapon_datum *weapon = (const weapon_datum *)object;
            const weapon_definition *wd = (const weapon_definition *)tag_get('weap', object->definition_index);
            if (!wd || weapon_is_support_weapon_or_must_be_readied(item.object_index))
                continue;
            item.kind = _bot_item_weapon;
            item.ammo = bot_weapon_fullness(weapon);
            if (item.ammo <= 0.02f)
                continue;
        } else if (object->object_type == _object_type_equipment) {
            long grenade = game_get_grenade_type_index_from_item_defintion(object->definition_index);
            if (grenade != NONE) {
                item.kind = _bot_item_grenade;
                item.grenade_type = (short)grenade;
            } else {
                const s_bot_equip_info eq = bot_classify_equipment(item.definition_index);
                if (!campaign_useful_equipment(eq.kind))
                    continue;
                item.kind = _bot_item_equipment;
            }
        } else {
            continue;
        }
        g_items[g_item_count++] = item;
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Sightings: what the squad's bots know of the enemy

struct s_bot_sighting {
    long unit_index;
    real_point3d pos;
    long tick;     // when last seen or heard
    bool seen;     // in sight then (not just heard, or a dot on the motion tracker)
};

#define BOT_SIGHTING_MAX 24
static s_bot_sighting g_sightings[BOT_SIGHTING_MAX];
static int g_sighting_count;

static void bot_sighting_note(long unit_index, const real_point3d &pos, long now, bool seen)
{
    int slot = -1;
    for (int i = 0; i < g_sighting_count; i++)
        if (g_sightings[i].unit_index == unit_index) {
            slot = i;
            break;
        }
    if (slot < 0) {
        if (g_sighting_count < BOT_SIGHTING_MAX) {
            slot = g_sighting_count++;
        } else {
            slot = 0;
            for (int i = 1; i < g_sighting_count; i++)
                if (g_sightings[i].tick < g_sightings[slot].tick)
                    slot = i;
        }
        g_sightings[slot].seen = false;
    } else if (!seen && g_sightings[slot].seen && now - g_sightings[slot].tick < 15) {
        return; // a better account of it from just now
    }
    g_sightings[slot].unit_index = unit_index;
    g_sightings[slot].pos = pos;
    g_sightings[slot].tick = now;
    g_sightings[slot].seen = seen;
}

// Forgets the dead and the long gone (15 seconds).
static void bot_sightings_age(long now)
{
    int kept = 0;
    for (int i = 0; i < g_sighting_count; i++) {
        const s_bot_sighting &s = g_sightings[i];
        if (now - s.tick > 450 || now < s.tick || !bot_unit_alive(bot_unit(s.unit_index)))
            continue;
        g_sightings[kept++] = s;
    }
    g_sighting_count = kept;
}

// The freshest sighting near a point (within `radius`), or the freshest anywhere (radius 0).
static const s_bot_sighting *bot_sighting_freshest(const real_point3d &near_point, float radius)
{
    const s_bot_sighting *best = 0;
    for (int i = 0; i < g_sighting_count; i++) {
        const s_bot_sighting &s = g_sightings[i];
        if (radius > 0.0f && dist3(s.pos, near_point) > radius)
            continue;
        if (!best || s.tick > best->tick)
            best = &s;
    }
    return best;
}

// Everything above, brought up to date once a tick for all the bots.
static long g_world_tick = -1;
static void bot_world_update(long now)
{
    if (now == g_world_tick)
        return;
    g_world_tick = now;
    bot_posts_refresh();
    bot_hazards_update(now);
    bot_items_update(now);
    if ((now % 15) == 0)
        bot_sightings_age(now);
}
