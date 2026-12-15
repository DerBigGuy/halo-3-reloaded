// Vehicles: how the bots find them, get in, drive, man the guns, ride along and get out again.
// (Part of mp_bots.cpp, which includes this file. It is not compiled on its own.)
//
// What comes from the campaign's AI and what does not. The campaign drives over pathfinding data that multiplayer
// maps do not have, with figures from character tags they do not have either, and through an "actor", which a
// player's body is not. So its code cannot be called from here. What the bots use is its rules:
//   - which seat: a gun to man before a wheel when there is a driver for it, a wheel before a ride; nobody climbs
//     onto something that is moving or lying on its roof (ai_vehicle_enterable)
//   - how to drive: steer for a point ahead along the route, slow down for the corner that is coming and for the
//     end of the route, back up and swing round when the way to go is behind (the three-point turn), and in
//     vehicles that can slide sideways, slide rather than turn (actor_moving_vehicle_directional_ground and
//     _nondirectional_ground)
//   - when to get out: on its roof, nobody driving, nothing left to do in it, or the job is one for someone on foot
// The route comes from the bots' own map of the level. Each link of it is tested once for whether a vehicle fits
// along it (ground all the way, no step, not too steep, room either side), for narrow vehicles and for wide ones.
// A bot's input is a player's: the stick, where the camera looks, the trigger, the brake, the action button.

// (Needs objects/object_placement.h, units/unit_definitions.h, units/unit_seat.h, units/unit_seat_source.h and
// units/vehicles.h, which mp_bots.cpp includes at its top.)

enum {
    _veh_seat_driver = 1,
    _veh_seat_gunner = 2,
    _veh_seat_passenger = 3,
    _veh_seat_boarding = 4, // the place an enemy clings to while hijacking
};

// Why a bot got out (the "vleave" line of the simulation log).
enum {
    _veh_leave_flipped = 1,
    _veh_leave_no_driver = 2,
    _veh_leave_on_foot_job = 3, // the flag to pick up, the hill to stand in
    _veh_leave_stuck = 4,
    _veh_leave_end_of_road = 5, // as near as a vehicle gets: the rest is on foot
    _veh_leave_fight = 6,       // nothing to fight with from this seat and an enemy close
    _veh_leave_no_way = 7,      // parked where nothing can be driven to
    _veh_leave_wreck = 8,       // what it is sitting on is a wreck (it boarded it and saw to that)
    _veh_leave_bailout = 9,     // doomed/burning or plasma/spike-stuck: eject immediately
    _veh_leave_ordered = 10,    // a teammate told it to get out, or to get in somewhere else (mp_bots_orders.inl)
};

#define BOT_MAX_VEHICLES 24
#define BOT_MAX_SEATS 16

struct s_bot_seat {
    long unit_index;   // what the seat is on: the vehicle itself, or a turret fixed to it
    short seat_index;
    unsigned char role;
    long occupant;     // the unit sitting in it, or NONE
    int occupant_side; // -1 nobody, -2 someone who is not a player
};

struct s_bot_vehicle {
    long index;
    int type;          // e_vehicle_type
    int cls;           // 2: needs a wide way. 1: gets along a narrow one
    int drive;         // how the stick moves it: 1 forward and back, turning toward where the camera looks while it
                       // rolls (Warthog, Mongoose, Chopper). 2 forward and back, turning on the spot (Wraith).
                       // 3 any way, relative to the camera (Scorpion, Ghost)
    real_point3d pos;
    real_vector3d vel, fwd;
    float up_k;        // 1 upright, below 0 on its roof
    float speed, radius;
    bool flipped;
    int seat_count;
    s_bot_seat seats[BOT_MAX_SEATS];
    int side;          // of whoever is in it; -1 empty
    long driver;       // the unit at the controls, or NONE
    int node;          // the waypoint it is nearest to
    // Tag-driven weapon, physics, crew & hazard classification (M5)
    bool driver_armed;          // driver seat actually fires a mounted weapon (fixes Prowler vs Ghost/Wraith)
    bool driver_is_mortar;      // primary weapon fires a gravity-arced lobbed projectile (Wraith mortar)
    float primary_speed;        // primary projectile initial velocity (wu/s)
    float primary_gravity;      // primary projectile gravity acceleration (wu/s^2)
    bool has_secondary;         // driver weapon has a secondary trigger or 2nd mounted gun (Banshee bomb, Hornet rockets)
    unsigned char sec_input;    // trigger input index (1 -> bit 19 + secondary, 2 -> bit 31)
    bool sec_is_explosive;      // secondary projectile has detonation splash
    float sec_speed;            // secondary projectile initial velocity (wu/s)
    float sec_gravity;          // secondary projectile gravity acceleration (wu/s^2)
    bool has_boost;             // unit_definition::flags bit 28
    bool doomed;                // burning / about to explode (hanging_on_to_life or body_vitality <= 14%)
    bool has_stuck_grenade;     // live explosive projectile attached/parented to this vehicle
    bool has_gunner_seat;       // has a dedicated non-driver gunner seat (Warthog, Prowler, Wraith)
    bool has_open_crew_seat;    // at least one unoccupied gunner or passenger seat
};

static s_bot_vehicle g_vehicles[BOT_MAX_VEHICLES];
static int g_vehicle_count;
static long g_vehicle_tick = -100000;

// Flying vehicles enabled (Banshee alien_fighter & Hornet vtol).
static const bool k_bot_vehicles_fly = true;

static bool veh_type_slides(int type)
{
    // The stick moves these relative to where the camera looks, as on foot (Scorpion, Ghost, Wraith, Prowler).
    // The others (Warthog, Mongoose, Chopper) go forward or back and turn toward where the camera looks.
    return type == _vehicle_type_human_tank || type == _vehicle_type_alien_scout || type == _vehicle_type_mantis;
}

static bool veh_type_flies(int type)
{
    return type == _vehicle_type_alien_fighter || type == _vehicle_type_vtol;
}

static bool veh_is_driver_armed(const s_bot_vehicle &v)
{
    return v.driver_armed;
}

// Guns fixed to the hull: they point where the vehicle points, which follows the camera with a delay.
static bool veh_type_hull_guns(int type)
{
    return type == _vehicle_type_alien_scout || type == _vehicle_type_chopper || type == _vehicle_type_alien_fighter;
}

static float veh_world_gravity()
{
    float g = g_physics_constants ? global_gravity_get() : 4.17126f;
    return (g > 0.2f && g < 30.0f) ? g : 4.17126f;
}

static void veh_inspect_barrel_proj(const weapon_definition *wd, int bi, float grav,
    float *out_speed, float *out_grav, bool *out_expl, bool *out_damaging)
{
    *out_speed = 0.0f;
    *out_grav = 0.0f;
    *out_expl = false;
    *out_damaging = false;
    if (!wd || bi < 0 || bi >= wd->barrel_count || !wd->barrels)
        return;
    const s_weapon_barrel_definition &b = wd->barrels[bi];
    const projectile_definition *pd = (b.projectile_index != NONE)
        ? (const projectile_definition *)tag_get(0, b.projectile_index) : 0;
    if (pd) {
        if (pd->initial_velocity > 0.5f && pd->initial_velocity < 100000.0f)
            *out_speed = pd->initial_velocity;
        if (pd->air_gravity_scale > 0.0f && pd->air_gravity_scale < 25.0f)
            *out_grav = pd->air_gravity_scale * grav;
        const long refs[3] = { pd->collision_damage.index, pd->detonation_damage.index, pd->impact_damage.index };
        for (int ri = 0; ri < 3; ri++) {
            if (refs[ri] == NONE)
                continue;
            const s_damage_effect_definition *de = (const s_damage_effect_definition *)tag_get(0, refs[ri]);
            if (!de)
                continue;
            if (de->damage.damage_upper_bound.lower >= 1.0f)
                *out_damaging = true;
            if (ri == 1 && de->radius.upper >= 0.8f && de->radius.upper < 30.0f &&
                de->damage.damage_upper_bound.lower >= 30.0f)
            {
                *out_expl = true;
            }
        }
        if (*out_speed > 1.0f)
            *out_damaging = true;
    }
    if (b.damage_effect_index != NONE) {
        const s_damage_effect_definition *de = (const s_damage_effect_definition *)tag_get(0, b.damage_effect_index);
        if (de && de->damage.damage_upper_bound.lower >= 1.0f) {
            *out_damaging = true;
            if (de->radius.upper >= 0.8f && de->radius.upper < 30.0f &&
                de->damage.damage_upper_bound.lower >= 30.0f)
            {
                *out_expl = true;
            }
        }
    }
}

// Low-arc gravity-compensated ballistic pitch solver (Wraith mortar, Banshee fuel-rod bomb).
// Returns false if the target is cleanly out of ballistic reach.
static bool veh_solve_ballistic_pitch(const real_point3d &from, const real_point3d &to,
    float v0, float g, float *out_pitch, float *out_flight)
{
    float dx = to.x - from.x, dy = to.y - from.y, dz = to.z - from.z;
    float hd = sqrtf(dx * dx + dy * dy);
    if (hd < 0.8f || v0 < 2.0f || g < 0.2f) {
        float p = clampf(atan2f(dz, hd > 0.1f ? hd : 0.1f), -1.15f, 1.15f);
        if (out_pitch) *out_pitch = p;
        if (out_flight) *out_flight = (v0 > 1.0f) ? (sqrtf(hd * hd + dz * dz) / v0) : 0.0f;
        return true;
    }
    float v2 = v0 * v0;
    float disc = v2 * v2 - g * (g * hd * hd + 2.0f * dz * v2);
    if (disc >= 0.0f) {
        float tan_th = (v2 - sqrtf(disc)) / (g * hd);
        float p = clampf(atanf(tan_th), -1.10f, 1.15f);
        float cp = cosf(p);
        if (out_pitch) *out_pitch = p;
        if (out_flight) *out_flight = (cp > 0.12f) ? (hd / (v0 * cp)) : (hd / v0);
        return true;
    }
    // Just beyond flat max range: allow a high-arc lob if close to maximum reach.
    float max_range = v2 / g;
    if (hd <= max_range * 1.12f) {
        float p = 0.72f;
        if (out_pitch) *out_pitch = p;
        if (out_flight) *out_flight = hd / (v0 * 0.75f);
        return true;
    }
    return false;
}

static const s_bot_vehicle *veh_find(long index)
{
    for (int i = 0; i < g_vehicle_count; i++) {
        if (g_vehicles[i].index == index)
            return &g_vehicles[i];
    }
    return 0;
}

static const s_bot_seat *veh_seat_of(const s_bot_vehicle &v, long seat_unit, short seat_index)
{
    for (int i = 0; i < v.seat_count; i++) {
        if (v.seats[i].unit_index == seat_unit && v.seats[i].seat_index == seat_index)
            return &v.seats[i];
    }
    return 0;
}

// ---- Which links of the map a vehicle can be driven along ----
// 0 not looked at yet, 1 no, 2 narrow vehicles only, 3 those and wide ones, 4 any.
struct s_veh_link {
    short to;
    unsigned char cls;
};
static s_veh_link g_veh_links[BOT_MAX_WAYPOINTS][BOT_MAX_NEIGHBORS];
static long g_veh_links_scenario;
static int g_veh_links_count;  // the map's waypoint count when the links were last all looked at
static int g_veh_cursor;
static bool g_veh_ready;       // every link has been looked at once

// The ground and the room between two waypoints (the same in both directions).
static unsigned char veh_link_room(const real_point3d &A, const real_point3d &B)
{
    float dx = B.x - A.x, dy = B.y - A.y, dz = B.z - A.z;
    float d2 = sqrtf(dx * dx + dy * dy);
    if (d2 < 0.2f)
        return (fabsf(dz) < 0.3f) ? 3 : 1;
    if (d2 > 7.0f)
        return 1;
    // Ground all the way, level enough to drive on, and no step in it.
    // (Looked at every half a world unit or so: a kerb or the lip of a platform is a step a slope is not, and a
    // vehicle driven off one lands on its side.)
    int parts = (int)(d2 / 0.6f) + 1;
    if (parts < 4)
        parts = 4;
    if (parts > 10)
        parts = 10;
    float part = d2 / (float)parts;
    float prev_z = A.z;
    for (int i = 1; i < parts; i++) {
        float f = (float)i / (float)parts;
        real_point3d p = { A.x + dx * f, A.y + dy * f, A.z + dz * f + 1.0f };
        real_vector3d down = { 0.0f, 0.0f, -2.4f };
        float t = 1.0f, level = 1.0f;
        if (!bot_ray_static(p, down, &t, &level))
            return 1;
        float gz = p.z - 2.4f * t;
        // (Ground a vehicle rolls over on: anything steeper than about 28 degrees, across the way as much as along it.)
        if (level < 0.88f || fabsf(gz - prev_z) > 0.22f + part * 0.55f)
            return 1;
        prev_z = gz;
    }
    if (fabsf(B.z - prev_z) > 0.22f + part * 0.55f)
        return 1;
    // Nothing low overhead.
    {
        real_point3d mid = { A.x + dx * 0.5f, A.y + dy * 0.5f, A.z + dz * 0.5f + 0.5f };
        real_vector3d up = { 0.0f, 0.0f, 1.2f };
        if (bot_ray_static(mid, up, 0))
            return 1;
    }
    // Inside the map for a vehicle (some of a map's unseen barriers hold back vehicles and not people).
    if (bot_line_out_of_bounds(A, B, true))
        return 1;
    // Room either side: for something wide, and failing that for something narrow.
    float px = -dy / d2, py = dx / d2;
    for (int pass = 0; pass < 3; pass++) {
        float half = (pass == 0) ? 1.75f : (pass == 1) ? 1.15f : 0.62f;
        bool clear = true;
        for (int side = -1; side <= 1 && clear; side += 2) {
            float ox = px * half * (float)side, oy = py * half * (float)side;
            real_vector3d across = { ox, oy, 0.0f };
            real_vector3d along = { dx, dy, dz };
            real_point3d a = { A.x, A.y, A.z + 0.6f };
            real_point3d b = { B.x, B.y, B.z + 0.6f };
            real_point3d a_side = { A.x + ox, A.y + oy, A.z + 0.6f };
            if (bot_ray_static(a, across, 0) || bot_ray_static(b, across, 0) || bot_ray_static(a_side, along, 0)) {
                clear = false;
                break;
            }
            // (and ground under that side, not the edge of a drop)
            real_point3d over = { A.x + dx * 0.5f + ox, A.y + dy * 0.5f + oy, A.z + dz * 0.5f + 1.0f };
            real_vector3d down = { 0.0f, 0.0f, -2.6f };
            if (!bot_ray_static(over, down, 0))
                clear = false;
        }
        if (clear)
            return (unsigned char)(4 - pass);
    }
    return 1;
}

// One way along a link: the room, and whether the climb or the drop that way can be driven.
static unsigned char veh_link_one_way(const real_point3d &A, const real_point3d &B, unsigned char room)
{
    if (room <= 1)
        return room;
    float dx = B.x - A.x, dy = B.y - A.y, dz = B.z - A.z;
    float d2 = sqrtf(dx * dx + dy * dy);
    if (dz > d2 * 0.5f + 0.15f)
        return 1; // too steep to climb
    if (dz < -(d2 * 0.6f + 0.3f))
        return 1; // a drop
    return room;
}

// Looks at a few links a tick until all have been looked at, and afterwards at those that change (the map is still
// learned while it is played). Nothing is looked at on a map with no vehicles on it.
static void veh_graph_tick(long now_tick)
{
    (void)now_tick;
    if (g_veh_links_scenario != g_nav.built_for_scenario || g_nav.count < g_veh_links_count) {
        memset(g_veh_links, 0, sizeof(g_veh_links));
        g_veh_links_scenario = g_nav.built_for_scenario;
        g_veh_links_count = 0;
        g_veh_cursor = 0;
        g_veh_ready = false;
    }
    if (g_vehicle_count == 0 || !g_nav.flood_done || g_nav.count <= 0)
        return;
    long rays_before = g_static_rays;
    long budget = g_veh_ready ? 150 : 1200;
    int looked = 0;
    while (g_static_rays - rays_before < budget && looked < 400) {
        if (g_veh_cursor >= g_nav.count) {
            g_veh_cursor = 0;
            g_veh_links_count = g_nav.count;
            if (!g_veh_ready && bot_tele_on()) {
                int any = 0, narrow = 0, none = 0;
                for (int i = 0; i < g_nav.count; i++) {
                    for (int k = 0; k < g_nav.nodes[i].neighbor_count; k++) {
                        unsigned char c = g_veh_links[i][k].cls;
                        if (c >= 3) any++; else if (c == 2) narrow++; else none++;
                    }
                }
                char line[160];
                csnzprintf(line, sizeof(line), "botsim VG t=%ld nodes=%d wide=%d narrow=%d none=%d\n", now_tick,
                    g_nav.count, any, narrow, none);
                bot_tele_out(line);
            }
            g_veh_ready = true;
            break;
        }
        int a = g_veh_cursor++;
        looked++;
        const s_bot_waypoint &wa = g_nav.nodes[a];
        for (int k = 0; k < wa.neighbor_count && k < BOT_MAX_NEIGHBORS; k++) {
            int b = wa.neighbors[k];
            s_veh_link &l = g_veh_links[a][k];
            if (l.cls != 0 && l.to == (short)b)
                continue;
            l.to = (short)b;
            if (b < 0 || b >= g_nav.count) {
                l.cls = 1;
                continue;
            }
            const s_bot_waypoint &wb = g_nav.nodes[b];
            unsigned char room = veh_link_room(wa.pos, wb.pos);
            l.cls = veh_link_one_way(wa.pos, wb.pos, room);
            // The same ground serves the link back.
            for (int j = 0; j < wb.neighbor_count && j < BOT_MAX_NEIGHBORS; j++) {
                if (wb.neighbors[j] == a) {
                    g_veh_links[b][j].to = (short)a;
                    g_veh_links[b][j].cls = veh_link_one_way(wb.pos, wa.pos, room);
                }
            }
        }
    }
}

