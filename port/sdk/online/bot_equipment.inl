// Shared tag classification for multiplayer and campaign player bots.
enum e_bot_equip_kind {
    _bot_equip_unknown = 0,
    _bot_equip_powerup_os,      // Overshield (instant walkover pickup)
    _bot_equip_powerup_camo,    // Active Camo (instant walkover pickup)
    _bot_equip_powerup_other,   // Custom powerup / Invincibility
    _bot_equip_bubble_shield,   // Protective dome around player/objective
    _bot_equip_regenerator,     // Shield-healing field (equipment_types[8])
    _bot_equip_power_drain,     // Offensive thrown EMP/shield-drain sphere
    _bot_equip_trip_mine,       // Proximity mine (equipment_types[3])
    _bot_equip_radar_jammer,    // Motion tracker jammer (equipment_types[4])
    _bot_equip_flare,           // Blinding flare (equipment_types[5] or offensive flash)
    _bot_equip_grav_lift,       // Deployable vertical launch pad
    _bot_equip_deploy_cover,    // Directional deployable energy shield
};

struct s_bot_equip_info {
    bool valid;
    bool is_powerup;     // instant pickup on walkover (never occupies held equipment slot)
    bool is_grenade;     // grenade pickup (handled separately from deployable equipment)
    bool offensive_throw;// thrown toward enemies (ai_flags & 4)
    int kind;
    float radius;        // effective radius (ai_radius or spawn_area_radius)
    float throw_dist;    // ai_throw_distance (0 if dropped at feet)
    float pickup_value;  // desirability score for seeking on the map
};

