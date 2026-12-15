// Orders from the team's people: spoken squad commands (bot_commands.h) carried out by the bots.
// (Part of mp_bots.cpp, which includes this file. It is not compiled on its own.)
//
// What a person on a bot's team tells it ("follow me", "get on the gun", "let me drive", "hold there", "get out",
// "as you were"), heard by the microphone (port/sdk/xhv/bot_voice.c) or read from a test script (HALO3_BOT_ORDERS),
// becomes an order for one bot or for the whole team. An order only changes what the bot wants: its task (follow and
// cover: escort the speaker; hold: guard a place), the seat it walks to, or a reason to get out of a vehicle. It does
// all of it through its player's inputs as before, still fights what it meets on the way, still runs to cover when it
// is hurt and still picks up a gun when it has none, and a bot carrying the flag, the bomb or the ball keeps to that.
// An order ends when it is done, when the speaker says "as you were", or after a while (k_order_*_ticks).
//
// Only the host runs the bots, so only the host's own players give orders: there is no network message, Halo 3
// Online and retail peers see nothing new, and a film replays the bots' inputs as it always did. Team games only.
//
// Who hears it: with "everyone" / "team" / "squad", every bot on the speaker's team. Otherwise one bot: the one the
// speaker is looking at, else the nearest one (for a vehicle, the nearest to the vehicle). "There" and "that" are
// where the speaker's crosshair is: a place on the ground, or a vehicle. Each order is answered on the speaker's HUD
// ("toastyboi: On the gun."), so a command that was not understood is plain to see.
//
// HALO3_BOT_ORDERS=<seconds>:<words>;... gives the local player's commands at those times after a round starts, as if
// said ("20:everyone follow me;45:get on the gun"): for bot simulation runs (port/tools/botsim) and tests.

enum e_bot_order {
    _bot_order_none = 0,
    _bot_order_follow,
    _bot_order_cover,
    _bot_order_hold,
    _bot_order_board,
    _bot_order_exit,
};

struct s_bot_order {
    int kind;
    int issuer;          // who gave it (absolute player index)
    real_point3d pos;    // hold: where
    float radius;        // hold: how far from there to range
    long vehicle;        // board: the vehicle. exit: the one to leave (NONE: whatever it is in)
    long seat_unit;      // board: the seat picked for it (another like it when that one is taken)
    short seat_index;
    int seat_kind;       // board: port_bot_command_seat
    long bot_unit;       // board, exit: the body it was given to (they end with that life)
    long issued_tick, until_tick;
    long seated_tick;    // board: when it sat down in a seat that fits (0: not yet)
    bool want_set;       // board: its walk to the seat has started
};

static s_bot_order g_bot_orders[16];
static long g_bot_orders_tick = -1;
static long g_bot_orders_round = -1;
static const long k_order_follow_ticks = 30 * 180;
static const long k_order_hold_ticks = 30 * 120;
static const long k_order_board_ticks = 30 * 30;
static const long k_order_seated_ticks = 30 * 20; // sitting at a gun or the wheel, waiting for the speaker to get in
static const long k_order_exit_ticks = 30 * 8;
static const int k_order_task_key = 200; // the task an order sets (keys below are the game type's own)

// ---- small things ----

static real_point3d order_point(float x, float y, float z)
{
    real_point3d p;
    p.x = x;
    p.y = y;
    p.z = z;
    return p;
}

static real_vector3d order_vector(float i, float j, float k)
{
    real_vector3d v;
    v.i = i;
    v.j = j;
    v.k = k;
    return v;
}

static bool order_player_live(int abs)
{
    return abs >= 0 && abs < 16 && g_obj_players[abs].present && g_obj_players[abs].alive;
}

// The vehicle `unit` is riding in (its ultimate parent), or NONE.
static long order_vehicle_of(long unit)
{
    const unit_datum *u = (unit != NONE)
        ? (const unit_datum *)object_try_and_get_unsafe_and_verify_type(unit, _object_mask_unit) : 0;
    if (!u || u->object.parent_object_index == NONE)
        return NONE;
    long root = object_get_ultimate_parent(unit);
    return (root != NONE && root != unit) ? root : NONE;
}

static bool order_teammate_bot(int b, int issuer)
{
    return b != issuer && b >= 0 && b < 16 && g_obj_players[b].present && g_obj_players[b].bot &&
        g_obj_players[b].side == g_obj_players[issuer].side;
}

// The local user (0..3) whose player `abs` is, or -1.
static int order_local_user(int abs)
{
    s_user_globals *users = player_mapping_globals;
    if (!users || abs < 0)
        return -1;
    for (int u = 0; u < 4; u++) {
        long handle = users->player_indices[u];
        if (handle != NONE && (int)(handle & 0xFFFF) == abs)
            return u;
    }
    return -1;
}

// The first of this machine's players in the game: who the microphone and the test script speak for.
static int order_local_speaker(void)
{
    s_user_globals *users = player_mapping_globals;
    if (!users)
        return -1;
    for (int u = 0; u < 4; u++) {
        long handle = users->player_indices[u];
        int abs = (handle != NONE) ? (int)(handle & 0xFFFF) : -1;
        if (abs >= 0 && abs < 16 && g_obj_players[abs].present)
            return abs;
    }
    return -1;
}

