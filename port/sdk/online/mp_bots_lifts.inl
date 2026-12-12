// ---- Lifts, man cannons, and teleporters: discovered from Halo 3's own tags and game state ----
// (Included by mp_bots.cpp; not compiled on its own.)
//
// Nothing here is per-map:
//   - Teleporters are read directly from multiplayer object properties (types 9 two-way, 10 sender, 11 receiver,
//     matched by teleporter_channel and player passability), using the game's own destination helper.
//   - Grav lifts and man cannons are discovered by inspecting every active map object's physics_model_definition
//     for player-affecting phantom acceleration volumes (s_physics_model_phantom_type), reading their exact launch
//     marker axis, axial/radial acceleration and maximum velocity, and physics bounding box, then integrating the
//     Spartan's actual trajectory under g_phys.gravity to find the landing floor.
//
// Works identically on every stock map and every Forge map (including dynamic Forge lifts and teleporters).

#define BOT_MAX_PORTAL_LINKS 128

enum {
    _bot_portal_teleporter = 1,
    _bot_portal_lift = 2,
    _bot_portal_cannon = 3,
};

struct s_bot_portal_link {
    unsigned char kind;
    long source_object;
    real_point3d entry;
    real_point3d exit;
    real_vector3d launch_dir;
    float entry_radius;
    float travel_time;
};

static s_bot_portal_link g_portal_links[BOT_MAX_PORTAL_LINKS];
static int g_portal_link_count = 0;

struct s_bot_portal_edge { short a, b; };
static s_bot_portal_edge g_portal_edges[BOT_MAX_PORTAL_LINKS];
static int g_portal_edge_count = 0;
static long g_portals_scenario = -1;
static bool g_portals_injected = false;
static int g_portal_base_specials = 0;
static long g_portal_now_tick = 0;

// Safety net: if a bot gets held inside a phantom volume off the ground without making progress toward the
// landing spot for ~1 s, ban that portal edge from A* routes (30 s first time, rest of match if it repeats).
struct s_bot_portal_ban {
    short from_wp, to_wp;
    long until_tick;
    int hits;
};
struct s_bot_portal_ride {
    short from_wp, to_wp;
    long last_tick;
    float best_dist;
    int stall_ticks;
};
static s_bot_portal_ban g_portal_bans[32];
static int g_portal_ban_count = 0;
static s_bot_portal_ride g_portal_rides[16];

static bool bot_portal_is_banned(int from_wp, int to_wp)
{
    for (int i = 0; i < g_portal_ban_count; i++) {
        if (g_portal_bans[i].from_wp == from_wp && g_portal_bans[i].to_wp == to_wp &&
            g_portal_now_tick < g_portal_bans[i].until_tick)
        {
            return true;
        }
    }
    return false;
}

static void bot_portal_ban_edge(int from_wp, int to_wp, long now_tick)
{
    for (int i = 0; i < g_portal_ban_count; i++) {
        if (g_portal_bans[i].from_wp == from_wp && g_portal_bans[i].to_wp == to_wp) {
            g_portal_bans[i].hits++;
            g_portal_bans[i].until_tick = now_tick + (g_portal_bans[i].hits >= 2 ? 100000 : 900);
            return;
        }
    }
    if (g_portal_ban_count < 32) {
        s_bot_portal_ban &b = g_portal_bans[g_portal_ban_count++];
        b.from_wp = (short)from_wp;
        b.to_wp = (short)to_wp;
        b.hits = 1;
        b.until_tick = now_tick + 900;
    }
}

// Monitors a bot actively riding a lift/cannon special leg. Returns true if the phantom failed to carry the bot
// toward `sp->land` (off the ground, no progress for ~1.1 s), banning that portal link so it replans around it.
static bool bot_portal_watch_ride(int abs_idx, long now_tick, const real_point3d &my_pos, const s_nav_special *sp,
    bool in_phantom, bool on_ground)
{
    if (!sp)
        return false;
    s_bot_portal_ride &r = g_portal_rides[abs_idx & 15];
    if (r.from_wp != sp->from || r.to_wp != sp->to || now_tick < r.last_tick || now_tick - r.last_tick > 15) {
        r.from_wp = sp->from;
        r.to_wp = sp->to;
        r.best_dist = vec_dist(my_pos, sp->land);
        r.stall_ticks = 0;
    }
    r.last_tick = now_tick;
    float d = vec_dist(my_pos, sp->land);
    if (d < r.best_dist - 0.5f) {
        r.best_dist = d;
        r.stall_ticks = 0;
        return false;
    }
    // Include a failed entry: a pad that never activates used to wait forever.
    bool waiting = on_ground && vec_dist_2d(my_pos, sp->takeoff) < 1.4f &&
        fabsf(my_pos.z - sp->takeoff.z) < 0.8f;
    if ((in_phantom && !on_ground) || waiting) {
        r.stall_ticks++;
        if (r.stall_ticks >= (waiting ? 55 : 35)) {
            bot_portal_ban_edge(sp->from, sp->to, now_tick);
            r.stall_ticks = 0;
            return true;
        }
    } else if (r.stall_ticks > 0) {
        r.stall_ticks--;
    }
    return false;
}