static s_bot_equip_info bot_classify_equipment(long def_index)
{
    s_bot_equip_info info;
    memset(&info, 0, sizeof(info));
    if (def_index == NONE)
        return info;
    if (game_get_grenade_type_index_from_item_defintion(def_index) >= 0) {
        info.is_grenade = true;
        return info;
    }
    const s_equipment_definition *ed = (const s_equipment_definition *)tag_get(0, def_index);
    if (!ed)
        return info;

    info.valid = true;
    info.radius = (ed->ai_radius > 0.2f && ed->ai_radius < 30.0f) ? ed->ai_radius : 3.0f;
    info.throw_dist = (ed->ai_throw_distance > 0.2f && ed->ai_throw_distance < 30.0f) ? ed->ai_throw_distance : 0.0f;
    info.offensive_throw = ((ed->ai_flags & 4) != 0);

    // 1. Direct multiplayer powerups (auto-picked up on touch).
    if (ed->equipment_types[1].count > 0 && ed->equipment_types[1].address) {
        long ptype = *(const long *)ed->equipment_types[1].address;
        info.is_powerup = true;
        if (ptype == 0) {
            info.kind = _bot_equip_powerup_os;
            info.pickup_value = 1.45f;
        } else if (ptype == 1) {
            info.kind = _bot_equip_powerup_camo;
            info.pickup_value = 1.35f;
        } else {
            info.kind = _bot_equip_powerup_other;
            info.pickup_value = 1.25f;
        }
        return info;
    }
    if (ed->equipment_types[0].count > 0) {
        info.is_powerup = true;
        info.kind = _bot_equip_powerup_os;
        info.pickup_value = 1.45f;
        return info;
    }
    if (ed->equipment_types[6].count > 0) {
        info.is_powerup = true;
        info.kind = _bot_equip_powerup_camo;
        info.pickup_value = 1.35f;
        return info;
    }
    if (ed->equipment_types[7].count > 0) {
        info.kind = _bot_equip_powerup_other;
        info.pickup_value = 1.30f;
        return info;
    }

    // 2. Inspect both outer equipment and any spawned equipment/object (types[2] spawner).
    const s_equipment_definition *inner_ed = 0;
    const s_object_definition *spawn_od = 0;
    const s_equipment_spawner_definition *sp = 0;
    unsigned long spawn_group = 0;
    if (ed->equipment_types[2].count > 0 && ed->equipment_types[2].address) {
        sp = (const s_equipment_spawner_definition *)ed->equipment_types[2].address;
        if (sp->spawned_object.index != NONE) {
            spawn_group = sp->spawned_object.group_tag;
            spawn_od = (const s_object_definition *)tag_get(0, sp->spawned_object.index);
            if (spawn_group == 'eqip')
                inner_ed = (const s_equipment_definition *)spawn_od;
            if (sp->spawn_area_radius > 0.5f && sp->spawn_area_radius < 30.0f)
                info.radius = sp->spawn_area_radius;
        }
    }
    if (inner_ed) {
        if (inner_ed->ai_radius > 0.2f && inner_ed->ai_radius < 30.0f)
            info.radius = inner_ed->ai_radius;
        if (inner_ed->ai_throw_distance > 0.2f && inner_ed->ai_throw_distance < 30.0f)
            info.throw_dist = inner_ed->ai_throw_distance;
        if ((inner_ed->ai_flags & 4) != 0)
            info.offensive_throw = true;
    }

    const s_equipment_definition *chk = inner_ed ? inner_ed : ed;
    const s_equipment_proximity_mine_definition *mine_def = 0;
    if (ed->equipment_types[3].count > 0 && ed->equipment_types[3].address)
        mine_def = (const s_equipment_proximity_mine_definition *)ed->equipment_types[3].address;
    else if (chk->equipment_types[3].count > 0 && chk->equipment_types[3].address)
        mine_def = (const s_equipment_proximity_mine_definition *)chk->equipment_types[3].address;

    if (ed->equipment_types[8].count > 0 || chk->equipment_types[8].count > 0) {
        info.kind = _bot_equip_regenerator;
        info.pickup_value = 0.85f;
    } else if (ed->equipment_types[4].count > 0 || chk->equipment_types[4].count > 0) {
        info.kind = _bot_equip_radar_jammer;
        info.pickup_value = 0.55f;
    } else if (ed->equipment_types[5].count > 0 || chk->equipment_types[5].count > 0) {
        info.kind = _bot_equip_flare;
        info.offensive_throw = true;
        info.pickup_value = 0.58f;
    } else if (mine_def && !info.offensive_throw && mine_def->trigger_velocity > 0.01f &&
               mine_def->detonation_damage_effect.index != NONE)
    {
        info.kind = _bot_equip_trip_mine;
        info.pickup_value = 0.65f;
    } else if (sp) {
        // Distinguish spawner-based equipment (Power Drain, Bubble Shield, Deployable Cover, Grav Lift, Flare)
        // purely from tag structure: ai_flags, object type, bounding radius, and spawner physics!
        float bound_r = spawn_od ? spawn_od->bounding_radius : 0.0f;
        bool has_det_dmg = (ed->item.detonation_damage_effect.index != NONE) ||
            (inner_ed && inner_ed->item.detonation_damage_effect.index != NONE);
        if (info.offensive_throw || has_det_dmg) {
            // Thrown offensive equipment (Power Drain has EMP/damage or large drain radius; Flare is smaller/flash).
            if (has_det_dmg || info.radius >= 2.2f || info.throw_dist >= 3.0f) {
                info.kind = _bot_equip_power_drain;
                info.pickup_value = 0.90f;
            } else {
                info.kind = _bot_equip_flare;
                info.pickup_value = 0.58f;
            }
        } else if (spawn_group == 'bloc' && bound_r >= 1.35f) {
            // Large protective dome (Bubble Shield) vs medium directional shield (Deployable Cover).
            info.kind = (bound_r >= 2.0f || sp->type == 0) ? _bot_equip_bubble_shield : _bot_equip_deploy_cover;
            info.pickup_value = (info.kind == _bot_equip_bubble_shield) ? 0.92f : 0.68f;
        } else if (spawn_group == 'bloc' && bound_r >= 0.65f) {
            info.kind = _bot_equip_deploy_cover;
            info.pickup_value = 0.68f;
        } else if (spawn_group == 'bloc' || spawn_group == 'scen' || spawn_group == 'mach' || spawn_group == 'eqip') {
            // Compact ground-deployed pad (Grav Lift) or fallback defensive spawner.
            if (sp->spawn_z_offset > 0.01f || bound_r < 0.65f) {
                info.kind = _bot_equip_grav_lift;
                info.pickup_value = 0.55f;
            } else {
                info.kind = _bot_equip_bubble_shield;
                info.pickup_value = 0.85f;
            }
        } else {
            info.kind = _bot_equip_bubble_shield;
            info.pickup_value = 0.70f;
        }
    } else {
        info.kind = _bot_equip_unknown;
        info.pickup_value = 0.50f;
    }

    return info;
}