// Can something of this width be driven in a straight line from where it is to `to`? (Ground all the way that it
// will not roll over on, no step, and room either side.) A vehicle is steered for a point well ahead on its route
// when the ground between is open, not from one waypoint to the next.
static bool veh_straight_ok(const real_point3d &from, const real_point3d &to, int cls)
{
    float dx = to.x - from.x, dy = to.y - from.y, dz = to.z - from.z;
    float d2 = sqrtf(dx * dx + dy * dy);
    if (d2 < 0.5f)
        return fabsf(dz) < 1.2f;
    if (d2 > 26.0f || fabsf(dz) > d2 * 0.5f + 0.8f)
        return false;
    int steps = (int)(d2 / 1.0f) + 1;
    if (steps > 26)
        steps = 26;
    float seg = d2 / (float)steps;
    float ground[28];
    float prev_z = from.z;
    for (int i = 0; i <= steps; i++) {
        float f = (float)i / (float)steps;
        real_point3d p = { from.x + dx * f, from.y + dy * f, prev_z + 1.3f };
        real_vector3d down = { 0.0f, 0.0f, -3.4f };
        float t = 1.0f, level = 1.0f;
        if (!bot_ray_static(p, down, &t, &level))
            return false;
        float gz = p.z - 3.4f * t;
        if (i > 0 && (level < 0.88f || fabsf(gz - prev_z) > 0.22f + seg * 0.55f))
            return false;
        ground[i] = gz;
        prev_z = gz;
        real_point3d at = { p.x, p.y, gz };
        if (bot_out_of_bounds(at, true))
            return false;
    }
    if (fabsf(ground[steps] - to.z) > 1.0f)
        return false; // (that is another floor)
    float half = (cls >= 3) ? 1.75f : (cls >= 2) ? 1.15f : 0.62f;
    float px = -dy / d2 * half, py = dx / d2 * half;
    for (int i = 0; i < steps; i++) {
        float f0 = (float)i / (float)steps;
        real_vector3d along = { dx / (float)steps, dy / (float)steps, ground[i + 1] - ground[i] };
        for (int side = -1; side <= 1; side += 2) {
            real_point3d a = { from.x + dx * f0 + px * (float)side, from.y + dy * f0 + py * (float)side, ground[i] + 0.7f };
            if (bot_ray_static(a, along, 0))
                return false;
        }
    }
    return true;
}

static bool veh_link_ok(int a, int k, int cls)
{
    const s_veh_link &l = g_veh_links[a][k];
    return l.to == g_nav.nodes[a].neighbors[k] && l.cls >= (cls >= 3 ? 4 : cls >= 2 ? 3 : 2);
}

// Can something of this width be driven anywhere from this waypoint?
static bool veh_node_drivable(int node, int cls)
{
    if (node < 0 || node >= g_nav.count)
        return false;
    for (int k = 0; k < g_nav.nodes[node].neighbor_count; k++) {
        if (veh_link_ok(node, k, cls))
            return true;
    }
    return false;
}

// The nearest waypoint a vehicle of this width can be driven away from: where its route starts. (The nearest
// waypoint of all may be one only someone on foot can use, with no way on for a vehicle.)
static int veh_nearest_drivable(const real_point3d &pos, int cls)
{
    int best = -1;
    float best_d = 12.0f * 12.0f;
    for (int i = 0; i < g_nav.count; i++) {
        const s_bot_waypoint &wp = g_nav.nodes[i];
        if (wp.kind == 5)
            continue;
        float dz = wp.pos.z - pos.z;
        if (dz > 2.5f || dz < -2.5f)
            continue;
        float dx = wp.pos.x - pos.x, dy = wp.pos.y - pos.y;
        float d = dx * dx + dy * dy + dz * dz * 4.0f;
        if (d < best_d && veh_node_drivable(i, cls)) {
            best_d = d;
            best = i;
        }
    }
    return best;
}

// Waypoints a vehicle got stuck driving for: left out of every vehicle's route for half a minute, so the next one
// worked out goes another way instead of into the same rock.
struct s_veh_block {
    short node;
    long until_tick;
};
static s_veh_block g_veh_blocks[12];
static int g_veh_block_next;

static void veh_block_node(int node, long now_tick)
{
    s_veh_block &b = g_veh_blocks[g_veh_block_next++ % 12];
    b.node = (short)node;
    b.until_tick = now_tick + 900;
}

static bool veh_node_blocked(int node, long now_tick)
{
    for (int i = 0; i < 12; i++) {
        const s_veh_block &b = g_veh_blocks[i];
        if (b.until_tick != 0 && b.node == node && now_tick < b.until_tick && b.until_tick - now_tick <= 900)
            return true;
    }
    return false;
}

// The way to drive from one waypoint to another: writes the waypoints to pass, in order (not the one it starts
// from), and returns how many. When the goal cannot be driven to, the way ends at the nearest place to it that can
// (*complete is then false): from there it is on foot.
static int veh_route(int start, int goal, int cls, short *out, int max_out, bool *complete, long now_tick = 0)
{
    *complete = false;
    if (start < 0 || goal < 0 || start >= g_nav.count || goal >= g_nav.count)
        return 0;
    static float dist[BOT_MAX_WAYPOINTS];
    static short parent[BOT_MAX_WAYPOINTS];
    struct s_entry { float d; short node; };
    static s_entry heap[BOT_MAX_WAYPOINTS * BOT_MAX_NEIGHBORS + 1];
    static short path[BOT_MAX_WAYPOINTS];
    int heap_count = 0;
    for (int i = 0; i < g_nav.count; i++) {
        dist[i] = 1e30f;
        parent[i] = -1;
    }
    dist[start] = 0.0f;
    heap[heap_count].d = 0.0f;
    heap[heap_count++].node = (short)start;
    const real_point3d &goal_pos = g_nav.nodes[goal].pos;
    int nearest = start;
    float nearest_d = vec_dist(g_nav.nodes[start].pos, goal_pos);
    bool found = (start == goal);
    while (heap_count > 0 && !found) {
        s_entry top = heap[0];
        s_entry last = heap[--heap_count];
        int at = 0;
        for (;;) {
            int child = at * 2 + 1;
            if (child >= heap_count)
                break;
            if (child + 1 < heap_count && heap[child + 1].d < heap[child].d)
                child++;
            if (last.d <= heap[child].d)
                break;
            heap[at] = heap[child];
            at = child;
        }
        heap[at] = last;
        int cur = top.node;
        if (top.d > dist[cur])
            continue;
        if (cur == goal) {
            found = true;
            break;
        }
        float to_goal = vec_dist(g_nav.nodes[cur].pos, goal_pos);
        if (to_goal < nearest_d) {
            nearest_d = to_goal;
            nearest = cur;
        }
        const s_bot_waypoint &wp = g_nav.nodes[cur];
        for (int k = 0; k < wp.neighbor_count; k++) {
            if (!veh_link_ok(cur, k, cls))
                continue;
            int nb = wp.neighbors[k];
            if (now_tick != 0 && nb != goal && veh_node_blocked(nb, now_tick))
                continue;
            float step = vec_dist(wp.pos, g_nav.nodes[nb].pos);
            float nd = top.d + step;
            if (nd < dist[nb]) {
                dist[nb] = nd;
                parent[nb] = (short)cur;
                int pos = heap_count++;
                while (pos > 0) {
                    int up = (pos - 1) / 2;
                    if (heap[up].d <= nd)
                        break;
                    heap[pos] = heap[up];
                    pos = up;
                }
                heap[pos].d = nd;
                heap[pos].node = (short)nb;
            }
        }
    }
    int end = found ? goal : nearest;
    *complete = found;
    int n = 0;
    for (int at = end; at != start && at >= 0 && n < BOT_MAX_WAYPOINTS; at = parent[at])
        path[n++] = (short)at;
    int count = 0;
    for (int i = n - 1; i >= 0 && count < max_out; i--)
        out[count++] = path[i];
    return count;
}

// ---- What is on the map ----
static void veh_scan(long now_tick)
{
    if (now_tick >= g_vehicle_tick && now_tick - g_vehicle_tick < 6)
        return;
    g_vehicle_tick = now_tick;
    // (Which waypoint each one is at is kept from the last look while it has not moved.)
    static s_bot_vehicle before[BOT_MAX_VEHICLES];
    int before_count = g_vehicle_count;
    memcpy(before, g_vehicles, sizeof(before));
    g_vehicle_count = 0;
    s_data_array *objs = tls_object_header_data();
    if (!objs || !objs->data)
        return;
    long limit = objs->first_unallocated;
    if (limit > 2048)
        limit = 2048;
    for (long i = 0; i < limit && g_vehicle_count < BOT_MAX_VEHICLES; i++) {
        const s_object_header *hdr = (const s_object_header *)((const unsigned char *)objs->data + i * objs->size);
        if (!hdr || hdr->identifier == 0 || !hdr->datum || hdr->object_type != _object_type_vehicle)
            continue;
        const unit_datum *u = (const unit_datum *)hdr->datum;
        if (u->object.parent_object_index != NONE)
            continue; // a part of another vehicle: found through that one's seats
        if ((u->object.damage_flags & 4) != 0)
            continue; // wrecked
        long handle = ((long)(unsigned short)hdr->identifier << 16) | (i & 0xFFFF);
        s_bot_vehicle &v = g_vehicles[g_vehicle_count];
        memset(&v, 0, sizeof(v));
        v.index = handle;
        v.type = (int)vehicle_get_type(handle);
        v.pos = u->object.position;
        v.vel = u->object.linear_velocity;
        v.fwd = u->object.forward;
        v.up_k = u->object.up.k;
        v.speed = sqrtf(v.vel.i * v.vel.i + v.vel.j * v.vel.j);
        v.radius = u->object.bounding_radius;
        // On its side or its roof, and going nowhere. (Not the game's vehicle_is_flipped: that is true of anything
        // leaning past an angle a hillside reaches, wheels on the ground and driving.)
        v.flipped = (v.up_k < 0.3f && v.speed < 2.5f);
        // (Bounding sizes: Mongoose 0.8, Banshee 1.4, Warthog 1.5, Wraith 1.9.)
        // Width: 1 narrow (Mongoose, Ghost), 2 wide (Warthog), 3 very wide (Wraith, Scorpion).
        v.cls = (v.radius >= 1.7f || v.type == _vehicle_type_human_tank) ? 3 : (v.radius >= 1.3f ? 2 : 1);
        const vehicle_definition *vd = (const vehicle_definition *)tag_get(0, u->object.definition_index);
        const unit_definition *ud = (const unit_definition *)vd;
        v.has_boost = (ud && ((ud->flags >> 28) & 1) != 0);
        v.doomed = ((u->object.damage_flags & (1UL << 14)) != 0) ||
            (u->object.maximum_body_vitality > 0.0f && u->object.body_vitality <= 0.14f);
        v.drive = 1;
        if (v.type == _vehicle_type_human_tank || v.type == _vehicle_type_mantis) {
            v.drive = 3;
        } else if (v.type == _vehicle_type_alien_scout) {
            const vehicle_type_alien_scout_handling *h =
                vd ? (const vehicle_type_alien_scout_handling *)vd->alien_scout.address : 0;
            v.drive = (h && h->control_type == 4) ? 2 : 3;
        }
        v.side = -1;
        v.driver = NONE;
        v.node = -1;
        bool driver_seat_is_gunner = false;
        bool has_root_gunner_seat = false;
        unit_seat_source src[BOT_MAX_SEATS];
        short n = 0;
        unit_get_all_seats_internal(handle, src, &n, BOT_MAX_SEATS, 0);
        for (short k = 0; k < n; k++) {
            const unit_seat *def = src[k].definition;
            if (!def)
                continue;
            s_bot_seat &s = v.seats[v.seat_count++];
            s.unit_index = src[k].unit_index;
            s.seat_index = src[k].seat_index;
            s.role = (unsigned char)((def->flags & (1ul << 11)) ? _veh_seat_boarding
                : (def->flags & (1ul << 2)) ? _veh_seat_driver
                : (def->flags & (1ul << 3)) ? _veh_seat_gunner : _veh_seat_passenger);
            if (s.role == _veh_seat_driver && (def->flags & (1ul << 3)) != 0)
                driver_seat_is_gunner = true;
            if (s.role == _veh_seat_gunner) {
                v.has_gunner_seat = true;
                if (s.unit_index == handle)
                    has_root_gunner_seat = true;
            }
            s.occupant = unit_seat_get_occupant(s.unit_index, s.seat_index);
            s.occupant_side = -1;
            if (s.occupant != NONE) {
                s.occupant_side = -2;
                for (int p = 0; p < 16; p++) {
                    if (g_obj_players[p].present && g_obj_players[p].unit == s.occupant)
                        s.occupant_side = g_obj_players[p].side;
                }
                if (v.side == -1 || s.occupant_side >= 0)
                    v.side = s.occupant_side;
                if (s.role == _veh_seat_driver)
                    v.driver = s.occupant;
            } else if (s.role == _veh_seat_gunner || s.role == _veh_seat_passenger) {
                v.has_open_crew_seat = true;
            }
        }
        if (v.seat_count == 0)
            continue;
        // Tag-driven driver weapon inspection using the engine's own active-primary lookup (walks integrated
        // driver turrets flagged with unit_definition bit 27 like Wraith mortar & Scorpion cannon, ignores
        // passenger-manned turrets like Warthog & Prowler, and filters out non-damaging car horns!).
        long wep_owner = NONE;
        long drv_wep_0 = unit_get_active_primary_weapon(handle, &wep_owner);
        if (drv_wep_0 != NONE && (driver_seat_is_gunner || wep_owner != handle || !has_root_gunner_seat)) {
            const object_datum *wo = (const object_datum *)object_try_and_get_unsafe_and_verify_type(drv_wep_0, _object_mask_weapon);
            const weapon_definition *wd = wo ? (const weapon_definition *)tag_get(0, wo->definition_index) : 0;
            if (wd && wd->barrel_count > 0 && wd->barrels) {
                float grav = veh_world_gravity();
                int p_barrel = 0;
                if (wd->trigger_count > 0 && wd->triggers && wd->triggers[0].primary_barrel >= 0 &&
                    wd->triggers[0].primary_barrel < wd->barrel_count)
                {
                    p_barrel = wd->triggers[0].primary_barrel;
                }
                bool p_expl = false, p_dmg = false;
                veh_inspect_barrel_proj(wd, p_barrel, grav, &v.primary_speed, &v.primary_gravity, &p_expl, &p_dmg);
                if (p_dmg) {
                    v.driver_armed = true;
                    if (v.primary_gravity > grav * 0.25f && v.primary_speed > 2.0f && v.primary_speed < 48.0f)
                        v.driver_is_mortar = true;
                    // Secondary trigger on the primary vehicle weapon (Hornet rockets input=1, Banshee fuel-rod input=2).
                    for (long ti = 0; ti < wd->trigger_count && wd->triggers && !v.has_secondary; ti++) {
                        const s_weapon_trigger_definition &tr = wd->triggers[ti];
                        if ((tr.input == 1 || tr.input == 2) && tr.primary_barrel >= 0 && tr.primary_barrel < wd->barrel_count) {
                            bool s_dmg = false;
                            veh_inspect_barrel_proj(wd, tr.primary_barrel, grav, &v.sec_speed, &v.sec_gravity, &v.sec_is_explosive, &s_dmg);
                            if (s_dmg) {
                                v.has_secondary = true;
                                v.sec_input = (unsigned char)tr.input;
                            }
                        }
                    }
                    // Or a second mounted damaging weapon on the weapon owner (coax / secondary launcher).
                    const unit_datum *owner_u = (wep_owner != NONE)
                        ? (const unit_datum *)object_try_and_get_unsafe_and_verify_type(wep_owner, _object_mask_unit) : u;
                    long drv_wep_1 = owner_u ? owner_u->unit.weapon_object_indices[1] : NONE;
                    if (!v.has_secondary && drv_wep_1 != NONE && drv_wep_1 != drv_wep_0) {
                        const object_datum *wo2 = (const object_datum *)object_try_and_get_unsafe_and_verify_type(drv_wep_1, _object_mask_weapon);
                        const weapon_definition *wd2 = wo2 ? (const weapon_definition *)tag_get(0, wo2->definition_index) : 0;
                        if (wd2 && wd2->barrel_count > 0 && wd2->barrels) {
                            bool s_dmg = false;
                            veh_inspect_barrel_proj(wd2, 0, grav, &v.sec_speed, &v.sec_gravity, &v.sec_is_explosive, &s_dmg);
                            if (s_dmg) {
                                v.has_secondary = true;
                                v.sec_input = 1;
                            }
                        }
                    }
                }
            }
        }
        for (int b = 0; b < before_count; b++) {
            if (before[b].index == handle && before[b].node >= 0 && before[b].node < g_nav.count &&
                vec_dist_sq(before[b].pos, v.pos) < 0.25f)
            {
                v.node = before[b].node;
            }
        }
        if (v.node < 0 && g_nav.count > 0)
            v.node = nav_find_nearest(v.pos);
        if (bot_tele_on()) {
            // Once for each kind of vehicle: what it is.
            static long logged[24];
            static int logged_count;
            bool seen = false;
            for (int q = 0; q < logged_count && !seen; q++)
                seen = (logged[q] == u->object.definition_index);
            if (!seen && logged_count < 24) {
                logged[logged_count++] = u->object.definition_index;
                char roles[BOT_MAX_SEATS + 1];
                for (int q = 0; q < v.seat_count; q++)
                    roles[q] = (char)('0' + v.seats[q].role);
                roles[v.seat_count] = 0;
                char line[240];
                csnzprintf(line, sizeof(line),
                    "botsim V def=%ld type=%d r=%d cls=%d drive=%d seats=%s da=%d mo=%d sc=%d si=%d bs=%d x=%d y=%d z=%d\n",
                    u->object.definition_index & 0xFFFF, v.type, (int)(v.radius * 100.0f), v.cls, v.drive, roles,
                    v.driver_armed ? 1 : 0, v.driver_is_mortar ? 1 : 0, v.has_secondary ? 1 : 0, (int)v.sec_input,
                    v.has_boost ? 1 : 0, (int)(v.pos.x * 100.0f), (int)(v.pos.y * 100.0f), (int)(v.pos.z * 100.0f));
                bot_tele_out(line);
            }
        }
        g_vehicle_count++;
    }
    // Check for live explosive projectiles stuck/parented to any scanned vehicle (Plasma/Spike grenade bailout).
    if (g_vehicle_count > 0) {
        for (long i = 0; i < limit; i++) {
            const s_object_header *hdr = (const s_object_header *)((const unsigned char *)objs->data + i * objs->size);
            if (!hdr || hdr->identifier == 0 || !hdr->datum || hdr->object_type != _object_type_projectile)
                continue;
            const object_datum *po = (const object_datum *)hdr->datum;
            if (po->parent_object_index == NONE)
                continue;
            const projectile_definition *pd = (const projectile_definition *)tag_get(0, po->definition_index);
            if (!pd || pd->detonation_damage.index == NONE)
                continue;
            const s_damage_effect_definition *de = (const s_damage_effect_definition *)tag_get(0, pd->detonation_damage.index);
            if (!de || de->radius.upper < 1.2f || de->damage.damage_upper_bound.lower < 40.0f)
                continue;
            long phandle = ((long)(unsigned short)hdr->identifier << 16) | (i & 0xFFFF);
            long root_parent = object_get_ultimate_parent(phandle);
            for (int vi = 0; vi < g_vehicle_count; vi++) {
                if (g_vehicles[vi].index == po->parent_object_index || g_vehicles[vi].index == root_parent)
                    g_vehicles[vi].has_stuck_grenade = true;
            }
        }
    }
}