static void portal_add_link(unsigned char kind, long src_obj, const real_point3d &entry, const real_point3d &exit_pt,
    const real_vector3d &dir, float entry_radius, float travel_time)
{
    if (g_portal_link_count >= BOT_MAX_PORTAL_LINKS)
        return;
    // Avoid near-duplicate links between the same entry and exit.
    for (int i = 0; i < g_portal_link_count; i++) {
        const s_bot_portal_link &e = g_portal_links[i];
        if (e.kind == kind && vec_dist_sq(e.entry, entry) < 1.2f * 1.2f && vec_dist_sq(e.exit, exit_pt) < 1.5f * 1.5f)
            return;
    }
    s_bot_portal_link &l = g_portal_links[g_portal_link_count++];
    l.kind = kind;
    l.source_object = src_obj;
    l.entry = entry;
    l.exit = exit_pt;
    l.launch_dir = dir;
    l.entry_radius = entry_radius;
    l.travel_time = travel_time;
}

// Finds a walkable floor near `probe` (dropping from +height_up down by total_drop) that has headroom and is in bounds.
static bool portal_find_floor(const real_point3d &probe, float height_up, float total_drop, real_point3d *out_floor,
    float min_walk_k = -1.0f)
{
    real_point3d from = { probe.x, probe.y, probe.z + height_up };
    real_vector3d down = { 0.0f, 0.0f, -total_drop };
    float t = 1.0f, level = 1.0f;
    if (!sv_ray(from, down, &t, &level))
        return false;
    float walk_k = (min_walk_k > 0.0f) ? min_walk_k : ((g_phys.walk_k > 0.3f) ? g_phys.walk_k : k_bot_steep);
    if (level < walk_k)
        return false;
    real_point3d hit = { probe.x, probe.y, from.z + down.k * t };
    real_point3d feet = { hit.x, hit.y, hit.z + 0.14f };
    float stand_h = (g_phys.stand_height > 0.3f) ? g_phys.stand_height : 0.7f;
    real_vector3d up = { 0.0f, 0.0f, stand_h - 0.08f };
    if (bot_ray_static(feet, up, 0) || bot_out_of_bounds(hit))
        return false;
    *out_floor = hit;
    return true;
}

// Discovers all player-passable teleporter pairs (two-way, sender -> receiver) on matching channels.
static int bot_discover_teleporters(void)
{
    struct s_tp_node {
        long obj_index;
        int mp_type; // 9 two-way, 10 sender, 11 receiver
        int channel;
        real_point3d pos;
        real_point3d spawn_pos;
        real_vector3d forward;
        float radius;
    };
    s_tp_node nodes[64];
    int count = 0;

    s_data_array *objs = tls_object_header_data();
    if (!objs || !objs->data)
        return 0;
    long limit = objs->first_unallocated;
    if (limit > 2048)
        limit = 2048;
    for (long i = 0; i < limit && count < 64; i++) {
        const s_object_header *hdr = (const s_object_header *)((const unsigned char *)objs->data + i * objs->size);
        if (!hdr || hdr->identifier == 0 || !hdr->datum)
            continue;
        const object_datum *obj = (const object_datum *)hdr->datum;
        if (obj->parent_object_index != NONE || obj->multiplayer_data_offset == -1)
            continue;
        const s_multiplayer_object_properties *mp =
            (const s_multiplayer_object_properties *)((const char *)obj + obj->multiplayer_data_offset);
        int t = (int)mp->object_type.get();
        if (t != 9 && t != 10 && t != 11)
            continue;
        if (mp->passability.test(_multiplayer_object_boundary_passability_disallow_players))
            continue;
        long handle = ((long)hdr->identifier << 16) | i;
        s_tp_node &n = nodes[count++];
        n.obj_index = handle;
        n.mp_type = t;
        n.channel = (int)mp->teleporter_channel.get();
        n.pos = obj->position;
        n.spawn_pos = obj->position;
        n.forward.i = 1.0f; n.forward.j = 0.0f; n.forward.k = 0.0f;
        real_vector3d up = { 0.0f, 0.0f, 1.0f };
        multiplayer_get_spawn_object_position_and_facing_vectors(handle, &n.spawn_pos, &n.forward, &up);
        n.radius = clampf(mp->boundary_size > 0.2f ? mp->boundary_size : 0.9f, 0.5f, 2.2f);
    }

    int added = 0;
    for (int a = 0; a < count; a++) {
        if (nodes[a].mp_type != 9 && nodes[a].mp_type != 10)
            continue;
        real_point3d entry_floor;
        if (!portal_find_floor(nodes[a].pos, 1.2f, 3.0f, &entry_floor))
            entry_floor = nodes[a].pos;
        for (int b = 0; b < count; b++) {
            if (b == a || nodes[b].channel != nodes[a].channel)
                continue;
            if (nodes[b].mp_type != 9 && nodes[b].mp_type != 11)
                continue;
            real_point3d exit_floor;
            if (!portal_find_floor(nodes[b].spawn_pos, 1.2f, 3.2f, &exit_floor)) {
                if (!portal_find_floor(nodes[b].pos, 1.2f, 3.2f, &exit_floor))
                    continue;
            }
            if (vec_dist(entry_floor, exit_floor) < 2.0f)
                continue;
            real_vector3d dir = { exit_floor.x - entry_floor.x, exit_floor.y - entry_floor.y, 0.0f };
            float dl = sqrtf(dir.i * dir.i + dir.j * dir.j);
            if (dl > 0.01f) { dir.i /= dl; dir.j /= dl; }
            portal_add_link(_bot_portal_teleporter, nodes[a].obj_index, entry_floor, exit_floor, dir, nodes[a].radius, 0.45f);
            added++;
        }
    }
    return added;
}