static void order_wide_append(wchar_t *out, int capacity, int *n, const char *text)
{
    for (; text && *text && *n + 1 < capacity; text++)
        out[(*n)++] = (wchar_t)(unsigned char)*text;
    out[*n] = 0;
}

// An answer on the speaker's HUD, as the bot (or the squad, for more than one) would give it.
static void order_say(int issuer, int bot, int count, const char *line)
{
    int user = order_local_user(issuer);
    if (user < 0 || !chud_persistent_user_data())
        return;
    wchar_t text[96];
    int n = 0;
    text[0] = 0;
    const player_datum *pl = (bot >= 0 && count == 1)
        ? (const player_datum *)datum_try_and_get_absolute(tls_player_data(), bot) : 0;
    if (pl) {
        for (int i = 0; i < 16 && pl->configuration.host.name[i] && n + 1 < 96; i++)
            text[n++] = pl->configuration.host.name[i];
        text[n] = 0;
    } else {
        order_wide_append(text, 96, &n, count > 1 ? "Squad" : "Bots");
    }
    order_wide_append(text, 96, &n, ": ");
    order_wide_append(text, 96, &n, line);
    chud_persistent_user_data()[user].m_messaging_manager.post(text, _chud_message_context_self);
}

static void order_clear(int p)
{
    s_bot_order &o = g_bot_orders[p];
    if (o.kind == _bot_order_none)
        return;
    s_bot_brain &brain = g_brains[p];
    if (brain.task.key == k_order_task_key) {
        // back to its own play at once, from its next tick
        brain.task.kind = _bot_task_none;
        brain.task.directed = false;
        brain.task.key = -1;
        brain.hold_until_tick = 0;
    }
    brain.task_tick = 0;
    if (o.kind == _bot_order_board && brain.veh_want == o.vehicle && brain.veh_in == NONE)
        brain.veh_want = NONE;
    tele_event(g_bot_orders_tick, p, "orderend", o.kind, 0);
    memset(&o, 0, sizeof(o));
}

// ---- vehicles ----

static bool order_vehicle_usable(const s_bot_vehicle &v, int side)
{
    return !v.flipped && !v.doomed && !v.has_stuck_grenade && v.radius <= 4.5f && (v.side == -1 || v.side == side);
}

// A best guess at the vehicle a name means, from what the bots know of each (vehicles.inl's s_bot_vehicle).
static bool order_vehicle_is(const s_bot_vehicle &v, int named)
{
    switch (named) {
    case PORT_BOT_VEHICLE_WARTHOG: return v.type == _vehicle_type_human_jeep && v.cls >= 2;
    case PORT_BOT_VEHICLE_MONGOOSE: return v.type == _vehicle_type_human_jeep && v.cls < 2;
    case PORT_BOT_VEHICLE_GHOST: return v.type == _vehicle_type_alien_scout && v.driver_armed && v.cls < 2;
    case PORT_BOT_VEHICLE_WRAITH: return v.type == _vehicle_type_alien_scout && v.driver_armed && v.cls >= 2;
    case PORT_BOT_VEHICLE_PROWLER: return v.type == _vehicle_type_alien_scout && !v.driver_armed;
    case PORT_BOT_VEHICLE_BANSHEE: return v.type == _vehicle_type_alien_fighter;
    case PORT_BOT_VEHICLE_HORNET: return v.type == _vehicle_type_vtol;
    case PORT_BOT_VEHICLE_SCORPION: return v.type == _vehicle_type_human_tank;
    case PORT_BOT_VEHICLE_CHOPPER: return v.type == _vehicle_type_chopper;
    default: return true;
    }
}

static bool order_seat_fits(int seat_kind, int role)
{
    switch (seat_kind) {
    case PORT_BOT_SEAT_DRIVER: return role == _veh_seat_driver;
    case PORT_BOT_SEAT_GUNNER: return role == _veh_seat_gunner;
    case PORT_BOT_SEAT_PASSENGER: return role == _veh_seat_passenger;
    case PORT_BOT_SEAT_CREW: return role == _veh_seat_gunner || role == _veh_seat_passenger;
    default: return role != _veh_seat_boarding;
    }
}

