// port/sdk/online/campaign_bots.cpp: bot squadmates for Campaign (see campaign_bots.h).
//
// Built like the game (MS ABI, the game's headers). Each bot is a host-local input user; once a game tick it reads
// the game and decides its buttons, the way a person at a controller would. Campaign levels are built for the
// Covenant AI, so the bots fight with what the AI fights with (campaign_bots_world.inl, campaign_bots_posts.inl):
//   - where to stand: a post among the level's AI firing positions, picked the AI's way (near its squad but not on
//     top of the leader or another squadmate, at its weapon's distance from the fight, by cover against the enemies
//     the squad knows of, tested with the AI's own line-of-sight test), kept a while and re-picked as the fight moves;
//   - how to get there: the level's AI pathfinding (the sectors the Covenant walk), taking the AI's jump links;
//   - what to get away from: the grenades and charging vehicles the AI flees, once it has noticed them;
//   - how it is doing: in a fight it fights from its post (ducking behind cover to reload or recharge, up to shoot,
//     strafing in the open); with its shield gone it falls back to a post the enemy cannot see and waits for it to
//     come back; between encounters it tops up ammo, picks up a better weapon, and grenades, and holds a
//     post near the squad facing where the enemy was; with nobody left to follow, it goes and finds them.
// What it notices and how it aims and shoots are Halo 3 Reloaded's bots' (mp_bots.cpp): a person's reaction time to
// anything new (mp_bots_reflex.inl), a hand that wanders as people's do (k_bot_hand), the weapon's reach read from its
// tag, the game's own aim assist, grenades on a real throw arc (mp_bots_combat.inl), and a turn toward whoever is
// shooting at it, as roughly as the damage indicator would say. Each bot is someone (campaign_bots_character): bolder
// or more patient, fond of closer or longer fights; the same name plays the same way every game.
// Who plays: port_campaign_bots_tick signs bots in as guests on free controllers to fill a Campaign lobby this machine
// leads (the Campaign Bots setting), and out again when a person joins or the party breaks up.
// It never writes game state and draws no game random numbers: the host's bots are the same on every machine because
// only their buttons travel, as any player's do.
//
// HALO3_CAMPAIGN_BOT_LOG=1 writes the bots' comings and goings and decisions ("campaign-bot:" lines) to the error log.
#include "campaign_bots.h"
#include "campaign_bot_count.h"
#include "campaign_bot_tactics.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "cseries/cseries.h"
#include "memory/data.h"
#include "memory/datum_index.h"
#include "memory/tls_globals.h"
#include "game/game_globals_storage.h"
#include "game/game_globals.h"
#include "game/game_globals_inline.h"
#include "game/game_time_access.h"
#include "game/game_time_types.h"
#include "game/game_types.h"
#include "game/game_allegiance.h"
#include "game/player_access.h"
#include "game/player_types.h"
#include "game/players.h"
#include "game/players_globals.h"
#include "game/player_in_game_iterator.h"
#include "game/aim_assist_control.h"
#include "simulation/player_action.h"
#include "objects/object_datum.h"
#include "objects/object_header_access.h"
#include "objects/object_iterator.h"
#include "objects/object_types.h"
#include "objects/cluster_reference.h"
#include "objects/damage_effect_definitions.h"
#include "units/unit_types.h"
#include "units/units.h"
#include "objects/object_placement.h"
#include "objects/object_definitions.h"
#include "objects/object_markers_inline.h"
#include "units/unit_definitions.h"
#include "units/unit_seat.h"
#include "units/unit_seat_source.h"
#include "units/vehicles.h"
#include "units/vehicle_definitions.h"
#include "interface/chud/chud_user_data_types.h"
#include "scenario/scenario_cutscene_flag.h"
#include "units/bipeds.h"
#include "items/weapon_definitions.h"
#include "items/weapons.h"
#include "physics/physics_constants_globals.h"
#include "items/projectile_definitions.h"
#include "items/projectile_material_response_definitions.h"
#include "items/projectiles.h"
#include "items/equipment_definitions.h"
#include "ai/weapon_datum_types.h"
#include "ai/ai.h"
#include "ai/ai_reference_frame.h"
#include "ai/actor_data.h"
#include "ai/actor_datum.h"
#include "ai/Zone.h"
#include "ai/firing_position_definition.h"
#include "ai/path.h"
#include "ai/path_types.h"
#include "ai/path_state_types.h"
#include "ai/path_result.h"
#include "ai/sector_geometry.h"
#include "ai/special_movement_types.h"
#include "physics/collision_test_flags.h"
#include "physics/collision_vector_query.h"
#include "physics/collision_types.h"
#include "scenario/scenario.h"
#include "scenario/scenario_tag.h"
#include "tag_files/tag_groups.h"

#include "interface/controller_types.h"
#include "interface/gui_game_mode_types.h"
#include "interface/user_interface_controller.h"
#include "networking/logic/network_life_cycle.h"
#include "networking/logic/network_session_interface.h"
#include "networking/logic/life_cycle/life_cycle_manager.h"
#include "networking/logic/life_cycle/life_cycle_globals_types.h"
#include "networking/session/network_session.h"

#include "../runtime/port_abi.h"
#include "../runtime/port_runtime.h"

// The setting (port_config.h) and the bots' controllers and sign-ins (xam_ui.h, host code).
extern "C" PORT_MS_ABI int port_config_campaign_bots(void);
extern "C" PORT_MS_ABI int port_config_coop_4p(void);
extern "C" PORT_MS_ABI int port_xam_controller_is_bot(unsigned int user);
extern "C" PORT_MS_ABI int port_xam_controller_free_for_bot(unsigned int user);
extern "C" PORT_MS_ABI unsigned int port_xam_bot_sign_in(unsigned int user, const char *name);
extern "C" PORT_MS_ABI void port_xam_bot_sign_out(unsigned int user);
extern "C" PORT_MS_ABI int port_profile_signed_in(unsigned int user_index);

// ---------------------------------------------------------------------------------------------------------------------
// Small helpers

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static const float k_bot_pi = 3.14159265f;
static float wrap_yaw(float a)
{
    while (a > k_bot_pi)
        a -= 2.0f * k_bot_pi;
    while (a < -k_bot_pi)
        a += 2.0f * k_bot_pi;
    return a;
}
static float angle_diff(float from, float to) { return wrap_yaw(to - from); }
static float dist3(const real_point3d &a, const real_point3d &b)
{
    float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return sqrtf(dx * dx + dy * dy + dz * dz);
}
static float dist2d(const real_point3d &a, const real_point3d &b)
{
    float dx = a.x - b.x, dy = a.y - b.y;
    return sqrtf(dx * dx + dy * dy);
}

static bool bot_log_enabled(void)
{
    static int enabled = -1;
    if (enabled < 0) {
        const char *v = getenv("HALO3_CAMPAIGN_BOT_LOG");
        enabled = (v && v[0] && v[0] != '0') ? 1 : 0;
    }
    return enabled != 0;
}
static void bot_log(const char *fmt, ...)
{
    if (!bot_log_enabled())
        return;
    char text[512];
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(text, sizeof(text) - 2, fmt, args);
    va_end(args);
    if (n < 0)
        return;
    if (n > (int)sizeof(text) - 2)
        n = (int)sizeof(text) - 2;
    text[n] = '\n';
    text[n + 1] = 0;
    port_write_error(text);
}

// The bots' own random numbers (never the game's: drawing those would change the game on the host alone).
static unsigned long g_rng = 0x9E3779B9u;
static unsigned long bot_rand(void)
{
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 17;
    g_rng ^= g_rng << 5;
    return g_rng;
}
static float bot_rand_float(void) { return (float)(bot_rand() & 0xFFFFFF) / 16777216.0f; }
static float bot_rand_signed(void) { return bot_rand_float() * 2.0f - 1.0f; }
// Roughly normal, -1..1 mostly (sum of three uniforms).
static float bot_bell(void) { return (bot_rand_signed() + bot_rand_signed() + bot_rand_signed()) / 3.0f * 1.7f; }

// ---------------------------------------------------------------------------------------------------------------------
// Which users are bots

extern "C" bool port_campaign_bot_user(long user_index)
{
    if (user_index < 0 || user_index >= 4)
        return false;
    // A user whose controller a bot holds (the Campaign Bots setting).
    for (unsigned int controller = 0; controller < 4; controller++)
        if (g_controller_globals.controllers[controller].get_user_index() == user_index)
            return port_xam_controller_is_bot(controller) != 0;
    return false;
}

// ---------------------------------------------------------------------------------------------------------------------
// The lobby: bots fill a Campaign party's empty places

// Their names: invented ones, in the styles real gamertags have (Halo 3 Reloaded's bot personas), none a known player's.
static const char *const k_bot_names[] = {
    "darkhorse82", "toastyboi", "kilo nine", "frostbyte", "wafflez", "pinecone", "jbone27", "skeeter",
    "rustbucket", "nachoman5", "Cobalt Fox", "Iron Badger", "Night Owl 23", "Big Country", "Silent Storm", "Rogue Pilot",
};
static unsigned int g_bot_name_next;

static unsigned int bots_signed_in(unsigned int *highest)
{
    unsigned int count = 0;
    *highest = 0;
    for (unsigned int controller = 1; controller < 4; controller++)
        if (port_xam_controller_is_bot(controller)) {
            count++;
            *highest = controller;
        }
    return count;
}

static void bots_sign_out_all(void)
{
    for (unsigned int controller = 1; controller < 4; controller++)
        if (port_xam_controller_is_bot(controller))
            port_xam_bot_sign_out(controller);
}

// Whether a person plays after a bot in the order of users: the screen is split between the first users, so the bots
// go (and come back after the people) to keep the people's views.
static bool bots_before_a_person(void)
{
    long first_bot = 4, last_person = -1;
    for (unsigned int controller = 0; controller < 4; controller++) {
        const long user = g_controller_globals.controllers[controller].get_user_index();
        if (user < 0 || user >= 4)
            continue;
        if (port_xam_controller_is_bot(controller)) {
            if (user < first_bot)
                first_bot = user;
        } else if (port_profile_signed_in(controller)) {
            if (user > last_person)
                last_person = user;
        }
    }
    return first_bot < last_person;
}

// A bot signs in as a guest: the party has it before its name is known (the name follows in the same controller
// update), and the profile load that would send a person's name and look again never comes for a guest. Send them
// once the party has the bot with another name.
static void bots_publish_names(void)
{
    for (unsigned int controller = 1; controller < 4; controller++) {
        if (!port_xam_controller_is_bot(controller))
            continue;
        c_controller_interface *record = &g_controller_globals.controllers[controller];
        const long user = record->get_user_index();
        if (user < 0 || user >= 4 || record->get_display_name()[0] == 0)
            continue;
        s_player_configuration configuration;
        if (!network_session_interface_get_local_user_properties(user, 0, &configuration, 0))
            continue;
        if (wcsncmp(configuration.client.name, record->get_display_name(), 16) != 0)
            user_interface_controller_update_network_properties((e_controller_index)controller);
    }
}