// ---- On foot: which one to walk to ----
// What a seat is worth walking for, in world units of walk (about 4.5 a unit of worth).
static float veh_driver_worth(const s_bot_vehicle &v)
{
    if (veh_type_flies(v.type))
        return k_bot_vehicles_fly ? 7.5f : 0.0f;
    if (!v.driver_armed)
        return (v.has_gunner_seat || v.cls >= 2) ? 4.5f : 3.0f; // Warthog, Prowler, Mongoose
    switch (v.type) {
    case _vehicle_type_human_tank: return 9.0f;
    case _vehicle_type_alien_scout:
    case _vehicle_type_mantis: return (v.cls >= 2) ? 8.2f : 6.8f; // Wraith, Ghost
    case _vehicle_type_chopper: return 6.5f;
    default: return 6.0f;
    }
}

// Is a teammate already walking to that seat? / to the wheel of that vehicle?
static bool veh_seat_spoken_for(int abs, long seat_unit, short seat_index)
{
    for (int b = 0; b < 16; b++) {
        if (b == abs || !g_obj_players[b].present || !g_obj_players[b].alive ||
            g_obj_players[b].side != g_obj_players[abs].side)
        {
            continue;
        }
        if (g_brains[b].veh_want != NONE && g_brains[b].veh_seat_unit == seat_unit && g_brains[b].veh_seat == seat_index)
            return true;
    }
    return false;
}

static bool veh_driver_coming(int abs, const s_bot_vehicle &v)
{
    if (v.driver != NONE)
        return true;
    for (int b = 0; b < 16; b++) {
        if (b == abs || !g_obj_players[b].present || !g_obj_players[b].alive ||
            g_obj_players[b].side != g_obj_players[abs].side)
        {
            continue;
        }
        if (g_brains[b].veh_want == v.index && g_brains[b].veh_role == _veh_seat_driver)
            return true;
    }
    return bot_order_driver_expected(abs, v.index); // told to man it by someone coming to drive
}

// A vehicle someone got out of because it would not move, and where: left alone by everyone while it is still there.
struct s_veh_wedged {
    long index;
    real_point3d pos;
    long until_tick;
};
static s_veh_wedged g_veh_wedged[8];
static int g_veh_wedged_next;

static void veh_mark_wedged(long index, const real_point3d &pos, long now_tick)
{
    s_veh_wedged &w = g_veh_wedged[g_veh_wedged_next++ % 8];
    w.index = index;
    w.pos = pos;
    w.until_tick = now_tick + 3600;
}

static bool veh_is_wedged(const s_bot_vehicle &v, long now_tick)
{
    for (int i = 0; i < 8; i++) {
        if (g_veh_wedged[i].index == v.index && now_tick < g_veh_wedged[i].until_tick && g_veh_wedged[i].until_tick != 0 &&
            now_tick > g_veh_wedged[i].until_tick - 3700 && vec_dist_sq(g_veh_wedged[i].pos, v.pos) < 9.0f)
        {
            return true;
        }
    }
    return false;
}

// Is this vehicle somewhere a player can get to? Worked out once for each place it stops at.
struct s_veh_bounds {
    long index;
    real_point3d pos;
    bool in_bounds;
};
static s_veh_bounds g_veh_bounds[BOT_MAX_VEHICLES];
static int g_veh_bounds_next;

static bool veh_in_bounds(const s_bot_vehicle &v)
{
    for (int i = 0; i < BOT_MAX_VEHICLES; i++) {
        if (g_veh_bounds[i].index == v.index && vec_dist_sq(g_veh_bounds[i].pos, v.pos) < 0.25f)
            return g_veh_bounds[i].in_bounds;
    }
    bool ok = false;
    if (v.node >= 0 && v.node < g_nav.count && vec_dist(g_nav.nodes[v.node].pos, v.pos) < 6.0f && !bot_out_of_bounds(v.pos)) {
        // A spot beside it, on each of four sides: one that can be walked to is enough.
        float reach = v.radius * 0.8f + 0.35f;
        float base = atan2f(v.fwd.j, v.fwd.i) + 1.5708f;
        for (int side = 0; side < 4 && !ok; side++) {
            float a = base + (float)side * 1.5708f;
            real_point3d beside = { v.pos.x + cosf(a) * reach, v.pos.y + sinf(a) * reach, v.pos.z + 0.3f };
            ok = nav_can_walk_to(beside);
        }
    }
    s_veh_bounds &slot = g_veh_bounds[g_veh_bounds_next++ % BOT_MAX_VEHICLES];
    slot.index = v.index;
    slot.pos = v.pos;
    slot.in_bounds = ok;
    if (bot_tele_on())
        tele_event(g_vehicle_tick, -1, "vbounds", v.type, ok ? 1 : 0);
    return ok;
}

static bool veh_choose(long now_tick, int abs, const real_point3d &my_pos, bool carrying, float trip, bool posted)
{
    s_bot_brain &brain = g_brains[abs];
    // In a game won on the objective, a vehicle is for getting to it from far off, not a detour on the way to a
    // place close by (mp_bots_game.inl).
    if (game_objective_first() && trip < 35.0f)
        return false;
    int side = g_obj_players[abs].side;
    float best = 0.0f;
    const s_bot_vehicle *best_v = 0;
    const s_bot_seat *best_s = 0;
    for (int i = 0; i < g_vehicle_count; i++) {
        const s_bot_vehicle &v = g_vehicles[i];
        if (v.index == brain.veh_shun && now_tick < brain.veh_shun_until_tick)
            continue;
        if (v.radius > 4.5f || v.speed > 2.0f || v.flipped || v.doomed || v.has_stuck_grenade || veh_is_wedged(v, now_tick))
            continue; // (too big, on the move, flipped, burning/stuck-grenade, or wedged)
        if (v.side != -1 && v.side != side)
            continue;
        float d = vec_dist(my_pos, v.pos);
        if (d > 30.0f || fabsf(my_pos.z - v.pos.z) > 6.0f)
            continue;
        if (brain.plan_kind != 0 && d > 12.0f)
            continue; // (set off somewhere with a plan: only one close by is worth the turn)
        // Out of bounds: somewhere the bots' map does not reach, or cannot be walked to from it (behind a fence, under
        // the floor, past the edge of the map). Scenery, as far as anyone on foot is concerned.
        if (!veh_in_bounds(v))
            continue;
        for (int k = 0; k < v.seat_count; k++) {
            const s_bot_seat &s = v.seats[k];
            if (s.occupant != NONE || s.role == _veh_seat_boarding)
                continue;
            float worth = 0.0f;
            if (s.role == _veh_seat_driver) {
                // (Nobody drives with a flag or a bomb in their hands; flying craft do not need ground road links.)
                if (carrying || (!veh_type_flies(v.type) && !veh_node_drivable(v.node, v.cls)))
                    continue;
                // Something that is only a ride (no gun for whoever drives it — Warthog, Prowler, Mongoose):
                // for a long way to go, and not for someone whose job is to stay where they are.
                if (!veh_is_driver_armed(v) && (posted || trip < (v.cls >= 2 ? 20.0f : 30.0f) || d > trip * 0.4f))
                    continue;
                worth = veh_driver_worth(v);
                if (worth > 0.0f && trip > 40.0f)
                    worth += 2.0f; // a long way to go
            } else if (s.role == _veh_seat_gunner) {
                if (carrying || posted || !veh_driver_coming(abs, v))
                    continue;
                worth = (!veh_is_driver_armed(v)) ? 6.0f : 3.5f; // Warthog & Prowler turrets before Wraith mini-turret
            } else if (carrying) {
                // With the flag: a lift home, when home is a long way off, the driver is already sitting there and
                // the vehicle is right here.
                if (v.driver == NONE || trip < 35.0f || d > 12.0f)
                    continue;
                worth = 6.0f;
            } else {
                if (posted || !veh_driver_coming(abs, v))
                    continue;
                worth = (v.type == _vehicle_type_vtol) ? 4.5f : ((trip > 40.0f) ? 3.0f : 0.0f);
            }
            if (worth <= 0.0f || veh_seat_spoken_for(abs, s.unit_index, s.seat_index))
                continue;
            float score = worth - d * 0.22f;
            if (score > best) {
                best = score;
                best_v = &v;
                best_s = &s;
            }
        }
    }
    if (!best_v)
        return false;
    brain.veh_want = best_v->index;
    brain.veh_seat_unit = best_s->unit_index;
    brain.veh_seat = best_s->seat_index;
    brain.veh_role = best_s->role;
    brain.veh_want_tick = now_tick;
    brain.veh_door_tick = 0;
    brain.veh_near = vec_dist(my_pos, best_v->pos);
    brain.veh_near_tick = now_tick;
    tele_event(now_tick, abs, "vwant", best_v->type, best_s->role);
    return true;
}

// Where to stand to get into a seat, and what to look at there: the game lets a player in who is within the seat's
// reach of its entry marker, on the open side of it, and looking at it.
static bool veh_seat_entry(const s_bot_seat &s, const real_point3d &from, real_point3d *stand, real_point3d *mark)
{
    const unit_datum *u = (const unit_datum *)object_try_and_get_unsafe_and_verify_type(s.unit_index, _object_mask_unit);
    if (!u)
        return false;
    const unit_definition *def = (const unit_definition *)tag_get(0, u->object.definition_index);
    if (!def || s.seat_index < 0 || s.seat_index >= def->seats.count())
        return false;
    const unit_seat *seat = &def->seats[s.seat_index];
    object_marker markers[4];
    short n = internal_object_get_markers_by_string_id(s.unit_index, seat->entry_marker_name, markers, 4, false);
    if (n <= 0)
        return false;
    int pick = 0;
    float pick_d = 1e30f;
    for (short i = 0; i < n && i < 4; i++) {
        float d = vec_dist_sq(from, markers[i].matrix.position);
        if (d < pick_d) {
            pick_d = d;
            pick = i;
        }
    }
    float r = clampf(seat->entry_radius, 0.5f, 2.5f);
    const real_point3d &m = markers[pick].matrix.position;
    const real_vector3d &f = markers[pick].matrix.forward;
    *mark = m;
    stand->x = m.x + f.i * r * 0.5f;
    stand->y = m.y + f.j * r * 0.5f;
    stand->z = m.z - 0.5f;
    return true;
}

// On foot: is there a vehicle to get into? When there is, `task` becomes the walk to its seat and `look` what to
// look at once there.
static bool veh_on_foot(long now_tick, int abs, const real_point3d &my_pos, bool carrying, bool enemy_near, float trip,
    bool posted, s_bot_task *task, real_point3d *look)
{
    s_bot_brain &brain = g_brains[abs];
    if (brain.veh_in != NONE) {
        tele_event(now_tick, abs, "vout", brain.veh_leave, now_tick - brain.veh_in_tick);
        long prev_veh = brain.veh_in;
        int prev_leave = brain.veh_leave;
        brain.veh_in = NONE;
        brain.veh_leave = 0;
        // Out because it went over: put it back on its wheels.
        // Out because the driver died/left: hop straight into the open driver seat if the vehicle is healthy & safe!
        if (prev_leave == _veh_leave_flipped) {
            bot_telemetry_note_flip(my_pos);
            brain.veh_flip = prev_veh;
            brain.veh_flip_until_tick = now_tick + 240;
            brain.veh_shun_until_tick = 0;
            brain.veh_think_tick = now_tick;
        } else if (prev_leave == _veh_leave_no_driver && !carrying && !enemy_near) {
            const s_bot_vehicle *sv = veh_find(prev_veh);
            const s_bot_seat *drv = 0;
            if (sv && !sv->flipped && !sv->doomed && !sv->has_stuck_grenade && sv->speed < 3.0f &&
                !veh_is_wedged(*sv, now_tick) && (sv->driver_armed || !posted) &&
                (veh_type_flies(sv->type) || veh_node_drivable(sv->node, sv->cls)))
            {
                for (int k = 0; k < sv->seat_count; k++) {
                    if (sv->seats[k].role == _veh_seat_driver && sv->seats[k].occupant == NONE &&
                        !veh_seat_spoken_for(abs, sv->seats[k].unit_index, sv->seats[k].seat_index))
                    {
                        drv = &sv->seats[k];
                        break;
                    }
                }
            }
            if (sv && drv) {
                brain.veh_shun = NONE;
                brain.veh_shun_until_tick = 0;
                brain.veh_want = sv->index;
                brain.veh_seat_unit = drv->unit_index;
                brain.veh_seat = drv->seat_index;
                brain.veh_role = _veh_seat_driver;
                brain.veh_want_tick = now_tick;
                brain.veh_door_tick = 0;
                brain.veh_near = vec_dist(my_pos, sv->pos);
                brain.veh_near_tick = now_tick;
                brain.veh_think_tick = now_tick;
                tele_event(now_tick, abs, "vswap", sv->type, 0);
            } else {
                brain.veh_think_tick = now_tick + 120 + (long)(bot_rand() % 90u);
            }
        } else {
            brain.veh_think_tick = now_tick + 150 + (long)(bot_rand() % 150u);
        }
    }
    if (brain.veh_flip != NONE) {
        const s_bot_vehicle *fv = veh_find(brain.veh_flip);
        if (!fv || !fv->flipped || now_tick >= brain.veh_flip_until_tick || enemy_near || carrying ||
            vec_dist(my_pos, fv->pos) > 12.0f)
        {
            brain.veh_flip = NONE;
        } else {
            obj_task(task, _bot_task_board, 1, fv->pos);
            task->object_index = fv->index;
            task->key = -2; // (to turn it over, not to get in)
            task->radius = 1.0f;
            *look = fv->pos;
            return true;
        }
    }
    if (!g_veh_ready || g_vehicle_count == 0) {
        brain.veh_want = NONE;
        return false;
    }
    int side = g_obj_players[abs].side;
    const s_bot_vehicle *v = 0;
    const s_bot_seat *s = 0;
    if (brain.veh_want != NONE) {
        v = veh_find(brain.veh_want);
        s = v ? veh_seat_of(*v, brain.veh_seat_unit, brain.veh_seat) : 0;
        bool ok = (v && s && s->occupant == NONE && !v->flipped && !v->doomed && !v->has_stuck_grenade &&
            v->speed < 3.0f && (v->side == -1 || v->side == side) &&
            !(carrying && s->role != _veh_seat_passenger));
        if (ok && s->role != _veh_seat_driver && !veh_driver_coming(abs, *v))
            ok = false;
        if (ok) {
            float d = vec_dist(my_pos, v->pos);
            if (d < brain.veh_near - 1.5f) {
                brain.veh_near = d;
                brain.veh_near_tick = now_tick;
            }
            // Getting no nearer, or too long getting there: it is not worth it after all.
            if (now_tick - brain.veh_near_tick > 120 || now_tick - brain.veh_want_tick > 450) {
                tele_event(now_tick, abs, "vgiveup", v->type, 10 + s->role);
                brain.veh_shun = brain.veh_want;
                brain.veh_shun_until_tick = now_tick + 1800;
                ok = false;
            }
        }
        if (!ok) {
            brain.veh_want = NONE;
            brain.veh_think_tick = now_tick + 30;
            v = 0;
            s = 0;
        }
    }
    if (brain.veh_want == NONE) {
        if (now_tick < brain.veh_think_tick || enemy_near)
            return false;
        brain.veh_think_tick = now_tick + 40 + (long)(bot_rand() % 40u);
        if (!veh_choose(now_tick, abs, my_pos, carrying, trip, posted))
            return false;
        v = veh_find(brain.veh_want);
        s = v ? veh_seat_of(*v, brain.veh_seat_unit, brain.veh_seat) : 0;
        if (!v || !s) {
            brain.veh_want = NONE;
            return false;
        }
    }
    real_point3d stand, mark;
    if (!veh_seat_entry(*s, my_pos, &stand, &mark)) {
        stand = v->pos;
        mark = v->pos;
    }
    obj_task(task, _bot_task_board, 1, stand);
    task->object_index = s->unit_index;
    task->key = (int)s->seat_index;
    task->radius = 1.0f;
    // Nearly there, and it is something to fight from: getting in comes before the fight.
    if (vec_dist(my_pos, stand) < 7.0f && (s->role == _veh_seat_gunner || veh_is_driver_armed(*v)))
        task->weight = 2;
    *look = mark;
    // Standing at the door and not let in: leave this one alone for a while.
    if (vec_dist_2d(my_pos, stand) < 1.0f) {
        if (brain.veh_door_tick == 0) {
            brain.veh_door_tick = now_tick;
        } else if (now_tick - brain.veh_door_tick > 75) {
            tele_event(now_tick, abs, "vgiveup", v->type, s->role);
            brain.veh_shun = brain.veh_want;
            brain.veh_shun_until_tick = now_tick + 450;
            brain.veh_want = NONE;
            return false;
        }
    } else {
        brain.veh_door_tick = 0;
    }
    return true;
}