// The open seats of `v` a BOARD command's `seat_kind` can mean, the best first. With "get in" and the speaker on
// foot, the wheel comes last (it is theirs to take); with the speaker at the wheel, it is not offered at all.
static int order_seats(const s_bot_vehicle &v, int seat_kind, int speaker_role, int bot, const s_bot_seat **out)
{
    int roles[3] = { 0, 0, 0 };
    switch (seat_kind) {
    case PORT_BOT_SEAT_DRIVER: roles[0] = _veh_seat_driver; break;
    case PORT_BOT_SEAT_GUNNER: roles[0] = _veh_seat_gunner; break;
    case PORT_BOT_SEAT_PASSENGER: roles[0] = _veh_seat_passenger; break;
    case PORT_BOT_SEAT_CREW: roles[0] = _veh_seat_gunner; roles[1] = _veh_seat_passenger; break;
    default:
        if (speaker_role == _veh_seat_driver) {
            roles[0] = _veh_seat_gunner; roles[1] = _veh_seat_passenger;
        } else if (speaker_role != 0) {
            roles[0] = _veh_seat_driver; roles[1] = _veh_seat_gunner; roles[2] = _veh_seat_passenger;
        } else {
            roles[0] = _veh_seat_gunner; roles[1] = _veh_seat_passenger; roles[2] = _veh_seat_driver;
        }
        break;
    }
    int count = 0;
    for (int r = 0; r < 3 && roles[r]; r++) {
        for (int k = 0; k < v.seat_count && count < BOT_MAX_SEATS; k++) {
            const s_bot_seat &s = v.seats[k];
            if (s.role == roles[r] && s.occupant == NONE && !veh_seat_spoken_for(bot, s.unit_index, s.seat_index))
                out[count++] = &s;
        }
    }
    return count;
}

// The role of the seat `unit` sits in on `v`, or 0 (not aboard).
static int order_role_on(const s_bot_vehicle &v, long unit)
{
    for (int k = 0; k < v.seat_count; k++) {
        if (v.seats[k].occupant == unit && unit != NONE)
            return v.seats[k].role;
    }
    return 0;
}

// ---- what the speaker is looking at ----

struct s_order_view {
    int issuer, side;
    long unit, vehicle;     // the speaker's body, and what they ride in (NONE: on foot)
    real_point3d pos, eye;
    real_vector3d look;     // unit length
};

static bool order_view_of(int issuer, s_order_view *view)
{
    if (!order_player_live(issuer))
        return false;
    view->issuer = issuer;
    view->side = g_obj_players[issuer].side;
    view->unit = g_obj_players[issuer].unit;
    view->vehicle = order_vehicle_of(view->unit);
    view->pos = g_obj_players[issuer].pos;
    first_person_camera_deterministic(view->unit, &view->eye, &view->look);
    float len = sqrtf(view->look.i * view->look.i + view->look.j * view->look.j + view->look.k * view->look.k);
    if (len < 0.01f)
        return false;
    view->look.i /= len;
    view->look.j /= len;
    view->look.k /= len;
    return true;
}

// How far off the speaker's crosshair `at` is (radians), and how far away.
static float order_off_aim(const s_order_view &view, const real_point3d &at, float *distance)
{
    float dx = at.x - view.eye.x, dy = at.y - view.eye.y, dz = at.z - view.eye.z;
    float d = sqrtf(dx * dx + dy * dy + dz * dz);
    *distance = d;
    if (d < 0.01f)
        return 0.0f;
    float c = clampf((dx * view.look.i + dy * view.look.j + dz * view.look.k) / d, -1.0f, 1.0f);
    return acosf(c);
}

// The teammate bot nearest the crosshair, when one is near enough to it to be the one meant, or -1.
static int order_looked_at_bot(const s_order_view &view)
{
    int best = -1;
    float best_off = 1e9f;
    for (int b = 0; b < 16; b++) {
        if (!order_teammate_bot(b, view.issuer) || !g_obj_players[b].alive)
            continue;
        real_point3d chest = g_obj_players[b].pos;
        chest.z += 0.35f;
        float d = 0.0f;
        float off = order_off_aim(view, chest, &d);
        if (d < 0.5f || d > 60.0f || off > clampf(atan2f(0.7f, d), 0.10f, 3.2f) || off >= best_off)
            continue;
        if (!bot_has_los(view.eye, chest, view.unit, g_obj_players[b].unit))
            continue;
        best = b;
        best_off = off;
    }
    return best;
}

// The vehicle meant: the one in the crosshair, else the one the speaker is in, else the nearest to them. A vehicle
// named ("the warthog") is looked for that way first, then any.
static const s_bot_vehicle *order_pick_vehicle(const s_order_view &view, int named)
{
    for (int pass = (named != PORT_BOT_VEHICLE_ANY) ? 0 : 1; pass < 2; pass++) {
        const int want = pass == 0 ? named : PORT_BOT_VEHICLE_ANY;
        const s_bot_vehicle *best = 0;
        float best_off = 1e9f;
        for (int i = 0; i < g_vehicle_count; i++) {
            const s_bot_vehicle &v = g_vehicles[i];
            if (!order_vehicle_usable(v, view.side) || !order_vehicle_is(v, want))
                continue;
            real_point3d middle = v.pos;
            middle.z += 0.5f;
            float d = 0.0f;
            float off = order_off_aim(view, middle, &d);
            if (d > 60.0f || off > clampf(atan2f(v.radius * 1.2f, d > 0.1f ? d : 0.1f), 0.12f, 3.2f) || off >= best_off)
                continue;
            if (!bot_has_los(view.eye, middle, view.unit, v.index))
                continue;
            best = &v;
            best_off = off;
        }
        if (best)
            return best;
        if (view.vehicle != NONE) {
            const s_bot_vehicle *mine = veh_find(view.vehicle);
            if (mine && order_vehicle_is(*mine, want))
                return mine;
        }
        float best_d = 25.0f;
        for (int i = 0; i < g_vehicle_count; i++) {
            const s_bot_vehicle &v = g_vehicles[i];
            float d = vec_dist(view.pos, v.pos);
            if (d < best_d && order_vehicle_usable(v, view.side) && order_vehicle_is(v, want)) {
                best = &v;
                best_d = d;
            }
        }
        if (best)
            return best;
    }
    return 0;
}