extern "C" void port_campaign_bots_tick(void)
{
    static unsigned long frame, last_change;
    frame++;
    if ((frame % 15) != 0)
        return;
    unsigned int highest = 0;
    const unsigned int bots = bots_signed_in(&highest);
    const long requested = port_config_campaign_bots();
    if (!bots && !requested)
        return;
    s_life_cycle_globals *life_cycle = network_life_cycle_globals_get();
    const long state = life_cycle->initialized ? (long)life_cycle->manager.m_current_state : (long)_life_cycle_state_none;
    if (state != _life_cycle_state_pre_game) {
        // Out of any party (the main menu): the bots go. A game starting, playing or over keeps the squad it has.
        if (state == _life_cycle_state_none && bots != 0)
            bots_sign_out_all();
        return;
    }
    c_network_session *squad = 0;
    if (!network_life_cycle_try_and_get_squad_session(&squad) || squad == 0 || !squad->established())
        return;
    const e_network_session_class session = squad->session_class();
    if (!requested || !squad->is_host() || network_life_cycle_squad_session_get_ui_game_mode() != _gui_game_mode_campaign ||
        !network_life_cycle_squad_local_peer_is_leader() ||
        (session != _network_session_class_offline && session != _network_session_class_system_link &&
            session != _network_session_class_xbox_live)) {
        if (bots) {
            bots_sign_out_all();
            last_change = frame;
        }
        return;
    }
    if (bots != 0)
        bots_publish_names();
    if (frame - last_change < 60)
        return; // allow time for each guest to join the party
    // The people: everyone in the party but our bots, at least those signed in here.
    long people = squad->get_session_membership()->get_player_count() - (long)bots;
    long local_people = 0;
    for (unsigned int controller = 0; controller < 4; controller++)
        if (port_profile_signed_in(controller) && !port_xam_controller_is_bot(controller))
            local_people++;
    const long target = campaign_bot_count(requested, people, local_people, port_config_coop_4p(),
        session != _network_session_class_offline);
    if (bots != 0 && bots_before_a_person()) {
        bot_log("campaign-bot: a person after the bots: they step out to come back after");
        bots_sign_out_all();
        last_change = frame;
    } else if ((long)bots > target) {
        bot_log("campaign-bot: bot on controller %u leaves (%ld wanted)", highest, target);
        port_xam_bot_sign_out(highest);
        last_change = frame;
    } else if ((long)bots < target) {
        for (unsigned int controller = 3; controller >= 1; controller--) {
            if (!port_xam_controller_free_for_bot(controller))
                continue;
            const char *name = k_bot_names[g_bot_name_next++ % (sizeof(k_bot_names) / sizeof(k_bot_names[0]))];
            const unsigned int result = port_xam_bot_sign_in(controller, name);
            bot_log("campaign-bot: %s joins on controller %u (%u)", name, controller, result);
            last_change = frame;
            break;
        }
    }
}

extern "C" long port_campaign_bot_view_count(long local_player_count)
{
    // The views go to users 0, 1, ... in turn, so the humans keep theirs when they come before the bots.
    long views = local_player_count;
    while (views > 1 && port_campaign_bot_user(views - 1))
        views--;
    return views;
}

// ---------------------------------------------------------------------------------------------------------------------
#include "campaign_bot_skill.h"

// ---------------------------------------------------------------------------------------------------------------------
// What a weapon is good for, read from its tag (a short form of Halo 3 Reloaded's bot_weapon_use)

struct s_bot_weapon {
    bool valid;
    bool automatic;     // trigger behavior 0: held to spray
    bool zoomed;        // it has a scope
    bool explosive;     // its shot goes off with a blast
    float full;         // within this it does all it can
    float reach;        // past this shots are wasted
    float ideal;        // where to stand to fight with it
    float rate;         // shots a second
    float blast;        // its blast's radius (explosive)
    long magazine_max;  // rounds a full magazine holds (0 unknown)
};