// ---- In the seat ----
struct s_veh_ctx {
    long now_tick;
    long abs;
    player_datum *me;
    unit_datum *my_unit;
    s_bot_brain *brain;
    const s_bot_skill_profile *skill;
    float dt;
    real_point3d my_pos, my_eye;
    unit_datum *enemy_unit; // whoever the bot is fighting (in sight), or 0
    real_point3d enemy_pos;
    real_vector3d enemy_vel;
    float enemy_dist;
    long enemy_vehicle_index;
    bool has_enemy_area;
    real_point3d enemy_area_pos;
    const s_bot_task *task;
    bool carrying;
    float cur_shield;
    bool recently_hit;
    player_action *action;
};

static float veh_yaw_to(const real_point3d &from, const real_point3d &to)
{
    return atan2f(to.y - from.y, to.x - from.x);
}

// ---- Map-agnostic aerial bounds (derived from g_nav, zero hardcoded map coords) ----
struct s_veh_air_bounds {
    long scenario;
    int nav_count;
    float min_x, max_x, min_y, max_y;
    float center_x, center_y, avg_z;
    bool valid;
};
static s_veh_air_bounds g_veh_air_bounds;

static const s_veh_air_bounds &veh_get_air_bounds()
{
    long scen = g_veh_links_scenario;
    if (g_veh_air_bounds.valid && g_veh_air_bounds.scenario == scen && g_veh_air_bounds.nav_count == g_nav.count)
        return g_veh_air_bounds;
    g_veh_air_bounds.scenario = scen;
    g_veh_air_bounds.nav_count = g_nav.count;
    g_veh_air_bounds.valid = false;
    if (g_nav.count <= 0)
        return g_veh_air_bounds;
    float min_x = 1e9f, max_x = -1e9f, min_y = 1e9f, max_y = -1e9f;
    double sx = 0.0, sy = 0.0, sz = 0.0;
    for (int i = 0; i < g_nav.count; i++) {
        const real_point3d &p = g_nav.nodes[i].pos;
        if (p.x < min_x) min_x = p.x;
        if (p.x > max_x) max_x = p.x;
        if (p.y < min_y) min_y = p.y;
        if (p.y > max_y) max_y = p.y;
        sx += p.x;
        sy += p.y;
        sz += p.z;
    }
    g_veh_air_bounds.min_x = min_x;
    g_veh_air_bounds.max_x = max_x;
    g_veh_air_bounds.min_y = min_y;
    g_veh_air_bounds.max_y = max_y;
    g_veh_air_bounds.center_x = (float)(sx / (double)g_nav.count);
    g_veh_air_bounds.center_y = (float)(sy / (double)g_nav.count);
    g_veh_air_bounds.avg_z = (float)(sz / (double)g_nav.count);
    g_veh_air_bounds.valid = true;
    return g_veh_air_bounds;
}

static bool veh_air_in_bounds(const real_point3d &p, float margin)
{
    const s_veh_air_bounds &b = veh_get_air_bounds();
    if (!b.valid)
        return !bot_out_of_bounds(p, true);
    if (p.x < b.min_x - margin || p.x > b.max_x + margin ||
        p.y < b.min_y - margin || p.y > b.max_y + margin)
    {
        return false;
    }
    return !bot_out_of_bounds(p, true);
}

static float veh_air_ground_agl(const real_point3d &pos, float *out_ground_z = 0)
{
    real_point3d from = { pos.x, pos.y, pos.z + 0.5f };
    real_vector3d down = { 0.0f, 0.0f, -45.0f };
    float t = 1.0f;
    if (bot_ray_static(from, down, &t, 0)) {
        float gz = from.z - 45.0f * t;
        if (out_ground_z) *out_ground_z = gz;
        return pos.z - gz;
    }
    const s_veh_air_bounds &b = veh_get_air_bounds();
    float gz = b.valid ? b.avg_z : (pos.z - 12.0f);
    if (out_ground_z) *out_ground_z = gz;
    return pos.z - gz;
}

static bool veh_pick_air_goal(const s_bot_vehicle &v, const s_veh_ctx &c, float hover_agl, real_point3d *out)
{
    const s_veh_air_bounds &b = veh_get_air_bounds();
    if (g_nav.count <= 0)
        return false;
    // Prefer objective, last-known enemy, or fair enemy area when inside map bounds; otherwise pick an open map node.
    real_point3d anchor = { b.center_x, b.center_y, b.avg_z };
    bool have_anchor = false;
    if (c.task->kind == _bot_task_hunt || c.task->kind == _bot_task_guard || c.task->kind == _bot_task_take ||
        c.task->kind == _bot_task_stand)
    {
        anchor = c.task->pos;
        have_anchor = true;
    } else if (c.brain->has_last_known_enemy && c.now_tick - c.brain->target_lost_tick < 240) {
        anchor = c.brain->last_known_enemy_pos;
        have_anchor = true;
    } else if (c.has_enemy_area) {
        anchor = c.enemy_area_pos;
        have_anchor = true;
    }
    int best = -1;
    float best_score = -1e30f;
    for (int tries = 0; tries < 28; tries++) {
        int cand = (int)(bot_rand() % (unsigned int)g_nav.count);
        const real_point3d &p = g_nav.nodes[cand].pos;
        float d = vec_dist_2d(v.pos, p);
        if (d < 22.0f)
            continue;
        real_point3d sky = { p.x, p.y, p.z + hover_agl };
        if (!veh_air_in_bounds(sky, 2.0f))
            continue;
        // Prefer open sky (no low roof right over the waypoint).
        real_point3d up_from = { p.x, p.y, p.z + 1.5f };
        real_vector3d up_ray = { 0.0f, 0.0f, hover_agl + 3.0f };
        if (bot_ray_static(up_from, up_ray, 0))
            continue;
        float score = bot_rand_float() * 8.0f - fabsf(d - 42.0f) * 0.08f;
        if (have_anchor)
            score -= vec_dist_2d(anchor, p) * 0.14f;
        if (score > best_score) {
            best_score = score;
            best = cand;
        }
    }
    if (best >= 0) {
        *out = g_nav.nodes[best].pos;
        out->z += hover_agl;
        return true;
    }
    // Fallback: orbit map center at cruising altitude.
    out->x = b.center_x + (bot_rand_signed() * 14.0f);
    out->y = b.center_y + (bot_rand_signed() * 14.0f);
    out->z = b.avg_z + hover_agl;
    return true;
}

// Check if a bot or approaching human teammate wants an open seat on this multi-seat vehicle.
// Immediately cancelled under fire or close threat so drivers never sit like ducks.
static bool veh_should_wait_for_crew(const s_bot_vehicle &v, const s_veh_ctx &c, long root)
{
    s_bot_brain &brain = *c.brain;
    if (!v.has_open_crew_seat || v.doomed || v.has_stuck_grenade)
        return false;
    if (c.recently_hit || c.cur_shield < 0.65f || (c.enemy_unit && c.enemy_dist < 24.0f)) {
        brain.veh_human_wait_tick = 0;
        return false;
    }
    if (bot_order_wait_for_issuer((int)c.abs, root))
        return true; // told to drive it: for whoever said so
    const int my_side = g_obj_players[c.abs].side;
    // 1. Bot teammates already walking to this vehicle (first 10s after boarding).
    if (!c.enemy_unit && c.now_tick - brain.veh_in_tick < 300) {
        for (int b = 0; b < 16; b++) {
            if (b == c.abs || !g_obj_players[b].present || !g_obj_players[b].alive ||
                g_obj_players[b].side != my_side || !g_obj_players[b].bot)
            {
                continue;
            }
            if (g_brains[b].veh_want == root && vec_dist_2d(g_obj_players[b].pos, v.pos) < 16.0f)
                return true;
        }
    }
    // 2. Human teammates approaching or facing the vehicle within 14 wu (wait up to 4.5s).
    bool human_approaching = false;
    for (int p = 0; p < 16; p++) {
        const s_obj_player &o = g_obj_players[p];
        if (p == c.abs || !o.present || !o.alive || o.side != my_side || o.bot)
            continue;
        bool aboard = false;
        for (int k = 0; k < v.seat_count; k++)
            aboard = aboard || (v.seats[k].occupant == o.unit);
        if (aboard)
            continue;
        float d2 = vec_dist_2d(o.pos, v.pos);
        if (d2 > 14.0f || fabsf(o.pos.z - v.pos.z) > 4.0f)
            continue;
        const unit_datum *hu = (const unit_datum *)object_try_and_get_unsafe_and_verify_type(o.unit, _object_mask_unit);
        if (!hu)
            continue;
        float tx = v.pos.x - o.pos.x, ty = v.pos.y - o.pos.y;
        float tl = sqrtf(tx * tx + ty * ty);
        if (tl < 0.1f) {
            human_approaching = true;
            break;
        }
        tx /= tl; ty /= tl;
        float hspd = sqrtf(hu->object.linear_velocity.i * hu->object.linear_velocity.i +
                           hu->object.linear_velocity.j * hu->object.linear_velocity.j);
        float vel_dot = (hspd > 0.4f)
            ? ((hu->object.linear_velocity.i * tx + hu->object.linear_velocity.j * ty) / hspd) : 0.0f;
        float fl = sqrtf(hu->unit.facing_vector.i * hu->unit.facing_vector.i +
                         hu->unit.facing_vector.j * hu->unit.facing_vector.j);
        float face_dot = (fl > 0.2f)
            ? ((hu->unit.facing_vector.i * tx + hu->unit.facing_vector.j * ty) / fl) : 0.0f;
        if (vel_dot > 0.35f || (d2 < 8.5f && face_dot > 0.55f)) {
            human_approaching = true;
            break;
        }
    }
    if (human_approaching) {
        if (brain.veh_human_wait_tick == 0)
            brain.veh_human_wait_tick = c.now_tick;
        if (c.now_tick - brain.veh_human_wait_tick < 135)
            return true;
    } else if (brain.veh_human_wait_tick != 0 && c.now_tick - brain.veh_human_wait_tick > 180) {
        brain.veh_human_wait_tick = 0;
    }
    return false;
}