// Where the crosshair meets the world, as a waypoint near it the bots can get to.
static bool order_aim_point(const s_order_view &view, real_point3d *out)
{
    real_vector3d ray = order_vector(view.look.i * 80.0f, view.look.j * 80.0f, view.look.k * 80.0f);
    collision_result hit;
    memset(&hit, 0, sizeof(hit));
    if (!collision_test_vector(k_bot_world_solid_flags, false, &view.eye, &ray, view.unit, view.vehicle, NONE, &hit))
        return false;
    float t = hit.t - 0.6f / 80.0f; // a step back toward the speaker: in front of a wall, not in it
    if (t < 0.0f)
        t = 0.0f;
    real_point3d at = order_point(view.eye.x + ray.i * t, view.eye.y + ray.j * t, view.eye.z + ray.k * t);
    int node = nav_find_nearest(at, true);
    if (node < 0 || vec_dist(g_nav.nodes[node].pos, at) > 8.0f)
        return false;
    *out = g_nav.nodes[node].pos;
    return true;
}

// The nearest live teammate bot to `at` that `allow` lets through, or -1.
template <typename F>
static int order_nearest_bot(int issuer, const real_point3d &at, F allow)
{
    int best = -1;
    float best_d = 1e30f;
    for (int b = 0; b < 16; b++) {
        if (!order_teammate_bot(b, issuer) || !g_obj_players[b].alive || !allow(b))
            continue;
        float d = vec_dist(g_obj_players[b].pos, at);
        if (d < best_d) {
            best_d = d;
            best = b;
        }
    }
    return best;
}

static void order_start(int b, int kind, int issuer, long now_tick, long ticks)
{
    order_clear(b);
    s_bot_order &o = g_bot_orders[b];
    o.kind = kind;
    o.issuer = issuer;
    o.vehicle = NONE;
    o.seat_unit = NONE;
    o.seat_index = -1;
    o.bot_unit = g_obj_players[b].unit;
    o.issued_tick = now_tick;
    o.until_tick = now_tick + ticks;
    g_brains[b].task_tick = 0;
    g_brains[b].hold_until_tick = 0;
    g_brains[b].goal_node = -1;
    g_brains[b].route_tick = 0;
    tele_event(now_tick, b, "order", kind, issuer);
}

static const char *order_seat_line(int role)
{
    return role == _veh_seat_driver ? "I'll drive." : role == _veh_seat_gunner ? "On the gun." : "Getting in.";
}

// ---- a command, to orders ----