static void portal_diag(int *diag_count, long idx, int otype, int has_par, unsigned long flags,
    const real_vector3d &ax, float acc, float max_v, float rad, const real_rectangle3d &aabb, const char *res)
{
    if (!bot_tele_on() || *diag_count >= 32)
        return;
    (*diag_count)++;
    char line[256];
    csnzprintf(line, sizeof(line),
        "botsim PTD i=%ld t=%d par=%d fl=%lx ax=(%.2f,%.2f,%.2f) acc=%.1f mv=%.1f rad=%.1f box=(%.1f,%.1f,%.1f)-(%.1f,%.1f,%.1f) %s\n",
        idx, otype, has_par, flags, ax.i, ax.j, ax.k, acc, max_v, rad,
        aabb.x0, aabb.y0, aabb.z0, aabb.x1, aabb.y1, aabb.z1, res);
    bot_tele_out(line);
}

// Discovers all grav lifts and man cannons by reading physics_model phantom acceleration volumes on map objects.
// Emits at most ONE link per phantom object (selecting the strongest valid player-affecting phantom stage):
//   - Vertical grav lift: strictly vertical axis (ax.k >= 0.95), real shaft height (>= 2.5 wu), max_v >= 2.0 with sustained upward acceleration.
//   - Angled man cannon: tilted axis (ax.k < 0.95), real launch velocity (max_v >= 5.0), real volume (>= 2.2 wu
//     tall or >= 2.4 wu wide), verified by integrating Halo 3's phantom acceleration + ballistic flight to a
//     walkable landing floor.
static void bot_discover_phantoms(int *out_lifts, int *out_cannons)
{
    int lifts = 0, cannons = 0, diag_count = 0;
    s_data_array *objs = tls_object_header_data();
    if (!objs || !objs->data) {
        if (out_lifts) *out_lifts = 0;
        if (out_cannons) *out_cannons = 0;
        return;
    }
    float g = (g_phys.read && g_phys.gravity > 0.5f)
        ? g_phys.gravity * ((g_phys.gravity_scale > 0.05f && g_phys.gravity_scale < 5.0f) ? g_phys.gravity_scale : 1.0f)
        : 4.17f;
    float walk_k = (g_phys.walk_k > 0.3f) ? g_phys.walk_k : k_bot_steep;
    const float dt = 1.0f / 30.0f;

    long limit = objs->first_unallocated;
    if (limit > 2048)
        limit = 2048;
    for (long i = 0; i < limit; i++) {
        const s_object_header *hdr = (const s_object_header *)((const unsigned char *)objs->data + i * objs->size);
        if (!hdr || hdr->identifier == 0 || !hdr->datum)
            continue;
        if (hdr->object_type == _object_type_biped || hdr->object_type == _object_type_vehicle ||
            hdr->object_type == _object_type_weapon || hdr->object_type == _object_type_projectile)
            continue;
        const object_datum *obj = (const object_datum *)hdr->datum;
        if (obj->definition_index == NONE)
            continue;
        int has_par = (obj->parent_object_index != NONE) ? 1 : 0;
        if (has_par) {
            long root = object_get_ultimate_parent(((long)hdr->identifier << 16) | i);
            long ridx = root & 0xFFFF;
            if (ridx >= 0 && ridx < limit) {
                const s_object_header *rhdr =
                    (const s_object_header *)((const unsigned char *)objs->data + ridx * objs->size);
                if (!rhdr || rhdr->object_type == _object_type_biped || rhdr->object_type == _object_type_vehicle)
                    continue;
            }
        }
        const s_object_definition *odef = (const s_object_definition *)tag_get('obje', obj->definition_index);
        if (!odef || odef->model.index == NONE)
            continue;
        const s_model_definition *mdef = (const s_model_definition *)tag_get('hlmt', odef->model.index);
        if (!mdef || mdef->physics_model_index == NONE)
            continue;
        const s_physics_model_definition *phmo =
            (const s_physics_model_definition *)tag_get('phmo', mdef->physics_model_index);
        if (!phmo || phmo->phantom_types.count <= 0 || !phmo->phantom_types.address ||
            phmo->phantoms.count <= 0 || !phmo->phantoms.address)
            continue;

        long handle = ((long)hdr->identifier << 16) | i;
        real_rectangle3d aabb;
        bool has_aabb = false;
        if (obj->havok_component_index != NONE && g_havok_component_data && g_havok_component_data->data) {
            long cidx = obj->havok_component_index & 0xFFFF;
            if (cidx >= 0 && cidx < g_havok_component_data->first_unallocated) {
                c_havok_component *comp = (c_havok_component *)((char *)g_havok_component_data->data +
                    cidx * g_havok_component_data->size);
                if (comp && comp->get_object_index() == handle)
                    has_aabb = comp->calculate_physics_bounding_box(&aabb);
            }
        }
        if (!has_aabb) {
            float r = clampf(obj->bounding_radius, 0.8f, 12.0f);
            aabb.x0 = obj->position.x - r; aabb.x1 = obj->position.x + r;
            aabb.y0 = obj->position.y - r; aabb.y1 = obj->position.y + r;
            aabb.z0 = obj->position.z - r; aabb.z1 = obj->position.z + r;
        }
        float box_x = aabb.x1 - aabb.x0;
        float box_y = aabb.y1 - aabb.y0;
        float box_h = aabb.z1 - aabb.z0;
        float box_horiz = (box_x > box_y ? box_x : box_y);
        // Tiny volumes (< 2.2 wu tall AND < 2.4 wu wide) are ambient floaters, jump-bumps, or undeployed pickups.
        if (box_h < 2.2f && box_horiz < 2.4f)
            continue;

        const s_physics_model_phantom *phantoms = (const s_physics_model_phantom *)phmo->phantoms.address;
        const s_physics_model_phantom_type *ptypes = (const s_physics_model_phantom_type *)phmo->phantom_types.address;

        // Order sub-phantoms on this object by peak velocity descending so the primary launch volume runs first,
        // and emit at most ONE link per object (prevents multi-stage lifts/cannons from spamming duplicate links).
        long pcount = phmo->phantoms.count < 8 ? phmo->phantoms.count : 8;
        int order[8];
        float order_v[8];
        int n_order = 0;
        for (long pi = 0; pi < pcount; pi++) {
            short pt_idx = phantoms[pi].phantom_type_index;
            if (pt_idx < 0 || pt_idx >= phmo->phantom_types.count)
                continue;
            const s_physics_model_phantom_type &pt = ptypes[pt_idx];
            if ((pt.flags & (1UL << 3)) != 0 || (pt.flags & (1UL << 5)) != 0)
                continue;
            float mv = (fabsf(pt.axial_acceleration) >= 1.5f) ? fabsf(pt.axial_maximum_velocity)
                     : (fabsf(pt.radial_acceleration) >= 1.5f ? fabsf(pt.radial_maximum_velocity) : 0.0f);
            if (mv < 2.0f)
                continue;
            int pos = n_order;
            while (pos > 0 && order_v[pos - 1] < mv) {
                order[pos] = order[pos - 1];
                order_v[pos] = order_v[pos - 1];
                pos--;
            }
            order[pos] = (int)pi;
            order_v[pos] = mv;
            n_order++;
        }

        bool obj_linked = false;
        for (int oi = 0; oi < n_order && !obj_linked; oi++) {
            long pi = order[oi];
            const s_physics_model_phantom_type &pt = ptypes[phantoms[pi].phantom_type_index];

            object_marker marker;
            memset(&marker, 0, sizeof(marker));
            if (pt.marker_name == 0 || pt.marker_name == -1 ||
                !object_get_markers_by_string_id(handle, pt.marker_name, &marker, 1))
            {
                object_get_world_matrix(handle, &marker.matrix);
            }
            real_point3d center = {
                (aabb.x0 + aabb.x1) * 0.5f,
                (aabb.y0 + aabb.y1) * 0.5f,
                aabb.z0 + 0.4f
            };

            bool use_axial = (fabsf(pt.axial_acceleration) >= 1.5f && fabsf(pt.axial_maximum_velocity) >= 2.0f);
            bool use_radial = (!use_axial && fabsf(pt.radial_acceleration) >= 1.5f && fabsf(pt.radial_maximum_velocity) >= 2.0f);
            if (!use_axial && !use_radial)
                continue;

            real_vector3d ax = marker.matrix.rotation.forward;
            float accel = fabsf(pt.axial_acceleration);
            float max_v = fabsf(pt.axial_maximum_velocity);
            if (use_radial) {
                ax.i = marker.matrix.position.x - center.x;
                ax.j = marker.matrix.position.y - center.y;
                ax.k = marker.matrix.position.z - center.z;
                if (pt.radial_acceleration < 0.0f) { ax.i = -ax.i; ax.j = -ax.j; ax.k = -ax.k; }
                accel = fabsf(pt.radial_acceleration);
                max_v = fabsf(pt.radial_maximum_velocity);
            } else if (pt.axial_acceleration < 0.0f) {
                ax.i = -ax.i; ax.j = -ax.j; ax.k = -ax.k;
            }
            float axl = sqrtf(ax.i * ax.i + ax.j * ax.j + ax.k * ax.k);
            if (axl < 0.01f)
                continue;
            ax.i /= axl; ax.j /= axl; ax.k /= axl;
            bool ignore_grav = (pt.flags & (1UL << 2)) != 0;
            bool instant_lin = (pt.flags & (1UL << 25)) != 0;

            bool is_vertical_lift = (ax.k >= 0.95f);
            // A continuous column can carry a player several floors at walking
            // speed. A short impulse at that speed cannot.
            if (is_vertical_lift && max_v < 4.5f && (instant_lin || (!ignore_grav && accel * ax.k <= g)))
                continue;
            if (is_vertical_lift && box_h < 2.5f) {
                portal_diag(&diag_count, i, hdr->object_type, has_par, pt.flags, ax,
                    accel, max_v, pt.radial_acceleration, aabb, "skip_short_lift");
                continue;
            }
            if (!is_vertical_lift && max_v < 5.0f) {
                portal_diag(&diag_count, i, hdr->object_type, has_par, pt.flags, ax,
                    accel, max_v, pt.radial_acceleration, aabb, "skip_weak_cannon");
                continue;
            }

            float half_x = box_x * 0.5f;
            float half_y = box_y * 0.5f;
            float half_horiz = box_horiz * 0.5f;

            // Find the walkable floor at the entry of the phantom volume.
            // Must lie near the bottom of the box (never on an upper arch or roof above aabb.z0 + 2.2 wu).
            float entry_walk_k = walk_k * 0.78f;
            real_point3d entry_floor;
            bool got_entry = false;
            auto try_entry = [&](const real_point3d &probe) -> bool {
                real_point3d fl;
                if (!portal_find_floor(probe, 1.4f, 3.2f, &fl, entry_walk_k))
                    return false;
                if (fl.z > aabb.z0 + 2.2f || fl.z < aabb.z0 - 1.8f)
                    return false;
                entry_floor = fl;
                return true;
            };

            if (!is_vertical_lift) {
                // Angled man cannon: launch tubes can be 6..12 wu long, so the entry pad sits at the BACK-BOTTOM
                // of the physics AABB along the horizontal launch direction.
                float hlen = sqrtf(ax.i * ax.i + ax.j * ax.j);
                if (hlen > 0.05f) {
                    float hx = ax.i / hlen, hy = ax.j / hlen;
                    float proj_half = fabsf(hx) * half_x + fabsf(hy) * half_y;
                    float back_full = clampf(proj_half - 0.7f, 0.0f, proj_half);
                    real_point3d p_back = { center.x - hx * back_full, center.y - hy * back_full, aabb.z0 + 0.4f };
                    got_entry = try_entry(p_back);
                    if (!got_entry && back_full > 0.8f) {
                        real_point3d p_mid = { center.x - hx * (back_full * 0.5f), center.y - hy * (back_full * 0.5f), aabb.z0 + 0.4f };
                        got_entry = try_entry(p_mid);
                    }
                    if (!got_entry) {
                        real_point3d p_lip = { center.x - hx * (proj_half + 0.4f), center.y - hy * (proj_half + 0.4f), aabb.z0 + 0.4f };
                        got_entry = try_entry(p_lip);
                    }
                }
            }
            if (!got_entry)
                got_entry = try_entry(center);
            if (!got_entry && obj->position.z <= aabb.z0 + 2.2f)
                got_entry = try_entry(obj->position);
            if (!got_entry) {
                static const float k_ring_r[2] = { 0.75f, 1.35f };
                for (int ri = 0; ri < 2 && !got_entry; ri++) {
                    for (int k = 0; k < 8 && !got_entry; k++) {
                        float a = (float)k * (k_two_pi / 8.0f);
                        real_point3d ring = { center.x + cosf(a) * k_ring_r[ri], center.y + sinf(a) * k_ring_r[ri], aabb.z0 + 0.4f };
                        got_entry = try_entry(ring);
                    }
                }
            }
            if (!got_entry) {
                portal_diag(&diag_count, i, hdr->object_type, has_par, pt.flags, ax,
                    accel, max_v, pt.radial_acceleration, aabb, "no_entry");
                continue;
            }

            if (is_vertical_lift) {
                // Strictly vertical grav lift: trace up the shaft and pick the single best upper-rim exit deck.
                float box_top_z = aabb.z1;
                float shaft_h = box_top_z - entry_floor.z;
                if (shaft_h < 1.5f)
                    shaft_h = clampf(max_v * max_v / (2.0f * g), 2.5f, 14.0f);
                real_point3d shaft_start = { entry_floor.x, entry_floor.y, entry_floor.z + 0.8f };
                float trace_h = shaft_h + 2.0f;
                real_vector3d shaft_up = { ax.i * trace_h, ax.j * trace_h, ax.k * trace_h };
                float hit_t = 1.0f;
                float ceil_z = shaft_start.z + shaft_up.k;
                if (bot_ray_static(shaft_start, shaft_up, &hit_t))
                    ceil_z = shaft_start.z + shaft_up.k * hit_t - 0.5f;
                float top_z = (box_top_z > entry_floor.z + 1.5f) ? box_top_z : (entry_floor.z + shaft_h);
                if (top_z > ceil_z)
                    top_z = ceil_z;
                if (top_z < entry_floor.z + 1.5f) {
                    portal_diag(&diag_count, i, hdr->object_type, has_par, pt.flags, ax,
                        accel, max_v, pt.radial_acceleration, aabb, "no_shaft");
                    continue;
                }

                float top_x = entry_floor.x + ax.i * (top_z - entry_floor.z) / ax.k;
                float top_y = entry_floor.y + ax.j * (top_z - entry_floor.z) / ax.k;
                float est_time = clampf((top_z - entry_floor.z) / (max_v * 0.7f + 0.5f) + 0.4f, 0.6f, 4.0f);

                // Multi-exit vertical grav lift: collect up to 3 distinct upper-rim exits (separated >= 60 deg & >= 3.5 wu)
                // so central lifts like Construct's purple/gold lifts link cleanly onto every reachable upper ledge!
                struct s_lift_exit {
                    real_point3d land;
                    real_vector3d dir;
                    float ang;
                    float score;
                };
                s_lift_exit exits[8];
                int exit_count = 0;
                static const float k_rim_r[4] = { 1.2f, 2.0f, 2.9f, 3.8f };
                for (int d = 0; d < 8; d++) {
                    float ang = (float)d * (k_two_pi / 8.0f);
                    float dx = cosf(ang), dy = sinf(ang);
                    for (int ri = 0; ri < 4; ri++) {
                        float r = k_rim_r[ri];
                        real_point3d cand = { top_x + dx * r, top_y + dy * r, top_z };
                        real_point3d land;
                        if (!portal_find_floor(cand, 0.8f, 4.8f, &land))
                            continue;
                        if (land.z < entry_floor.z + 1.5f || land.z > ceil_z + 0.5f)
                            continue;
                        float check_z = (land.z + 0.65f > ceil_z) ? ceil_z : (land.z + 0.65f);
                        real_point3d shaft_pt = { top_x, top_y, check_z };
                        real_vector3d rim_out = { land.x - shaft_pt.x, land.y - shaft_pt.y, 0.0f };
                        if (bot_ray_static(shaft_pt, rim_out, 0))
                            continue;
                        float sc = (land.z - entry_floor.z) * 0.4f - r * 0.6f;
                        int near_wp = nav_find_nearest(land);
                        if (near_wp >= 0 && vec_dist_2d(g_nav.nodes[near_wp].pos, land) < 6.0f &&
                            fabsf(g_nav.nodes[near_wp].pos.z - land.z) < 2.2f)
                        {
                            sc += 10.0f - vec_dist_2d(g_nav.nodes[near_wp].pos, land);
                        }
                        if (exit_count < 8) {
                            exits[exit_count].land = land;
                            exits[exit_count].dir = { dx, dy, 0.0f };
                            exits[exit_count].ang = ang;
                            exits[exit_count].score = sc;
                            exit_count++;
                        }
                        break;
                    }
                }
                // Sort exits descending by score and inject up to 3 well-separated exits.
                for (int a = 0; a < exit_count; a++) {
                    for (int b = a + 1; b < exit_count; b++) {
                        if (exits[b].score > exits[a].score) {
                            s_lift_exit tmp = exits[a]; exits[a] = exits[b]; exits[b] = tmp;
                        }
                    }
                }
                int kept = 0;
                s_lift_exit chosen[3];
                for (int ei = 0; ei < exit_count && kept < 3; ei++) {
                    bool dup = false;
                    for (int ki = 0; ki < kept; ki++) {
                        float da = fabsf(angle_diff(exits[ei].ang, chosen[ki].ang));
                        if (da < 1.05f || vec_dist_2d(exits[ei].land, chosen[ki].land) < 3.5f) {
                            dup = true;
                            break;
                        }
                    }
                    if (dup)
                        continue;
                    chosen[kept++] = exits[ei];
                    portal_add_link(_bot_portal_lift, handle, entry_floor, exits[ei].land, exits[ei].dir,
                        clampf(half_horiz, 0.7f, 1.8f), est_time);
                    lifts++;
                }
                if (kept > 0) {
                    obj_linked = true;
                    portal_diag(&diag_count, i, hdr->object_type, has_par, pt.flags, ax,
                        accel, max_v, pt.radial_acceleration, aabb, kept > 1 ? "lift:multi" : "lift:1");
                } else {
                    portal_diag(&diag_count, i, hdr->object_type, has_par, pt.flags, ax,
                        accel, max_v, pt.radial_acceleration, aabb, "lift:0");
                }
            } else {
                // Angled man cannon / tilted grav lift: integrate Halo 3 phantom acceleration + ballistic flight
                // starting from the back-bottom entry pad inside the phantom box.
                real_point3d p = {
                    entry_floor.x,
                    entry_floor.y,
                    (entry_floor.z + 0.65f > aabb.z0 + 0.45f) ? (entry_floor.z + 0.65f) : (aabb.z0 + 0.45f)
                };
                real_vector3d v = { ax.i * 1.8f, ax.j * 1.8f, ax.k * 0.8f };
                bool landed = false;
                real_point3d land_pt = entry_floor;
                int ticks_sim = 0;
                for (int step = 0; step < 180; step++) {
                    ticks_sim = step + 1;
                    bool in_box = (p.x >= aabb.x0 - 0.55f && p.x <= aabb.x1 + 0.55f &&
                                   p.y >= aabb.y0 - 0.55f && p.y <= aabb.y1 + 0.55f &&
                                   p.z >= aabb.z0 - 0.55f && p.z <= aabb.z1 + 0.55f);
                    if (in_box) {
                        float sp = v.i * ax.i + v.j * ax.j + v.k * ax.k;
                        float dv = instant_lin ? (max_v - sp) : accel * dt;
                        if (dv > max_v - sp)
                            dv = max_v - sp;
                        if (dv > 0.0f) {
                            v.i += ax.i * dv;
                            v.j += ax.j * dv;
                            v.k += ax.k * dv;
                        }
                        if (!ignore_grav)
                            v.k -= g * dt;
                    } else {
                        v.k -= g * dt;
                    }
                    real_vector3d dp = { v.i * dt, v.j * dt, v.k * dt };
                    float ht = 1.0f, lvl = 1.0f;
                    if (sv_ray(p, dp, &ht, &lvl)) {
                        real_point3d hit = { p.x + dp.i * ht, p.y + dp.j * ht, p.z + dp.k * ht };
                        bool far_enough = (vec_dist_2d(hit, entry_floor) > 2.5f || hit.z > entry_floor.z + 1.8f);
                        if (step >= 5 && lvl >= walk_k && !bot_out_of_bounds(hit) && far_enough) {
                            land_pt = hit;
                            landed = true;
                            break;
                        }
                        // While still launching inside/over the emitter ramp, glide past the lip without killing speed.
                        if (in_box || step < 8) {
                            p.x += dp.i;
                            p.y += dp.j;
                            p.z = (hit.z + 0.25f > p.z + dp.k) ? (hit.z + 0.25f) : (p.z + dp.k);
                            continue;
                        }
                        // Hit a steep wall mid-flight: stop if already descending, otherwise nudge past lip.
                        if (v.k < 0.0f && step > 10)
                            break;
                        p = hit;
                        p.z += 0.2f;
                        v.i *= 0.4f;
                        v.j *= 0.4f;
                    } else {
                        p.x += dp.i;
                        p.y += dp.j;
                        p.z += dp.k;
                        if (bot_out_of_bounds(p))
                            break;
                    }
                }
                if (landed) {
                    real_point3d clean_land;
                    if (portal_find_floor(land_pt, 0.6f, 2.0f, &clean_land))
                        land_pt = clean_land;
                    real_vector3d hdir = { ax.i, ax.j, 0.0f };
                    float hl = sqrtf(hdir.i * hdir.i + hdir.j * hdir.j);
                    if (hl > 0.01f) { hdir.i /= hl; hdir.j /= hl; }
                    portal_add_link(_bot_portal_cannon, handle, entry_floor, land_pt, hdir,
                        clampf(half_horiz, 0.8f, 2.0f), (float)ticks_sim * dt);
                    cannons++;
                    obj_linked = true;
                    portal_diag(&diag_count, i, hdr->object_type, has_par, pt.flags, ax,
                        accel, max_v, pt.radial_acceleration, aabb, "cannon:ok");
                } else {
                    portal_diag(&diag_count, i, hdr->object_type, has_par, pt.flags, ax,
                        accel, max_v, pt.radial_acceleration, aabb, "cannon:no_land");
                }
            }
        }
    }
    if (out_lifts) *out_lifts = lifts;
    if (out_cannons) *out_cannons = cannons;
}

