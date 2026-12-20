// Campaign orders are observations and controller inputs only. No actor commands or script calls.
static void campaign_look(const real_point3d &from, const real_point3d &to, float *yaw, float *pitch)
{
    *yaw = atan2f(to.y - from.y, to.x - from.x);
    *pitch = atan2f(to.z - from.z, dist2d(from, to));
}

static bool campaign_first_bot(long user)
{
    for (long i = 0; i < user; ++i)
        if (g_brains[i].active && port_campaign_bot_user(i) && bot_unit_alive(bot_unit(g_brains[i].unit_index)))
            return false;
    return true;
}

// The first shooter holds the line. The others approach from opposing sides
// of the human's line to the target. Count only recent, live squad members.
static int campaign_flank(long user, const s_bot_brain &b, long now)
{
    if (b.target_unit == NONE)
        return 0;
    int rank = 0;
    for (long i = 0; i < user; ++i) {
        const s_bot_brain &other = g_brains[i];
        if (other.active && other.target_unit == b.target_unit && now - other.last_tick <= 2 &&
            other.mode == _bot_mode_fight && bot_unit_alive(bot_unit(other.unit_index)))
            ++rank;
    }
    return rank == 0 ? 0 : (rank == 1 ? 1 : -1);
}

static bool campaign_flanker_moving(const s_bot_brain &b, long now)
{
    for (long i = 0; i < 4; ++i) {
        const s_bot_brain &other = g_brains[i];
        if (&other != &b && other.active && other.mode == _bot_mode_fight && other.target_unit == b.target_unit &&
            now - other.last_tick <= 2 && other.action.velocity_exceeds_motion_tracker_threshold &&
            campaign_flank(i, other, now))
            return true;
    }
    return false;
}

// Only follow flags currently shown by the mission to the primary player.
// Searching all scenario flags would expose later encounters and cinematic marks.
static bool campaign_objective(const real_point3d &pos, real_point3d *goal)
{
    const c_chud_persistent_user_data *hud = chud_persistent_user_data();
    if (!hud || !global_scenario)
        return false;
    const c_chud_navpoint_manager &nav = hud[0].m_navpoint_manager;
    float best = 1000.0f;
    bool found = false;
    for (long i = 0; i < nav.scripted_navpoint_count && i < 8; ++i) {
        short index = nav.scripted_navpoint_cutscene_flag_indices[i];
        if (index < 0 || index >= global_scenario->cutscene_flags.count())
            continue;
        const real_point3d &point = global_scenario->cutscene_flags[index].position;
        float d = dist3(pos, point);
        if (d < best) {
            *goal = point;
            best = d;
            found = true;
        }
    }
    return found;
}

static bool campaign_device(s_campaign_orders &o, const s_player_interaction &prompt,
    const real_point3d &goal, long now)
{
    object_datum *device = prompt.type == 3 ? bot_object(prompt.object_index) : 0;
    const bool marked = device && dist3(device->bounding_center, goal) <= 1.5f;
    return o.device.update(marked ? prompt.object_index : NONE, now);
}