static void bot_orders_command(long now_tick, int issuer, const port_bot_command &c)
{
    s_order_view view;
    if (!order_view_of(issuer, &view))
        return; // (dead: nobody to follow, nowhere to look)
    if (!game_engine_has_teams()) {
        order_say(issuer, -1, 0, "Bots take orders in team games.");
        return;
    }
    const int looked = order_looked_at_bot(view);
    int given = 0, last = -1;

    switch (c.kind) {
    case PORT_BOT_COMMAND_CANCEL: {
        for (int b = 0; b < 16; b++) {
            if (g_bot_orders[b].kind == _bot_order_none || g_bot_orders[b].issuer != issuer)
                continue;
            if (!c.everyone && looked >= 0 && b != looked)
                continue;
            order_clear(b);
            given++;
            last = b;
        }
        order_say(issuer, last, given, given ? "As you were." : "Nobody had orders.");
        return;
    }

    case PORT_BOT_COMMAND_FOLLOW:
    case PORT_BOT_COMMAND_COVER:
    case PORT_BOT_COMMAND_HOLD: {
        real_point3d at = view.pos;
        if (c.kind == PORT_BOT_COMMAND_HOLD && c.place == PORT_BOT_PLACE_AIM && !order_aim_point(view, &at)) {
            order_say(issuer, -1, 0, "Where? Look at the spot.");
            return;
        }
        int to[16];
        int count = 0;
        if (c.everyone) {
            for (int b = 0; b < 16; b++) {
                if (order_teammate_bot(b, issuer) && (g_obj_players[b].alive || c.kind != PORT_BOT_COMMAND_HOLD ||
                        c.place != PORT_BOT_PLACE_SELF))
                    to[count++] = b;
            }
        } else {
            int b = looked >= 0 ? looked : order_nearest_bot(issuer, view.pos, [](int) { return true; });
            if (b >= 0)
                to[count++] = b;
        }
        if (count == 0) {
            order_say(issuer, -1, 0, "No bots on your team to hear that.");
            return;
        }
        for (int i = 0; i < count; i++) {
            int b = to[i];
            if (c.kind == PORT_BOT_COMMAND_HOLD) {
                order_start(b, _bot_order_hold, issuer, now_tick, k_order_hold_ticks);
                g_bot_orders[b].pos = (c.place == PORT_BOT_PLACE_SELF) ? g_obj_players[b].pos : at;
                g_bot_orders[b].radius = (count > 1 && c.place != PORT_BOT_PLACE_SELF) ? 5.5f : 3.0f;
            } else {
                order_start(b, c.kind == PORT_BOT_COMMAND_COVER ? _bot_order_cover : _bot_order_follow, issuer,
                    now_tick, k_order_follow_ticks);
            }
            given++;
            last = b;
        }
        const char *line = c.kind == PORT_BOT_COMMAND_FOLLOW ? "On you."
            : c.kind == PORT_BOT_COMMAND_COVER ? "Got your back."
            : c.place == PORT_BOT_PLACE_AIM ? "Moving." : "Holding here.";
        order_say(issuer, last, given, line);
        return;
    }

    case PORT_BOT_COMMAND_BOARD: {
        const s_bot_vehicle *v = order_pick_vehicle(view, c.vehicle);
        if (!v) {
            order_say(issuer, -1, 0, "What vehicle? Look at it.");
            return;
        }
        const int speaker_role = order_role_on(*v, view.unit);
        // (Already sitting where asked: nothing to do. Asked for a seat it is not in: it gets out and round.)
        auto placed = [&](int b) {
            int role = order_role_on(*v, g_obj_players[b].unit);
            return role != 0 && order_seat_fits(c.seat, role);
        };
        auto free_to_go = [&](int b) { return !g_brains[b].task_carrying && !placed(b); };
        const int seat_kind = c.seat;
        int wanted = c.everyone ? 16 : 1;
        int first_role = 0;
        bool chosen[16] = {};
        for (int n = 0; n < wanted; n++) {
            int b = -1;
            if (!c.everyone && n == 0 && looked >= 0 && free_to_go(looked))
                b = looked;
            if (b < 0) {
                b = order_nearest_bot(issuer, v->pos, [&](int x) {
                    return !chosen[x] && free_to_go(x) && vec_dist(g_obj_players[x].pos, v->pos) < 70.0f;
                });
            }
            if (b < 0)
                break;
            const s_bot_seat *seats[BOT_MAX_SEATS];
            int open = order_seats(*v, seat_kind, speaker_role, b, seats);
            // (Everyone getting in round a speaker on foot: the wheel is left to the speaker.)
            const s_bot_seat *seat = 0;
            for (int k = 0; k < open && !seat; k++) {
                bool taken = false;
                for (int q = 0; q < 16; q++) {
                    if (chosen[q] && g_bot_orders[q].seat_unit == seats[k]->unit_index &&
                        g_bot_orders[q].seat_index == seats[k]->seat_index)
                        taken = true;
                }
                if (taken || (c.everyone && seat_kind == PORT_BOT_SEAT_ANY && speaker_role == 0 &&
                        seats[k]->role == _veh_seat_driver && open > 1))
                    continue;
                seat = seats[k];
            }
            if (!seat)
                break;
            chosen[b] = true;
            order_start(b, _bot_order_board, issuer, now_tick, k_order_board_ticks);
            s_bot_order &o = g_bot_orders[b];
            o.vehicle = v->index;
            o.seat_unit = seat->unit_index;
            o.seat_index = seat->seat_index;
            o.seat_kind = seat_kind == PORT_BOT_SEAT_ANY ? (seat->role == _veh_seat_driver ? PORT_BOT_SEAT_DRIVER
                : seat->role == _veh_seat_gunner ? PORT_BOT_SEAT_GUNNER : PORT_BOT_SEAT_PASSENGER) : seat_kind;
            if (g_brains[b].veh_shun == v->index)
                g_brains[b].veh_shun = NONE; // told to: it gives that one another go
            if (!first_role)
                first_role = seat->role;
            given++;
            last = b;
        }
        if (given == 0) {
            bool already = false;
            for (int b = 0; b < 16; b++)
                already = already || (order_teammate_bot(b, issuer) && placed(b));
            order_say(issuer, -1, 0, already ? "Already in." : "No room in that, or nobody near it.");
            return;
        }
        order_say(issuer, last, given, given > 1 ? "Mounting up." : order_seat_line(first_role));
        return;
    }

    case PORT_BOT_COMMAND_EXIT: {
        // Who is meant: the bot looked at, if it is riding; everyone riding; or the crew of the vehicle the speaker
        // is in, else of the one they look at; else the nearest bot riding anything.
        auto riding_in = [&](int b, long vehicle) {
            if (!order_teammate_bot(b, issuer) || !g_obj_players[b].alive)
                return false;
            long in = order_vehicle_of(g_obj_players[b].unit);
            const s_bot_vehicle *iv = in != NONE ? veh_find(in) : 0;
            return in != NONE && (vehicle == NONE || in == vehicle) &&
                (c.vehicle == PORT_BOT_VEHICLE_ANY || !iv || order_vehicle_is(*iv, c.vehicle));
        };
        auto order_out = [&](int b) {
            order_start(b, _bot_order_exit, issuer, now_tick, k_order_exit_ticks);
            g_bot_orders[b].vehicle = order_vehicle_of(g_obj_players[b].unit);
            given++;
            last = b;
        };
        if (!c.everyone && looked >= 0 && riding_in(looked, NONE)) {
            order_out(looked);
        } else if (c.everyone) {
            for (int b = 0; b < 16; b++) {
                if (riding_in(b, NONE))
                    order_out(b);
            }
        } else {
            const s_bot_vehicle *crewed = view.vehicle != NONE ? veh_find(view.vehicle) : order_pick_vehicle(view, c.vehicle);
            for (int b = 0; crewed && b < 16; b++) {
                if (riding_in(b, crewed->index))
                    order_out(b);
            }
            if (given == 0) {
                int b = order_nearest_bot(issuer, view.pos, [&](int x) {
                    return riding_in(x, NONE) && vec_dist(g_obj_players[x].pos, view.pos) < 40.0f;
                });
                if (b >= 0)
                    order_out(b);
            }
        }
        order_say(issuer, last, given, given ? "Getting out." : "Nobody's in a vehicle.");
        return;
    }

    default:
        return;
    }
}