static void bot_discover_portals(long now_tick)
{
    g_portal_link_count = 0;
    int tele = bot_discover_teleporters();
    int lifts = 0, cannons = 0;
    bot_discover_phantoms(&lifts, &cannons);
    if (bot_tele_on() || bot_log_enabled()) {
        char line[160];
        csnzprintf(line, sizeof(line), "botsim PT t=%ld tele=%d lift=%d cannon=%d total=%d\n",
            now_tick, tele, lifts, cannons, g_portal_link_count);
        if (bot_tele_on())
            bot_tele_out(line);
        else
            bot_log(line);
    }
}

// Finds the closest live waypoint within horizontal radius `max_r` and vertical band `max_dz`, verifying clear
// static LOS to the portal pad so entries/exits never snap through solid walls into an unreachable room!
static int portal_snap_waypoint(const real_point3d &pos, float max_r, float max_dz, int exclude = -1)
{
    int best_clear = -1;
    float best_clear_d2 = max_r * max_r;
    int best_any = -1;
    float best_any_d2 = (max_r * 0.65f) * (max_r * 0.65f);
    real_point3d pad_eye = { pos.x, pos.y, pos.z + 0.52f };
    for (int i = 0; i < g_nav.count; i++) {
        if (i == exclude)
            continue;
        const s_bot_waypoint &wp = g_nav.nodes[i];
        if (wp.kind == 5 || wp.neighbor_count == 0)
            continue;
        float dz = fabsf(wp.pos.z - pos.z);
        if (dz > max_dz)
            continue;
        float dx = wp.pos.x - pos.x, dy = wp.pos.y - pos.y;
        float d2 = dx * dx + dy * dy + dz * dz * 1.5f;
        if (d2 >= best_clear_d2 && d2 >= best_any_d2)
            continue;
        real_vector3d to_wp = { wp.pos.x - pad_eye.x, wp.pos.y - pad_eye.y, (wp.pos.z + 0.52f) - pad_eye.z };
        bool clear = (d2 < 0.36f) || !bot_ray_static(pad_eye, to_wp, 0);
        if (clear && d2 < best_clear_d2) {
            best_clear_d2 = d2;
            best_clear = i;
        } else if (!clear && d2 < best_any_d2 && dz < 1.2f) {
            best_any_d2 = d2;
            best_any = i;
        }
    }
    return (best_clear >= 0) ? best_clear : best_any;
}