static bool campaign_deploy(const unit_datum *me, const unit_datum *enemy, const s_bot_brain &b,
    const real_point3d &eye, bool fighting, bool stuck_below)
{
    if ((!fighting && !stuck_below) || me->unit.equipment_object_index == NONE)
        return false;
    const object_datum *item = bot_object(me->unit.equipment_object_index);
    if (!item || item->object_type != _object_type_equipment)
        return false;
    const s_bot_equip_info eq = bot_classify_equipment(item->definition_index);
    if (eq.kind == _bot_equip_grav_lift) {
        real_point3d above = eye;
        above.z += 4.0f;
        return stuck_below && !fighting && bot_clear_line(eye, above, b.unit_index, NONE);
    }
    if (!fighting)
        return false;
    if (eq.kind == _bot_equip_regenerator)
        return me->object.shield_vitality < 0.55f;
    if (eq.kind == _bot_equip_bubble_shield || eq.kind == _bot_equip_deploy_cover)
        return me->object.shield_vitality < 0.35f && (!enemy || dist3(eye, enemy->object.position) > 4.0f);
    if (!enemy || !campaign_useful_equipment(eq.kind))
        return false;
    const real_point3d &to = enemy->object.bounding_center;
    float yaw, pitch;
    campaign_look(eye, to, &yaw, &pitch);
    const float range = eq.throw_dist > 0 ? eq.throw_dist : 8.0f;
    return (eq.kind != _bot_equip_trip_mine || enemy->object.object_type == _object_type_vehicle) &&
        fabsf(angle_diff(b.yaw, yaw)) < 0.15f && fabsf(b.pitch - pitch) < 0.2f &&
        dist3(eye, to) < range + 1.0f && bot_grenade_safe(to, eq.radius) &&
        !bot_friend_in_line(b.unit_index, eye, to, dist3(eye, to));
}

static long campaign_mount(const unit_datum *rider)
{
    if (!rider || rider->unit.parent_seat_index == NONE)
        return NONE;
    long root = rider->object.parent_object_index;
    for (int depth = 0; depth < 4; ++depth) {
        unit_datum *parent = bot_unit(root);
        if (!parent || parent->object.object_type != _object_type_vehicle)
            return NONE;
        if (parent->object.parent_object_index == NONE)
            return root;
        root = parent->object.parent_object_index;
    }
    return NONE;
}

static bool campaign_reserved(long user, long unit, short seat, long now)
{
    for (long i = 0; i < 4; ++i) {
        const s_bot_brain &other = g_brains[i];
        const s_campaign_orders &o = other.orders;
        if (i != user && other.active && now - other.last_tick <= 2 && o.vehicle != NONE &&
            o.seat_unit == unit && o.seat == seat && o.deadline > now)
            return true;
    }
    return false;
}

static void campaign_avoid(s_campaign_orders &o, long vehicle, long now)
{
    o.avoid = vehicle;
    o.avoid_until = now + 300;
    o.vehicle = NONE;
}