static void bot_orders_hear(long now_tick, int issuer, const char *text, const char *source, bool spoken = false)
{
    port_bot_command c;
    if (!port_bot_command_parse(text, &c))
        return;
    if (spoken && port_config_bot_voice_feedback()) {
        const int user = order_local_user(issuer);
        if (user >= 0 && chud_persistent_user_data()) {
            wchar_t heard[96] = {};
            int length = 0;
            order_wide_append(heard, 96, &length, "Heard: ");
            order_wide_append(heard, 96, &length, text);
            chud_persistent_user_data()[user].m_messaging_manager.post(heard, _chud_message_context_self);
        }
    }
    if (bot_log_enabled()) {
        char line[256];
        csnzprintf(line, sizeof(line), "mp-bots: order \"%s\" (%s%s) from player %d, by %s\n", text,
            port_bot_command_name(&c), c.everyone ? ", everyone" : "", issuer, source);
        bot_log(line);
    }
    bot_orders_command(now_tick, issuer, c);
}

// ---- once a tick (bots_shared_tick) ----

static void bot_orders_script(long now_tick, int issuer)
{
    static const char *script = 0;
    static bool read = false;
    static long round = -1;
    static int done = 0; // entries given this round
    if (!read) {
        read = true;
        script = getenv("HALO3_BOT_ORDERS");
    }
    if (!script || !script[0] || issuer < 0 || !g_world.in_round)
        return;
    if (round != g_world.round_start_tick) {
        round = g_world.round_start_tick;
        done = 0;
    }
    long since = now_tick - g_world.round_start_tick;
    int index = 0;
    for (const char *p = script; *p; index++) {
        const char *end = p;
        while (*end && *end != ';')
            end++;
        if (index == done) {
            long seconds = 0;
            const char *q = p;
            while (q < end && *q >= '0' && *q <= '9')
                seconds = seconds * 10 + (*q++ - '0');
            if (q >= end || *q != ':') {
                done++; // (not "<seconds>:<words>": passed over)
                return;
            }
            if (since >= seconds * 30) {
                char text[160];
                int n = 0;
                for (q++; q < end && n + 1 < (int)sizeof(text); q++)
                    text[n++] = *q;
                text[n] = 0;
                done++;
                bot_orders_hear(now_tick, issuer, text, "HALO3_BOT_ORDERS");
            }
            return; // one a tick, in order
        }
        p = *end ? end + 1 : end;
    }
}

static void bot_orders_tick(long now_tick)
{
    if (now_tick < g_bot_orders_tick || g_world.round_start_tick != g_bot_orders_round) {
        for (int p = 0; p < 16; p++)
            order_clear(p);
        g_bot_orders_round = g_world.round_start_tick;
    }
    g_bot_orders_tick = now_tick;

    for (int p = 0; p < 16; p++) {
        s_bot_order &o = g_bot_orders[p];
        if (o.kind == _bot_order_none)
            continue;
        if (now_tick >= o.until_tick || !g_obj_players[p].present || !g_obj_players[p].bot ||
            o.issuer < 0 || o.issuer >= 16 || !g_obj_players[o.issuer].present ||
            ((o.kind == _bot_order_board || o.kind == _bot_order_exit) && g_obj_players[p].unit != o.bot_unit))
        {
            order_clear(p); // done with, out of time, or the bot or its speaker is gone (or it died)
        }
    }

    const int speaker = order_local_speaker();
    bot_orders_script(now_tick, speaker);

    // The microphone (bot_voice.c): listening only while a team game's round is on, so nothing is heard otherwise.
    static long setting_tick = -1000;
    static int voice_on = 0;
    if (now_tick - setting_tick >= 30 || now_tick < setting_tick) {
        setting_tick = now_tick;
        voice_on = port_config_bot_voice();
    }
    if (voice_on && speaker >= 0 && g_world.in_round && game_engine_has_teams()) {
        bot_voice_listen();
        char text[160];
        while (bot_voice_take(text, sizeof(text)))
            bot_orders_hear(now_tick, speaker, text, "voice", true);
    }
}

// ---- in each bot's tick: what its order asks of it ----