// Once per match (after the shipped map loads or live survey finishes), discovers all teleporters, grav lifts,
// and man cannons and injects them as runtime graph edges + special links. Never baked or saved to map files,
// so Forge and stock maps get live, accurate links in <2 ms.
static void bot_portals_tick(long now_tick)
{
    g_portal_now_tick = now_tick;
    // (Every time the graph is made again, each match: it comes back from the map file without them.)
    if (g_portals_scenario != g_nav.built_for_scenario || !g_nav.portals_seen) {
        g_portals_scenario = g_nav.built_for_scenario;
        g_nav.portals_seen = true;
        g_portals_injected = false;
        g_portal_link_count = 0;
        g_portal_edge_count = 0;
        g_portal_base_specials = 0;
        g_portal_ban_count = 0;
        memset(g_portal_rides, 0, sizeof(g_portal_rides));
    }
    if (g_portals_injected || !g_nav.flood_done || g_nav.count < 8 || now_tick < 15)
        return;
    g_portals_injected = true;
    g_portal_base_specials = g_nav_special_count;
    bot_discover_portals(now_tick);

    int linked = 0;
    for (int i = 0; i < g_portal_link_count; i++) {
        const s_bot_portal_link &pl = g_portal_links[i];
        bool vertical = pl.kind == _bot_portal_lift;
        int from_wp = portal_snap_waypoint(pl.entry, vertical ? 2.6f : 6.0f, vertical ? 0.85f : 2.4f);
        if (from_wp < 0 && !vertical)
            from_wp = portal_snap_waypoint(pl.entry, 9.5f, 2.8f);
        int to_wp = portal_snap_waypoint(pl.exit, vertical ? 2.6f : 6.0f, vertical ? 0.85f : 2.4f, from_wp);
        if (to_wp < 0 && !vertical)
            to_wp = portal_snap_waypoint(pl.exit, 9.5f, 2.8f, from_wp);
        if (from_wp < 0 || to_wp < 0 || from_wp == to_wp) {
            if (bot_tele_on()) {
                char line[180];
                csnzprintf(line, sizeof(line),
                    "botsim PTS skip i=%d k=%d from=%d to=%d in=(%.1f,%.1f,%.1f) out=(%.1f,%.1f,%.1f)\n",
                    i, (int)pl.kind, from_wp, to_wp, pl.entry.x, pl.entry.y, pl.entry.z,
                    pl.exit.x, pl.exit.y, pl.exit.z);
                bot_tele_out(line);
            }
            continue;
        }
        if (nav_special_find(from_wp, to_wp))
            continue;
        if (g_nav_special_count >= BOT_MAX_SPECIAL)
            break;
        if (!bot_map_has_link(g_nav.nodes[from_wp], to_wp)) {
            if (g_nav.nodes[from_wp].neighbor_count >= BOT_MAX_NEIGHBORS)
                continue;
            nav_add_edge(from_wp, to_wp);
            if (g_portal_edge_count < BOT_MAX_PORTAL_LINKS) {
                g_portal_edges[g_portal_edge_count].a = (short)from_wp;
                g_portal_edges[g_portal_edge_count].b = (short)to_wp;
                g_portal_edge_count++;
            }
        }
        s_nav_special &sp = g_nav_special[g_nav_special_count++];
        memset(&sp, 0, sizeof(sp));
        sp.from = (short)from_wp;
        sp.to = (short)to_wp;
        sp.kind = (pl.kind == _bot_portal_teleporter) ? _nav_special_teleporter
                : (pl.kind == _bot_portal_lift)       ? _nav_special_lift
                                                      : _nav_special_cannon;
        sp.takeoff = pl.entry;
        sp.land = pl.exit;
        linked++;
    }
    if ((bot_tele_on() || bot_log_enabled()) && g_portal_link_count > 0) {
        char line[140];
        csnzprintf(line, sizeof(line), "botsim PTL t=%ld discovered=%d linked=%d\n", now_tick, g_portal_link_count, linked);
        if (bot_tele_on())
            bot_tele_out(line);
        else
            bot_log(line);
    }
}