static bool campaign_seek_seat(long user, long self, const unit_datum *me, const unit_datum *leader,
    bool fighting, long now)
{
    s_campaign_orders &o = g_brains[user].orders;
    const long convoy = campaign_mount(leader);
    const real_point3d &pos = me->object.position;
    if (o.vehicle != NONE && now >= o.deadline)
        campaign_avoid(o, o.vehicle, now);
    if (now < o.next_scan) {
        if (o.vehicle == NONE || !bot_unit_alive(bot_unit(o.vehicle)) || !bot_unit(o.seat_unit) ||
            unit_seat_get_occupant(o.seat_unit, o.seat) != NONE)
            return false;
        return leader && g_brains[user].mode != _bot_mode_recover;
    }
    o.next_scan = now + 12 + user;
    const long previous = o.vehicle;
    const short old_seat = o.seat;
    o.vehicle = NONE;
    if (!leader || g_brains[user].mode == _bot_mode_recover)
        return false;
    float best = 0.0f;
    c_object_iterator<unit_datum> vehicles;
    vehicles.begin(_object_mask_vehicle, 0);
    while (vehicles.next()) {
        const unit_datum *vehicle = vehicles.get_datum();
        const long root = vehicles.get_index();
        if (!bot_unit_alive(vehicle) || vehicle->object.parent_object_index != NONE ||
            (root == o.avoid && now < o.avoid_until) || (root != convoy &&
            bot_is_enemy_team(me->unit.team, vehicle->unit.team)))
            continue;
        const float distance = dist3(pos, vehicle->object.position);
        if (distance > (root == convoy ? 22.0f : 10.0f))
            continue;
        unit_seat_source seats[32];
        short count = 0;
        unit_get_all_seats_internal(root, seats, &count, 32, 0);
        bool driven = false, hostile = false;
        for (short i = 0; i < count; ++i) {
            const unit_seat_source &s = seats[i];
            const unit_datum *rider = bot_unit(unit_seat_get_occupant(s.unit_index, s.seat_index));
            if (!rider || !s.definition)
                continue;
            if (bot_is_enemy_team(me->unit.team, rider->unit.team))
                hostile = true;
            if (s.definition->is_driver_seat())
                driven = true;
        }
        if (hostile)
            continue;
        for (short i = 0; i < count; ++i) {
            const unit_seat_source &s = seats[i];
            const unit_seat *def = s.definition;
            if (!def || (def->flags & (1ul << 11)) || unit_seat_get_occupant(s.unit_index, s.seat_index) != NONE ||
                campaign_reserved(user, s.unit_index, s.seat_index, now))
                continue;
            const bool driver = def->is_driver_seat(), gunner = (def->flags & 8) != 0;
            if (!campaign_seat_role(driver, gunner, driven, root == convoy, convoy != NONE, fighting,
                vehicle_get_type(root) == _vehicle_type_turret))
                continue;
            long evict = NONE;
            bool board = false, extra = false;
            if (!unit_can_enter_seat(self, s.unit_index, s.seat_index, &evict, &board, &extra) || evict != NONE)
                continue;
            object_marker markers[4];
            short n = internal_object_get_markers_by_string_id(s.unit_index, def->entry_marker_name, markers, 4, false);
            for (short k = 0; k < n && k < 4; ++k) {
                const real_point3d &m = markers[k].matrix.position;
                float score = (root == convoy ? 40.0f : 12.0f) + (gunner ? 6.0f : 0.0f) +
                    (root == previous && s.seat_index == old_seat ? 2.0f : 0.0f) - dist3(pos, m);
                if (score <= best)
                    continue;
                best = score;
                o.vehicle = root;
                o.seat_unit = s.unit_index;
                o.seat = s.seat_index;
                o.marker = o.entry = m;
                o.entry.x += markers[k].matrix.forward.i * 0.5f;
                o.entry.y += markers[k].matrix.forward.j * 0.5f;
                o.entry.z -= 0.5f;
            }
        }
    }
    if (o.vehicle != NONE && o.vehicle != previous)
        o.deadline = now + 180;
    return o.vehicle != NONE;
}

// Use local clearance probes instead of the multiplayer map's driving graph.
// A footpath may happily cross a catwalk too narrow for a Warthog.
static bool campaign_lane(long root, const real_point3d &origin, float yaw, float distance, bool air)
{
    const float x = cosf(yaw), y = sinf(yaw);
    real_point3d end = origin;
    end.x += distance*x;
    end.y += distance*y;
    if (!bot_clear_line(origin, end, root, NONE))
        return false;
    if (air)
        return true;
    real_point3d below = end;
    below.z -= 3.5f;
    return !bot_clear_line(end, below, root, NONE);
}