static void bot_weapon_read(long definition_index, s_bot_weapon *out)
{
    memset(out, 0, sizeof(*out));
    out->full = 6.0f;
    out->reach = 15.0f;
    out->ideal = 6.0f;
    out->rate = 4.0f;
    if (definition_index == NONE)
        return;
    const weapon_definition *wd = (const weapon_definition *)tag_get('weap', definition_index);
    if (!wd)
        return;
    out->valid = true;
    float falloff = clampf(wd->autoaim_falloff_range, 1.5f, 60.0f);
    float range = clampf(wd->autoaim_range, falloff, 80.0f);
    float zoom = (wd->zoom_level_count >= 1) ? clampf(wd->zoom_magnification_maximum, 1.0f, 10.0f) : 1.0f;
    out->zoomed = zoom > 1.5f;
    out->full = clampf(falloff * zoom, falloff, 45.0f);
    out->reach = clampf(range * zoom, range, 60.0f);
    out->ideal = zoom >= 4.0f ? 14.0f : (zoom > 1.0f ? 9.0f : clampf(falloff * 0.6f, 2.5f, 7.0f));
    short behavior = -1;
    if (wd->trigger_count > 0 && wd->triggers)
        behavior = wd->triggers[0].behavior;
    if (wd->barrel_count > 0 && wd->barrels) {
        const s_weapon_barrel_definition &b = wd->barrels[0];
        float rate = b.rounds_per_second_upper;
        if (rate < 0.5f)
            rate = (b.recovery_time > 0.15f && b.recovery_time < 4.0f) ? 1.0f / b.recovery_time : 2.5f;
        out->rate = rate;
        if (b.projectile_index != NONE) {
            // A slow shot (a needle, a fuel rod) only reaches as far as it gets before the target has moved.
            float t = projectile_estimate_time_to_target(b.projectile_index, out->reach);
            if (t > 0.9f && t < 60.0f)
                out->reach = clampf(out->reach * 0.9f / t, 6.0f, out->reach);
            if (out->full > out->reach)
                out->full = out->reach;
            // A shot that goes off with a blast: a weapon to keep away from walls and from its own feet.
            const projectile_definition *projectile = (const projectile_definition *)tag_get('proj', b.projectile_index);
            if (projectile && projectile->detonation_damage.index != NONE) {
                const s_damage_effect_definition *damage =
                    (const s_damage_effect_definition *)tag_get('jpt!', projectile->detonation_damage.index);
                if (damage && damage->radius.upper >= 1.5f && damage->radius.upper < 15.0f) {
                    out->explosive = true;
                    out->blast = damage->radius.upper;
                    if (out->ideal < out->blast + 3.0f)
                        out->ideal = out->blast + 3.0f;
                }
            }
        }
    }
    out->automatic = behavior >= 0 ? (behavior == 0) : (out->rate >= 5.0f);
    if (wd->magazines.count() > 0) {
        const s_weapon_magazine_definition *magazine = wd->magazines.begin();
        if (magazine)
            out->magazine_max = magazine->rounds_loaded_maximum;
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Looking at the world (read only)

static bool bot_clear_line(const real_point3d &from, const real_point3d &to, long ignore_a, long ignore_b)
{
    real_vector3d delta = { to.x - from.x, to.y - from.y, to.z - from.z };
    collision_result hit;
    memset(&hit, 0, sizeof(hit));
    return !collision_test_vector(k_ai_line_of_sight_default_flags, false, &from, &delta, ignore_a, ignore_b, NONE, &hit);
}

// An object a remembered handle still names (null once it is gone; object_get does not check).
static object_datum *bot_object(long object_index)
{
    return (object_datum *)object_try_and_get_and_verify_type_inline(object_index, 0xffffffffu);
}

static unit_datum *bot_unit(long unit_index)
{
    object_datum *object = bot_object(unit_index);
    if (!object)
        return 0;
    if (((1ul << object->object_type) & _object_mask_unit) == 0)
        return 0;
    return (unit_datum *)object;
}

static bool bot_unit_alive(const unit_datum *unit)
{
    return unit && !unit->object.m_damage_flags.test(_object_damage_body_depleted_bit);
}

// An enemy's team: a real team the game says is hostile. An empty vehicle has none (-1), and is no threat.
static bool bot_is_enemy_team(e_game_team mine, e_game_team theirs)
{
    return (long)theirs >= 0 && game_team_is_enemy(mine, theirs);
}

// Whether the AI behind a unit is after `my_unit` (its target), and whether it is firing.
static bool bot_unit_after(const unit_datum *unit, long my_unit, bool *firing)
{
    *firing = false;
    if (unit->unit.actor_index == NONE || !actor_data)
        return false;
    actor_datum *actor = (actor_datum *)datum_try_and_get(actor_data, unit->unit.actor_index);
    if (!actor || actor->target_object_index != my_unit)
        return false;
    *firing = actor->current_fire_target_type > 0;
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// The level's AI pathfinding, used for a bot's route (one shared search state: bots plan one at a time)

static path_state g_path_state;

#define BOT_ROUTE_MAX 40

static bool bot_ground_sector(const real_point3d &position, c_ai_point3d *point, c_sector_ref *sector)
{
    real_vector3d up = { 0.0f, 0.0f, 1.0f };
    collision_result collision;
    memset(&collision, 0, sizeof(collision));
    collision.global_material.m_index = -1;
    *sector = pathfinding_find_ground_sector(&position, &up, point, &collision, 0.5f);
    return sector->sector_index != 0xffff && sector->structure_bsp_index != -1;
}

// Plans from `from` to `to` and puts up to BOT_ROUTE_MAX points along the way into `route`, the last one the end (or
// the nearest reachable point to it, then the end in a straight line: *reached false). `jumps` marks the points where
// the AI's map has a jump link (take off there). Returns the number of points, 0 when there is no route.
static long bot_plan_route(long unit_index, const real_point3d &from, const real_point3d &to, real_point3d *route,
    unsigned char *jumps, bool *reached)
{
    *reached = false;
    c_ai_point3d start_point, goal_point;
    c_sector_ref start_sector, goal_sector;
    if (!bot_ground_sector(from, &start_point, &start_sector))
        return 0;
    if (!bot_ground_sector(to, &goal_point, &goal_sector))
        return 0;
    path_input input;
    memset(&input, 0, sizeof(input));
    input.radius = 0.25f;
    input.unit_index = unit_index;
    input.destination_object_index = NONE;
    input.attractor_object_index = NONE;
    input.start = start_point;
    input.start_sector_ref = start_sector;
    input.start_set = true;
    // What an actor on foot may use (actor_special_movement_new): the links every actor takes, and jump links up
    // to a crouch's height (as high as a person jumps).
    special_movement movement;
    memset(&movement, 0, sizeof(movement));
    movement.hint_types = 0x301 | (1ul << 1);
    movement.jump_heights = (1 << 3) - 1;
    path_state *state = &g_path_state;
    path_state_new(&input, state, 0, 0, &movement, 0);
    state->goal.set(&goal_point, &goal_sector, 0.0f);
    state->has_goal = true;
    // As the engine's own callers do: no full path still leaves the nearest reachable node to go to.
    path_state_find(state);
    path_result result;
    memset(&result, 0, sizeof(result));
    short node_index = path_node_from_hash_table(state, goal_sector);
    result.destination = state->goal;
    bool partial = false;
    if (node_index == NONE) {
        // No way through on the AI's map (a drop a player can take, say): go to the place it reached that is
        // nearest the goal, then on in a straight line.
        float nearest = 1e30f;
        for (short i = 0; i < state->node_count; i++) {
            float d = dist3(state->node_list[i].point.point, to);
            if (d < nearest) {
                nearest = d;
                node_index = i;
            }
        }
        if (node_index == NONE)
            return 0;
        result.destination.point = state->node_list[node_index].point;
        result.destination.sector = state->node_list[node_index].sector_ref;
        partial = true;
    }
    path_step steps[40];
    path_step_source sources[10];
    bool finished = true;
    short source_count = 0;
    short count = build_raw_path(NONE, state, &result, node_index, 40, steps, &finished, &source_count, sources, 10);
    if (count <= 0)
        return 0;
    long n = 0;
    for (short i = 0; i < count && n < BOT_ROUTE_MAX; i++) {
        jumps[n] = (steps[i].type == 1 || steps[i].type == 6) ? 1 : 0;
        route[n++] = steps[i].point.point;
    }
    if (partial && n < BOT_ROUTE_MAX) {
        jumps[n] = 0;
        route[n++] = to;
    }
    *reached = !partial || dist3(route[n >= 2 ? n - 2 : 0], to) < 2.0f;
    return n;
}

// ---------------------------------------------------------------------------------------------------------------------
// A bot's mind

#define BOT_TRACK_HISTORY 12
#define BOT_DISCARD_MAX 8

enum e_bot_mode {
    _bot_mode_hold,     // nobody to fight: a post near the squad, facing where the enemy was
    _bot_mode_fight,    // fighting from a post
    _bot_mode_recover,  // shield gone: back to a post they cannot see until it is back
    _bot_mode_supply,   // between fights: ammo, a better weapon, grenades
    _bot_mode_hunt,     // nobody to stay with, or a long lull: go and find them
    k_bot_mode_count
};
static const char *const k_bot_mode_names[k_bot_mode_count] = { "hold", "fight", "recover", "supply", "hunt" };
static const char *const k_bot_cover_names[3] = { "open", "peek", "hidden" };

// Who a bot is: leanings, each -1..1 (Halo 3 Reloaded's mp_bots_character.inl, the ones a squadmate shows).
struct s_bot_character {
    float bold;     // closes in, keeps fighting hurt, goes looking for them
    float reach;    // likes a longer fight, ranges further from the squad
    float patient;  // keeps its post, falls back sooner
    float flair;    // crouches and jumps more
};

struct s_campaign_orders {
    long vehicle, seat_unit, next_scan, deadline, avoid, avoid_until;
    short seat;
    real_point3d entry, marker;
    s_campaign_device_use device;
    long equipment_tick, stuck_since;
    real_point3d last_position;
};

struct s_bot_brain {
    s_campaign_orders orders;
    bool active;
    long unit_index;       // the body it was last in (a new one: it respawned)
    long last_tick;        // the tick its action was last worked out for
    player_action action;  // that action (given again on the frames in between)
    int tier;              // 0..3
    float react_ms;        // its own usual reaction time
    s_bot_character character;
    float yaw, pitch;      // where it is looking

    long target_unit;      // who it is fighting (NONE: nobody)
    long target_seen_tick; // when it first noticed them
    long target_ready_tick;// when it has taken them in (reaction time)
    long target_lost_tick; // last tick it could see them
    real_point3d target_last_pos;
    real_point3d track_pos[BOT_TRACK_HISTORY];
    real_vector3d track_vel[BOT_TRACK_HISTORY];
    int track_head, track_count;
    long last_enemy_seen_tick;

    // the hand
    float hand_amp, hand_u_yaw, hand_u_pitch, hand_goal_yaw, hand_goal_pitch, hand_lead, hand_lead_goal;
    float settle_yaw, settle_pitch;
    bool settle_due;
    long hand_next_tick;
    long last_hurt_tick;
    float last_shield, last_body;
    float hurt_yaw;
    long hurt_react_tick, hurt_turn_until_tick;

    // what it is doing
    int mode;
    long mode_tick;

    // its post
    bool post_valid;
    long post_index;
    real_point3d post_pos;
    int post_cover;
    long post_review_tick;
    long post_choose_tick;
    real_point3d post_anchor;
    int post_mode;
    long post_hurt_count;
    real_point3d discard_pos[BOT_DISCARD_MAX];
    long discard_until[BOT_DISCARD_MAX];
    int discard_head;

    // footwork
    bool crouch;
    long crouch_change_tick;
    long jump_cooldown_tick;

    // firing
    long next_tap_tick;
    long burst_until_tick, burst_rest_until_tick;
    long empty_since_tick, empty_ready_tick;
    long reload_cooldown_tick;
    long melee_cooldown_tick;

    // grenades
    long grenade_cooldown_tick, grenade_check_tick, grenade_switch_tick;
    short grenade_slot;
    bool throw_pending;
    long throw_until_tick;
    float throw_yaw, throw_pitch;

    // weapons and pickups
    long switch_cooldown_tick;
    long recover_block_tick;    // no falling back again before this (after it was cut short)
    long item_object;           // what it is going for (NONE: nothing)
    int item_kind;
    real_point3d item_pos;
    long item_giveup_tick;
    long item_skip[4];
    int item_skip_head;
    long prompt_object, prompt_seen_tick, pickup_cooldown_tick;

    // dodging
    long hazard_object, hazard_seen_tick, hazard_notice_ticks;

    // moving
    real_point3d route[BOT_ROUTE_MAX];
    unsigned char route_jump[BOT_ROUTE_MAX];
    long route_count, route_step;
    bool route_reaches;
    real_point3d route_goal;
    long route_tick;
    float strafe_dir;
    long strafe_change_tick;
    real_point3d stuck_pos;
    long stuck_check_tick;
    long unstick_until_tick;
    float unstick_yaw;
    float progress_best;
    long progress_tick;

    // looking about
    float scan_offset;
    long scan_tick;

    // hunting: the nearest enemy, wherever it is
    bool hunt_valid;
    real_point3d hunt_pos;
    long hunt_tick;
};

static s_bot_brain g_brains[4];

// A person's reaction to something new: about their usual time, now and then a good deal slower.
static long bot_react_ticks(const s_bot_brain &brain, float extra_ms)
{
    float spread = expf(bot_bell() * 0.18f);
    float ms = brain.react_ms * spread + extra_ms;
    if (bot_rand_float() < 0.06f)
        ms *= 1.5f;
    float tick_ms = game_time_globals->tick_length * 1000.0f;
    long ticks = (long)(ms / (tick_ms > 1.0f ? tick_ms : 33.3f) + 0.5f);
    return ticks < 1 ? 1 : ticks;
}

// Who a named bot is: the same leanings for the same name every game (a hash of it), a spread for each.
static void bot_character_make(long user_index, s_bot_character *character)
{
    unsigned long h = 2166136261u;
    bool named = false;
    for (unsigned int controller = 0; controller < 4; controller++) {
        c_controller_interface *record = &g_controller_globals.controllers[controller];
        if (record->get_user_index() != user_index)
            continue;
        for (const wchar_t *c = record->get_display_name(); c && *c; c++) {
            h = (h ^ (unsigned long)*c) * 16777619u;
            named = true;
        }
    }
    if (!named)
        h ^= (unsigned long)(user_index + 1) * 0x9E3779B9u;
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    character->bold = (float)(h & 0xff) / 127.5f - 1.0f;
    character->reach = (float)((h >> 8) & 0xff) / 127.5f - 1.0f;
    character->patient = (float)((h >> 16) & 0xff) / 127.5f - 1.0f;
    character->flair = (float)((h >> 24) & 0xff) / 127.5f - 1.0f;
}

static void bot_brain_reset(s_bot_brain &brain, long user_index, long unit_index, const unit_datum *unit)
{
    bool fresh = !brain.active;
    if (fresh) {
        memset(&brain, 0, sizeof(brain));
        brain.active = true;
        g_rng ^= (unsigned long)(user_index * 0x45d9f3b + game_time_get() * 2654435761u) | 1u;
        brain.tier = campaign_bot_tier(tls_game_globals()->options.campaign_difficulty);
        brain.react_ms = k_bot_skill[brain.tier].react_ms + bot_rand_signed() * 5.0f;
        brain.last_tick = -1;
        bot_character_make(user_index, &brain.character);
        bot_log("campaign-bot: u%ld is tier %d, %.0f ms, bold %.2f reach %.2f patient %.2f flair %.2f", user_index, brain.tier,
            brain.react_ms, brain.character.bold, brain.character.reach, brain.character.patient, brain.character.flair);
    }
    long now = game_time_get();
    memset(&brain.orders, 0, sizeof(brain.orders));
    brain.orders.vehicle = brain.orders.avoid = brain.orders.device.current = brain.orders.device.used = NONE;
    brain.unit_index = unit_index;
    brain.target_unit = NONE;
    brain.track_count = 0;
    brain.route_count = 0;
    brain.route_tick = -1000;
    brain.strafe_dir = (bot_rand() & 1) ? 1.0f : -1.0f;
    brain.hand_lead = 1.0f;
    brain.hand_lead_goal = 1.0f;
    brain.last_shield = unit->object.shield_vitality;
    brain.last_body = unit->object.body_vitality;
    brain.last_hurt_tick = -1000;
    brain.hurt_turn_until_tick = -1000;
    const real_vector3d &aim = unit->unit.aiming_vector;
    brain.yaw = atan2f(aim.j, aim.i);
    brain.pitch = 0.0f;
    brain.stuck_pos = unit->object.position;
    brain.stuck_check_tick = now + 30;
    brain.mode = _bot_mode_hold;
    brain.mode_tick = now;
    brain.post_valid = false;
    brain.post_index = NONE;
    brain.post_review_tick = now;
    brain.post_choose_tick = -1000;
    brain.crouch = false;
    brain.throw_pending = false;
    brain.item_object = NONE;
    brain.prompt_object = NONE;
    brain.hazard_object = NONE;
    brain.grenade_cooldown_tick = now + 90;
    brain.progress_best = 1e30f;
    brain.progress_tick = now;
    brain.last_enemy_seen_tick = -1000;
    brain.target_lost_tick = -1000;
}

static bool bot_player_is_bot(const player_datum *player)
{
    s_players_globals *globals = players_globals;
    return globals && player->machine_index == globals->local_machine_index && port_campaign_bot_user(player->user_index);
}

// The squad's leader: the first human player with a body.
static long bot_leader_unit(void)
{
    c_player_in_game_iterator iterator;
    iterator.begin();
    while (iterator.next()) {
        player_datum *player = iterator.get_datum();
        if (player->unit_index != NONE && !bot_player_is_bot(player) && bot_unit_alive(bot_unit(player->unit_index)))
            return player->unit_index;
    }
    return NONE;
}

// Whether someone on our side stands in the line of fire, nearer than the target.
static bool bot_friend_in_line(long my_unit, const real_point3d &eye, const real_point3d &aim, float target_dist)
{
    real_vector3d line = { aim.x - eye.x, aim.y - eye.y, aim.z - eye.z };
    float len = sqrtf(line.i * line.i + line.j * line.j + line.k * line.k);
    if (len < 0.1f)
        return false;
    c_player_in_game_iterator iterator;
    iterator.begin();
    while (iterator.next()) {
        player_datum *player = iterator.get_datum();
        if (player->unit_index == NONE || player->unit_index == my_unit)
            continue;
        unit_datum *unit = bot_unit(player->unit_index);
        if (!bot_unit_alive(unit))
            continue;
        const real_point3d &p = unit->object.bounding_center;
        real_vector3d to = { p.x - eye.x, p.y - eye.y, p.z - eye.z };
        float along = (to.i * line.i + to.j * line.j + to.k * line.k) / len;
        if (along < 0.0f || along > target_dist)
            continue;
        float d2 = to.i * to.i + to.j * to.j + to.k * to.k - along * along;
        if (d2 < 0.8f * 0.8f)
            return true;
    }
    return false;
}

#include "bot_equipment.inl"
static bool campaign_useful_equipment(int kind)
{
    return kind == _bot_equip_bubble_shield || kind == _bot_equip_regenerator ||
        kind == _bot_equip_deploy_cover || kind == _bot_equip_power_drain ||
        kind == _bot_equip_trip_mine || kind == _bot_equip_flare || kind == _bot_equip_grav_lift;
}
#include "campaign_bots_world.inl"
#include "campaign_bots_posts.inl"
#include "campaign_bots_combat.inl"

// The nearest live enemy, seen or not: where a bot with nobody to stay with goes to find the fight.
static bool bot_nearest_enemy(long my_unit_index, const unit_datum *me, real_point3d *position)
{
    float best = 1e30f;
    c_object_iterator<unit_datum> iterator;
    iterator.begin(_object_mask_unit, 0);
    while (iterator.next()) {
        unit_datum *unit = iterator.get_datum();
        if (iterator.get_index() == my_unit_index || !bot_unit_alive(unit) || unit->unit.player_index != NONE ||
            unit->object.parent_object_index != NONE || !bot_is_enemy_team(me->unit.team, unit->unit.team))
            continue;
        float d = dist3(me->object.position, unit->object.position);
        if (d >= best)
            continue;
        // Only one standing on ground the AI's map knows: not a dropship overhead or a Banshee in the air.
        c_ai_point3d point;
        c_sector_ref sector;
        if (!bot_ground_sector(unit->object.position, &point, &sector))
            continue;
        best = d;
        *position = unit->object.position;
    }
    return best < 1e29f;
}

struct s_bot_candidate {
    long unit_index;
    float score;
};

// How many of the other bots are fighting `unit_index`.
static int bot_others_on(long user_index, long unit_index)
{
    int count = 0;
    for (long other = 0; other < 4; other++)
        if (other != user_index && g_brains[other].active && g_brains[other].unit_index != NONE &&
            g_brains[other].target_unit == unit_index)
            count++;
    return count;
}

// Picks who to fight among the enemies it can see in front of it or hear close by: the nearest first, before them
// whoever is shooting at it and whoever is nearly finished, staying with the current one unless another is clearly
// more pressing, and spreading out from one that two squadmates are on already. Every enemy it sees or hears, and
// every one moving near enough to show on the motion tracker, goes into the squad's picture (the sightings).
static long bot_pick_target(long user_index, s_bot_brain &brain, long my_unit_index, long mount, const unit_datum *me,
    const real_point3d &eye, long now, float *tracker_yaw)
{
    const e_game_team my_team = me->unit.team;
    s_bot_candidate list[8];
    long list_count = 0;
    float tracker_best = 1e30f;
    *tracker_yaw = 100.0f;
    c_object_iterator<unit_datum> iterator;
    iterator.begin(_object_mask_unit, 0);
    while (iterator.next()) {
        unit_datum *unit = iterator.get_datum();
        long index = iterator.get_index();
        if (index == my_unit_index || index == mount || !bot_unit_alive(unit))
            continue;
        if (unit->unit.player_index != NONE)
            continue; // players are never enemies in Campaign
        if (unit->object.parent_object_index != NONE)
            continue; // a driver or gunner: the vehicle is the target
        if (!bot_is_enemy_team(my_team, unit->unit.team))
            continue;
        const real_point3d &c = unit->object.bounding_center;
        float d = dist3(eye, c);
        // The motion tracker: anyone moving (or firing) within its range shows.
        const real_vector3d &v = unit->object.translational_velocity;
        bool firing = false;
        bool after_me = bot_unit_after(unit, my_unit_index, &firing);
        if (d < 25.0f && (v.i * v.i + v.j * v.j > 1.0f || firing)) {
            bot_sighting_note(index, unit->object.position, now, false);
            if (d < tracker_best) {
                tracker_best = d;
                *tracker_yaw = atan2f(c.y - eye.y, c.x - eye.x);
            }
        }
        if (d > 60.0f)
            continue;
        // In view (a person's 110 degrees or so), or close enough to hear.
        float yaw_to = atan2f(c.y - eye.y, c.x - eye.x);
        float off = fabsf(angle_diff(brain.yaw, yaw_to));
        bool heard = d < 6.0f || (firing && d < 15.0f);
        if (off > 1.0f && !heard && index != brain.target_unit)
            continue;
        float score = d + off * 6.0f - (index == brain.target_unit ? 8.0f : 0.0f);
        if (after_me)
            score -= firing ? 7.0f : 3.0f;
        if (unit->object.shield_vitality <= 0.0f && unit->object.body_vitality < 0.4f)
            score -= 5.0f; // nearly done
        if (index != brain.target_unit && bot_others_on(user_index, index) >= 2)
            score += 6.0f;
        // Keep the nearest few for the (costly) line-of-sight tests.
        if (list_count < 8) {
            list[list_count].unit_index = index;
            list[list_count].score = score;
            list_count++;
        } else {
            long worst = 0;
            for (long i = 1; i < 8; i++)
                if (list[i].score > list[worst].score)
                    worst = i;
            if (score < list[worst].score) {
                list[worst].unit_index = index;
                list[worst].score = score;
            }
        }
    }
    long best = NONE;
    for (long pass = 0; pass < list_count; pass++) {
        long pick = -1;
        for (long i = 0; i < list_count; i++)
            if (list[i].unit_index != NONE && (pick < 0 || list[i].score < list[pick].score))
                pick = i;
        if (pick < 0)
            break;
        long index = list[pick].unit_index;
        list[pick].unit_index = NONE;
        unit_datum *unit = bot_unit(index);
        if (bot_clear_line(eye, unit->object.bounding_center, mount != NONE ? mount : my_unit_index, index)) {
            bot_sighting_note(index, unit->object.position, now, true);
            if (best == NONE)
                best = index;
        }
    }
    return best;
}

// The threats a post is judged against: whoever it is fighting first, then the freshest of what the squad knows
// near the post's area.
static int bot_threats_gather(const s_bot_brain &brain, const real_point3d &around, long now, s_bot_threat *threats,
    int most)
{
    int count = 0;
    unit_datum *target = bot_unit(brain.target_unit);
    if (target && bot_unit_alive(target)) {
        threats[count].head = target->object.bounding_center;
        threats[count].head.z += 0.4f;
        threats[count].unit_index = brain.target_unit;
        count++;
    }
    while (count < most) {
        const s_bot_sighting *best = 0;
        for (int i = 0; i < g_sighting_count; i++) {
            const s_bot_sighting &s = g_sightings[i];
            if (now - s.tick > 300 || dist3(s.pos, around) > 40.0f)
                continue;
            bool have = false;
            for (int t = 0; t < count; t++)
                if (threats[t].unit_index == s.unit_index)
                    have = true;
            if (have)
                continue;
            if (!best || s.tick > best->tick || (s.tick == best->tick && dist3(s.pos, around) < dist3(best->pos, around)))
                best = &s;
        }
        if (!best)
            break;
        // Where it is now if it was in sight just now, otherwise where it was.
        unit_datum *unit = bot_unit(best->unit_index);
        threats[count].head = (unit && now - best->tick < 60) ? unit->object.bounding_center : best->pos;
        threats[count].head.z += (unit && now - best->tick < 60) ? 0.4f : 1.0f;
        threats[count].unit_index = best->unit_index;
        count++;
    }
    return count;
}

// Steering: the world direction `dir_yaw` at `speed` (0..1) as the stick's forward and left from where it looks.
static void bot_stick(float look_yaw, float dir_yaw, float speed, float *forward, float *left)
{
    float rel = angle_diff(look_yaw, dir_yaw);
    *forward = cosf(rel) * speed;
    *left = sinf(rel) * speed;
}

static void bot_set_mode(s_bot_brain &brain, long user_index, int mode, long now, const char *why)
{
    if (brain.mode == mode)
        return;
    bot_log("campaign-bot: u%ld %s -> %s (%s)", user_index, k_bot_mode_names[brain.mode], k_bot_mode_names[mode], why);
    brain.mode = mode;
    brain.mode_tick = now;
    brain.post_review_tick = now; // a new post for a new job
}

// The item worth going for now, if any (between fights): ammo or a better weapon when low,
// grenades when out. Scored by need over distance.
static bool bot_pick_item(s_bot_brain &brain, const unit_datum *me, const s_bot_arms &arms, const real_point3d &my_pos,
    bool desperate, long now)
{
    float best_score = 0.0f;
    const s_bot_item *best = 0;
    long held_def = arms.held_index != NONE ? object_get(arms.held_index)->definition_index : (long)NONE;
    long other_def = arms.other_index != NONE ? object_get(arms.other_index)->definition_index : (long)NONE;
    float held_worth = bot_weapon_worth(held_def, arms.held_full);
    float other_worth = arms.other_index != NONE ? bot_weapon_worth(other_def, arms.other_full) : 0.0f;
    float worse_worth = other_worth < held_worth ? other_worth : held_worth;
    int grenades = 0;
    for (int slot = 0; slot < 4; slot++)
        grenades += me->unit.grenade_counts[slot];
    for (int i = 0; i < g_item_count; i++) {
        const s_bot_item &item = g_items[i];
        bool skipped = false;
        for (int s = 0; s < 4; s++)
            if (brain.item_skip[s] == item.object_index)
                skipped = true;
        if (skipped)
            continue;
        float d = dist3(item.pos, my_pos);
        float need = 0.0f;
        switch (item.kind) {
        case _bot_item_equipment:
            if (!desperate && me->unit.equipment_object_index == NONE && d < 9.0f)
                need = 0.65f;
            break;
        case _bot_item_grenade:
            if (grenades < 2 && d < 15.0f && item.grenade_type >= 0 && item.grenade_type < 4 &&
                me->unit.grenade_counts[item.grenade_type] < 2)
                need = 0.8f;
            break;
        case _bot_item_weapon:
            if (d > (desperate ? 14.0f : 28.0f))
                break;
            if (item.definition_index == held_def || item.definition_index == other_def) {
                // The same as one it carries: walking over it tops that one up.
                float full = item.definition_index == held_def ? arms.held_full : arms.other_full;
                if (full < 0.6f)
                    need = (0.6f - full) * 2.5f;
            } else {
                float worth = bot_weapon_worth(item.definition_index, item.ammo);
                if (arms.other_index == NONE)
                    need = worth * 1.5f;
                else if (worth > worse_worth * 1.2f + 0.05f)
                    need = (worth - worse_worth) * 3.0f;
                if (desperate)
                    need += 1.0f;
            }
            break;
        }
        if (need <= 0.0f)
            continue;
        float score = need / (1.0f + d * 0.08f);
        if (score > best_score) {
            best_score = score;
            best = &item;
        }
    }
    if (!best || best_score < 0.25f)
        return false;
    if (brain.item_object != best->object_index) {
        brain.item_object = best->object_index;
        brain.item_giveup_tick = now + 360;
        bot_log("campaign-bot: u%ld going for %s %ld (%.1f away)", (long)(&brain - g_brains), best->kind == _bot_item_weapon ? "weapon" :
            best->kind == _bot_item_equipment ? "equipment" : "grenade", best->object_index & 0xffff,
            dist3(best->pos, my_pos));
    }
    brain.item_kind = best->kind;
    brain.item_pos = best->pos;
    return true;
}

static void bot_item_skip(s_bot_brain &brain)
{
    if (brain.item_object == NONE)
        return;
    brain.item_skip[brain.item_skip_head] = brain.item_object;
    brain.item_skip_head = (brain.item_skip_head + 1) % 4;
    brain.item_object = NONE;
}

#include "campaign_bots_orders.inl"

static void bot_think(long user_index, long player_index, player_action *action)
{
    s_bot_brain &brain = g_brains[user_index];
    player_datum *me = player_get(player_index);
    long my_unit_index = me ? me->unit_index : NONE;
    unit_datum *my_unit = bot_unit(my_unit_index);
    const long now = game_time_get();
    if (!my_unit || !bot_unit_alive(my_unit)) {
        brain.unit_index = NONE;
        brain.post_valid = false;
        return; // dead or not yet spawned: leave the (idle) controller action
    }
    // The same local slot and unit index can survive a mission restart.
    if (brain.active && brain.tier != campaign_bot_tier(tls_game_globals()->options.campaign_difficulty))
        brain.active = false;
    if (!brain.active || brain.unit_index != my_unit_index)
        bot_brain_reset(brain, user_index, my_unit_index, my_unit);
    bot_world_update(now);
    const float dt = game_time_globals->tick_length > 0.0f ? game_time_globals->tick_length : (1.0f / 30.0f);
    const s_bot_skill &skill = k_bot_skill[brain.tier];
    const s_bot_hand &hand = k_bot_hand[brain.tier];
    const s_bot_character &character = brain.character;

    real_point3d eye;
    unit_get_camera_position(my_unit_index, &eye);
    const real_point3d &my_pos = my_unit->object.position;
    const long mount = campaign_mount(my_unit);
    const bool in_vehicle = mount != NONE;

    // ---- 0. Hurt just now? Then turn toward whoever is shooting, as roughly as the damage indicator says.
    const float shield = my_unit->object.shield_vitality, body = my_unit->object.body_vitality;
    if (shield < brain.last_shield - 0.01f || body < brain.last_body - 0.01f) {
        bool fresh_hurt = now - brain.last_hurt_tick > 20;
        brain.last_hurt_tick = now;
        if (brain.post_valid && brain.mode == _bot_mode_fight && dist3(my_pos, brain.post_pos) < 1.5f &&
            brain.crouch && brain.post_cover == _bot_cover_peek)
            brain.post_hurt_count++; // hit while ducked: that cover is no good
        if (fresh_hurt) {
            float nearest = 1e30f;
            const unit_datum *shooter = 0;
            c_object_iterator<unit_datum> iterator;
            iterator.begin(_object_mask_unit, 0);
            while (iterator.next()) {
                unit_datum *unit = iterator.get_datum();
                bool firing = false;
                if (!bot_unit_alive(unit) || !bot_unit_after(unit, my_unit_index, &firing) || !firing)
                    continue;
                float d = dist3(unit->object.position, my_pos);
                if (d < nearest) {
                    nearest = d;
                    shooter = unit;
                }
            }
            if (shooter) {
                float raw = atan2f(shooter->object.position.y - my_pos.y, shooter->object.position.x - my_pos.x);
                brain.hurt_yaw = wrap_yaw(raw + bot_rand_signed() * (0.26f + 0.12f * (float)(3 - brain.tier)));
                long react = bot_react_ticks(brain, 0.0f);
                brain.hurt_react_tick = now + react;
                brain.hurt_turn_until_tick = now + react + 28;
                real_point3d guess = my_pos;
                float guess_d = clampf(nearest, 4.0f, 20.0f);
                guess.x += cosf(brain.hurt_yaw) * guess_d;
                guess.y += sinf(brain.hurt_yaw) * guess_d;
                guess.z = shooter->object.position.z;
                long shooter_index = NONE;
                c_object_iterator<unit_datum> find;
                find.begin(_object_mask_unit, 0);
                while (find.next())
                    if (find.get_datum() == shooter)
                        shooter_index = find.get_index();
                if (shooter_index != NONE)
                    bot_sighting_note(shooter_index, guess, now, false);
            }
        }
    }
    brain.last_shield = shield;
    brain.last_body = body;
    const bool hurt_lately = now - brain.last_hurt_tick < 45;

    // ---- 1. The weapons it carries
    s_bot_arms arms;
    bot_arms_read(my_unit, &arms);
    weapon_datum *weapon = arms.held_index != NONE ? (weapon_datum *)object_get(arms.held_index) : 0;
    s_bot_weapon use;
    bot_weapon_read(weapon ? weapon->item.object.definition_index : (long)NONE, &use);

    // ---- 2. Who to fight
    float tracker_yaw = 100.0f;
    long target = bot_pick_target(user_index, brain, my_unit_index, mount, my_unit, eye, now, &tracker_yaw);
    if (target != NONE) {
        if (target != brain.target_unit) {
            // Someone new: it takes a reaction time to take them in, a little less if it was fighting already.
            bool switching = brain.target_unit != NONE && now - brain.target_lost_tick < 15;
            brain.target_unit = target;
            brain.target_seen_tick = now;
            brain.target_ready_tick = now + bot_react_ticks(brain, switching ? -60.0f : 0.0f);
            brain.track_count = 0;
            brain.settle_due = true;
        }
        brain.target_lost_tick = now;
        brain.last_enemy_seen_tick = now;
    } else if (brain.target_unit != NONE && now - brain.target_lost_tick > 45) {
        brain.target_unit = NONE;
    }
    unit_datum *enemy = (target != NONE) ? bot_unit(target) : 0;
    float enemy_dist = enemy ? dist3(eye, enemy->object.bounding_center) : 999.0f;
    if (enemy) {
        brain.target_last_pos = enemy->object.position;
        brain.track_head = (brain.track_head + 1) % BOT_TRACK_HISTORY;
        brain.track_pos[brain.track_head] = enemy->object.bounding_center;
        brain.track_vel[brain.track_head] = enemy->object.translational_velocity;
        if (brain.track_count < BOT_TRACK_HISTORY)
            brain.track_count++;
    }
    const bool ready = enemy && now >= brain.target_ready_tick;

    // ---- 3. What to do: fight, fall back, stock up, hold or go looking
    long leader = bot_leader_unit();
    unit_datum *leader_unit = (leader != my_unit_index) ? bot_unit(leader) : 0;
    const s_bot_sighting *near_sighting = bot_sighting_freshest(my_pos, 30.0f);
    const bool fight_on = enemy != 0 || (near_sighting && now - near_sighting->tick < 150);
    s_campaign_orders &orders = brain.orders;
    real_point3d objective = my_pos;
    const bool marked = campaign_objective(my_pos, &objective);
    if (in_vehicle) {
        campaign_ride(brain, my_unit, my_unit_index, leader_unit, ready ? enemy : 0, eye,
            marked ? &objective : 0, action, now, dt);
        return;
    }
    const int flank = campaign_flank(user_index, brain, now);
    const float recover_at = clampf(0.22f + 0.10f * character.patient - 0.08f * character.bold, 0.08f, 0.45f);
    const bool point_blank = enemy && enemy_dist < 3.0f;
    const bool desperate = arms.held_full <= 0.01f && (arms.other_index == NONE || arms.other_full <= 0.01f);
    {
        int want = brain.mode;
        const char *why = "";
        if (brain.mode == _bot_mode_recover) {
            // Back when the shield is (it never waits forever, and it fights back at arm's length).
            if (shield >= 0.9f || point_blank || now - brain.mode_tick > 360 ||
                (!fight_on && !hurt_lately)) {
                want = fight_on ? _bot_mode_fight : _bot_mode_hold;
                why = "recovered";
                // Cut short (someone at arm's length, or too long waiting): fight a while before falling back again.
                if (shield < 0.9f)
                    brain.recover_block_tick = now + 150;
            }
        } else if (!in_vehicle && fight_on && !point_blank && now >= brain.recover_block_tick &&
            ((shield < recover_at && (hurt_lately || enemy)) || (body < 0.3f && shield < 0.5f && hurt_lately)))
        {
            want = _bot_mode_recover;
            why = "shield gone";
        } else if (fight_on && !desperate) {
            want = _bot_mode_fight;
            why = "enemy";
        } else if ((!fight_on || desperate) && bot_pick_item(brain, my_unit, arms, my_pos, desperate, now)) {
            want = _bot_mode_supply;
            why = "an item";
        } else if (fight_on) {
            want = _bot_mode_fight;
            why = "enemy";
        } else {
            // After a lull (longer for the patient), it goes looking, as the Covenant search for a lost target.
            bool lull_long = now - brain.last_enemy_seen_tick > 120 + (long)((character.patient + 1.0f) * 60.0f) &&
                (!near_sighting || now - near_sighting->tick > 240);
            if (lull_long && !leader_unit) {
                want = _bot_mode_hunt;
                why = "nobody about";
            } else {
                want = _bot_mode_hold;
                why = "lull";
            }
        }
        if (brain.mode == _bot_mode_supply && want != _bot_mode_supply)
            brain.item_object = NONE;
        bot_set_mode(brain, user_index, want, now, why);
    }
    if (brain.mode == _bot_mode_supply) {
        // Give up on one it cannot reach.
        if (now > brain.item_giveup_tick || !bot_object(brain.item_object)) {
            bot_item_skip(brain);
            bot_set_mode(brain, user_index, _bot_mode_hold, now, "item gone");
        }
    }

    // ---- 4. A grenade or a vehicle to get away from (once noticed)
    const s_bot_hazard *hazard = in_vehicle ? 0 : bot_hazard_threatening(my_pos, eye, brain.yaw, my_unit_index);
    bool dodging = false;
    if (hazard) {
        if (brain.hazard_object != hazard->object_index) {
            brain.hazard_object = hazard->object_index;
            brain.hazard_seen_tick = now;
            brain.hazard_notice_ticks = bot_react_ticks(brain, hazard->vehicle ? 0.0f : -40.0f);
        }
        dodging = now - brain.hazard_seen_tick >= brain.hazard_notice_ticks;
        if (dodging && now - brain.hazard_seen_tick == brain.hazard_notice_ticks)
            bot_log("campaign-bot: u%ld dodges a %s %.1f away", user_index, hazard->vehicle ? "vehicle" : "grenade",
                dist2d(my_pos, hazard->pos));
    } else {
        brain.hazard_object = NONE;
    }

    // ---- 5. Its post
    // A post is looked for from where it is, around the fight; the squad is a pull, not a leash.
    const real_point3d anchor = my_pos;
    const float squad_far = 25.0f + character.reach * 8.0f;
    bool has_focus = false;
    real_point3d focus = my_pos;
    if (enemy) {
        focus = enemy->object.position;
        has_focus = true;
    } else if (near_sighting) {
        focus = near_sighting->pos;
        has_focus = true;
    } else {
        const s_bot_sighting *any = bot_sighting_freshest(my_pos, 45.0f);
        if (any) {
            focus = any->pos;
            has_focus = true;
        }
    }
    bool want_post = !in_vehicle && (brain.mode == _bot_mode_hold || brain.mode == _bot_mode_fight ||
        brain.mode == _bot_mode_recover);
    if (!want_post) {
        brain.post_valid = false;
    } else {
        float leash = brain.mode == _bot_mode_fight ? 16.0f + character.reach * 4.0f :
            (brain.mode == _bot_mode_recover ? 12.0f : 10.0f);
        // Re-picked when the fight moves (not when the squad does), or when the squad has left it far behind.
        bool focus_moved = brain.post_valid && has_focus && dist3(focus, brain.post_anchor) > 8.0f;
        bool left_behind = brain.post_valid && leader_unit &&
            dist3(brain.post_pos, leader_unit->object.position) > squad_far + 12.0f;
        bool review = !brain.post_valid || now >= brain.post_review_tick || focus_moved || left_behind ||
            brain.post_mode != brain.mode || brain.post_hurt_count >= 2;
        if (review && now - brain.post_choose_tick >= 15) {
            if (brain.post_hurt_count >= 2 && brain.post_valid)
                bot_post_discard(brain, brain.post_pos, now, 300);
            s_bot_post_wish wish;
            wish.mode = brain.mode;
            wish.flank = brain.mode == _bot_mode_fight ? flank : 0;
            wish.anchor = anchor;
            wish.leash = leash;
            wish.has_squad = leader_unit != 0;
            wish.squad = leader_unit ? leader_unit->object.position : my_pos;
            wish.squad_far = squad_far;
            wish.crowd = 3.0f;
            wish.has_focus = has_focus;
            wish.focus = focus;
            float ideal = use.ideal * (1.0f + character.reach * 0.3f - character.bold * 0.2f);
            if (wish.flank) ideal *= 0.72f;
            wish.ideal = clampf(ideal, 3.0f, 25.0f);
            wish.near_limit = clampf(3.5f - character.bold * 1.0f + (use.explosive ? use.blast : 0.0f), 2.0f, 10.0f);
            s_bot_threat threats[3];
            int threat_count = has_focus ? bot_threats_gather(brain, focus, now, threats, 3) : 0;
            int cover = _bot_cover_open;
            long chosen = bot_post_choose(user_index, brain, my_unit_index, my_pos, wish, threats, threat_count, now,
                &cover);
            brain.post_choose_tick = now;
            brain.post_hurt_count = 0;
            brain.post_mode = brain.mode;
            long hold_ticks;
            if (brain.mode == _bot_mode_fight)
                hold_ticks = 90 + (long)((character.patient + 1.0f) * 45.0f) + (long)(bot_rand() % 60u);
            else if (brain.mode == _bot_mode_recover)
                hold_ticks = 150;
            else
                hold_ticks = 180 + (long)((character.patient + 1.0f) * 60.0f) + (long)(bot_rand() % 120u);
            brain.post_review_tick = now + hold_ticks;
            if (chosen != NONE) {
                if (!brain.post_valid || brain.post_index != chosen)
                    bot_log("campaign-bot: u%ld %s post %ld (%s) %.1f away, %.1f from the squad, %d threats", user_index,
                        k_bot_mode_names[brain.mode], chosen, k_bot_cover_names[cover], dist3(g_posts[chosen].point, my_pos),
                        leader_unit ? dist3(g_posts[chosen].point, leader_unit->object.position) : 0.0f, threat_count);
                brain.post_valid = true;
                brain.post_index = chosen;
                brain.post_pos = g_posts[chosen].point;
                brain.post_cover = cover;
                brain.post_anchor = has_focus ? focus : my_pos;
            } else {
                brain.post_valid = false;
            }
        }
    }

    // ---- 6. Where to go
    real_point3d goal = my_pos;
    bool has_goal = false;
    float stop_at = 1.0f;
    bool at_post = false;
    // Campaign encounters move on. Regroup instead of camping an old post or
    // searching ahead into the next encounter while the human is travelling.
    const bool boarding = campaign_seek_seat(user_index, my_unit_index, my_unit, leader_unit, fight_on, now);
    const bool assist = marked && leader_unit && !fight_on && dist3(leader_unit->object.position, objective) < 9.0f &&
        dist3(my_pos, objective) < 18.0f && campaign_first_bot(user_index);
    if (boarding && !dodging) {
        goal = orders.entry;
        has_goal = true;
        stop_at = 0.25f;
        brain.post_valid = false;
    } else if (assist) {
        goal = objective;
        has_goal = true;
        stop_at = 0.8f;
        brain.post_valid = false;
    } else if (leader_unit && dist3(my_pos, leader_unit->object.position) > (fight_on ? 35.0f : 12.0f)) {
        goal = leader_unit->object.position;
        has_goal = true;
        stop_at = 6.0f;
        brain.post_valid = false;
    } else if (brain.mode == _bot_mode_supply && brain.item_object != NONE) {
        goal = brain.item_pos;
        has_goal = true;
        stop_at = 0.3f; // onto it (ammo and grenades are taken by walking over them)
    } else if (brain.post_valid) {
        goal = brain.post_pos;
        has_goal = true;
        stop_at = 0.7f;
        at_post = dist3(my_pos, brain.post_pos) < 1.2f;
    } else if (brain.mode == _bot_mode_hunt) {
        if (now - brain.hunt_tick >= 30 || now < brain.hunt_tick) {
            brain.hunt_valid = bot_nearest_enemy(my_unit_index, my_unit, &brain.hunt_pos);
            brain.hunt_tick = now;
        }
        if (brain.hunt_valid) {
            goal = brain.hunt_pos;
            has_goal = true;
            stop_at = 2.0f; // unseen yet (above on a ledge, round a corner): keep going until it is
        }
    } else if (leader_unit) {
        // No post to be had: keep within reach of the squad, from well apart.
        float slack = enemy ? squad_far : 20.0f;
        if (dist3(my_pos, leader_unit->object.position) > slack) {
            goal = leader_unit->object.position;
            has_goal = true;
            stop_at = 10.0f;
        }
    }
    if (!has_goal && enemy && ready && !brain.post_valid) {
        // Keep the weapon's distance: close in from too far.
        const real_point3d &ep = enemy->object.position;
        float d2 = dist2d(my_pos, ep);
        if (d2 > use.full * 0.9f || d2 > use.ideal * 1.6f) {
            goal = ep;
            has_goal = true;
            stop_at = use.ideal;
        }
    }

    float move_dir = brain.yaw, move_speed = 0.0f;
    unsigned long flags = 0;
    if (has_goal && dist3(my_pos, goal) > stop_at) {
        bool replan = brain.route_count == 0 || now - brain.route_tick > 45 || dist3(goal, brain.route_goal) > 2.0f;
        if (replan && now - brain.route_tick > 8) {
            bool new_goal = dist3(goal, brain.route_goal) > 2.0f;
            brain.route_count = bot_plan_route(my_unit_index, my_pos, goal, brain.route, brain.route_jump, &brain.route_reaches);
            brain.route_step = 0;
            brain.route_goal = goal;
            brain.route_tick = now;
            if (new_goal) {
                brain.progress_best = 1e30f;
                brain.progress_tick = now;
            }
            if (brain.route_count == 0 || !brain.route_reaches) {
                // Not a place it can walk to: another post (or item) next time.
                if (brain.post_valid && dist3(goal, brain.post_pos) < 0.5f) {
                    bot_post_discard(brain, brain.post_pos, now, 450);
                    brain.post_valid = false;
                    brain.post_review_tick = now;
                } else if (brain.mode == _bot_mode_supply && brain.route_count == 0) {
                    bot_item_skip(brain);
                }
            }
        }
        real_point3d toward = goal;
        if (brain.route_count > 0) {
            // The next point along the route not yet reached.
            while (brain.route_step < brain.route_count - 1 && dist2d(my_pos, brain.route[brain.route_step]) < 0.8f)
                brain.route_step++;
            toward = brain.route[brain.route_step];
            // The AI's jump link: take off at its point.
            if (brain.route_step > 0 && brain.route_jump[brain.route_step - 1] && now >= brain.jump_cooldown_tick &&
                dist2d(my_pos, brain.route[brain.route_step - 1]) < 1.2f)
            {
                flags |= 1ul << 1;
                brain.jump_cooldown_tick = now + 20;
            }
        }
        move_dir = atan2f(toward.y - my_pos.y, toward.x - my_pos.x);
        move_speed = 1.0f;
        // Getting nowhere near its goal for three seconds (going round in circles, or held on something): give up on
        // that goal.
        float to_goal = dist3(my_pos, goal);
        if (to_goal < brain.progress_best - 1.0f) {
            brain.progress_best = to_goal;
            brain.progress_tick = now;
        } else if (now - brain.progress_tick > 90) {
            bot_log("campaign-bot: u%ld gets nowhere (%.1f to go): gives that up", user_index, to_goal);
            brain.progress_tick = now;
            brain.progress_best = 1e30f;
            brain.route_count = 0;
            if (brain.post_valid) {
                bot_post_discard(brain, brain.post_pos, now, 450);
                brain.post_valid = false;
                brain.post_review_tick = now;
            } else if (brain.mode == _bot_mode_supply) {
                bot_item_skip(brain);
            }
        }
    } else {
        brain.progress_best = 1e30f;
        brain.progress_tick = now;
        if (enemy && ready && !(at_post && brain.post_cover != _bot_cover_open)) {
            // In the fight in the open: strafe, changing direction now and then, never a jitter; back to the post
            // when it drifts off it.
            if (now >= brain.strafe_change_tick) {
                brain.strafe_dir = -brain.strafe_dir;
                brain.strafe_change_tick = now + 14 + (long)(bot_rand() % 22u) + (long)(bot_rand() % 10u);
            }
            float to_enemy = atan2f(enemy->object.position.y - my_pos.y, enemy->object.position.x - my_pos.x);
            move_dir = wrap_yaw(to_enemy + brain.strafe_dir * 1.5708f);
            move_speed = 0.8f;
            if (dist2d(my_pos, enemy->object.position) < use.ideal * 0.5f && !(character.bold > 0.5f && enemy_dist > 2.0f))
                move_dir = wrap_yaw(to_enemy + k_bot_pi + brain.strafe_dir * 0.6f); // back off
            if (brain.post_valid && dist2d(my_pos, brain.post_pos) > 1.8f) {
                float home = atan2f(brain.post_pos.y - my_pos.y, brain.post_pos.x - my_pos.x);
                move_dir = wrap_yaw(home + clampf(angle_diff(home, move_dir), -0.9f, 0.9f));
            }
        }
    }

    // Bound forward under covering fire, releasing the hold for hazards,
    // retreat, a close-range threat or an objective.
    if (ready && !point_blank && !boarding && !assist && !dodging && !hurt_lately &&
        brain.mode == _bot_mode_fight && brain.post_valid && enemy_dist < use.full &&
        campaign_cover_turn(flank, now, bot_others_on(user_index, target) > 0)) {
        move_speed = 0;
        brain.progress_tick = now;
    }

    // A grenade or a vehicle coming: straight away from it, or off to either side if something is in the way, and
    // jump when still inside it.
    if (dodging) {
        float ax = my_pos.x - hazard->pos.x, ay = my_pos.y - hazard->pos.y;
        float alen = sqrtf(ax * ax + ay * ay);
        float away = alen > 0.05f ? atan2f(ay, ax) : wrap_yaw(brain.yaw + k_bot_pi);
        if (hazard->vehicle) {
            // Out of its path, to the side.
            unit_datum *vehicle = bot_unit(hazard->object_index);
            if (vehicle) {
                const real_vector3d &v = vehicle->object.translational_velocity;
                float heading = atan2f(v.j, v.i);
                float side = angle_diff(heading, away) > 0.0f ? 1.5708f : -1.5708f;
                away = wrap_yaw(heading + side);
            }
        }
        static const float k_offsets[5] = { 0.0f, 0.87f, -0.87f, 1.57f, -1.57f };
        real_point3d chest = { my_pos.x, my_pos.y, my_pos.z + 0.55f };
        float best_clear = -1.0f, best_yaw = away;
        for (int o = 0; o < 5; o++) {
            float a = away + k_offsets[o];
            real_point3d probe = { chest.x + cosf(a) * 2.2f, chest.y + sinf(a) * 2.2f, chest.z };
            float clear = bot_clear_line(chest, probe, my_unit_index, NONE) ? 1.3f - fabsf(k_offsets[o]) * 0.12f : 0.2f;
            // Ground to land on that way (better the grenade than a fall).
            real_point3d below = { probe.x, probe.y, probe.z - 3.0f };
            if (bot_clear_line(probe, below, my_unit_index, NONE))
                clear = -0.5f;
            if (clear > best_clear) {
                best_clear = clear;
                best_yaw = a;
            }
        }
        if (best_clear > 0.0f) {
            move_dir = best_yaw;
            move_speed = 1.0f;
            if (now >= brain.jump_cooldown_tick && alen < hazard->radius - 0.3f && best_clear > 0.45f) {
                flags |= 1ul << 1;
                brain.jump_cooldown_tick = now + 40;
            }
        }
    }

    // Stuck: trying to move and not getting anywhere. Jump and side-step, then plan again.
    if (now >= brain.stuck_check_tick) {
        if (move_speed > 0.5f && dist2d(my_pos, brain.stuck_pos) < 0.35f && now >= brain.unstick_until_tick) {
            brain.unstick_until_tick = now + 18;
            brain.unstick_yaw = wrap_yaw(move_dir + (bot_rand() & 1 ? 1.2f : -1.2f));
            brain.route_count = 0;
            flags |= 1ul << 1; // jump
        }
        brain.stuck_pos = my_pos;
        brain.stuck_check_tick = now + 30;
    }
    if (now < brain.unstick_until_tick && !dodging) {
        move_dir = brain.unstick_yaw;
        move_speed = 1.0f;
    }

    // ---- 7. Aim: the target in a fight (where it was a moment ago carried forward, with a hand's wander)
    float desired_yaw = brain.yaw, desired_pitch = 0.0f;
    float drift_lerp = clampf(dt * 3.2f, 0.0f, 1.0f);
    {
        float amp = hand.steady;
        if (enemy && enemy_dist > 0.3f) {
            const real_vector3d &mv = my_unit->object.translational_velocity;
            const real_vector3d &ev = brain.track_vel[brain.track_head];
            real_vector3d line = { enemy->object.bounding_center.x - eye.x, enemy->object.bounding_center.y - eye.y,
                enemy->object.bounding_center.z - eye.z };
            float line_len = sqrtf(line.i * line.i + line.j * line.j + line.k * line.k);
            if (line_len > 0.3f) {
                real_vector3d rel = { ev.i - mv.i, ev.j - mv.j, ev.k - mv.k };
                float along = (rel.i * line.i + rel.j * line.j + rel.k * line.k) / line_len;
                float across2 = rel.i * rel.i + rel.j * rel.j + rel.k * rel.k - along * along;
                amp += hand.track * clampf(sqrtf(across2 > 0.0f ? across2 : 0.0f) / line_len, 0.0f, 0.5f);
            }
        }
        long hurt_age = now - brain.last_hurt_tick;
        if (hurt_age >= 0 && hurt_age < 15)
            amp += hand.hurt * (1.0f - (float)hurt_age / 15.0f);
        brain.hand_amp += (amp - brain.hand_amp) * clampf(dt * 5.0f, 0.0f, 1.0f);
        if (now >= brain.hand_next_tick) {
            brain.hand_goal_yaw = bot_bell();
            brain.hand_goal_pitch = bot_bell();
            brain.hand_lead_goal = 1.0f + bot_rand_signed() * hand.lead_slack;
            brain.hand_next_tick = now + 14 + (long)(bot_rand() % 18u);
        }
        brain.hand_u_yaw += (brain.hand_goal_yaw - brain.hand_u_yaw) * drift_lerp;
        brain.hand_u_pitch += (brain.hand_goal_pitch - brain.hand_u_pitch) * drift_lerp;
        brain.hand_lead += (brain.hand_lead_goal - brain.hand_lead) * drift_lerp;
        float settle_keep = 1.0f - clampf(dt * 3.5f, 0.0f, 1.0f);
        brain.settle_yaw *= settle_keep;
        brain.settle_pitch *= settle_keep;
    }
    float hand_yaw = brain.hand_u_yaw * brain.hand_amp + brain.settle_yaw;
    float hand_pitch = brain.hand_u_pitch * brain.hand_amp * 0.6f + brain.settle_pitch;
    float aim_err = 10.0f;
    if (enemy && ready) {
        int delay = hand.track_delay;
        if (delay > brain.track_count - 1)
            delay = brain.track_count - 1;
        if (delay < 0)
            delay = 0;
        int sample = (brain.track_head - delay + BOT_TRACK_HISTORY) % BOT_TRACK_HISTORY;
        real_point3d aim_point = brain.track_pos[sample];
        const real_vector3d &seen_vel = brain.track_vel[sample];
        float flight = 0.0f;
        if (arms.held_index != NONE) {
            flight = weapon_estimate_time_to_target(arms.held_index, 0, enemy_dist);
            if (!(flight >= 0.0f) || flight > 2.0f)
                flight = 0.0f;
            if (flight > 0.8f)
                flight = 0.8f;
        }
        float ahead = ((float)delay * dt + 0.9f / skill.aim_gain + flight * skill.lead_accuracy) * brain.hand_lead;
        aim_point.x += seen_vel.i * ahead;
        aim_point.y += seen_vel.j * ahead;
        aim_point.z += seen_vel.k * ahead * 0.5f;
        // A blast weapon at their feet; anything else at the middle of them.
        if (use.explosive)
            aim_point.z -= 0.35f;
        float dx = aim_point.x - eye.x, dy = aim_point.y - eye.y, dz = aim_point.z - eye.z;
        float hdist = sqrtf(dx * dx + dy * dy);
        float true_yaw = atan2f(dy, dx);
        float true_pitch = atan2f(dz, hdist > 0.05f ? hdist : 0.05f);
        if (brain.settle_due) {
            // The swing onto someone new ends a little off, by the size of the swing, and is then corrected.
            brain.settle_due = false;
            float swing = fabsf(angle_diff(brain.yaw, true_yaw)) + fabsf(true_pitch - brain.pitch);
            float off = clampf(swing * hand.settle, 0.0f, 0.10f);
            brain.settle_yaw = bot_bell() * off;
            brain.settle_pitch = bot_bell() * off * 0.5f;
            hand_yaw += brain.settle_yaw;
            hand_pitch += brain.settle_pitch;
        }
        desired_yaw = wrap_yaw(true_yaw + hand_yaw);
        desired_pitch = clampf(true_pitch + hand_pitch, -1.35f, 1.35f);
        // How far off the target the crosshair is, against how big the target looks.
        aim_err = fabsf(angle_diff(brain.yaw, true_yaw)) + fabsf(brain.pitch - true_pitch);
    } else {
        // ---- Looking about: whoever just hit it, a dot on the tracker, where the enemy was, the way it is going.
        desired_pitch = 0.0f;
        if (now >= brain.scan_tick) {
            brain.scan_offset = bot_rand_signed() * (0.35f + 0.2f * (character.patient + 1.0f));
            brain.scan_tick = now + 40 + (long)(bot_rand() % 60u);
        }
        const s_bot_sighting *watch = bot_sighting_freshest(my_pos, 40.0f);
        if (now >= brain.hurt_react_tick && now < brain.hurt_turn_until_tick) {
            desired_yaw = brain.hurt_yaw;
        } else if (tracker_yaw < 50.0f && (bot_rand() % 8u) != 0) {
            desired_yaw = tracker_yaw;
        } else if (enemy && !ready) {
            desired_yaw = brain.yaw; // taking them in
        } else if (watch && now - watch->tick < 300 && (move_speed < 0.5f || dist3(watch->pos, my_pos) < 25.0f)) {
            desired_yaw = atan2f(watch->pos.y - my_pos.y, watch->pos.x - my_pos.x);
            if (move_speed < 0.5f)
                desired_yaw = wrap_yaw(desired_yaw + brain.scan_offset * 0.6f);
            float hd = dist2d(watch->pos, my_pos);
            desired_pitch = clampf(atan2f(watch->pos.z + 0.6f - eye.z, hd > 1.0f ? hd : 1.0f), -0.6f, 0.6f);
        } else if (move_speed > 0.5f) {
            desired_yaw = move_dir;
        } else if (leader_unit) {
            desired_yaw = wrap_yaw(atan2f(leader_unit->unit.aiming_vector.j, leader_unit->unit.aiming_vector.i) +
                brain.scan_offset);
        } else {
            desired_yaw = wrap_yaw(brain.yaw + brain.scan_offset * 0.05f);
        }
    }

    // ---- 8. Grenades: at a group, at a big one with a plasma, into cover after one that ducked, or when the gun is
    // out; never where a friend would be caught, nor too near itself.
    if (brain.throw_pending) {
        if (now > brain.throw_until_tick || dodging || (!enemy && now - brain.target_lost_tick > 90))
            brain.throw_pending = false;
        else {
            desired_yaw = brain.throw_yaw;
            desired_pitch = brain.throw_pitch;
        }
    }
    // From what the unit wants now, not the action: the controller's own state still names the old choice, and would
    // undo a change the tick after it was made.
    short desired_grenade = my_unit->unit.desired_grenade_index;
    if (!in_vehicle && !brain.throw_pending && !dodging && brain.mode == _bot_mode_fight && now >= brain.grenade_check_tick &&
        now >= brain.grenade_cooldown_tick)
    {
        brain.grenade_check_tick = now + 10;
        bool flush = !enemy && brain.target_unit != NONE && now - brain.target_lost_tick > 15 &&
            now - brain.target_lost_tick < 90;
        unit_datum *mark = enemy ? enemy : (flush ? bot_unit(brain.target_unit) : 0);
        if (mark && (ready || flush)) {
            real_point3d land = enemy ? enemy->object.position : brain.target_last_pos;
            float d = dist3(my_pos, land);
            bool big = bot_unit_is_big(mark);
            s_bot_grenade_info info;
            memset(&info, 0, sizeof(info));
            short slot = bot_pick_grenade(my_unit, big, &info);
            if (slot >= 0 && d > info.radius + 1.5f && d < 16.0f && bot_grenade_safe(land, info.radius)) {
                float chance = 0.0f;
                int crowd = bot_enemies_near(land, info.radius, my_unit->unit.team);
                const char *why = "";
                if (crowd >= 2) {
                    chance = 0.45f;
                    why = "a group";
                } else if (big && info.sticky && d < 10.0f && enemy) {
                    chance = 0.25f;
                    why = "a big one";
                } else if (flush) {
                    chance = 0.3f;
                    why = "into cover";
                } else if (desperate || (weapon && use.magazine_max > 0 && weapon->magazines[0].rounds_loaded <= 0)) {
                    chance = 0.35f;
                    why = "gun empty";
                } else if (enemy && enemy_dist > use.full) {
                    chance = 0.06f;
                    why = "out of gun range";
                }
                chance *= 1.0f + character.bold * 0.3f;
                if (chance > 0.0f && bot_rand_float() < chance) {
                    if (enemy) {
                        // Where they will be when it lands, and short of their feet for a frag to roll into them.
                        float ahead = clampf(d / info.speed, 0.2f, 0.95f) * (info.sticky ? 0.85f : 1.0f);
                        land.x += enemy->object.translational_velocity.i * ahead;
                        land.y += enemy->object.translational_velocity.j * ahead;
                    }
                    if (info.sticky) {
                        land.z += 0.45f;
                    } else {
                        float ldx = land.x - my_pos.x, ldy = land.y - my_pos.y;
                        float ld = sqrtf(ldx * ldx + ldy * ldy);
                        if (ld > 2.5f) {
                            float pull = clampf(ld * 0.12f, 0.5f, 1.2f);
                            land.x -= ldx / ld * pull;
                            land.y -= ldy / ld * pull;
                        }
                        land.z += 0.05f;
                    }
                    float gy, gp;
                    if (bot_grenade_arc(info, eye, land, my_unit_index, &gy, &gp)) {
                        brain.throw_pending = true;
                        brain.throw_until_tick = now + 20;
                        brain.throw_yaw = gy;
                        brain.throw_pitch = gp;
                        brain.grenade_slot = slot;
                        bot_log("campaign-bot: u%ld grenade at %s, %.1f away (%s)", user_index, why, d,
                            info.sticky ? "plasma" : "frag");
                    }
                }
            }
        }
    }
    if (brain.throw_pending)
        desired_grenade = brain.grenade_slot;

    const bool suppress = !boarding && !dodging && !enemy && !flank && brain.mode == _bot_mode_fight && brain.track_count > 0 &&
        brain.target_unit != NONE && now - brain.target_lost_tick <= 12 && !brain.throw_pending &&
        use.automatic && !use.explosive && campaign_flanker_moving(brain, now);
    const real_point3d &last = brain.track_pos[brain.track_head];
    if (suppress)
        campaign_look(eye, last, &desired_yaw, &desired_pitch);
    else if (!brain.throw_pending && !dodging && ((boarding && dist3(my_pos, orders.entry) < 3.0f) || assist))
        campaign_look(eye, boarding ? orders.marker : objective, &desired_yaw, &desired_pitch);

    // ---- 9. Turning: as fast as a hand does, slower when nothing is in front of it
    float max_step = skill.aim_turn_rate * dt;
    float close_frac = clampf(skill.aim_gain * dt, 0.0f, 0.9f);
    if (!(enemy && ready) && !brain.throw_pending) {
        max_step *= 0.6f; // nobody whips round to look along a corridor
        close_frac *= 0.5f;
    }
    brain.yaw = wrap_yaw(brain.yaw + clampf(angle_diff(brain.yaw, desired_yaw) * close_frac, -max_step, max_step));
    brain.pitch = clampf(brain.pitch + clampf((desired_pitch - brain.pitch) * close_frac, -max_step, max_step),
        -1.4f, 1.4f);

    // ---- 10. Fire, melee, reload, throw
    float primary = 0.0f;
    unsigned short buttons = 0;
    short rounds_loaded = weapon ? weapon->magazines[0].rounds_loaded : 0;
    short rounds_inventory = weapon ? weapon->magazines[0].rounds_inventory : 0;
    bool has_magazine = use.magazine_max > 0;
    bool dry = has_magazine && rounds_loaded <= 0;
    float heat = weapon ? weapon->heat : 0.0f;
    bool firing_wanted = false;
    if (enemy && ready && weapon && !dry && heat < 0.9f && !brain.throw_pending) {
        float radius = 0.35f;
        float cone = atan2f(radius, enemy_dist > 0.5f ? enemy_dist : 0.5f) * 1.3f + 0.015f;
        bool in_reach = enemy_dist <= use.reach;
        bool clear = !bot_friend_in_line(my_unit_index, eye, enemy->object.bounding_center, enemy_dist);
        // A blast weapon is not fired at someone in its own blast, nor into a wall at its face.
        bool blast_ok = !use.explosive || enemy_dist > use.blast + 0.5f;
        firing_wanted = in_reach && clear && blast_ok;
        if (firing_wanted && aim_err < cone) {
            if (use.automatic) {
                // Held; at the edge of its range fired in bursts, as people do.
                if (enemy_dist > use.full) {
                    if (now >= brain.burst_rest_until_tick && now >= brain.burst_until_tick) {
                        brain.burst_until_tick = now + 8 + (long)(bot_rand() % 8u);
                        brain.burst_rest_until_tick = brain.burst_until_tick + 6 + (long)(bot_rand() % 8u);
                    }
                    if (now < brain.burst_until_tick)
                        primary = 1.0f;
                } else {
                    primary = 1.0f;
                }
            } else if (now >= brain.next_tap_tick) {
                // A tap, then a person's pace to the next: no faster than the weapon fires, nor than a finger.
                primary = 1.0f;
                float interval = 1.0f / (use.rate > 0.5f ? use.rate : 2.0f);
                float finger = 0.17f + bot_rand_float() * 0.08f;
                if (interval < finger)
                    interval = finger;
                brain.next_tap_tick = now + 1 + (long)(interval / dt + 0.5f);
            }
        }
        if (primary > 0.0f)
            flags |= 1ul << 18;
    }
    if (suppress && bot_unit_alive(bot_unit(brain.target_unit)) && weapon && !dry && heat < 0.7f && dist3(eye, last) < use.reach &&
        fabsf(angle_diff(brain.yaw, desired_yaw)) < 0.06f && fabsf(brain.pitch - desired_pitch) < 0.06f &&
        bot_clear_line(eye, last, my_unit_index, NONE) && !bot_friend_in_line(my_unit_index, eye, last, dist3(eye, last))) {
        primary = 1.0f;
        flags |= 1ul << 18;
    }
    // Melee: someone in lunge reach (the game's own pick, the action context's melee target).
    if (enemy && ready && action->action_context.melee_target_unit == target && enemy_dist < 1.6f &&
        now >= brain.melee_cooldown_tick)
    {
        flags |= 1ul << 5;
        brain.melee_cooldown_tick = now + 25 + bot_react_ticks(brain, 0.0f);
    }
    // Reload: a dry gun a reaction time after it goes dry; a low one when nobody is about, or ducked behind cover.
    if (!dry) {
        brain.empty_since_tick = 0;
    } else if (brain.empty_since_tick == 0) {
        brain.empty_since_tick = now;
        brain.empty_ready_tick = now + bot_react_ticks(brain, 0.0f);
    }
    bool low = has_magazine && rounds_loaded < use.magazine_max / 2;
    bool reloading = false;
    if (weapon && rounds_inventory > 0 && now >= brain.reload_cooldown_tick &&
        ((dry && now >= brain.empty_ready_tick) || (low && !enemy && now - brain.target_lost_tick > 30) ||
            (low && brain.mode == _bot_mode_recover)))
    {
        buttons |= 1u << 2;
        flags |= 1ul << 29;
        brain.reload_cooldown_tick = now + 55;
        reloading = true;
    }
    if (now < brain.reload_cooldown_tick && brain.reload_cooldown_tick - now > 10)
        reloading = true;
    // The throw, once the arm is round to it and the grenade in hand.
    if (brain.throw_pending) {
        float err = fabsf(angle_diff(brain.yaw, brain.throw_yaw)) + fabsf(brain.pitch - brain.throw_pitch);
        if (my_unit->unit.current_grenade_index == brain.grenade_slot && err < 0.07f &&
            my_unit->unit.grenade_counts[brain.grenade_slot] > 0)
        {
            real_point3d ahead = { eye.x + cosf(brain.yaw) * 1.3f, eye.y + sinf(brain.yaw) * 1.3f,
                eye.z + sinf(brain.pitch) * 0.6f };
            if (bot_clear_line(eye, ahead, my_unit_index, NONE)) {
                flags |= 1ul << 28;
                brain.grenade_cooldown_tick = now + 120 + (long)((1.0f - character.bold) * 40.0f) + (long)(bot_rand() % 60u);
            }
            brain.throw_pending = false;
        }
    }

    // ---- 11. Weapons: change to the other when this one is out, before trading the worse one in for something
    // better, or when the other does much more at this distance; take what it came for.
    s_unit_weapon_set weapons = my_unit->unit.desired_weapon_set;
    if (arms.other_index != NONE && now >= brain.switch_cooldown_tick && !in_vehicle) {
        bool change = false;
        const char *why = "";
        float other_worth = bot_weapon_worth(object_get(arms.other_index)->definition_index, arms.other_full);
        float held_worth = weapon ? bot_weapon_worth(weapon->item.object.definition_index, arms.held_full) : 0.0f;
        if (arms.held_full <= 0.01f && arms.other_full > 0.01f) {
            change = true;
            why = "out of ammo";
        } else if (dry && rounds_inventory <= 0 && arms.other_full > 0.05f) {
            change = true;
            why = "out of ammo";
        } else if (brain.mode == _bot_mode_supply && brain.item_kind == _bot_item_weapon && brain.item_object != NONE &&
            dist3(my_pos, brain.item_pos) < 4.0f && other_worth < held_worth)
        {
            change = true; // the worse of the two is the one that goes
            why = "to trade it in";
        } else if (enemy && ready && enemy_dist > 3.0f) {
            s_bot_weapon other_use;
            bot_weapon_read(object_get(arms.other_index)->definition_index, &other_use);
            bool mine_reaches = enemy_dist <= use.full;
            bool theirs_reaches = enemy_dist <= other_use.full;
            if (!mine_reaches && theirs_reaches && arms.other_full > 0.15f && !(use.explosive && !other_use.explosive)) {
                change = true;
                why = "for the distance";
            }
        }
        if (change) {
            weapons.weapon_indices[0] = (signed char)arms.other_slot;
            weapons.weapon_indices[1] = -1;
            brain.switch_cooldown_tick = now + 75;
            bot_log("campaign-bot: u%ld changes weapon (%s)", user_index, why);
        }
    }
    // Wait for the matching weapon or equipment prompt before holding Action.
    if (!boarding && !assist && brain.mode == _bot_mode_supply && brain.item_object != NONE &&
        (brain.item_kind == _bot_item_weapon || brain.item_kind == _bot_item_equipment)) {
        const s_player_interaction &prompt = action->action_context.interaction;
        bool offered = prompt.object_index == brain.item_object && (brain.item_kind == _bot_item_equipment ?
            prompt.type == 2 && my_unit->unit.equipment_object_index == NONE : prompt.type == 1 || prompt.type == 9);
        if (offered) {
            if (brain.prompt_object != prompt.object_index) {
                brain.prompt_object = prompt.object_index;
                brain.prompt_seen_tick = now + bot_react_ticks(brain, 100.0f);
            }
            if (now >= brain.prompt_seen_tick && now >= brain.pickup_cooldown_tick && now >= brain.switch_cooldown_tick - 45) {
                buttons |= 1u << 1;
                brain.pickup_cooldown_tick = now + 45;
                bot_log("campaign-bot: u%ld picks up %ld", user_index, brain.item_object & 0xffff);
            }
        } else {
            brain.prompt_object = NONE;
        }
        // Gone into its hands (or someone else's): done.
        object_datum *item = bot_object(brain.item_object);
        if (!item || item->parent_object_index != NONE) {
            brain.item_object = NONE;
            brain.mode_tick = now;
        }
    } else if (brain.mode == _bot_mode_supply && brain.item_object != NONE && dist3(my_pos, brain.item_pos) < 0.6f &&
        now - brain.mode_tick > 30)
    {
        // Walked over it and it is still there (full up already): leave it be.
        object_datum *item = bot_object(brain.item_object);
        if (item && item->parent_object_index == NONE && dist3(item->position, brain.item_pos) < 0.5f)
            bot_item_skip(brain);
        else
            brain.item_object = NONE;
    }

    // ---- 12. Footwork at the post: duck behind its cover to reload, recharge or wait for a shot; up to shoot.
    if (at_post && brain.post_cover != _bot_cover_open && !dodging && move_speed < 0.5f) {
        bool duck;
        if (brain.mode == _bot_mode_recover)
            duck = true;
        else if (brain.mode == _bot_mode_fight)
            duck = reloading || brain.throw_pending ? false : (!ready || reloading || shield < 0.35f || heat > 0.85f);
        else
            duck = brain.post_cover == _bot_cover_peek && character.patient + character.flair > 0.3f;
        if (reloading && brain.mode == _bot_mode_fight)
            duck = true;
        if (brain.throw_pending)
            duck = false;
        // Not up and down every tick: a person holds each a moment.
        if (duck != brain.crouch && now - brain.crouch_change_tick > 9) {
            brain.crouch = duck;
            brain.crouch_change_tick = now;
        }
    } else if (brain.crouch && now - brain.crouch_change_tick > 9) {
        brain.crouch = false;
        brain.crouch_change_tick = now;
    }
    if (brain.crouch)
        flags |= 1ul << 0;

    const bool can_interact = !dodging && !brain.throw_pending && !buttons && !(flags & (1ul << 28));
    if (!can_interact || !assist || boarding)
        orders.device.current = NONE;
    if (can_interact) {
        const s_player_interaction &prompt = action->action_context.interaction;
        const unit_datum *board_target = prompt.type == 8 ? bot_unit(prompt.object_index) : 0;
        if (board_target && shield > 0.4f && bot_is_enemy_team(my_unit->unit.team, board_target->unit.team))
            buttons |= 1u << 1;
        else if (!enemy && prompt.type == 10 && orders.vehicle != NONE && prompt.object_index == orders.vehicle &&
            now % 30 == 0)
            buttons |= (1u << 0) | (1u << 2);
        else if (boarding && campaign_enter_prompt(prompt.type, prompt.object_index, prompt.seat_index,
            orders.seat_unit, orders.seat))
            buttons |= 1u << 1;
        else if (assist && !boarding && campaign_device(orders, prompt, objective, now))
            buttons |= 1u << 1;
        else if (!boarding && !assist && !reloading && !primary && now >= orders.equipment_tick &&
            campaign_deploy(my_unit, ready ? enemy : 0, brain, eye, fight_on,
                has_goal && goal.z > my_pos.z + 1.0f && brain.unstick_until_tick > now)) {
            flags |= 1ul << 4;
            orders.equipment_tick = now + 45;
        }
    }
    // ---- 13. The action
    float forward = 0.0f, left = 0.0f;
    bot_stick(brain.yaw, move_dir, move_speed, &forward, &left);
    action->unit_valid = 1;
    action->unit_flags = (unsigned char)(my_unit->unit.unit_input_flags & 0xFu);
    // The action's yaw is 0..2pi, as the controller's is: the lockstep packs it for that range, and a value outside
    // it spills into the buttons packed before it (every button down: a cinematic skip, a reload...).
    float yaw = brain.yaw;
    while (yaw < 0.0f)
        yaw += 2.0f * k_bot_pi;
    while (yaw >= 2.0f * k_bot_pi)
        yaw -= 2.0f * k_bot_pi;
    action->facing.yaw = yaw;
    action->facing.pitch = clampf(brain.pitch, -1.48f, 1.48f);
    action->move.x = clampf(forward, -1.0f, 1.0f);
    action->move.y = clampf(left, -1.0f, 1.0f);
    action->primary = primary;
    action->secondary = 0.0f;
    action->flags = flags;
    action->action_flags = buttons;
    action->weapons = weapons;
    if (desired_grenade >= 0 && desired_grenade < 4 && my_unit->unit.grenade_counts[desired_grenade] > 0)
        action->grenade = desired_grenade;
    action->velocity_exceeds_motion_tracker_threshold = move_speed > 0.5f;
    // The game's aim assist, for where the bot looks, as any player has it.
    bot_aim_assist(user_index, player_index, action->facing.yaw, action->facing.pitch, action->zoom, &action->aim_assist);
    (void)firing_wanted;
}

// The parts of an action the bot decides: the sticks, the triggers, the buttons, its weapon and grenade, and the
// aim assist worked out for where it looks.
static void bot_apply_controls(const player_action &from, player_action *to)
{
    to->unit_valid = from.unit_valid;
    to->unit_flags = from.unit_flags;
    to->facing = from.facing;
    to->move = from.move;
    to->primary = from.primary;
    to->secondary = from.secondary;
    to->extra_short = from.extra_short;
    to->zoom = from.zoom;
    to->flags = from.flags;
    to->action_flags = from.action_flags;
    to->weapons = from.weapons;
    to->grenade = from.grenade;
    to->aim_assist = from.aim_assist;
    to->velocity_exceeds_motion_tracker_threshold = from.velocity_exceeds_motion_tracker_threshold;
}

extern "C" void port_campaign_bot_action(long user_index, long player_index, player_action *action)
{
    if (user_index < 0 || user_index >= 4 || player_index == NONE || !game_is_campaign() ||
        tls_game_globals()->options.game_playback != 0)
        return;
    s_bot_brain &brain = g_brains[user_index];
    const long now = game_time_get();
    // A checkpoint revert can reuse unit indices and move the clock backwards.
    if (now < g_world_tick || global_scenario != g_posts_scenario) {
        memset(g_brains, 0, sizeof(g_brains));
        g_sighting_count = 0;
        g_hazard_tick = g_world_tick = -1;
        g_item_tick = -1000;
        g_posts_scenario = 0;
    }
    if (brain.active && brain.last_tick == now) {
        // Once a tick: the frames in between give the same sticks and buttons again. Only those: the rest of the
        // action (its commands, context) is this frame's own.
        if (brain.unit_index != NONE)
            bot_apply_controls(brain.action, action);
        return;
    }
    bot_think(user_index, player_index, action);
    brain.last_tick = now;
    brain.action = *action;
}