// Removes runtime-injected portal edges and reports the static special-link count before saving map memory.
static void bot_portals_strip(s_bot_waypoint *out, int count, long *out_special_count)
{
    for (int i = 0; i < g_portal_edge_count; i++) {
        int a = g_portal_edges[i].a, b = g_portal_edges[i].b;
        if (a < 0 || a >= count)
            continue;
        s_bot_waypoint &wp = out[a];
        for (int k = wp.neighbor_count - 1; k >= 0; k--) {
            if (wp.neighbors[k] == b)
                wp.neighbors[k] = wp.neighbors[--wp.neighbor_count];
        }
    }
    if (out_special_count && g_portals_injected && g_portal_base_specials <= *out_special_count)
        *out_special_count = g_portal_base_specials;
}

// Fast travel cost for teleporters, lifts, and man cannons in A*: proportional to traversal time, not 3D distance.
// Returns an effectively impassable cost if a portal edge has been banned by the phantom-stall safety net.
static float bot_portal_edge_cost(int from_wp, int to_wp, float default_cost)
{
    if (!g_portals_injected || g_portal_base_specials >= g_nav_special_count)
        return default_cost;
    for (int i = g_portal_base_specials; i < g_nav_special_count; i++) {
        if (g_nav_special[i].from == from_wp && g_nav_special[i].to == to_wp) {
            if (bot_portal_is_banned(from_wp, to_wp))
                return 1e6f;
            if (g_nav_special[i].kind == _nav_special_teleporter)
                return 2.2f;
            if (g_nav_special[i].kind == _nav_special_lift)
                return 4.5f;
            if (g_nav_special[i].kind == _nav_special_cannon)
                return 5.0f;
        }
    }
    return default_cost;
}