static void campaign_ride(s_bot_brain &b, const unit_datum *me, long self, const unit_datum *leader,
    const unit_datum *enemy, const real_point3d &eye, const real_point3d *objective,
    player_action *action, long now, float dt)
{
    const long root = campaign_mount(me);
    const unit_datum *v = bot_unit(root);
    const unit_datum *parent = bot_unit(me->object.parent_object_index);
    if (!v || !parent)
        return;
    const unit_definition *def = (const unit_definition *)tag_get(0, parent->object.definition_index);
    const short index = me->unit.parent_seat_index;
    if (!def || index < 0 || index >= def->seats.count())
        return;
    const unit_seat &seat = def->seats[index];
    const int type = vehicle_get_type(root);
    const bool driver = seat.is_driver_seat() && type != _vehicle_type_turret;
    const bool jet = type == _vehicle_type_alien_fighter;
    const bool hover = type == _vehicle_type_vtol;
    const bool air = jet || hover;
    const bool slides = hover || type == _vehicle_type_human_tank || type == _vehicle_type_alien_scout;
    const real_point3d &pos = v->object.bounding_center;
    const real_vector3d &velocity = v->object.translational_velocity;
    const float speed = sqrtf(velocity.i*velocity.i + velocity.j*velocity.j + velocity.k*velocity.k);
    const long convoy = campaign_mount(leader);
    const unit_datum *lead_car = bot_unit(convoy);
    const bool same = convoy == root;
    const s_bot_skill &skill = k_bot_skill[b.tier];
    s_campaign_orders &o = b.orders;
    o.vehicle = NONE;
    o.deadline = 0;
    b.post_valid = b.throw_pending = false;
    b.route_count = 0;
    o.device.current = NONE;
    b.mode = _bot_mode_hold;
    float yaw = b.yaw, pitch = 0, aim_yaw = yaw, aim_pitch = pitch;
    unsigned long flags = 0;
    float forward = 0, left = 0;
    short lift = 0;
    bool leave = false;
    long owner = NONE;
    const long aiming = unit_get_aiming_unit_index(self);
    const long gun = aiming == NONE ? NONE : unit_get_active_primary_weapon(aiming, &owner);
    const object_datum *weapon = bot_object(gun);
    bool shoot = false;
    if (enemy && weapon && weapon->object_type == _object_type_weapon) {
        s_bot_weapon use;
        bot_weapon_read(weapon->definition_index, &use);
        real_point3d aim = enemy->object.bounding_center;
        const float d = dist3(eye, aim);
        const float flight = weapon_estimate_time_to_target(gun, 0, d);
        const float lead = (flight > 0 && flight < 2 ? flight : 0) * skill.lead_accuracy;
        aim.x += enemy->object.translational_velocity.i * lead;
        aim.y += enemy->object.translational_velocity.j * lead;
        aim.z += enemy->object.translational_velocity.k * lead;
        campaign_look(eye, aim, &aim_yaw, &aim_pitch);
        yaw = aim_yaw;
        pitch = aim_pitch;
        shoot = d < use.reach && (!use.explosive || bot_grenade_safe(aim, use.blast)) &&
            !bot_friend_in_line(self, eye, aim, d) && bot_clear_line(eye, aim, root, b.target_unit);
    }

    const bool boarding = (seat.flags & (1ul << 11)) != 0;
    if (boarding) {
        shoot = false;
        if (bot_is_enemy_team(me->unit.team, v->unit.team)) {
            if (now % 16 == 0)
                flags |= 1ul << 5;
        } else {
            leave = true;
        }
    } else if (driver) {
        // Follow the human vehicle, never drive it away from a human passenger.
        // With a passenger aboard, take the marked route only if one is shown.
        const real_point3d *goal = same ? objective : lead_car ? &lead_car->object.bounding_center :
            leader ? &leader->object.position : 0;
        float distance = goal ? dist2d(pos, *goal) : 0;
        const float stop = same ? 4.0f : lead_car ? 8.0f : 6.0f;
        float heading = goal ? atan2f(goal->y - pos.y, goal->x - pos.x) : b.yaw;
        bool travel = goal && distance > stop;
        const float probe = clampf(3.0f + speed * 0.55f, 3.0f, 12.0f);
        if (jet && !travel) {
            heading = wrap_yaw(heading + 1.65f);
            travel = true;
        }
        if (travel && !campaign_lane(root, pos, heading, probe, air)) {
            if (campaign_lane(root, pos, heading + 0.85f, probe, air))
                heading += 0.85f;
            else if (campaign_lane(root, pos, heading - 0.85f, probe, air))
                heading -= 0.85f;
            else if (jet)
                heading += 1.5f;
            else
                travel = false;
        }
        if (!enemy || !slides || !shoot) {
            yaw = heading;
            pitch = 0.0f;
        }
        if (travel && !air && !slides && !campaign_lane(root, pos, b.yaw, 3.0f, false))
            travel = false;
        if (travel) {
            float throttle = clampf((distance - stop) * 0.14f, 0.25f, 1.0f);
            if (slides)
                bot_stick(b.yaw, heading, throttle, &forward, &left);
            else
                forward = jet ? 1.0f : throttle * clampf(cosf(angle_diff(b.yaw, heading)), 0.25f, 1.0f);
        } else if (!air) {
            flags |= 1ul << 1;
        }
        if (air) {
            real_point3d floor = pos, ceiling = pos;
            floor.z -= 5.0f;
            ceiling.z += 3.0f;
            const bool low = !bot_clear_line(pos, floor, root, NONE);
            const bool up = bot_clear_line(pos, ceiling, root, NONE);
            float dz = goal ? goal->z + (lead_car && (vehicle_get_type(convoy) == _vehicle_type_vtol ||
                vehicle_get_type(convoy) == _vehicle_type_alien_fighter) ? 0.0f : 7.0f) - pos.z : 0.0f;
            if (hover && leader && !lead_car && distance < 8.0f && !enemy) {
                // Descend beside a dismounted leader. Never bail out in mid-air.
                real_point3d ground = pos;
                ground.z -= 1.8f;
                if (bot_clear_line(pos, ground, root, NONE))
                    lift = 2;
                else
                    leave = speed < 1.0f;
            } else if (hover) {
                if (up && (low || dz > 2.0f)) lift = 1;
                else if (!low && dz < -2.0f) lift = 2;
            } else {
                pitch = low && up ? 0.5f : clampf(dz * 0.08f, -0.35f, up ? 0.35f : 0.0f);
                if (shoot && !low && fabsf(angle_diff(heading, aim_yaw)) < 0.45f) {
                    yaw = aim_yaw;
                    pitch = clampf(aim_pitch, -0.35f, 0.35f);
                }
            }
        } else {
            if (distance <= stop || dist2d(pos, o.last_position) > 1.5f || !o.stuck_since) {
                o.last_position = pos;
                o.stuck_since = now;
            }
            if (now - o.stuck_since > 55 && now - o.stuck_since < 90 &&
                campaign_lane(root, pos, b.yaw + k_bot_pi, 3.0f, false)) {
                forward = -0.6f;
                left = 0.5f;
                flags &= ~(1ul << 1);
            }
            leave = !same && (now - o.stuck_since > 150 || (leader && !lead_car && distance <= stop));
        }
    } else if (!same && leader && !enemy && (!lead_car || dist3(pos, leader->object.position) > 25.0f)) {
        real_point3d ground = pos;
        ground.z -= 2.0f;
        leave = !air || !bot_clear_line(pos, ground, root, NONE);
    }

    const float step = skill.aim_turn_rate * dt;
    b.yaw = wrap_yaw(b.yaw + clampf(angle_diff(b.yaw, yaw), -step, step));
    b.pitch = clampf(b.pitch + clampf(pitch - b.pitch, -step, step), -1.4f, 1.4f);
    if (shoot && !leave && fabsf(angle_diff(b.yaw, aim_yaw)) < 0.05f && fabsf(b.pitch - aim_pitch) < 0.05f) {
        action->primary = 1.0f;
        flags |= 1ul << 18;
    } else {
        action->primary = 0.0f;
    }
    action->action_flags = 0;
    if (leave && speed < 2.5f && now % 12 == 0) {
        action->action_flags = 1u << 1;
        campaign_avoid(o, root, now);
        o.stuck_since = 0;
    }
    action->unit_valid = 1;
    action->unit_flags = (unsigned char)(me->unit.unit_input_flags & 0xfu);
    action->move.x = forward;
    action->move.y = left;
    action->facing.yaw = b.yaw < 0 ? b.yaw + 2.0f*k_bot_pi : b.yaw;
    if (action->facing.yaw >= 2.0f*k_bot_pi)
        action->facing.yaw = 0.0f;
    action->facing.pitch = b.pitch;
    action->secondary = 0;
    action->extra_short = lift;
    action->flags = flags;
    action->zoom = -1;
    action->velocity_exceeds_motion_tracker_threshold = speed > 1.0f;
}