// ---- Banshee (_vehicle_type_alien_fighter) 3D Flight Controller ----
static void veh_fly_banshee(const s_bot_vehicle &v, const s_veh_ctx &c, long root,
    bool aiming, float enemy_yaw, float enemy_pitch, float hull_yaw,
    float *move_fwd, float *move_left, unsigned long *flags,
    float *want_yaw, float *want_pitch, float *turn_gain, int *branch, int *leave)
{
    s_bot_brain &brain = *c.brain;
    const long now_tick = c.now_tick;
    const real_point3d &vpos = v.pos;
    const s_veh_air_bounds &ab = veh_get_air_bounds();

    float ground_z = vpos.z - 10.0f;
    float agl = veh_air_ground_agl(vpos, &ground_z);
    float fly_yaw = (v.speed > 1.5f) ? atan2f(v.vel.j, v.vel.i) : hull_yaw;

    // Obstacle feelers (forward, left-30deg, right-30deg, ceiling).
    real_point3d nose = { vpos.x, vpos.y, vpos.z + 0.6f };
    float look_d = clampf(16.0f + v.speed * 0.9f, 16.0f, 30.0f);
    real_vector3d ray_f = { cosf(fly_yaw) * look_d, sinf(fly_yaw) * look_d, clampf(v.vel.k * 0.6f, -6.0f, 4.0f) };
    real_vector3d ray_l = { cosf(fly_yaw + 0.48f) * 20.0f, sinf(fly_yaw + 0.48f) * 20.0f, 1.5f };
    real_vector3d ray_r = { cosf(fly_yaw - 0.48f) * 20.0f, sinf(fly_yaw - 0.48f) * 20.0f, 1.5f };
    real_vector3d ray_up = { 0.0f, 0.0f, 10.0f };
    float tf = 1.0f, tl = 1.0f, tr = 1.0f, tup = 1.0f;
    bool hit_f = bot_ray_static(nose, ray_f, &tf, 0);
    bool hit_l = bot_ray_static(nose, ray_l, &tl, 0);
    bool hit_r = bot_ray_static(nose, ray_r, &tr, 0);
    bool hit_up = bot_ray_static(nose, ray_up, &tup, 0);
    float clear_f = hit_f ? (tf * look_d) : look_d;
    float ceil_clear = hit_up ? (tup * 10.0f) : 10.0f;

    real_point3d ahead_pt = { vpos.x + cosf(fly_yaw) * 18.0f, vpos.y + sinf(fly_yaw) * 18.0f, vpos.z };
    real_point3d above_pt = { vpos.x, vpos.y, vpos.z + 3.5f };
    real_point3d below_pt = { vpos.x, vpos.y, vpos.z - 4.0f };
    bool soft_ceil_hit = bot_out_of_bounds(above_pt, true) && !bot_out_of_bounds(below_pt, true);
    bool oob_now = !veh_air_in_bounds(vpos, 6.0f) && !soft_ceil_hit;
    bool oob_ahead = !veh_air_in_bounds(ahead_pt, 4.0f) && !soft_ceil_hit;

    // State machine: 0 takeoff, 1 cruise, 2 strafe, 3 pullup.
    if (now_tick - brain.veh_in_tick < 40 && agl < 7.5f) {
        brain.veh_air_state = 0;
    } else if (brain.veh_air_state == 0 && (agl >= 7.0f || now_tick - brain.veh_in_tick >= 60)) {
        brain.veh_air_state = 1;
        brain.veh_air_tick = now_tick;
    }

    if (brain.veh_air_state == 3 && now_tick >= brain.veh_air_tick && agl > 6.0f) {
        brain.veh_air_state = 1;
        brain.veh_air_tick = now_tick;
    }

    if (brain.veh_air_state == 1 && aiming && !oob_ahead && !oob_now &&
        c.enemy_dist > 12.0f && c.enemy_dist < 82.0f && agl > 4.5f &&
        fabsf(angle_diff(hull_yaw, enemy_yaw)) < 1.90f && enemy_pitch > -1.00f)
    {
        brain.veh_air_state = 2;
        brain.veh_air_tick = now_tick + 140; // max ~4.6s attack pass
    }

    if (brain.veh_air_state == 2) {
        if (!aiming || c.enemy_dist < 13.0f || agl < 4.5f || clear_f < 13.0f ||
            oob_ahead || oob_now || now_tick >= brain.veh_air_tick || enemy_pitch < -1.05f)
        {
            brain.veh_air_state = 3;
            brain.veh_air_tick = now_tick + 55; // ~1.8s climb-out & bank
            if ((bot_rand() & 1) == 0)
                brain.veh_orbit = -brain.veh_orbit;
        }
    }

    *turn_gain = 1.75f;
    *move_fwd = 1.0f;
    *move_left = 0.0f;

    if (brain.veh_air_state == 0) {
        // Takeoff: climb smoothly out of spawn pad toward map center.
        *want_yaw = ab.valid ? atan2f(ab.center_y - vpos.y, ab.center_x - vpos.x) : hull_yaw;
        *want_pitch = (ceil_clear > 5.0f) ? 0.40f : 0.08f;
        *move_fwd = 1.0f;
        *branch = 21;
    } else if (brain.veh_air_state == 2 && aiming) {
        // Dive-strafe attack pass: slow slightly for accuracy, line up nose on enemy.
        *want_yaw = enemy_yaw;
        *want_pitch = clampf(enemy_pitch, -0.85f, 0.45f);
        *move_fwd = (c.enemy_dist < 30.0f) ? 0.15f : 0.60f;
        *turn_gain = 1.60f;
        *branch = 24;
    } else if (brain.veh_air_state == 3) {
        // Pull-up & break-away: climb, bank laterally, boost or barrel-roll if hurt!
        *want_yaw = wrap_yaw(hull_yaw + 1.05f * (float)brain.veh_orbit);
        *want_pitch = (ceil_clear > 5.0f && agl < 16.0f) ? 0.40f : 0.04f;
        *move_fwd = 1.0f;
        if (v.has_boost && clear_f > 18.0f && !oob_ahead && (c.cur_shield < 0.45f || c.recently_hit || agl > 6.5f))
            *flags |= (1UL << 11);
        // Evasive barrel-roll trick when taking heavy damage with altitude to spare.
        if (c.recently_hit && c.cur_shield < 0.55f && agl > 8.5f && clear_f > 18.0f && ((now_tick % 45) == 0)) {
            *flags &= ~(1UL << 11);
            *flags |= (1UL << 1);
            *move_left = (float)brain.veh_orbit;
        }
        *branch = 21;
    } else {
        // Cruise / aerial hunt across map at ~9.5 wu AGL; bank onto spotted enemies immediately!
        if (aiming && !oob_now && !oob_ahead) {
            *want_yaw = enemy_yaw;
            *want_pitch = clampf((ground_z + 9.5f - vpos.z) * 0.07f, -0.30f, 0.36f);
            *move_fwd = 0.85f;
            *branch = 24;
        } else {
            if (now_tick >= brain.veh_air_goal_tick || vec_dist_2d(vpos, brain.veh_air_goal) < 16.0f ||
                !veh_air_in_bounds(brain.veh_air_goal, 2.0f))
            {
                if (veh_pick_air_goal(v, c, 9.5f, &brain.veh_air_goal))
                    brain.veh_air_goal_tick = now_tick + 180;
                else
                    brain.veh_air_goal_tick = now_tick + 60;
            }
            *want_yaw = veh_yaw_to(vpos, brain.veh_air_goal);
            float want_z = ground_z + 9.5f;
            if (brain.veh_air_goal.z > want_z && brain.veh_air_goal.z < ground_z + 16.0f)
                want_z = brain.veh_air_goal.z;
            *want_pitch = clampf((want_z - vpos.z) * 0.08f, -0.34f, 0.38f);
            *move_fwd = 1.0f;
            if (v.has_boost && clear_f > 22.0f && !oob_ahead && fabsf(angle_diff(hull_yaw, *want_yaw)) < 0.25f &&
                agl > 7.5f && ((now_tick % 90) < 30))
            {
                *flags |= (1UL << 11);
            }
            *branch = 21;
        }
    }

    // ---- Emergency 3D safety overrides (terrain floor, ceiling/soft-ceiling, walls, map boundaries) ----
    if (oob_now || oob_ahead) {
        if (ab.valid)
            *want_yaw = atan2f(ab.center_y - vpos.y, ab.center_x - vpos.x);
        else
            *want_yaw = wrap_yaw(hull_yaw + 2.4f);
        *want_pitch = clampf(*want_pitch, -0.40f, 0.22f);
        *flags &= ~(1UL << 11);
        *turn_gain = 2.2f;
    }
    if (clear_f < 13.0f) {
        float dodge_sign = (!hit_l && hit_r) ? 1.0f : (hit_l && !hit_r) ? -1.0f : (tl > tr ? 1.0f : -1.0f);
        *want_yaw = wrap_yaw(hull_yaw + dodge_sign * 1.25f);
        if (ceil_clear > 5.0f && !soft_ceil_hit)
            *want_pitch = (*want_pitch < 0.35f) ? 0.35f : *want_pitch;
        *flags &= ~(1UL << 11);
        *turn_gain = 2.2f;
    }
    if (agl < 4.5f && v.speed > 3.5f) {
        *want_pitch = (*want_pitch < 0.45f) ? 0.45f : *want_pitch;
        *flags &= ~(1UL << 11);
    }
    if (soft_ceil_hit || ceil_clear < 4.5f || agl > 16.5f) {
        float dive = soft_ceil_hit ? -0.48f : -0.34f;
        if (*want_pitch > dive)
            *want_pitch = dive;
        *flags &= ~(1UL << 11);
    }

    // 3D air stuck check (e.g. wedged under a base overhang or cliff).
    if (vec_dist(vpos, brain.veh_stuck_pos) > 2.2f) {
        brain.veh_stuck_pos = vpos;
        brain.veh_stuck_tick = now_tick;
    } else if (now_tick - brain.veh_stuck_tick > 75) {
        brain.veh_stuck_tick = now_tick;
        brain.veh_stuck_count++;
        tele_event(now_tick, (int)c.abs, "vstuck", brain.veh_stuck_count, v.type);
        if (brain.veh_stuck_count >= 4) {
            *leave = _veh_leave_stuck;
            veh_mark_wedged(root, vpos, now_tick);
        } else {
            brain.veh_reverse_until_tick = now_tick + 30;
            brain.veh_orbit = -brain.veh_orbit;
        }
    }
    if (now_tick < brain.veh_reverse_until_tick) {
        *move_fwd = -1.0f;
        *want_yaw = wrap_yaw(hull_yaw + 1.6f * (float)brain.veh_orbit);
        *want_pitch = 0.25f;
        *flags &= ~(1UL << 11);
    }
}

// ---- Hornet (_vehicle_type_vtol) 3D Hover & Combat Controller ----
// Engine note (tu/objectslibxbox/vehicle_type_vtol.cpp:88-105): for player-controlled Hornets, vertical throttle
// comes from camera pitch vs lift_dead_angle / drop_dead_angle; move.x / move.y translate horizontally relative to yaw.
static void veh_fly_hornet(const s_bot_vehicle &v, const s_veh_ctx &c, long root,
    bool aiming, float enemy_yaw, float enemy_pitch, float hull_yaw,
    float *move_fwd, float *move_left, unsigned long *flags, short *extra_short,
    float *want_yaw, float *want_pitch, float *turn_gain, int *branch, int *leave)
{
    s_bot_brain &brain = *c.brain;
    const long now_tick = c.now_tick;
    const real_point3d &vpos = v.pos;
    const s_veh_air_bounds &ab = veh_get_air_bounds();

    float ground_z = vpos.z - 8.0f;
    float agl = veh_air_ground_agl(vpos, &ground_z);

    // Wait calmly on takeoff pad if a friendly human/bot is running up to hop on the side skids.
    if (agl < 4.0f && veh_should_wait_for_crew(v, c, root)) {
        *move_fwd = 0.0f;
        *move_left = 0.0f;
        *want_yaw = hull_yaw;
        *want_pitch = 0.0f;
        *branch = 21;
        return;
    }

    // Obstacle feelers (forward, left, right, ceiling).
    real_point3d body = { vpos.x, vpos.y, vpos.z + 0.5f };
    float look_d = 14.0f;
    real_vector3d ray_f = { cosf(brain.yaw) * look_d, sinf(brain.yaw) * look_d, 0.0f };
    real_vector3d ray_l = { cosf(brain.yaw + 1.5708f) * 8.0f, sinf(brain.yaw + 1.5708f) * 8.0f, 0.0f };
    real_vector3d ray_r = { cosf(brain.yaw - 1.5708f) * 8.0f, sinf(brain.yaw - 1.5708f) * 8.0f, 0.0f };
    real_vector3d ray_up = { 0.0f, 0.0f, 8.0f };
    float tf = 1.0f, tup = 1.0f;
    bool hit_f = bot_ray_static(body, ray_f, &tf, 0);
    bool hit_l = bot_ray_static(body, ray_l, 0);
    bool hit_r = bot_ray_static(body, ray_r, 0);
    bool hit_up = bot_ray_static(body, ray_up, &tup, 0);
    float clear_f = hit_f ? (tf * look_d) : look_d;
    float ceil_clear = hit_up ? (tup * 8.0f) : 8.0f;

    real_point3d ahead_pt = { vpos.x + cosf(brain.yaw) * 12.0f, vpos.y + sinf(brain.yaw) * 12.0f, vpos.z };
    real_point3d above_pt = { vpos.x, vpos.y, vpos.z + 3.5f };
    real_point3d below_pt = { vpos.x, vpos.y, vpos.z - 4.0f };
    bool soft_ceil_hit = bot_out_of_bounds(above_pt, true) && !bot_out_of_bounds(below_pt, true);
    bool oob_now = !veh_air_in_bounds(vpos, 5.0f) && !soft_ceil_hit;
    bool oob_ahead = !veh_air_in_bounds(ahead_pt, 3.0f) && !soft_ceil_hit;

    if (now_tick >= brain.veh_orbit_tick) {
        brain.veh_orbit_tick = now_tick + 75 + (long)(bot_rand() % 75u);
        if ((bot_rand() & 3) == 0)
            brain.veh_orbit = -brain.veh_orbit;
    }

    // Pop-up altitude recovery: because looking down to shoot causes a player Hornet to slowly descend,
    // briefly climb back to safe hover altitude whenever AGL dips too low.
    if (brain.veh_air_state == 3 && (agl >= 11.5f || now_tick >= brain.veh_air_tick))
        brain.veh_air_state = 1;
    if (agl < 6.5f && ceil_clear > 5.0f && brain.veh_air_state != 3) {
        brain.veh_air_state = 3;
        brain.veh_air_tick = now_tick + 32; // ~1.1s climb pop-up
    }

    *turn_gain = 1.35f;
    if (brain.veh_air_state == 3) {
        // Climb-out pop-up while strafing laterally to evade fire.
        *want_yaw = aiming ? enemy_yaw : hull_yaw;
        *want_pitch = 0.50f;
        *extra_short |= 1;
        *move_left = (float)brain.veh_orbit * 0.85f;
        *move_fwd = (aiming && c.enemy_dist < 18.0f) ? -0.5f : 0.25f;
        *branch = aiming ? 24 : 21;
    } else if (aiming && c.enemy_dist < 62.0f && !oob_now) {
        // Hover-orbit combat: keep 18..34 wu standoff, strafe continuously, cannons + rockets.
        *want_yaw = enemy_yaw;
        *want_pitch = clampf(enemy_pitch, -0.52f, 0.48f);
        if (agl < 9.5f) *extra_short |= 1;
        else if (agl > 19.0f) *extra_short |= 2;
        if ((brain.veh_orbit > 0 && hit_l) || (brain.veh_orbit < 0 && hit_r))
            brain.veh_orbit = -brain.veh_orbit;
        *move_left = (float)brain.veh_orbit * 0.9f;
        if (c.enemy_dist < 18.0f)
            *move_fwd = -0.8f;
        else if (c.enemy_dist > 34.0f && clear_f > 7.0f && !oob_ahead)
            *move_fwd = 0.85f;
        else
            *move_fwd = 0.1f;
        *branch = 24;
    } else {
        // Aerial patrol / transit at 12..16 wu AGL.
        if (now_tick >= brain.veh_air_goal_tick || vec_dist_2d(vpos, brain.veh_air_goal) < 12.0f ||
            !veh_air_in_bounds(brain.veh_air_goal, 2.0f))
        {
            if (veh_pick_air_goal(v, c, 12.5f, &brain.veh_air_goal))
                brain.veh_air_goal_tick = now_tick + 210;
            else
                brain.veh_air_goal_tick = now_tick + 60;
        }
        *want_yaw = veh_yaw_to(vpos, brain.veh_air_goal);
        float want_agl = 12.5f;
        if (agl < want_agl - 2.0f && ceil_clear > 4.5f) {
            *want_pitch = 0.45f;
            *extra_short |= 1;
        } else if (agl > want_agl + 4.0f || ceil_clear < 4.0f) {
            *want_pitch = -0.35f;
            *extra_short |= 2;
        } else {
            *want_pitch = 0.0f;
        }
        float yaw_err = angle_diff(brain.yaw, *want_yaw);
        *move_fwd = cosf(yaw_err);
        *move_left = sinf(yaw_err);
        if (clear_f < 7.0f) {
            *move_fwd = -0.25f;
            *move_left = (!hit_l ? 1.0f : -1.0f);
        }
        *branch = 21;
    }

    // Map bounds & ceiling safety.
    if (oob_now || oob_ahead) {
        if (ab.valid) {
            float to_c = atan2f(ab.center_y - vpos.y, ab.center_x - vpos.x);
            float rel = angle_diff(brain.yaw, to_c);
            *want_yaw = to_c;
            *move_fwd = cosf(rel);
            *move_left = sinf(rel);
        }
    }
    if (soft_ceil_hit || ceil_clear < 3.5f || agl > 18.0f) {
        float dive = soft_ceil_hit ? -0.45f : -0.32f;
        if (*want_pitch > dive)
            *want_pitch = dive;
        *extra_short = (short)((*extra_short & ~1) | 2);
    }

    // 3D air stuck check.
    if (vec_dist(vpos, brain.veh_stuck_pos) > 1.8f) {
        brain.veh_stuck_pos = vpos;
        brain.veh_stuck_tick = now_tick;
    } else if (now_tick - brain.veh_stuck_tick > 85) {
        brain.veh_stuck_tick = now_tick;
        brain.veh_stuck_count++;
        tele_event(now_tick, (int)c.abs, "vstuck", brain.veh_stuck_count, v.type);
        if (brain.veh_stuck_count >= 4) {
            *leave = _veh_leave_stuck;
            veh_mark_wedged(root, vpos, now_tick);
        } else {
            brain.veh_reverse_until_tick = now_tick + 30;
            brain.veh_orbit = -brain.veh_orbit;
        }
    }
    if (now_tick < brain.veh_reverse_until_tick) {
        *move_fwd = -0.8f;
        *move_left = (float)brain.veh_orbit * 0.7f;
        *want_pitch = 0.42f;
        *extra_short = 1;
    }
    (void)flags;
}

// Somewhere to drive to when there is nothing else to go to: a waypoint a fair way off that a vehicle can reach.
// (With `around`: somewhere within `within` of that place, for someone whose job is to stay by it.)
static int veh_pick_roam(const s_bot_vehicle &v, const s_veh_ctx &c, const real_point3d *around = 0, float within = 0.0f)
{
    int best = -1;
    float best_score = -1e30f;
    for (int tries = 0; tries < (around ? 80 : 24) && g_nav.count > 0; tries++) {
        int cand = (int)(bot_rand() % (unsigned int)g_nav.count);
        if (!veh_node_drivable(cand, v.cls))
            continue;
        const real_point3d &p = g_nav.nodes[cand].pos;
        float d = vec_dist_2d(v.pos, p);
        float score;
        if (around) {
            if (d < 8.0f || vec_dist_2d(*around, p) > within)
                continue;
            score = bot_rand_float() * 6.0f;
        } else {
            if (d < 18.0f)
                continue;
            score = bot_rand_float() * 6.0f - fabsf(d - 45.0f) * 0.05f;
            score -= 3.5f * motion_recent_visit(c.abs, place_of_node(cand), c.now_tick);
        }
        if (c.has_enemy_area)
            score -= vec_dist_2d(c.enemy_area_pos, p) * 0.15f;
        if (score > best_score) {
            best_score = score;
            best = cand;
        }
    }
    return best;
}