// Walk to the order's seat (another like it when that one has gone). False when there is none to be had.
static bool order_want_seat(int abs, long now_tick, const real_point3d &my_pos, s_bot_brain &brain, s_bot_order &o)
{
    const s_bot_vehicle *v = veh_find(o.vehicle);
    if (!v || !order_vehicle_usable(*v, g_obj_players[abs].side))
        return false;
    const s_bot_seat *s = veh_seat_of(*v, o.seat_unit, o.seat_index);
    if (!s || s->occupant != NONE || veh_seat_spoken_for(abs, s->unit_index, s->seat_index)) {
        const s_bot_seat *seats[BOT_MAX_SEATS];
        int speaker_role = order_player_live(o.issuer) ? order_role_on(*v, g_obj_players[o.issuer].unit) : 0;
        s = order_seats(*v, o.seat_kind, speaker_role, abs, seats) > 0 ? seats[0] : 0;
        if (!s)
            return false;
        o.seat_unit = s->unit_index;
        o.seat_index = s->seat_index;
    }
    bool changed = brain.veh_want != v->index || brain.veh_seat_unit != s->unit_index || brain.veh_seat != s->seat_index;
    brain.veh_want = v->index;
    brain.veh_seat_unit = s->unit_index;
    brain.veh_seat = s->seat_index;
    brain.veh_role = s->role;
    if (changed) {
        brain.veh_want_tick = now_tick;
        brain.veh_door_tick = 0;
        brain.veh_near = vec_dist(my_pos, v->pos);
        brain.veh_near_tick = now_tick;
    }
    if (!o.want_set && brain.veh_shun == v->index)
        brain.veh_shun = NONE;
    o.want_set = true;
    // (Its own job must not keep it from walking there: vehicles.inl's walk to a seat is skipped for a directed task.)
    if (brain.task.directed) {
        brain.task.directed = false;
        brain.task.kind = _bot_task_none;
    }
    return true;
}

// After the bot chose its own task for this tick, and before it acts on it.
static void bot_order_apply(int abs, long now_tick, long my_unit, const real_point3d &my_pos, bool in_vehicle,
    bool carrying, s_bot_brain &brain)
{
    s_bot_order &o = g_bot_orders[abs & 15];
    if (o.kind == _bot_order_none)
        return;
    switch (o.kind) {
    case _bot_order_follow:
    case _bot_order_cover: {
        if (carrying || !order_player_live(o.issuer))
            return; // (the flag first; a speaker waiting to respawn is followed again when they are back)
        const s_obj_player &lead = g_obj_players[o.issuer];
        const long lead_vehicle = order_vehicle_of(lead.unit);
        if (in_vehicle && order_vehicle_of(my_unit) == lead_vehicle && lead_vehicle != NONE)
            return; // riding with them is following them
        if (!in_vehicle && lead_vehicle != NONE) {
            // They got in something with room and it has not gone yet: get in with them (the wheel first when nobody has it).
            const s_bot_vehicle *v = veh_find(lead_vehicle);
            if (v && v->speed < 3.0f && vec_dist(my_pos, v->pos) < 30.0f &&
                order_vehicle_usable(*v, g_obj_players[abs & 15].side)) {
                s_bot_order ride = o;
                ride.vehicle = lead_vehicle;
                ride.seat_unit = NONE;
                ride.seat_index = -1;
                ride.seat_kind = order_role_on(*v, lead.unit) == _veh_seat_driver ? PORT_BOT_SEAT_CREW : PORT_BOT_SEAT_ANY;
                ride.want_set = true;
                if (order_want_seat(abs, now_tick, my_pos, brain, ride))
                    return;
            }
        }
        // Behind the speaker and off to one side (bots on alternate sides), on their side of any wall.
        const unit_datum *lu = (const unit_datum *)object_try_and_get_unsafe_and_verify_type(lead.unit, _object_mask_unit);
        float fx = lu ? lu->unit.facing_vector.i : 1.0f, fy = lu ? lu->unit.facing_vector.j : 0.0f;
        float fl = sqrtf(fx * fx + fy * fy);
        if (fl < 0.1f) {
            fx = 1.0f;
            fy = 0.0f;
        } else {
            fx /= fl;
            fy /= fl;
        }
        const bool cover = (o.kind == _bot_order_cover);
        const float back = cover ? 1.5f : 2.5f, out = (cover ? 1.2f : 2.0f) * ((abs & 1) ? 1.0f : -1.0f);
        real_point3d spot = order_point(lead.pos.x - fx * back - fy * out, lead.pos.y - fy * back + fx * out, lead.pos.z);
        real_point3d chest = order_point(lead.pos.x, lead.pos.y, lead.pos.z + 0.5f);
        real_vector3d to_spot = order_vector(spot.x - chest.x, spot.y - chest.y, 0.0f);
        if (bot_ray_static(chest, to_spot, 0))
            spot = lead.pos;
        obj_task(&brain.task, _bot_task_escort, 2, spot);
        brain.task.directed = true;
        brain.task.has_dest = true;
        brain.task.dest = spot;
        brain.task.object_index = lead.unit;
        brain.task.radius = cover ? 2.5f : 4.5f;
        brain.task.key = k_order_task_key;
        brain.task_tick = now_tick + 30;
        if (!in_vehicle && brain.veh_want != NONE)
            brain.veh_want = NONE;
        return;
    }
    case _bot_order_hold:
        if (carrying)
            return;
        obj_task(&brain.task, _bot_task_guard, 2, o.pos);
        brain.task.directed = true;
        brain.task.radius = o.radius;
        brain.task.key = k_order_task_key;
        brain.task_tick = now_tick + 30;
        if (!in_vehicle && brain.veh_want != NONE)
            brain.veh_want = NONE;
        return;
    case _bot_order_board: {
        if (carrying) {
            order_clear(abs & 15); // (nobody drives or mans a gun with the flag in their hands)
            return;
        }
        const int issuer = o.issuer;
        if (in_vehicle) {
            const long mine = order_vehicle_of(my_unit);
            const s_bot_vehicle *v = (mine == o.vehicle) ? veh_find(mine) : 0;
            const int role = v ? order_role_on(*v, my_unit) : 0;
            if (!v || !order_seat_fits(o.seat_kind, role)) {
                // In the wrong vehicle or seat: getting out (bot_order_wants_out), then on to the right one. (Its
                // getting out has it shun this vehicle: order_want_seat lifts that for the one it was told to.)
                o.want_set = false;
                return;
            }
            if (o.seated_tick == 0)
                o.seated_tick = now_tick;
            // Done once the speaker is aboard too, or has not come.
            const bool speaker_in = order_player_live(issuer) && order_vehicle_of(g_obj_players[issuer].unit) == mine;
            if (speaker_in || !order_player_live(issuer) || now_tick - o.seated_tick > k_order_seated_ticks ||
                vec_dist(g_obj_players[issuer].pos, v->pos) > 35.0f)
                order_clear(abs & 15);
            return;
        }
        if (o.seated_tick != 0) {
            order_clear(abs & 15); // it was in, and it is out again (bailed out of a burning one, say)
            return;
        }
        // Walked there and gave up (vehicles.inl: no nearer for a while, or not let in at the door): it cannot.
        if (o.want_set && brain.veh_want == NONE && brain.veh_shun == o.vehicle && now_tick < brain.veh_shun_until_tick) {
            order_say(issuer, abs & 15, 1, "Can't get to it.");
            order_clear(abs & 15);
            return;
        }
        if (!order_want_seat(abs, now_tick, my_pos, brain, o)) {
            order_say(issuer, abs & 15, 1, "No room in that.");
            order_clear(abs & 15);
        }
        return;
    }
    case _bot_order_exit:
        if (!in_vehicle)
            order_clear(abs & 15); // out
        return;
    default:
        return;
    }
}