static bool bot_vehicle_act(const s_veh_ctx &c)
{
    s_bot_brain &brain = *c.brain;
    const long now_tick = c.now_tick;
    const long abs = c.abs;
    const s_bot_skill_profile &skill = *c.skill;
    const float dt = c.dt;
    const s_bot_task &task = *c.task;
    player_action *action = c.action;

    const long seat_unit = c.my_unit->object.parent_object_index;
    const short seat_index = c.my_unit->unit.parent_seat_index;
    const long root = object_get_ultimate_parent(c.me->unit_index);
    const s_bot_vehicle *v = veh_find(root);
    const s_bot_seat *seat = v ? veh_seat_of(*v, seat_unit, seat_index) : 0;
    const int role = seat ? (int)seat->role : _veh_seat_passenger;
    const int type = v ? v->type : _vehicle_type_none;
    if (brain.veh_in != root || (v && seat))
        brain.veh_known_tick = now_tick;

    if (brain.veh_in != root) {
        brain.motion.foot.last_tick = brain.motion.drive.last_tick = 0;
        brain.veh_in = root;
        brain.veh_route_complete = false;
        brain.veh_in_tick = now_tick;
        brain.veh_want = NONE;
        brain.veh_route_count = 0;
        brain.veh_route_at = 0;
        brain.veh_route_tick = 0;
        brain.veh_stuck_pos = c.my_pos;
        brain.veh_stuck_tick = now_tick;
        brain.veh_stuck_count = 0;
        brain.veh_stuck_last_tick = now_tick;
        brain.veh_reverse_until_tick = 0;
        brain.veh_leave = 0;
        brain.veh_alone_tick = now_tick;
        brain.veh_goal_node = -1;
        brain.veh_goal_tick = 0;
        brain.veh_orbit = (bot_rand() & 1) ? 1 : -1;
        brain.veh_orbit_tick = now_tick + 60;
        brain.veh_air_state = 0;
        brain.veh_air_tick = now_tick;
        brain.veh_air_goal_tick = 0;
        brain.veh_sec_cd_tick = now_tick + 20;
        brain.veh_human_wait_tick = 0;
        brain.veh_board_start_tick = now_tick;
        brain.veh_board_grenades = 0;
        for (int gi = 0; gi < 4; gi++)
            brain.veh_board_grenades += (int)c.my_unit->unit.grenade_counts[gi];
        tele_event(now_tick, abs, "venter", type, role);
    }
    // (What the bot was doing on foot is over: it starts afresh when it gets out.)
    brain.goal_node = -1;
    brain.next_node = -1;
    brain.route_step_node = -1;
    brain.route_from_node = -1;
    brain.cover_node = -1;
    brain.hold_node = -1;
    brain.fight_spot_node = -1;
    brain.hold_until_tick = 0;
    brain.retreat_until_tick = 0;
    brain.stuck_check_pos = c.my_pos;
    brain.stuck_check_tick = now_tick;
    brain.still_tick = now_tick;
    brain.last_pos = c.my_pos;

    float move_fwd = 0.0f, move_left = 0.0f, trigger = 0.0f, secondary = 0.0f;
    unsigned long flags = 0;
    unsigned short button_flags = 0;
    short extra_short = 0;
    short grenade_out = c.my_unit->unit.desired_grenade_index;
    float want_yaw = brain.yaw, want_pitch = 0.0f;
    float turn_gain = 1.0f;
    int leave = 0;
    int branch = 20 + role; // (the "br" of the log line: 21 driving, 22 at a gun, 23 riding)

    const float hull_yaw = v ? atan2f(v->fwd.j, v->fwd.i) : brain.yaw;
    const real_point3d vpos = v ? v->pos : c.my_pos;
    const float fwd_speed = v ? (v->vel.i * v->fwd.i + v->vel.j * v->fwd.j) : 0.0f;
    const bool driver_armed = (v && veh_is_driver_armed(*v));
    const bool can_fire = (role == _veh_seat_gunner || role == _veh_seat_passenger ||
        (role == _veh_seat_driver && driver_armed));

    // The gun this seat fires: the vehicle's for its driver or gunner, the bot's own for someone riding.
    long gun_owner = NONE;
    long gun = can_fire ? unit_get_active_primary_weapon(unit_get_aiming_unit_index(c.me->unit_index), &gun_owner) : NONE;
    float reach = 0.0f;
    if (gun != NONE) {
        const object_datum *g = (const object_datum *)object_try_and_get_unsafe_and_verify_type(gun, _object_mask_weapon);
        if (g) {
            s_bot_weapon_use use;
            bot_weapon_use(g->definition_index, false, &use);
            reach = use.reach;
            if (role != _veh_seat_passenger && reach < 45.0f)
                reach = 45.0f; // (a vehicle's gun carries further than hand weapons)
            if (role == _veh_seat_driver && v && (v->driver_is_mortar || veh_type_flies(type)) && reach < 68.0f)
                reach = 68.0f;
        } else {
            gun = NONE;
        }
    }

    // ---- Aiming at whoever is in sight, as on foot: a reaction time, a slightly old read of them, a hand that drifts
    bool reaction_ready = (c.enemy_unit != 0 && (now_tick - brain.target_spotted_tick) >=
        (brain.react_ticks > 0 ? brain.react_ticks : skill.reaction_ticks));
    if (now_tick >= brain.aim_drift_next_tick) {
        brain.aim_drift_goal_yaw = bot_rand_signed() * skill.aim_jitter;
        brain.aim_drift_goal_pitch = bot_rand_signed() * skill.aim_jitter * 0.55f;
        brain.aim_drift_next_tick = now_tick + 16 + (long)(bot_rand() % 16u);
    }
    {
        float drift_lerp = clampf(dt * 3.2f, 0.0f, 1.0f);
        brain.aim_drift_yaw += (brain.aim_drift_goal_yaw - brain.aim_drift_yaw) * drift_lerp;
        brain.aim_drift_pitch += (brain.aim_drift_goal_pitch - brain.aim_drift_pitch) * drift_lerp;
    }
    bool aiming = false;
    bool mortar_solution_ok = true;
    float enemy_yaw = brain.yaw, enemy_pitch = 0.0f;
    real_point3d aim_pt = c.enemy_pos;
    if (c.enemy_unit && reaction_ready) {
        int delay = skill.track_delay_ticks + bot_reflex_lag_ticks(abs);
        if (delay > brain.track_count - 1)
            delay = brain.track_count - 1;
        if (delay < 0)
            delay = 0;
        int sample = (brain.track_head - delay + BOT_TRACK_HISTORY) % BOT_TRACK_HISTORY;
        aim_pt = brain.track_pos[sample];
        const real_vector3d &seen_vel = brain.track_vel[sample];
        const bool is_mortar = (role == _veh_seat_driver && v && v->driver_is_mortar &&
            v->primary_speed > 2.0f && v->primary_gravity > 0.5f);
        // Mortar aims at feet/ground for splash; direct fire aims at torso/chassis.
        aim_pt.z += is_mortar ? 0.12f : ((c.enemy_vehicle_index != NONE) ? 0.25f : 0.42f);
        if (is_mortar) {
            real_point3d muzzle = { vpos.x, vpos.y, vpos.z + 1.15f };
            float mpitch = 0.0f, mflight = 0.0f;
            mortar_solution_ok = veh_solve_ballistic_pitch(muzzle, aim_pt, v->primary_speed, v->primary_gravity, &mpitch, &mflight);
            if (mortar_solution_ok) {
                float ahead = (float)delay * dt + clampf(mflight, 0.0f, 2.2f) * skill.lead_accuracy;
                aim_pt.x += seen_vel.i * ahead;
                aim_pt.y += seen_vel.j * ahead;
                mortar_solution_ok = veh_solve_ballistic_pitch(muzzle, aim_pt, v->primary_speed, v->primary_gravity, &mpitch, &mflight);
            }
            float dx = aim_pt.x - muzzle.x, dy = aim_pt.y - muzzle.y;
            enemy_yaw = wrap_yaw(atan2f(dy, dx) + brain.aim_drift_yaw);
            enemy_pitch = clampf(mpitch + brain.aim_drift_pitch * 0.5f, -0.60f, 1.15f);
            // Verify launch corridor is not blocked right in front of the mortar muzzle.
            if (mortar_solution_ok) {
                float cp = cosf(enemy_pitch), sp = sinf(enemy_pitch);
                real_vector3d launch = { cosf(enemy_yaw) * cp * 6.5f, sinf(enemy_yaw) * cp * 6.5f, sp * 6.5f };
                if (bot_ray_static(muzzle, launch, 0))
                    mortar_solution_ok = false;
            }
        } else {
            float flight = 0.0f;
            if (gun != NONE) {
                flight = weapon_estimate_time_to_target(gun, 0, c.enemy_dist);
                if (!(flight >= 0.0f) || flight > 3.0f)
                    flight = 0.0f;
                if (flight > 1.2f)
                    flight = 1.2f;
            }
            float ahead = (float)delay * dt + 0.9f / skill.aim_gain + flight * skill.lead_accuracy;
            aim_pt.x += seen_vel.i * ahead;
            aim_pt.y += seen_vel.j * ahead;
            aim_pt.z += seen_vel.k * ahead * 0.5f;
            float dx = aim_pt.x - c.my_eye.x, dy = aim_pt.y - c.my_eye.y, dz = aim_pt.z - c.my_eye.z;
            float hd = sqrtf(dx * dx + dy * dy);
            enemy_yaw = wrap_yaw(atan2f(dy, dx) + brain.aim_drift_yaw);
            enemy_pitch = clampf(atan2f(dz, hd > 0.05f ? hd : 0.05f) + brain.aim_drift_pitch, -1.35f, 1.35f);
        }
        aiming = true;
    }
    const bool enemy_on_foot = (c.enemy_unit != 0 && c.enemy_vehicle_index == NONE);

    // ---- Reasons to get out that hold for any seat
    if (!v || !seat) {
        // Not found this tick: just got in, or the vehicle is being destroyed. Sit tight for a moment; if it is
        // still not there, it is a wreck (one the bot boarded and beat in, say), and nothing to stay on.
        if (now_tick - brain.veh_known_tick > 30)
            leave = _veh_leave_wreck;
    } else if (role != _veh_seat_boarding && (v->doomed || v->has_stuck_grenade)) {
        // Burning / about to explode, or stuck with a plasma/spike grenade: bail out immediately!
        leave = _veh_leave_bailout;
    } else if (v->flipped && !veh_type_flies(type)) {
        leave = _veh_leave_flipped;
    } else if (role != _veh_seat_gunner && !veh_type_flies(type) &&
               (task.kind == _bot_task_take || task.kind == _bot_task_stand) &&
               vec_dist_2d(vpos, task.pos) < (task.kind == _bot_task_stand ? task.radius + 3.0f : 5.0f) &&
               fabsf(vpos.z - task.pos.z) < 4.0f)
    {
        leave = _veh_leave_on_foot_job;
    } else if (role != _veh_seat_driver && c.carrying && task.kind == _bot_task_carry && vec_dist_2d(vpos, task.pos) < 7.0f) {
        leave = _veh_leave_on_foot_job; // home with the flag
    } else if (v && seat && role != _veh_seat_boarding && bot_order_wants_out((int)abs, root, role)) {
        leave = _veh_leave_ordered;
    }
    if (v && seat && role != _veh_seat_driver && role != _veh_seat_boarding) {
        // Nobody at the wheel and nobody coming to it: bail after ~2.5s (so we can swap into the driver seat
        // or fight on foot rather than sitting stranded in a stationary turret/passenger seat).
        bool urgent_alone = (v->driver == NONE && !veh_driver_coming((int)abs, *v) && v->speed < 2.5f &&
            ((role == _veh_seat_passenger && c.enemy_unit && c.enemy_dist < 20.0f) ||
             (role == _veh_seat_gunner && c.cur_shield < 0.25f && c.recently_hit)));
        if (v->driver != NONE || veh_driver_coming((int)abs, *v) ||
            (c.enemy_unit && role == _veh_seat_gunner && c.cur_shield >= 0.35f))
        {
            brain.veh_alone_tick = now_tick;
        } else if (!leave && (urgent_alone || now_tick - brain.veh_alone_tick > 75)) {
            leave = _veh_leave_no_driver;
        }
    }

    // ---- Someone riding, or at a gun: look for something to shoot
    if (role != _veh_seat_driver) {
        if (aiming) {
            want_yaw = enemy_yaw;
            want_pitch = enemy_pitch;
        } else if (c.has_enemy_area && role == _veh_seat_gunner) {
            want_yaw = veh_yaw_to(c.my_pos, c.enemy_area_pos);
        } else {
            want_yaw = hull_yaw;
        }
    }

    // ---- At the controls of a flying vehicle (Banshee / Hornet)
    if (role == _veh_seat_driver && v && seat && !leave && veh_type_flies(type)) {
        if (type == _vehicle_type_alien_fighter) {
            veh_fly_banshee(*v, c, root, aiming, enemy_yaw, enemy_pitch, hull_yaw,
                &move_fwd, &move_left, &flags, &want_yaw, &want_pitch, &turn_gain, &branch, &leave);
        } else {
            veh_fly_hornet(*v, c, root, aiming, enemy_yaw, enemy_pitch, hull_yaw,
                &move_fwd, &move_left, &flags, &extra_short, &want_yaw, &want_pitch, &turn_gain, &branch, &leave);
        }
    }

    // ---- At the wheel (ground vehicles)
    if (role == _veh_seat_driver && v && seat && !leave && !veh_type_flies(type)) {
        const bool slides = (v->drive == 3);
        const bool spins = (v->drive == 2);
        const bool armed = driver_armed;
        const float top = (type == _vehicle_type_human_tank) ? 4.5f : 13.0f;
        bool gunner_aboard = false, riders = false;
        for (int k = 0; k < v->seat_count; k++) {
            if (v->seats[k].occupant != NONE && v->seats[k].role == _veh_seat_gunner)
                gunner_aboard = true;
            if (v->seats[k].occupant != NONE && v->seats[k].role != _veh_seat_driver)
                riders = true;
        }

        // Where to: the job in hand, whoever was last seen, where the enemy is thought to be, anywhere.
        real_point3d goal = vpos;
        bool have_goal = false;
        bool stop_there = false; // pull up at the end of the route
        bool out_there = false;  // ... and get out
        bool patrol = false;     // stay within reach of the task's place
        if (task.kind == _bot_task_take || task.kind == _bot_task_stand) {
            goal = task.pos;
            have_goal = true;
            stop_there = out_there = true;
        } else if (task.kind == _bot_task_hunt) {
            goal = task.pos;
            have_goal = true;
        } else if (task.kind == _bot_task_escort) {
            // Whoever is being looked after: drive to them and wait there. (Someone carrying a flag can then get on.)
            goal = task.pos;
            have_goal = true;
            stop_there = true;
        } else if (task.kind == _bot_task_guard && (armed || gunner_aboard)) {
            // A place to stay by, in something to fight from: drive about near it (below).
            patrol = true;
        } else if (task.kind == _bot_task_guard) {
            // ... in something that is only a ride: drive there and get out.
            goal = task.pos;
            have_goal = true;
            stop_there = out_there = true;
            if (vec_dist_2d(vpos, task.pos) < task.radius + 4.0f && fabsf(vpos.z - task.pos.z) < 4.0f)
                leave = _veh_leave_on_foot_job;
        } else if (brain.has_last_known_enemy && now_tick - brain.target_lost_tick < 240 && (armed || gunner_aboard)) {
            goal = brain.last_known_enemy_pos;
            have_goal = true;
        } else if (c.has_enemy_area && (armed || gunner_aboard)) {
            goal = c.enemy_area_pos;
            have_goal = true;
        }
        if (!have_goal) {
            if (brain.veh_goal_node < 0 || brain.veh_goal_node >= g_nav.count || now_tick >= brain.veh_goal_tick ||
                vec_dist_2d(vpos, g_nav.nodes[brain.veh_goal_node].pos) < 6.0f)
            {
                float within = task.radius > 24.0f ? task.radius : 24.0f;
                brain.veh_goal_node = patrol ? veh_pick_roam(*v, c, &task.pos, within) : veh_pick_roam(*v, c);
                brain.veh_goal_tick = now_tick + 900;
            }
            if (brain.veh_goal_node >= 0) {
                goal = g_nav.nodes[brain.veh_goal_node].pos;
                have_goal = true;
            }
        }

        // The route there.
        float heading = hull_yaw;
        float allowed = 0.0f; // the speed to be doing now
        bool driving = false;
        bool arrived = false;
        if (have_goal) {
            // A route is kept to: worked out afresh when there is none, when where it leads has moved, when the stretch
            // of it in hand is nearly driven, and every ten seconds. (Not every second: a fresh one from a slightly
            // different spot can start the other way, and a vehicle that keeps changing its mind goes nowhere.)
            bool goal_moved = vec_dist_2d(goal, brain.veh_route_goal) > 6.0f ||
                fabsf(goal.z - brain.veh_route_goal.z) > 2.5f;
            bool near_end = (brain.veh_route_count >= BOT_VEH_ROUTE && brain.veh_route_at >= brain.veh_route_count - 4);
            bool replan = now_tick >= brain.veh_route_tick &&
                (brain.veh_route_count == 0 || goal_moved || near_end || now_tick - brain.veh_route_made_tick > 300);
            bool replanned = false;
            int here = -1;
            if (replan) {
                here = veh_nearest_drivable(vpos, v->cls);
                if (here < 0)
                    here = nav_find_nearest(vpos);
            }
            if (replan && here >= 0) {
                replanned = true;
                brain.veh_route_made_tick = now_tick;
                int goal_node = veh_nearest_drivable(goal, v->cls);
                if (goal_node < 0)
                    goal_node = nav_find_nearest(goal);
                bool complete = false;
                brain.veh_route_count = veh_route(here, goal_node, v->cls, brain.veh_route, BOT_VEH_ROUTE, &complete, now_tick);
                if (!complete) {
                    // (No way round what it got stuck on: the same way again is better than none.)
                    static short plain[BOT_VEH_ROUTE];
                    bool plain_complete = false;
                    int plain_count = veh_route(here, goal_node, v->cls, plain, BOT_VEH_ROUTE, &plain_complete);
                    if (plain_complete || brain.veh_route_count == 0) {
                        memcpy(brain.veh_route, plain, sizeof(plain));
                        brain.veh_route_count = plain_count;
                        complete = plain_complete;
                    }
                }
                brain.veh_route_at = 0;
                // A road end near the destination can still require the last stretch on foot.
                brain.veh_route_complete = complete && goal_node >= 0 &&
                    vec_dist(g_nav.nodes[goal_node].pos, goal) <= 8.0f;
                brain.veh_route_goal = goal;
                brain.veh_route_tick = now_tick + 45 + (long)(bot_rand() % 20u);
            }
            int count = brain.veh_route_count;
            int at = brain.veh_route_at;
            for (int i = at; i >= 0 && i < count; ++i) {
                int node = brain.veh_route[i];
                if (node < 0 || node >= g_nav.count || g_nav.nodes[node].kind == 5) {
                    brain.veh_route_count = count = 0;
                    brain.veh_route_complete = false;
                    brain.veh_route_at = 0;
                    brain.veh_route_tick = 0;
                    break;
                }
            }
            if (at >= 0 && at < count) {
                // Proximity to the next waypoint through a wall is not evidence of passing a corner.
                float pass = clampf(1.4f + v->speed * 0.15f, 1.4f, 2.6f);
                while (at < count - 1) {
                    const real_point3d &p0 = g_nav.nodes[brain.veh_route[at]].pos;
                    if (fabsf(vpos.z - p0.z) > 1.6f || vec_dist_2d(vpos, p0) >= pass)
                        break;
                    at++;
                }
                // Open ground to the waypoint after: steer for that one.
                if (at < count - 1 && (replanned || now_tick >= brain.veh_ahead_tick)) {
                    brain.veh_ahead_tick = now_tick + 4;
                    int tries = replanned ? 8 : 1;
                    while (tries-- > 0 && at < count - 1 &&
                           veh_straight_ok(vpos, g_nav.nodes[brain.veh_route[at + 1]].pos, v->cls))
                    {
                        at++;
                    }
                }
                brain.veh_route_at = at;
                real_point3d target = g_nav.nodes[brain.veh_route[at]].pos;
                float d_t = vec_dist(vpos, target);
                bool last = (at == count - 1);
                bool whole = (count < BOT_VEH_ROUTE); // (a longer route is driven a stretch at a time)
                if (!last) {
                    // The corner coming: slow enough to take it by the time it comes.
                    const real_point3d &next = g_nav.nodes[brain.veh_route[at + 1]].pos;
                    float turn = fabsf(angle_diff(veh_yaw_to(vpos, target), veh_yaw_to(target, next)));
                    float corner = clampf(top - 5.5f * turn, 2.5f, top);
                    allowed = sqrtf(corner * corner + 2.0f * 5.0f * d_t);
                } else if (whole && (stop_there || !brain.veh_route_complete)) {
                    allowed = sqrtf(2.0f * 4.0f * (d_t > 1.5f ? d_t - 1.5f : 0.0f)) + 1.0f;
                    if (d_t < 2.5f)
                        arrived = true;
                } else {
                    allowed = top;
                    if (d_t < 2.5f && whole)
                        arrived = true;
                }
                if (allowed > top)
                    allowed = top;
                // Leaning over (across a slope, a wheel up on something): slowly, or it goes over.
                if (v->drive == 1 && v->up_k < 0.92f && allowed > 7.0f)
                    allowed = 7.0f;
                if (v->drive == 1 && v->up_k < 0.82f && allowed > 4.0f)
                    allowed = 4.0f;
                heading = veh_yaw_to(vpos, target);
                driving = !arrived;
            } else if (brain.veh_route_complete) {
                arrived = true;
            } else {
                // Nothing can be driven to from here.
                if (now_tick - brain.veh_in_tick > 90) {
                    leave = _veh_leave_no_way;
                    // (And nobody else need try: it is left alone while it sits there.)
                    if (brain.veh_leave == 0)
                        veh_mark_wedged(root, vpos, now_tick);
                }
            }
            if (arrived) {
                if (!brain.veh_route_complete && vec_dist(vpos, goal) > 8.0f) {
                    // As near as this gets.
                    if (task.kind != _bot_task_none && !patrol)
                        leave = _veh_leave_end_of_road;
                    else
                        brain.veh_goal_tick = 0;
                } else if (out_there) {
                    leave = _veh_leave_on_foot_job;
                } else if (!stop_there) {
                    brain.veh_goal_tick = 0; // somewhere else next
                }
            }
        }

        // The ground just ahead, as whoever is driving sees it: a drop, a bank or a rock coming up is slowed for.
        // (Most of what turns a jeep over is met at speed: the lip of a platform, a river bank, a boulder.)
        if (v->drive == 1 && driving && fwd_speed > 3.0f) {
            if (now_tick >= brain.veh_probe_tick) {
                brain.veh_probe_tick = now_tick + 3;
                brain.veh_probe_limit = 99.0f;
                float fl = sqrtf(v->fwd.i * v->fwd.i + v->fwd.j * v->fwd.j);
                real_point3d under = { vpos.x, vpos.y, vpos.z + 1.0f };
                real_vector3d down3 = { 0.0f, 0.0f, -3.0f };
                float t0 = 1.0f;
                if (fl > 0.3f && bot_ray_static(under, down3, &t0, 0)) {
                    float base_z = under.z - 3.0f * t0;
                    float fx = v->fwd.i / fl, fy = v->fwd.j / fl;
                    for (int k = 1; k <= 2; k++) {
                        float ahead = 1.5f + fwd_speed * 0.35f * (float)k;
                        float rise = 1.2f + ahead * 0.5f, fall = 1.2f + ahead * 0.6f;
                        real_point3d from = { vpos.x + fx * ahead, vpos.y + fy * ahead, base_z + rise };
                        real_vector3d down = { 0.0f, 0.0f, -(rise + fall) };
                        float t = 1.0f, level = 1.0f;
                        if (!bot_ray_static(from, down, &t, &level)) {
                            brain.veh_probe_limit = 2.5f; // nothing under there
                        } else {
                            float dzg = (from.z - (rise + fall) * t) - base_z;
                            if ((dzg < -(0.45f + ahead * 0.35f) || dzg > 0.45f + ahead * 0.45f || level < 0.86f) &&
                                brain.veh_probe_limit > 3.5f)
                            {
                                brain.veh_probe_limit = 3.5f;
                            }
                        }
                    }
                }
            }
            if (now_tick - brain.veh_probe_tick < 6 && allowed > brain.veh_probe_limit)
                allowed = brain.veh_probe_limit;
        }

        // Teammates on foot in the way: do not run them down.
        if (driving && v->speed > 1.0f) {
            float cy = cosf(hull_yaw), sy = sinf(hull_yaw);
            for (int p = 0; p < 16; p++) {
                const s_obj_player &o = g_obj_players[p];
                if (p == abs || !o.present || !o.alive || o.side != g_obj_players[abs].side)
                    continue;
                float rx = o.pos.x - vpos.x, ry = o.pos.y - vpos.y;
                float ahead = rx * cy + ry * sy, across = -rx * sy + ry * cy;
                if (ahead > 0.5f && ahead < 2.5f + v->speed * 0.6f && fabsf(across) < (v->cls >= 2 ? 1.5f : 1.0f) &&
                    fabsf(o.pos.z - vpos.z) < 2.0f)
                {
                    bool aboard = false;
                    for (int k = 0; k < v->seat_count; k++)
                        aboard = aboard || (v->seats[k].occupant == o.unit);
                    if (!aboard)
                        allowed = 0.0f;
                }
            }
        }

        // Teammates (bot or approaching human) wanting an open crew seat: pause briefly unless under fire.
        if (driving && veh_should_wait_for_crew(*v, c, root))
            allowed = 0.0f;

        // The fight, from the driver's seat.
        bool fighting = false;
        if (c.enemy_unit && reaction_ready) {
            float bearing = veh_yaw_to(vpos, aim_pt);
            float off_nose = fabsf(angle_diff(hull_yaw, bearing));
            bool level = fabsf(c.enemy_pos.z - vpos.z) < 2.5f;
            // Is the ground between here and them open? (Looked at a few times a second.)
            if (now_tick >= brain.veh_clear_tick) {
                brain.veh_clear_tick = now_tick + 6;
                float look = c.enemy_dist < 12.0f ? c.enemy_dist : 12.0f;
                real_point3d from = { vpos.x, vpos.y, vpos.z + 0.6f };
                real_vector3d to = { cosf(bearing) * look, sinf(bearing) * look, 0.0f };
                brain.veh_clear = !bot_ray_static(from, to, 0);
            }
            if (now_tick >= brain.veh_orbit_tick) {
                brain.veh_orbit_tick = now_tick + 60 + (long)(bot_rand() % 90u);
                if ((bot_rand() & 3) == 0)
                    brain.veh_orbit = -brain.veh_orbit;
            }
            if ((slides || spins) && armed) {
                // Scorpion, Ghost, Wraith: the gun follows the camera, the stick moves the hull under it.
                fighting = true;
                want_yaw = enemy_yaw;
                want_pitch = enemy_pitch;
                float want_range_near = v->driver_is_mortar ? 15.0f : ((type == _vehicle_type_human_tank || v->cls >= 2) ? 12.0f : 6.0f);
                float want_range_far = v->driver_is_mortar ? 62.0f : ((type == _vehicle_type_human_tank || v->cls >= 2) ? 45.0f : 16.0f);
                float rel_fwd = 0.0f, rel_left = 0.0f;
                if (c.enemy_dist > want_range_far) {
                    fighting = !driving; // out of reach: carry on along the route, turret on them
                } else if (enemy_on_foot && v->has_boost && c.enemy_dist < 11.0f && c.enemy_dist > 2.5f &&
                           level && brain.veh_clear && off_nose < 0.30f && (v->cls < 2 || v->driver_is_mortar))
                {
                    // Close unobstructed enemy on foot: boost splatter charge (Ghost / Wraith)!
                    rel_fwd = 1.0f;
                    flags |= (1UL << 11);
                    branch = 25;
                } else if (c.enemy_dist < want_range_near && !(enemy_on_foot && v->cls < 2 && c.enemy_dist < 5.0f)) {
                    rel_fwd = -0.8f;
                    rel_left = 0.55f * (float)brain.veh_orbit;
                } else if (enemy_on_foot && v->cls < 2 && c.enemy_dist < 5.0f && level && brain.veh_clear) {
                    rel_fwd = 1.0f; // close enough to run them over
                } else if (v->cls < 2) {
                    rel_left = (float)brain.veh_orbit; // a Ghost keeps moving across them
                    rel_fwd = (c.enemy_dist > (want_range_near + want_range_far) * 0.5f) ? 0.4f : -0.2f;
                } else if (v->driver_is_mortar && c.cur_shield < 0.35f) {
                    // Wraith taking heavy fire: strafe/backpedal out of focus while lobbing mortar fire.
                    rel_fwd = -0.5f;
                    rel_left = 0.6f * (float)brain.veh_orbit;
                }
                if (fighting) {
                    // (the stick is relative to the camera, which is on the enemy)
                    move_fwd = rel_fwd;
                    move_left = rel_left;
                    // Sliding into something: go the other way round.
                    if (fabsf(rel_left) > 0.3f && now_tick >= brain.veh_side_tick) {
                        brain.veh_side_tick = now_tick + 10;
                        float side_yaw = bearing + 1.5708f * (float)brain.veh_orbit;
                        real_point3d from = { vpos.x, vpos.y, vpos.z + 0.6f };
                        real_vector3d to = { cosf(side_yaw) * 3.0f, sinf(side_yaw) * 3.0f, 0.0f };
                        if (bot_ray_static(from, to, 0))
                            brain.veh_orbit = -brain.veh_orbit;
                    }
                    if (branch != 25)
                        branch = 24;
                } else {
                    want_yaw = enemy_yaw;
                    want_pitch = enemy_pitch;
                }
            } else if (type == _vehicle_type_chopper && c.enemy_dist < 45.0f && level && brain.veh_clear) {
                // Guns in the nose: point the whole thing at them and keep coming; boost-ram when lined up close!
                fighting = true;
                want_yaw = enemy_yaw;
                want_pitch = enemy_pitch;
                move_fwd = (off_nose < 1.2f || fwd_speed < 2.0f) ? 1.0f : 0.3f;
                if (v->has_boost && c.enemy_dist < 14.0f && off_nose < 0.25f) {
                    flags |= (1UL << 11);
                    branch = 25;
                } else {
                    branch = 24;
                }
            } else if (!armed && gunner_aboard && c.enemy_dist < 34.0f && level && brain.veh_clear) {
                // Warthog or Prowler with someone on the turret: keep moving and present a clean gun arc!
                fighting = true;
                if (slides) {
                    // Hover carrier with turret (Prowler): face enemy and strafe-orbit at 11..18 wu!
                    want_yaw = bearing;
                    move_left = (float)brain.veh_orbit * 0.9f;
                    move_fwd = clampf((c.enemy_dist - 14.0f) * 0.14f, -0.65f, 0.75f);
                    if (now_tick >= brain.veh_side_tick) {
                        brain.veh_side_tick = now_tick + 8;
                        float side_yaw = bearing + 1.5708f * (float)brain.veh_orbit;
                        real_point3d from = { vpos.x, vpos.y, vpos.z + 0.6f };
                        real_vector3d to = { cosf(side_yaw) * 4.5f, sinf(side_yaw) * 4.5f, 0.0f };
                        if (bot_ray_static(from, to, 0))
                            brain.veh_orbit = -brain.veh_orbit;
                    }
                } else {
                    // Wheeled carrier (Warthog): circle them at the gun's range, never still.
                    float lean = clampf((c.enemy_dist - 11.0f) * 0.12f, -0.6f, 0.9f);
                    want_yaw = wrap_yaw(bearing + (float)brain.veh_orbit * (1.5708f - lean));
                    move_fwd = 1.0f;
                    if (now_tick >= brain.veh_side_tick) {
                        brain.veh_side_tick = now_tick + 8;
                        real_point3d from = { vpos.x, vpos.y, vpos.z + 0.6f };
                        real_vector3d to = { cosf(want_yaw) * 5.0f, sinf(want_yaw) * 5.0f, 0.0f };
                        if (bot_ray_static(from, to, 0))
                            brain.veh_orbit = -brain.veh_orbit;
                    }
                }
                branch = 24;
            } else if (!armed && enemy_on_foot && c.enemy_dist < 14.0f && off_nose < 0.7f && level && brain.veh_clear &&
                       fwd_speed > 2.0f)
            {
                // Someone on foot ahead and nothing in between: run them over.
                fighting = true;
                want_yaw = bearing;
                move_fwd = 1.0f;
                if (v->has_boost && off_nose < 0.25f)
                    flags |= (1UL << 11);
                branch = 25;
            } else if (!armed && !gunner_aboard && !riders && c.enemy_dist < 9.0f && v->speed < 3.0f && !c.carrying) {
                // Sitting at the wheel of something with no gun, an enemy on top of it: fight on foot.
                leave = _veh_leave_fight;
            }
        }

        // Following the route.
        if (!fighting && driving && !leave) {
            float err = angle_diff(hull_yaw, heading);
            if (fabsf(err) > 1.0f && allowed > 4.0f)
                allowed = 4.0f;
            float speed_now = slides ? v->speed : fwd_speed;
            float throttle = (speed_now < allowed - 0.3f) ? 1.0f : ((speed_now > allowed + 1.5f) ? -0.5f : 0.25f);
            if (allowed <= 0.01f)
                throttle = (v->speed > 0.8f) ? -0.5f : 0.0f;
            bool reversing = (now_tick < brain.veh_reverse_until_tick);
            if (slides) {
                // Slide toward the heading whatever way the hull faces, and turn to face it while doing so.
                if (!aiming) {
                    want_yaw = heading;
                } else {
                    want_yaw = enemy_yaw;
                    want_pitch = enemy_pitch;
                }
                float rel = angle_diff(brain.yaw, reversing ? wrap_yaw(heading + 3.14159f) : heading);
                float t = (throttle > 0.0f) ? throttle : 0.0f;
                if (reversing)
                    t = 0.8f;
                move_fwd = cosf(rel) * t;
                move_left = sinf(rel) * t;
                if (throttle < 0.0f && !reversing) {
                    // (too fast: push back against the way it is going)
                    float vy = atan2f(v->vel.j, v->vel.i);
                    float back = angle_diff(brain.yaw, wrap_yaw(vy + 3.14159f));
                    move_fwd = cosf(back) * 0.5f;
                    move_left = sinf(back) * 0.5f;
                }
            } else {
                // Wheels: the hull turns toward where the camera looks, going forward or back.
                // What it wants is behind it and it is not going fast: back up, the nose swinging round.
                // (A Wraith turns where it stands: it waits for its nose to come round, then goes.)
                if (spins && !reversing && fabsf(err) > 0.7f)
                    throttle = 0.0f;
                if (!spins && !reversing && fabsf(err) > 2.2f && fwd_speed < 2.5f) {
                    brain.veh_reverse_until_tick = now_tick + 30;
                    reversing = true;
                }
                // Going over (a wheel up a bank, the side of a hill): off the throttle and back down the way it came.
                if (!spins && v->up_k < 0.72f && !reversing && fwd_speed > -0.5f) {
                    brain.veh_reverse_until_tick = now_tick + 25;
                    brain.veh_stuck_reverse = 2;
                    brain.veh_route_tick = 0;
                    reversing = true;
                }
                if (reversing && brain.veh_stuck_reverse == 0 && fabsf(err) < 0.9f) {
                    brain.veh_reverse_until_tick = 0;
                    reversing = false;
                }
                want_yaw = heading;
                turn_gain = 2.0f;
                if (reversing) {
                    move_fwd = -1.0f;
                    if (brain.veh_stuck_reverse == 2)
                        want_yaw = hull_yaw; // (straight back down)
                    else if (brain.veh_stuck_reverse != 0)
                        want_yaw = wrap_yaw(hull_yaw + 0.7f * (float)brain.veh_orbit); // (backing off something: swing out)
                } else {
                    move_fwd = throttle;
                    if (throttle < 0.0f && fwd_speed > allowed + 2.5f)
                        flags |= (1UL << 1); // the brake
                }
            }
            if (!reversing)
                brain.veh_stuck_reverse = 0;
            // Clear road ahead: tag-driven boost (Ghost, Wraith, Chopper, Prowler; never Warthog e-brake!).
            if (v->has_boost && allowed >= top - 0.5f && fabsf(err) < 0.15f && !reversing &&
                (brain.veh_route_at + 2 < brain.veh_route_count || (c.cur_shield < 0.25f && c.recently_hit)))
            {
                flags |= (1UL << 11);
            }
        } else if (!fighting && !leave) {
            // Nowhere to go this tick: stand on the brake, and look about.
            if (v->drive == 1 && v->speed > 0.5f)
                flags |= (1UL << 1);
            if (aiming) {
                want_yaw = enemy_yaw;
                want_pitch = enemy_pitch;
            } else if (c.has_enemy_area) {
                want_yaw = veh_yaw_to(vpos, c.enemy_area_pos);
            }
        }

        if (bot_tele_on() && (now_tick % 10) == 0) {
            char line[320];
            int at = brain.veh_route_at;
            int node = (at >= 0 && at < brain.veh_route_count) ? brain.veh_route[at] : -1;
            csnzprintf(line, sizeof(line),
                "botsim VD t=%ld p=%d ty=%d x=%ld y=%ld z=%ld hull=%ld head=%ld cam=%ld sp=%ld fs=%ld al=%ld mf=%ld ml=%ld fl=%lu rev=%d dr=%d fi=%d ar=%d at=%d n=%d cnt=%d cmp=%d tx=%ld ty2=%ld up=%ld gk=%d\n",
                now_tick, abs, type, (long)(vpos.x * 100.0f), (long)(vpos.y * 100.0f), (long)(vpos.z * 100.0f),
                (long)(hull_yaw * 100.0f), (long)(heading * 100.0f), (long)(brain.yaw * 100.0f), (long)(v->speed * 100.0f),
                (long)(fwd_speed * 100.0f), (long)(allowed * 100.0f), (long)(move_fwd * 100.0f), (long)(move_left * 100.0f),
                (unsigned long)(flags & 0xFFFul), now_tick < brain.veh_reverse_until_tick ? 1 : 0, driving ? 1 : 0,
                fighting ? 1 : 0, arrived ? 1 : 0, at, brain.veh_route_count, brain.veh_route_count,
                brain.veh_route_complete ? 1 : 0,
                node >= 0 && node < g_nav.count ? (long)(g_nav.nodes[node].pos.x * 100.0f) : 0L,
                node >= 0 && node < g_nav.count ? (long)(g_nav.nodes[node].pos.y * 100.0f) : 0L,
                (long)(v->up_k * 100.0f), (int)task.kind);
            bot_tele_out(line);
        }

        // Pushing and not moving: back off and try again; a few times of that and it is not worth staying in.
        bool pushing = (fabsf(move_fwd) > 0.5f || fabsf(move_left) > 0.5f);
        if (now_tick - brain.veh_stuck_last_tick > 450)
            brain.veh_stuck_count = 0;
        // Watch low throttle and turn/reverse loops too. Respect stops for crew and pedestrians.
        bool travelling = driving && !arrived && !fighting && !leave && allowed > 0.0f &&
            (now_tick >= brain.veh_reverse_until_tick || !brain.veh_stuck_reverse);
        bool stalled = motion_loop(brain.motion.drive, now_tick, travelling, vpos, goal, true);
        if (!stalled && (!pushing || vec_dist_2d(vpos, brain.veh_stuck_pos) > 1.0f)) {
            brain.veh_stuck_pos = vpos;
            brain.veh_stuck_tick = now_tick;
        } else if (stalled || now_tick - brain.veh_stuck_tick > 40) {
            brain.motion.drive.last_tick = 0;
            brain.veh_stuck_tick = now_tick;
            brain.veh_stuck_last_tick = now_tick;
            brain.veh_stuck_count++;
            tele_event(now_tick, abs, "vstuck", brain.veh_stuck_count, type);
            // The second time at the same business: that way is not one. The waypoint it was making for is left out
            // of routes for a while, and the next one goes round.
            if (brain.veh_stuck_count >= 2 && brain.veh_stuck_count < 5 && brain.veh_route_at >= 0 &&
                brain.veh_route_at < brain.veh_route_count)
            {
                int node = brain.veh_route[brain.veh_route_at];
                if (node >= 0 && node < g_nav.count && !veh_node_blocked(node, now_tick)) {
                    veh_block_node(node, now_tick);
                    tele_event(now_tick, abs, "vreroute", node, brain.veh_stuck_count);
                }
            }
            if (brain.veh_stuck_count >= 5) {
                leave = _veh_leave_stuck;
                veh_mark_wedged(root, vpos, now_tick);
            } else if (now_tick < brain.veh_reverse_until_tick) {
                brain.veh_reverse_until_tick = 0; // backing got it nowhere either: forward again
                brain.veh_stuck_reverse = 0;
            } else {
                brain.veh_reverse_until_tick = now_tick + 35;
                brain.veh_stuck_reverse = 1;
                brain.veh_orbit = -brain.veh_orbit;
                brain.veh_route_tick = 0;
                brain.veh_route_count = 0;
            }
        }
    }

    // ---- Turning the camera: as on foot, quickly when far off and gently as it arrives. (Steering is quicker than
    // aiming: there is nothing to line up.)
    {
        float max_step = skill.aim_turn_rate * dt * (turn_gain > 1.0f ? 1.3f : 1.0f);
        float close_frac = clampf(skill.aim_gain * turn_gain * dt, 0.0f, 0.9f);
        float d_yaw = clampf(angle_diff(brain.yaw, want_yaw) * close_frac, -max_step, max_step);
        float d_pitch = clampf((want_pitch - brain.pitch) * close_frac, -max_step * 0.85f, max_step * 0.85f);
        brain.yaw = wrap_yaw(brain.yaw + d_yaw);
        brain.pitch = clampf(brain.pitch + d_pitch, -1.40f, 1.40f);
    }

    // ---- The trigger(s): primary + tag-driven secondary (Banshee fuel-rod, Hornet rockets, coax MG)
    if (aiming && can_fire && gun != NONE && !leave) {
        float e_yaw = angle_diff(brain.yaw, enemy_yaw), e_pitch = enemy_pitch - brain.pitch;
        float err = sqrtf(e_yaw * e_yaw + e_pitch * e_pitch);
        float size = clampf(0.55f / (c.enemy_dist > 1.0f ? c.enemy_dist : 1.0f), 0.02f, 0.30f);
        if (c.enemy_vehicle_index != NONE)
            size *= 2.0f;
        if (v && v->driver_is_mortar)
            size += 0.10f; // splash radius tolerance for mortar shells
        bool lined_up = (err < size + ((type == _vehicle_type_alien_fighter) ? 0.14f : 0.04f));
        if (role == _veh_seat_driver && veh_type_hull_guns(type))
            lined_up = lined_up && fabsf(angle_diff(hull_yaw, enemy_yaw)) < size + ((type == _vehicle_type_alien_fighter) ? 0.26f : 0.16f);
        if (lined_up && c.enemy_dist <= reach && mortar_solution_ok) {
            trigger = 1.0f;
            flags |= (1UL << 18);
        }
        // Tag-driven secondary vehicle weapon (Banshee fuel-rod bomb, Hornet rockets, Scorpion coax).
        if (role == _veh_seat_driver && v && v->has_secondary && c.enemy_dist <= reach) {
            bool want_sec = false;
            if (v->sec_is_explosive) {
                // Splash secondary (fuel-rod bomb / rockets): fire at medium-long range when lined up!
                float sec_tol = size + ((type == _vehicle_type_alien_fighter) ? 0.22f : 0.14f);
                bool sec_lined = (err < sec_tol) &&
                    (!veh_type_hull_guns(type) || fabsf(angle_diff(hull_yaw, enemy_yaw)) < sec_tol + 0.10f);
                if (sec_lined && c.enemy_dist >= 8.0f && c.enemy_dist <= 65.0f && now_tick >= brain.veh_sec_cd_tick) {
                    want_sec = true;
                    brain.veh_sec_cd_tick = now_tick + 55; // ~1.8s salvo spacing
                    tele_event(now_tick, (int)abs, "vsec", type, (int)v->sec_input);
                }
            } else {
                // Non-explosive secondary (coax MG): fire at close-medium infantry!
                if (lined_up && enemy_on_foot && c.enemy_dist <= 30.0f)
                    want_sec = true;
            }
            if (want_sec) {
                secondary = 1.0f;
                if (v->sec_input == 2)
                    flags |= (1UL << 31); // _weapon_control_trigger_down_2 (Banshee fuel-rod)
                else
                    flags |= (1UL << 19); // _weapon_control_trigger_down_1 (Hornet rockets / secondary trigger)
            }
        }
    }

    // ---- Clinging to an enemy's vehicle: plant a grenade if seat supports it & we have one; otherwise bash!
    if (role == _veh_seat_boarding && !leave) {
        bool can_plant = false;
        short plant_slot = -1;
        int cur_nades = 0;
        for (int gi = 0; gi < 4; gi++) {
            int cnt = (int)c.my_unit->unit.grenade_counts[gi];
            cur_nades += cnt;
            if (cnt > 0 && plant_slot < 0)
                plant_slot = (short)gi;
        }
        if (plant_slot >= 0) {
            const unit_datum *pu = (const unit_datum *)object_try_and_get_unsafe_and_verify_type(seat_unit, _object_mask_unit);
            const unit_definition *pdef = pu ? (const unit_definition *)tag_get(0, pu->object.definition_index) : 0;
            if (pdef && seat_index >= 0 && seat_index < pdef->seats.count()) {
                const unit_seat &sdef = pdef->seats[seat_index];
                object_marker mk;
                if (sdef.boarding_grenade_marker != 0 &&
                    internal_object_get_markers_by_string_id(seat_unit, sdef.boarding_grenade_marker, &mk, 1, false) == 1)
                {
                    can_plant = true;
                }
            }
        }
        // Try planting first (up to 45 ticks if grenade hasn't been consumed yet); bash if no marker/grenade or hatch closed.
        long board_elapsed = now_tick - brain.veh_board_start_tick;
        if (can_plant && (cur_nades >= brain.veh_board_grenades) && board_elapsed < 45) {
            grenade_out = plant_slot;
            if ((board_elapsed % 18) < 3) {
                flags |= (1UL << 28); // Throw / Plant grenade (weapon_actions.cpp:1451)
                if (board_elapsed == 0)
                    tele_event(now_tick, (int)abs, "vplant", type, (int)plant_slot);
            }
        } else if (((now_tick + abs) % 16) == 0) {
            flags |= (1UL << 5); // Continuous melee bash
        }
    }

    // ---- Getting out: stop first (unless emergency bailout!), then the action button until out
    if (leave && brain.veh_leave == 0) {
        brain.veh_leave = leave;
        brain.veh_leave_tick = now_tick;
        tele_event(now_tick, abs, "vleave", leave, type);
    }
    if (brain.veh_leave != 0) {
        const bool bailout = (brain.veh_leave == _veh_leave_bailout);
        if (role == _veh_seat_driver && !bailout) {
            move_fwd = 0.0f;
            move_left = 0.0f;
            if (v && v->drive == 1)
                flags |= (1UL << 1);
            flags &= ~(1UL << 11);
        }
        long since = now_tick - brain.veh_leave_tick;
        if (bailout) {
            if ((since % 6) == 0)
                button_flags |= (1 << 1); // immediate eject before detonation!
        } else if ((role != _veh_seat_driver || !v || v->speed < 3.5f || since > 45) && (since % 12) == 0) {
            button_flags |= (1 << 1);
        }
        // Do NOT shun on _veh_leave_no_driver so veh_on_foot can immediately swap into the open driver seat!
        if (brain.veh_leave != _veh_leave_no_driver) {
            brain.veh_shun = root;
            brain.veh_shun_until_tick = now_tick + ((brain.veh_leave == _veh_leave_on_foot_job) ? 240
                : (brain.veh_leave == _veh_leave_no_way || brain.veh_leave == _veh_leave_stuck) ? 1800 : 600);
        }
        // (Changed its mind: say the flag was taken by someone else while it was pulling up.)
        if (!leave && !bailout && since > 90) {
            brain.veh_leave = 0;
        }
    }

    brain.mode = (c.enemy_unit != 0) ? 1 : 0;

    if (bot_tele_on()) {
        brain.tele_distance += vec_dist_2d(c.my_pos, brain.tele_last_pos);
        brain.tele_last_pos = c.my_pos;
        if (now_tick >= brain.tele_next_tick) {
            brain.tele_next_tick = now_tick + 30;
            // (am: the rounds in the gun this seat fires, to see that a held trigger is in fact firing it.)
            const weapon_datum *gw = (gun != NONE)
                ? (const weapon_datum *)object_try_and_get_unsafe_and_verify_type(gun, _object_mask_weapon) : 0;
            int rounds = gw ? (int)gw->magazines[0].rounds_loaded : -1;
            char line[320];
            csnzprintf(line, sizeof(line),
                "botsim S t=%ld p=%ld x=%ld y=%ld z=%ld sh=%ld m=%s tg=%ld vis=%d v=-999 d=%ld f=%d br=%d w=0 ed=%ld rz=0 wd=-1 pi=%ld aa=-1 tk=%d td=%ld vt=%d vs=%ld vr=%d am=%d\n",
                now_tick, abs, (long)(c.my_pos.x * 100.0f), (long)(c.my_pos.y * 100.0f), (long)(c.my_pos.z * 100.0f),
                (long)(c.cur_shield * 100.0f), k_bot_mode_names[brain.mode], -1L, c.enemy_unit ? 1 : 0,
                (long)(brain.tele_distance * 100.0f), trigger > 0.0f ? 1 : 0, branch,
                c.enemy_unit ? (long)(c.enemy_dist * 100.0f) : -1L, (long)(brain.pitch * 100.0f),
                task.kind * 10 + task.weight, task.kind != _bot_task_none ? (long)(vec_dist(c.my_pos, task.pos) * 100.0f) : -1L,
                type, v ? (long)(v->speed * 100.0f) : -1L, brain.veh_route_count - brain.veh_route_at, rounds);
            bot_tele_out(line);
            brain.tele_distance = 0.0f;
        }
    }

    action->unit_valid = 1;
    action->unit_flags = (unsigned long)(c.my_unit->unit.unit_input_flags & 0xFu);
    action->facing.yaw = brain.yaw;
    action->facing.pitch = brain.pitch;
    action->move.x = clampf(move_fwd, -1.0f, 1.0f);
    action->move.y = clampf(move_left, -1.0f, 1.0f);
    action->primary = trigger;
    action->secondary = secondary;
    action->extra_short = extra_short;
    action->flags = flags;
    action->action_flags = (unsigned short)(button_flags & 0x3FFFu);
    s_unit_weapon_set weapons = c.my_unit->unit.desired_weapon_set;
    if (weapons.set_identifier < -1) weapons.set_identifier = -1;
    if (weapons.set_identifier > 30) weapons.set_identifier = 30;
    for (int wi = 0; wi < 2; wi++) {
        if (weapons.weapon_indices[wi] < -1) weapons.weapon_indices[wi] = -1;
        if (weapons.weapon_indices[wi] > 6) weapons.weapon_indices[wi] = 6;
    }
    action->weapons = weapons;
    action->grenade = (short)(grenade_out < -1 ? -1 : (grenade_out > 6 ? 6 : grenade_out));
    action->zoom = -1;
    action->velocity_exceeds_motion_tracker_threshold = (v && v->speed > 1.0f);
    return true;
}