// ---- asked of an order by the rest of the bots (declared before mp_bots_vehicles.inl) ----

static bool bot_order_holds(int abs)
{
    return abs >= 0 && abs < 16 && g_bot_orders[abs].kind != _bot_order_none;
}

// Told to man a gun or ride in `vehicle` by a speaker who is in it or near it: they are the driver on the way, so the
// seat is worth taking and staying in (vehicles.inl's veh_driver_coming).
static bool bot_order_driver_expected(int abs, long vehicle)
{
    if (abs < 0 || abs >= 16)
        return false;
    const s_bot_order &o = g_bot_orders[abs];
    if (o.kind != _bot_order_board || o.vehicle != vehicle || o.seat_kind == PORT_BOT_SEAT_DRIVER ||
        !order_player_live(o.issuer))
        return false;
    if (order_vehicle_of(g_obj_players[o.issuer].unit) == vehicle)
        return true;
    const s_bot_vehicle *v = veh_find(vehicle);
    return v && vec_dist(g_obj_players[o.issuer].pos, v->pos) < 30.0f;
}

// Told to drive `vehicle` and sitting at its wheel: wait for the speaker to get on while they are near and on foot.
static bool bot_order_wait_for_issuer(int abs, long vehicle)
{
    if (abs < 0 || abs >= 16)
        return false;
    const s_bot_order &o = g_bot_orders[abs];
    if (o.kind != _bot_order_board || o.vehicle != vehicle || o.seat_kind != PORT_BOT_SEAT_DRIVER ||
        o.seated_tick == 0 || !order_player_live(o.issuer) || order_vehicle_of(g_obj_players[o.issuer].unit) != NONE)
        return false;
    const s_bot_vehicle *v = veh_find(vehicle);
    return v && vec_dist(g_obj_players[o.issuer].pos, v->pos) < 25.0f &&
        g_bot_orders_tick - o.seated_tick < k_order_seated_ticks;
}

// In `vehicle`, in a seat of `role`: does its order have it get out? (Told to; or told to sit somewhere else.)
static bool bot_order_wants_out(int abs, long vehicle, int role)
{
    if (abs < 0 || abs >= 16)
        return false;
    const s_bot_order &o = g_bot_orders[abs];
    if (o.kind == _bot_order_exit)
        return o.vehicle == NONE || o.vehicle == vehicle;
    if (o.kind == _bot_order_board)
        return o.vehicle != vehicle || !order_seat_fits(o.seat_kind, role);
    return false;
}
