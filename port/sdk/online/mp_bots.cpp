// port/sdk/online/mp_bots.cpp: Native host-simulated Halo 3 multiplayer bots, named like players.
//
// Runs directly inside the match host (zero external server cost/bandwidth, zero bot latency, works in every
// Matchmaking playlist and Custom Games, and replicates cleanly to all connected human clients through Halo 3's
// standard distributed simulation).
//
// Architecture:
//   1. Virtual Bot Peers: each bot occupies 1 peer slot + 1 player slot on the host (peer_user_index = 0,
//      controller_index = 0) with an unmistakable virtual MAC (02:B0:75:48:33:xx), player identifier
//      (B0:75:48:33:00:00:slot:gen), and Live-format XUID (0x0009B07000000000 + id). Because every bot is its own
//      solo party of size 1, Halo 3's team picker balances teams cleanly in every playlist.
//   2. Matchmaking & Custom Games Lifecycle:
//      - Matchmaking: respects Start Menu > Settings > Network > Bot Backfill (Normal / Delay 45s /
//        Humans Only). Searches for real humans first, backfills empty slots with bots, automatically
//        drops a bot whenever a real human joins, never lets a bot become host, and never lets bots block vetoes.
//      - Custom Games: respects Start Menu > Settings > Network > Custom Game Bots (0..15) when hosting a
//        multiplayer Custom Games lobby, automatically balancing teams.
//   3. In-Game 3D Bot AI (30 Hz on authority):
//      - Auto-builds a live 3D waypoint graph on any map from scenario starting locations, placed weapons/items,
//        and live player trails. Links are one-way and tested with collision rays for walls at body width and for
//        the floor height along the line (so a ledge can be dropped off but not walked up), then followed by BFS.
//      - Baked-in per-bot skill profiles (no user difficulty setting): four tiers close together, all at
//        experienced-player level (tightening further in Ranked playlists). Aim is human rather than perfect:
//        a reaction time before responding to a new enemy, and tracking from a slightly old read of the target
//        so strafe reversals cause misses. Plus weapon-aware shot leading, shield-break headshot shift,
//        burst discipline, combat strafing/crouch-strafing/jump-shots, melee finishers, sword/hammer lunges, smart
//        grenades, equipment use, reloads, weapon swaps, weapon pickups, teammate support, and full objective play
//        (CTF, Oddball, KOTH, Territories, Assault, Infection, VIP, Juggernaut, Slayer).
#include "mp_bots.h"
#include "../../../include/main/port_diagnostics.h"
#include "networking/logic/port_matchmaking_search.h"
#include "networking/logic/logic_matchmaking_composition_types.h"
#include "networking/logic/logic_matchmaking_composition_data_types.h"
#include "networking/logic/logic_matchmaking_composition.h"

#include <math.h>
#include <string.h>

#include "cseries/cseries.h"
#include "cseries/crt_xdk.h"
#include "math/real_math_types.h"
#include "memory/data.h"
#include "memory/data_absolute_index.h"
#include "memory/tls_globals.h"
#include "game/game_globals_storage.h"
#include "game/game_time_access.h"
#include "game/game_time_types.h"
#include "game/game_types.h"
#include "game/game_variant.h"
#include "game/hopper_configuration.h"
#include "game/multiplayer_game_hopper.h"
#include "game/multiplayer_game_hopper_globals.h"
#include "game/player_configuration.h"
#include "game/player_identifier_types.h"
#include "game/player_types.h"
#include "game/players.h"
#include "game/players_globals.h"
#include "game/player_mapping_globals.h"
#include "game/player_mapping_types.h"
#include "game/game_engine_globals.h"
#include "game/game_engine_scoring_globals.h"
#include "game/game_engine_king_globals.h"
#include "game/game_engine_territories_types.h"
#include "game/game_engine_team.h"
#include "game/game_engine.h"
#include "game/game_engine_variant.h"
#include "game/game_engine_area_set_types.h"
#include "game/game_engine_ctf_variant.h"
#include "game/game_engine_spawn_influencer.h"
#include "game/multiplayer_constants.h"
#include "game/game_engine_assault_variant.h"
#include "game/game_engine_assault_globals.h"
#include "game/game_engine_territories_variant.h"
#include "game/game_engine_vip_types.h"
#include "game/game_engine_vip_variant.h"
#include "game/game_engine_vip_globals.h"
#include "game/game_engine_juggernaut_types.h"
#include "game/game_engine_juggernaut_variant.h"
#include "game/game_engine_infection_globals.h"
#include "game/game_engine_infection_variant.h"
#include "game/game_engine_king_variant.h"
#include "game/game_engine_oddball_variant.h"
#include "game/game_variant_inline.h"
#include "tag_files/tag_groups.h"
#include "items/projectile_definitions.h"
#include "items/projectile_material_response_definitions.h"
#include "items/weapon_definitions.h"
#include "items/projectiles.h"
#include "objects/damage_effect_definitions.h"
#include "game/game_state_accessors.h"
#include "interface/user_interface_session.h"
#include "networking/logic/network_session_interface.h"
#include "interface/user_interface_matchmaking.h"
#include "interface/gui_pregame_setup_manager.h"
#include "interface/gui_pregame_setup_dependencies.h"
#include "interface/user_interface_session_game_setup.h"
#include "game/map_variant.h"
#include "game/game_options.h"
#include "interface/gui_game_mode_types.h"
#include "objects/object_datum.h"
#include "objects/object_types.h"
#include "objects/objects.h"
#include "units/unit_types.h"
#include "units/motor_program_state.h"
#include "units/units.h"
#include "objects/object_placement.h"
#include "units/unit_definitions.h"
#include "units/unit_seat.h"
#include "units/unit_seat_source.h"
#include "units/vehicles.h"
#include "units/vehicle_definitions.h"
#include "units/vehicle_alien_scout_definitions.h"
#include "scenario/scenario_trigger_volumes.h"
#include "objects/object_soft_ceiling_queries.h"
#include "items/equipment.h"
#include "items/equipment_definitions.h"
#include "objects/crate_definitions.h"
#include "interface/chud/chud_scripting_globals_types.h"
#include "interface/chud/chud_user_data_types.h" // (the HUD line a bot answers an order with)
#include "motor/player_equipment_action_state.h"
#include "physics/physics_constants_globals.h"

// The game's own motion tracker test and radar jammer fields (see the motion tracker section below).
bool object_velocity_exceeds_threshold(long object_index);
extern "C" long chud_find_slot_containing_point(s_equipment_slot *slots, const real_point3d *point, bool use_alternate_radius);
extern "C" {
extern __declspec(thread) chud_scripting_globals_tls *g_chud_scripting_globals;
}
#include "ai/weapon_datum_types.h"
#include "items/weapons.h"
#include "items/hit_evidence.h"
#include "physics/collision_test_vector.h"
#include "physics/collision_sphere_queries.h"
#include "physics/collision_types.h"
#include "physics/collision_result_types.h"
#include "physics/physics_constants_globals.h"
#include "objects/object_definitions.h"
#include "objects/object_markers_inline.h"
#include "objects/multiplayer_game_objects.h"
#include "models/model_types.h"
#include "physics/physics_model_definition_types.h"
#include "physics/havok_component.h"
#include "physics/havok_component_class.h"
#include "units/biped_definitions.h"
#include "game/game_globals.h"
#include "game/player_information_definition.h"
#include "objects/multiplayer_object_types.h"
#include "scenario/scenario.h"
#include "scenario/scenario_tag.h"
#include "scenario/scenario_player_starting_location.h"
#include "simulation/player_action.h"
#include "game/aim_assist.h"
#include "camera/first_person_camera.h"
#include "networking/transport/transport_security.h"
#include "networking/session/network_session_peer_state_types.h"
#include "networking/session/network_session_membership.h"
#include "networking/session/network_session_parameters.h"
#include "networking/session/network_session.h"
#include "networking/logic/life_cycle/life_cycle_globals_types.h"
#include "networking/network_time_types.h"
#include "scenario/scenario_access.h"
#include "structures/structure_bsp_tag.h"
#include "ai/pathfinding_data.h"
#include "../kernel/storage.h"
#include "bot_commands.h"     // spoken squad commands (mp_bots_orders.inl)
#include "../xhv/bot_voice.h" // ... heard by the microphone

extern "C" {
int port_config_bot_backfill(void);
int port_config_custom_bots(void);
PORT_MS_ABI unsigned port_config_bot_telemetry_epoch(void);
PORT_MS_ABI int port_config_bot_telemetry(void);
PORT_MS_ABI int port_config_bot_voice(void);
PORT_MS_ABI int port_config_bot_voice_feedback(void);
PORT_MS_ABI unsigned int port_input_function_presses(int number);
char *getenv(const char *name);
void port_write_error(const char *text);
// live.h (cross-play & community bot telemetry)
PORT_MS_ABI int port_live_players_other_port(const unsigned long long *xuids, unsigned int count);
PORT_MS_ABI void port_live_session_bots(const unsigned char xnkid[8], unsigned int count);
PORT_MS_ABI void port_live_bot_telemetry_upload(const char *json, unsigned int len);
PORT_MS_ABI void port_live_bot_recording_upload(long map_id, unsigned long layout_hash, long engine, long started,
    int chunk_count, int duration_sec, int delete_after, int evidence);
}

char *csnzprintf(char *buffer, unsigned int size, const char *format, ...);

// ============================================================================================================
// Constants & Virtual Bot Identity
// ============================================================================================================

namespace {

static const unsigned char k_bot_mac_magic[5] = { 0x02, 0xB0, 0x75, 0x48, 0x33 };
static const unsigned char k_bot_pid_magic[4] = { 0xB0, 0x75, 0x48, 0x33 };
static const unsigned __int64 k_bot_xuid_base = 0x0009B07000000000ULL;
static const unsigned __int64 k_bot_xuid_mask = 0xFFFFFFFFFFFF0000ULL;

static const float k_pi = 3.14159265358979323846f;
static const float k_two_pi = 6.28318530717958647692f;
static const float k_half_pi = 1.57079632679489661923f;

// The bots' profiles (mp_bots_personas.inl): a made-up gamertag, service tag, look and baked-in natural skill tier
// (0=Casual, 1=Solid, 2=Competitive, 3=Ace) each, so matches feel naturally varied like a real Halo 3 lobby
// without any user-selectable difficulty toggle.
struct s_bot_persona {
    const char *name;
    const char *tag;
    unsigned char skill_tier; // 0..3 baked-in natural skill
    unsigned char model;      // 0 = Spartan, 1 = Elite
    unsigned char helmet;
    unsigned char shoulder_l;
    unsigned char shoulder_r;
    unsigned char chest;
    unsigned char primary_color;
    unsigned char secondary_color;
    unsigned char tertiary_color;
    unsigned char emblem_fg;
    unsigned char emblem_bg;
};

#include "mp_bots_personas.inl"
static const int k_bot_persona_count = (int)(sizeof(k_bot_personas) / sizeof(k_bot_personas[0]));

// Deterministic fast PRNG (xorshift32).
static unsigned int g_bot_rng = 0x4833B075u;

static unsigned int bot_rand(void)
{
    unsigned int x = g_bot_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_bot_rng = x ? x : 0xA511E9B3u;
    return g_bot_rng;
}

static float bot_rand_float(void)
{
    return (float)(bot_rand() & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

static float bot_rand_signed(void)
{
    return bot_rand_float() * 2.0f - 1.0f;
}

static bool bot_log_enabled(void)
{
    static int checked = -1;
    if (checked == -1) {
        const char *v = getenv("HALO3_BOT_LOG");
        const char *v2 = getenv("HALO3_NET_LOG");
        checked = ((v && v[0] && v[0] != '0') || (v2 && v2[0] && v2[0] != '0')) ? 1 : 0;
    }
    return checked != 0;
}

static void bot_log(const char *msg)
{
    if (bot_log_enabled())
        port_write_error(msg);
}

static unsigned long bot_time_ms(void)
{
    if (g_network_time_globals.enabled)
        return g_network_time_globals.time;
    return GetTickCount();
}

static void copy_ascii_to_wchar(wchar_t *dst, int dst_cap, const char *src)
{
    int i = 0;
    while (i < dst_cap - 1 && src[i] != 0) {
        dst[i] = (wchar_t)(unsigned char)src[i];
        i++;
    }
    dst[i] = 0;
}

// A bot's gamertag: its profile's name as it is, with no mark that it is a bot (the missing Bungie.net mark tells).
static void format_bot_gamertag(wchar_t out[16], const char *base_name)
{
    int i = 0;
    for (int c = 0; base_name[c] != 0 && i < 15; c++)
        out[i++] = (wchar_t)(unsigned char)base_name[c];
    out[i] = 0;
}

static bool wchar_eq_ci(const wchar_t *a, const wchar_t *b)
{
    for (int i = 0; i < 16; i++) {
        wchar_t ca = a[i], cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = (wchar_t)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (wchar_t)(cb - 'A' + 'a');
        if (ca != cb)
            return false;
        if (ca == 0)
            return true;
    }
    return true;
}

// ============================================================================================================
// Part A: Virtual Bot Peer Management (Matchmaking & Custom Games)
// ============================================================================================================

static unsigned char g_bot_generation = 1;
static unsigned long g_last_backfill_add_ms = 0;
static unsigned long g_last_custom_sync_ms = 0;
static unsigned long g_sim_lobby_seen_ms = 0;       // simulation runs: last time the Custom Games lobby was idle
static unsigned long g_sim_lobby_full_since_ms = 0; // ... and since when it has had all of its bots

static void make_virtual_bot_address(unsigned char bot_slot, s_transport_secure_address *out)
{
    memset(out, 0, sizeof(*out));
    // Loopback-style IPv4 so nothing ever tries to route to a real internet IP.
    out->ina[0] = 127;
    out->ina[1] = 0;
    out->ina[2] = 176;
    out->ina[3] = bot_slot;
    out->ina_online[0] = 127;
    out->ina_online[1] = 0;
    out->ina_online[2] = 176;
    out->ina_online[3] = bot_slot;
    unsigned short port = (unsigned short)(3100 + bot_slot);
    out->port_online[0] = (unsigned char)(port & 0xFF);
    out->port_online[1] = (unsigned char)((port >> 8) & 0xFF);
    memcpy(out->identifier, k_bot_mac_magic, 5);
    out->identifier[5] = bot_slot;
    // Distinct online token bytes.
    memcpy(out->ab_online, k_bot_mac_magic, 5);
    out->ab_online[5] = bot_slot;
    out->ab_online[6] = g_bot_generation;
}

static void make_virtual_bot_player_id(unsigned char bot_slot, unsigned char persona_index, s_player_identifier *out)
{
    out->data[0] = k_bot_pid_magic[0];
    out->data[1] = k_bot_pid_magic[1];
    out->data[2] = k_bot_pid_magic[2];
    out->data[3] = k_bot_pid_magic[3];
    out->data[4] = persona_index;
    out->data[5] = 0;
    out->data[6] = bot_slot;
    out->data[7] = g_bot_generation;
}

static int pick_unused_persona(const c_network_session_membership *membership)
{
    int start = (int)(bot_rand() % (unsigned int)k_bot_persona_count);
    for (int offset = 0; offset < k_bot_persona_count; offset++) {
        int idx = (start + offset) % k_bot_persona_count;
        wchar_t candidate[16];
        format_bot_gamertag(candidate, k_bot_personas[idx].name);
        bool used = false;
        for (long p = membership->get_first_player(); p != -1; p = membership->get_next_player(p)) {
            const s_network_session_player *pl = membership->get_player(p);
            if (pl && wchar_eq_ci(pl->configuration.client.name, candidate)) {
                used = true;
                break;
            }
        }
        if (!used)
            return idx;
    }
    return start;
}

static int count_virtual_bot_peers(const c_network_session_membership *membership)
{
    int count = 0;
    for (long p = membership->get_first_peer(); p != -1; p = membership->get_next_peer(p)) {
        if (port_is_virtual_bot_address(&membership->get_peer(p)->secure_address))
            count++;
    }
    return count;
}

static int count_human_players(const c_network_session_membership *membership)
{
    int count = 0;
    for (long pl = membership->get_first_player(); pl != -1; pl = membership->get_next_player(pl)) {
        const s_network_session_player *player = membership->get_player(pl);
        if (player && !port_is_virtual_bot_player_id(&player->identifier))
            count++;
    }
    return count;
}

// Cross-play: whether a real player of this lobby plays another port's game, which does not know how to play with
// these bots (they are players with made-up addresses it can never reach): 1 yes, 0 no, -1 not known yet (the
// server is being asked; ask again on a later frame). No bots go into such a lobby.
static bool bot_sim_enabled(void);
static int lobby_has_other_port_player(const c_network_session_membership *membership)
{
    unsigned long long xuids[16];
    unsigned int n = 0;
    for (long pl = membership->get_first_player(); pl != -1 && n < 16; pl = membership->get_next_player(pl)) {
        const s_network_session_player *player = membership->get_player(pl);
        if (!player || port_is_virtual_bot_player_id(&player->identifier))
            continue;
        const unsigned long long xuid = membership->get_player_xuid(pl);
        if (xuid != 0)
            xuids[n++] = xuid;
    }
    // (A simulation runs offline, where nobody can be on another port and the server is never asked.)
    if (n == 0 || bot_sim_enabled())
        return 0;
    return port_live_players_other_port(xuids, n);
}

// Cross-play: the server is told how many bots the host's matchmaking lobby has, whenever that changes, so other
// ports' searches pass it by.
static void report_lobby_bots(c_network_session *session, const c_network_session_membership *membership)
{
    static unsigned char reported_id[8];
    static int reported = -1;
    s_transport_secure_identifier id;
    if (!session->get_session_id(&id))
        return;
    const int bots = count_virtual_bot_peers(membership);
    if (bots == reported && memcmp(reported_id, id.key_identifier, 8) == 0)
        return;
    memcpy(reported_id, id.key_identifier, 8);
    reported = bots;
    port_live_session_bots(id.key_identifier, (unsigned int)bots);
}

static void sync_virtual_bot_peer_properties(c_network_session *session)
{
    if (!session || !session->is_host() || !session->established())
        return;
    c_network_session_membership *membership = session->get_session_membership_for_update();
    if (!membership || !membership->has_membership())
        return;
    long host_peer_index = membership->local_peer_index();
    if (host_peer_index < 0 || !membership->is_peer_valid(host_peer_index))
        return;
    const s_network_session_peer *host_peer = membership->get_peer(host_peer_index);
    unsigned short valid_peer_mask = (unsigned short)(membership->get_peer_valid_mask() & 0xFFFFu);
    bool any_changed = false;

    for (long peer_index = membership->get_first_peer(); peer_index != -1; peer_index = membership->get_next_peer(peer_index)) {
        s_network_session_peer *peer = membership->get_peer(peer_index);
        if (!port_is_virtual_bot_address(&peer->secure_address))
            continue;

        s_network_session_peer_properties desired = peer->properties;
        desired.map_content_mask = host_peer->properties.map_content_mask;
        desired.map_id = host_peer->properties.map_id;
        desired.map_status = host_peer->properties.map_status;
        desired.map_progress = host_peer->properties.map_progress;
        desired.hopper_identifier = host_peer->properties.hopper_identifier;
        desired.hopper_error = 0;
        desired.has_gamestate_bonus = host_peer->properties.has_gamestate_bonus;
        desired.upstream_bandwidth = 0xA00000;
        desired.downstream_bandwidth = 0xA00000;
        desired.is_peer_flagged = false;
        desired.nat_type = 1; // Open
        desired.connection_quality = 100;
        desired.connectivity_badness = 0;
        desired.host_badness = 100; // Worst host badness as belt-and-suspenders
        desired.connectivity.peer_connectivity_mask = valid_peer_mask;
        desired.connectivity.peer_probe_mask = valid_peer_mask;
        desired.connectivity.latency_minimum_msec = 1;
        desired.connectivity.latency_average_msec = 1;
        desired.connectivity.latency_maximum_msec = 1;
        desired.language = host_peer->properties.language;
        desired.determinism_version = host_peer->properties.determinism_version;
        desired.determinism_compatible_version = host_peer->properties.determinism_compatible_version;
        desired.status_flags = host_peer->properties.status_flags;

        if (peer->connection_state != (e_network_session_peer_state)8) {
            peer->connection_state = (e_network_session_peer_state)8;
            any_changed = true;
        }
        if (memcmp(&peer->properties, &desired, sizeof(desired)) != 0) {
            peer->properties = desired;
            any_changed = true;
        }
    }

    if (any_changed)
        membership->increment_update();
}

// Custom Games team games: the bots make up the numbers, so they are the ones who move to keep the sides even.
// The lobby's own team assignment (network_session_update_team_assignments) only places a player once, and while the
// lobby is on a free-for-all game type every player's team is just their player number, so nothing a bot is given
// when it joins can be trusted once the host switches to a team game or changes sides. Run from the lobby idle tick:
// people stay where they chose to be, the teams in play are the ones people are on (two at least), and bots are moved,
// as few as possible, until no team in play is more than one player bigger than another.
static void balance_custom_bot_teams(c_network_session *session, const c_game_variant *variant)
{
    if (!variant || (unsigned long)variant->engine_type >= k_game_engine_type_count || !variant->has_teams())
        return;
    const c_network_session_membership *membership = session->get_session_membership();
    if (!membership || !membership->has_membership())
        return;
    long host_peer_index = membership->local_peer_index();
    if (host_peer_index < 0 || !membership->is_peer_valid(host_peer_index))
        return;
    long max_teams = game_engine_variant_get_maximum_team_count(
        variant, (e_map_id)membership->get_peer(host_peer_index)->properties.map_id);
    if (max_teams > 8)
        max_teams = 8;
    if (max_teams < 2)
        return;

    long size[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
    bool in_play[8] = { false, false, false, false, false, false, false, false };
    long bot_players[16];
    long bot_team[16];
    long bot_count = 0;
    long teams_in_play = 0;
    for (long pl = membership->get_first_player(); pl != -1; pl = membership->get_next_player(pl)) {
        const s_network_session_player *player = membership->get_player(pl);
        if (!player)
            continue;
        long team = player->configuration.host.team_index;
        if (port_is_virtual_bot_player_id(&player->identifier)) {
            if (bot_count < 16) {
                bot_players[bot_count] = pl;
                bot_team[bot_count] = team;
                bot_count++;
            }
            continue;
        }
        if (team < 0 || team >= max_teams)
            return; // the lobby has not placed this person yet; it will, and this runs again
        if (!in_play[team]) {
            in_play[team] = true;
            teams_in_play++;
        }
        size[team]++;
    }
    if (bot_count == 0)
        return;
    for (long team = 0; team < max_teams && teams_in_play < 2; team++) {
        if (!in_play[team]) {
            in_play[team] = true;
            teams_in_play++;
        }
    }

    bool changed = false;
    for (long b = 0; b < bot_count; b++) {
        if (bot_team[b] >= 0 && bot_team[b] < max_teams && in_play[bot_team[b]])
            size[bot_team[b]]++;
        else
            bot_team[b] = -1;
    }
    for (long b = 0; b < bot_count; b++) {
        if (bot_team[b] != -1)
            continue;
        long smallest = -1;
        for (long team = 0; team < max_teams; team++) {
            if (in_play[team] && (smallest < 0 || size[team] < size[smallest]))
                smallest = team;
        }
        bot_team[b] = smallest;
        size[smallest]++;
        changed = true;
    }
    for (long pass = 0; pass < 16; pass++) {
        long smallest = -1;
        long largest = -1; // the biggest team that has a bot to give
        for (long team = 0; team < max_teams; team++) {
            if (!in_play[team])
                continue;
            if (smallest < 0 || size[team] < size[smallest])
                smallest = team;
            bool has_bot = false;
            for (long b = 0; b < bot_count; b++)
                has_bot = has_bot || bot_team[b] == team;
            if (has_bot && (largest < 0 || size[team] > size[largest]))
                largest = team;
        }
        if (smallest < 0 || largest < 0 || size[largest] - size[smallest] <= 1)
            break;
        for (long b = bot_count - 1; b >= 0; b--) {
            if (bot_team[b] == largest) {
                bot_team[b] = smallest;
                break;
            }
        }
        size[largest]--;
        size[smallest]++;
        changed = true;
    }
    if (!changed)
        return;

    c_network_session_membership *update = session->get_session_membership_for_update();
    if (!update || !update->has_membership())
        return;
    for (long b = 0; b < bot_count; b++) {
        s_network_session_player *player = update->get_player(bot_players[b]);
        if (!player)
            continue;
        // all three: what the bot "asked for", what the lobby granted, and the team it is on
        player->configuration.client.desired_team_index = (signed char)bot_team[b];
        player->configuration.host.user_team_index = bot_team[b];
        player->configuration.host.team_index = bot_team[b];
    }
    update->increment_update();
    if (bot_log_enabled()) {
        char line[96];
        csnzprintf(line, sizeof(line), "mp-bots: teams evened (%ld %ld %ld %ld)\n", size[0], size[1], size[2], size[3]);
        bot_log(line);
    }
}

#include "mp_bots_profiles.inl"

static bool add_virtual_bot_peer(c_network_session *session, unsigned __int64 forced_party_nonce, bool assign_custom_team)
{
    if (!session || !session->is_host() || !session->established())
        return false;
    c_network_session_membership *membership = session->get_session_membership_for_update();
    if (!membership || !membership->has_membership())
        return false;
    if (membership->get_peer_count() >= 16 || membership->get_player_count() >= 16)
        return false;

    // Find a free peer slot.
    long free_peer = -1;
    for (long i = 0; i < 16; i++) {
        if (!membership->is_peer_valid(i)) {
            free_peer = i;
            break;
        }
    }
    if (free_peer < 0)
        return false;

    // Pick a unique bot_slot (1..250) not currently used by any peer in this session.
    unsigned char bot_slot = 0;
    for (unsigned char candidate = 1; candidate <= 250; candidate++) {
        bool in_use = false;
        for (long p = membership->get_first_peer(); p != -1; p = membership->get_next_peer(p)) {
            const s_transport_secure_address *addr = membership->get_peer_address(p);
            if (port_is_virtual_bot_address(addr) && addr->identifier[5] == candidate) {
                in_use = true;
                break;
            }
        }
        if (!in_use) {
            bot_slot = candidate;
            break;
        }
    }
    if (bot_slot == 0)
        return false;

    s_transport_secure_address bot_addr;
    make_virtual_bot_address(bot_slot, &bot_addr);

    unsigned __int64 join_nonce = ((unsigned __int64)0xB0754833u << 32) | ((unsigned __int64)bot_slot << 16) | (unsigned __int64)(bot_rand() & 0xFFFFu);
    unsigned __int64 party_nonce = forced_party_nonce ? forced_party_nonce : join_nonce;

    long host_peer_index = membership->local_peer_index();
    if ((unsigned long)host_peer_index >= 16 || !membership->is_peer_valid(host_peer_index))
        return false;
    const s_network_session_peer *host_peer = membership->get_peer(host_peer_index);
    const long local_player = port_bot_host_player(host_peer->user_player_indices, membership->get_player_valid_mask());
    if (assign_custom_team && local_player == -1)
        return false; // local player registration can trail the switch to Custom Games
    long peer_version = host_peer->peer_version;

    // Note: c_network_session_membership::add_peer takes (join_nonce, party_nonce) and stores them as
    // peer->party_nonce = arg4, peer->join_nonce = arg5! Pass party_nonce first so peer->party_nonce matches.
    if (!membership->add_peer(free_peer, (e_network_session_peer_state)8, peer_version, &bot_addr, party_nonce, join_nonce))
        return false;

    int persona_idx = bot_profile_pick_persona(membership); // near the lobby's people's rating (mp_bots_profiles.inl)
    const s_bot_persona &persona = k_bot_personas[persona_idx];

    s_player_identifier pid;
    make_virtual_bot_player_id(bot_slot, (unsigned char)persona_idx, &pid);

    unsigned __int64 xuid = bot_profile_xuid(persona_idx); // the same in every match: its statistics follow it
    bool is_online = (session->m_session_class == _network_session_class_xbox_live);
    const s_network_session_player *host_player = local_player >= 0 ? membership->get_player(local_player) : 0;

    // Start from the host player's client configuration so all capability/permission flags match Halo 3's checks
    // (note the decompiled field names: online=is-silver-or-gold-live, silver=is-online-enabled,
    //  is_content_creator=controller-connected/error-62, guest=has-beta/UGC-permissions, bot=has-external-storage).
    s_player_configuration_from_client cfg;
    if (host_player) {
        cfg = host_player->configuration.client;
    } else {
        memset(&cfg, 0, sizeof(cfg));
        cfg.hopper_access_flags = 0xFF;
        cfg.global_statistics.valid = true;
        cfg.global_statistics.highest_skill = 10;
        cfg.hopper_statistics.valid = true;
        cfg.hopper_statistics.old_skill = 10;
    }

    // Override bot-specific identity & safe capability flags.
    memset(cfg.name, 0, sizeof(cfg.name));
    format_bot_gamertag(cfg.name, persona.name);
    cfg.xuid = xuid;
    cfg.online = host_player ? host_player->configuration.client.online : is_online;
    cfg.silver = host_player ? host_player->configuration.client.silver : is_online;
    cfg.is_content_creator = true; // Must be true or pre-game thinks controller is disconnected (error 62)
    cfg.guest = true;              // has-beta-permissions / UGC allowed (needed for custom Forge maps like New Foundry)
    cfg.bot = true;                // has-external-storage
    cfg.ready = false;             // desires-veto: bots never vote to veto
    cfg.desires_rematch = false;
    cfg.is_griefer = false;
    cfg.cheat_flags = 0;
    cfg.player_flags = 0;          // ban flags: never banned
    cfg.experience_growth_banned = false;
    cfg.repeated_play_coefficient = 100; // a new opponent to this machine every time: a match counts in full for it
    cfg.desired_team_index = -1;
    bot_profile_start_statistics(&cfg); // its own rank and skill (mp_bots_profiles.inl), not the host's

    // Appearance: varied armor, colors, emblem, service tag.
    memset(&cfg.appearance, 0, sizeof(cfg.appearance));
    cfg.appearance.primary_color = (signed char)persona.primary_color;
    cfg.appearance.secondary_color = (signed char)persona.secondary_color;
    cfg.appearance.tertiary_color = (signed char)persona.tertiary_color;
    cfg.appearance.player_model_choice = (signed char)persona.model;
    cfg.appearance.emblem.foreground = persona.emblem_fg;
    cfg.appearance.emblem.background = persona.emblem_bg;
    cfg.appearance.emblem.primary_color = (signed char)persona.primary_color;
    cfg.appearance.emblem.secondary_color = (signed char)persona.secondary_color;
    cfg.appearance.emblem.background_color = (signed char)persona.tertiary_color;
    cfg.appearance.model_permutations[persona.model][0] = persona.helmet;
    cfg.appearance.model_permutations[persona.model][1] = persona.shoulder_l;
    cfg.appearance.model_permutations[persona.model][2] = persona.shoulder_r;
    cfg.appearance.model_permutations[persona.model][3] = persona.chest;
    copy_ascii_to_wchar(cfg.appearance.service_tag, 4, persona.tag);

    long player_index = membership->find_or_add_player(
        free_peer, 0, &pid, xuid, cfg.online, cfg.silver, cfg.guest, cfg.bot, false);
    if (player_index < 0) {
        membership->remove_peer(free_peer);
        return false;
    }

    // Set peer name to bot gamertag as well.
    s_network_session_peer *bot_peer = membership->get_peer(free_peer);
    memcpy(bot_peer->properties.name, cfg.name, sizeof(bot_peer->properties.name));

    membership->set_player_properties(player_index, 1, (e_controller_index)0, &cfg, 0);

    // Also set host.name & host.team_index directly so lobby UI and scoreboard show the bot's name immediately.
    s_network_session_player *player = membership->get_player(player_index);
    if (player) {
        memcpy(player->configuration.host.name, cfg.name, sizeof(player->configuration.host.name));
    }

    sync_virtual_bot_peer_properties(session);

    if (bot_log_enabled()) {
        char line[128];
        csnzprintf(line, sizeof(line), "mp-bots: added %s (peer=%ld player=%ld total=%ld)\n",
            persona.name, free_peer, player_index, membership->get_player_count());
        bot_log(line);
    }
    return true;
}

static bool remove_one_virtual_bot_peer(c_network_session *session)
{
    if (!session || !session->is_host() || !session->established())
        return false;
    c_network_session_membership *membership = session->get_session_membership_for_update();
    if (!membership || !membership->has_membership())
        return false;

    // Remove the highest-indexed virtual bot peer first (LIFO feels cleanest in lobby UI).
    long target_peer = -1;
    for (long p = membership->get_first_peer(); p != -1; p = membership->get_next_peer(p)) {
        if (port_is_virtual_bot_address(&membership->get_peer(p)->secure_address))
            target_peer = p;
    }
    if (target_peer < 0)
        return false;

    membership->remove_peer(target_peer);
    sync_virtual_bot_peer_properties(session);

    if (bot_log_enabled()) {
        char line[96];
        csnzprintf(line, sizeof(line), "mp-bots: removed bot peer=%ld (remaining=%ld)\n",
            target_peer, membership->get_player_count());
        bot_log(line);
    }
    return true;
}

static void remove_all_virtual_bot_peers(c_network_session *session)
{
    while (remove_one_virtual_bot_peer(session)) {
    }
}

// Compute the desired total player count for a matchmaking hopper when backfilling with bots.
static long compute_matchmaking_target_players(const c_hopper_configuration *hopper, long human_count)
{
    if (!hopper)
        return human_count;
    long min_p = hopper->get_minimum_player_count();
    long max_p = hopper->get_maximum_player_count();
    if (min_p < 2)
        min_p = 2;
    if (max_p < min_p)
        max_p = min_p;
    if (max_p > 16)
        max_p = 16;

    // Fill to max_players for small/standard playlists (<= 8 players: Lone Wolves 6, Team Slayer 8, Doubles 4)
    // and to at least min_players (capped at 12 for smooth CPU performance on large BTB maps, or max if humans push it higher).
    long target = max_p;
    if (target > 12)
        target = (min_p > 12) ? min_p : 12;
    if (target < min_p)
        target = min_p;
    if (target < human_count)
        target = human_count;

    // Keep team counts even in team-based playlists so team picker always succeeds cleanly.
    if (hopper->is_team_based()) {
        long team_count = hopper->get_team_count();
        if (team_count >= 2 && team_count <= 8) {
            long rem = target % team_count;
            if (rem != 0) {
                if (target + (team_count - rem) <= max_p)
                    target += (team_count - rem);
                else if (target - rem >= min_p && target - rem >= human_count)
                    target -= rem;
            }
        }
    }
    return target;
}

// ============================================================================================================
// Part B: In-Game 3D Native Halo 3 Bot AI
// ============================================================================================================

struct s_bot_skill_profile {
    float aim_gain;             // 1/sec: how fast the crosshair closes on where the bot believes the target is
    float aim_turn_rate;        // radians/sec cap on turning speed
    float aim_jitter;           // radians of slow hand drift around the aim point
    float lead_accuracy;        // 0..1 how much of the weapon's projectile flight time the bot leads by
    int reaction_ticks;         // ticks between first seeing an enemy and turning/firing on them
    int track_delay_ticks;      // how old the bot's read of a moving target is: a strafe reversal fools it this long
    float strafe_chance;        // 0..1 likelihood of combat strafing
    float crouch_strafe_chance; // 0..1 likelihood of crouch-strafing
    float jump_combat_chance;   // 0..1 likelihood of combat jump-shots
    float grenade_chance;       // 0..1 grenade usage aggressiveness
    float melee_range;          // world units threshold for melee finish
    float headshot_skill;       // 0..1 how accurately bot shifts to head when shields drop
    float pickup_desire;        // 0..1 likelihood to route for power/fresh weapons
};

// Four tiers kept close together and all at experienced-player level: the weakest bot is a solid regular, the best
// is a very good player. None of them is superhuman. They only react to what is inside their view and line of
// sight, they take a human reaction time to notice an enemy (0.17..0.27s), and they aim at where the target was a
// moment ago carried forward along its movement (track_delay_ticks), so they land nearly every shot on someone
// running in a straight line and miss for a beat whenever the target reverses a strafe, the way a person does.
static const s_bot_skill_profile k_skill_profiles[4] = {
    //  gain   turn   jitter  lead  react track strafe crouch jump  nade  melee  head  pickup
    {   9.0f, 6.0f, 0.016f, 0.85f, 8,    5,   0.88f, 0.30f, 0.38f, 0.65f, 1.15f, 0.82f, 0.65f },
    {  10.5f, 6.8f, 0.013f, 0.90f, 7,    4,   0.94f, 0.44f, 0.46f, 0.76f, 1.25f, 0.89f, 0.78f },
    {  12.0f, 7.6f, 0.010f, 0.95f, 6,    4,   0.98f, 0.58f, 0.54f, 0.86f, 1.32f, 0.94f, 0.88f },
    {  13.5f, 8.5f, 0.008f, 1.00f, 5,    3,   1.00f, 0.70f, 0.62f, 0.95f, 1.38f, 0.98f, 0.95f },
};

// The hand. A person's crosshair is never dead on: it wanders, more the harder the shot (a target crossing the
// view fast, the shooter in the air, the shooter being hit), it lands a little off at the end of a swing onto
// someone new, and it follows a turning target a reaction time behind. And nobody lands nearly all their shots.
// Counted shot by shot (mp_bots_shots.inl) over three matches in December 2026, a good player firing with an enemy
// in sight near the crosshair landed 65% of his battle rifle rounds; the community's recordings from before shots
// were counted, read the same way, put the usual player at about 52%, and the bots of the time at about 55%. Each
// bot counts its own such shots and hits and loosens or steadies its hand to stay at its share (`cap`, a little
// more or less from bot to bot): about what the usual player manages, under what a good one does, never more.
// (A first setting of 38-41%, from an estimate that read a third low, made every bot miss at arm's length.)
enum { _bot_hand_rifle = 0, _bot_hand_auto = 1, _bot_hand_sniper = 2, k_bot_hand_classes = 3 };
struct s_bot_hand {
    float steady;       // radians the crosshair wanders by on someone standing still
    float track;        // seconds: wander added for each radian a second the target crosses the view at
    float air;          // radians added while the bot is off the ground
    float hurt;         // radians added just after it is hit, fading over half a second
    float settle;       // the share of a swing onto a new target that it lands off by
    float lead_slack;   // how far its lead on a moving target strays either side of exact
    int track_delay;    // ticks: how old its read of a moving target is
    float cap[k_bot_hand_classes]; // the most of its shots it lands: rifles fired a shot or a burst at a time,
                                   // automatics, sniper rifles (no measurement of people yet: a guess)
};
static const s_bot_hand k_bot_hand[4] = {
    //  steady   track    air     hurt   settle slack delay   rifle  auto  sniper
    {  0.0105f, 0.075f, 0.016f, 0.016f, 0.16f, 0.35f, 6,   { 0.47f, 0.53f, 0.30f } },
    {  0.0095f, 0.068f, 0.014f, 0.014f, 0.14f, 0.30f, 5,   { 0.50f, 0.56f, 0.32f } },
    {  0.0085f, 0.061f, 0.012f, 0.012f, 0.12f, 0.26f, 5,   { 0.53f, 0.59f, 0.34f } },
    {  0.0078f, 0.055f, 0.011f, 0.010f, 0.10f, 0.22f, 4,   { 0.56f, 0.62f, 0.36f } },
};
// (No looser than about twice its usual wander: past that a bot is seen to be aiming at nothing.)
static const float k_bot_hand_loose_min = 0.6f, k_bot_hand_loose_max = 2.2f;
// How loose bots of each tier have had to be lately to stay under their share: where a new bot starts.
static float g_bot_hand_usual[4][k_bot_hand_classes] = {
    { 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f },
};

// Map waypoint graph, built automatically at the start of each match: seeded from spawn points and items, then
// grown outward over every piece of ground a player can walk, hop or drop to from there (a waypoint every couple
// of world units), plus the odd spot a live player reaches that the growing missed.
#define BOT_MAX_WAYPOINTS 4096
#define BOT_MAX_NEIGHBORS 14
#define BOT_TRACK_HISTORY 12

// Edges are one-way: neighbors[] lists the nodes a player can travel to from this one. A ledge you can drop off
// but not climb back up gets an edge in the downward direction only.
struct s_bot_waypoint {
    real_point3d pos;
    short neighbors[BOT_MAX_NEIGHBORS];
    unsigned char neighbor_count;
    unsigned char kind; // 0 = spawn, 1 = item/weapon, 2 = objective, 3 = live trail, 4 = grown from another waypoint, 5 = dead, 7 = on a big vehicle (mp_bots_terrain.inl)
    short sight;        // 0..100: how much of the rest of the map can be seen from here (a good place to watch from)
    float vantage;      // how good a position this is to hold: height over its surroundings plus sightlines
};

struct s_bot_nav_graph {
    long built_for_scenario; // pointer tag / game time check
    long last_trail_tick;
    long last_connect_tick;
    int connect_cursor;      // seeded nodes below this index have had their edges tested
    int seeded_count;        // nodes present when the graph was seeded (connected a few per tick)
    int flood_cursor;        // next waypoint to grow new waypoints from
    bool flood_done;
    float min_x, max_x, min_y, max_y, min_z, max_z; // the graph stays inside this box around the seeds
    int vantage_cursor;      // next waypoint to score as a position
    bool vantage_ready;      // sight and vantage are filled in
    short strike_from[12], strike_to[12]; // links a bot recently got stuck on (twice and the link is dropped)
    int strike_next;
    // Where a bot walked off and fell to its death this match, and which way it was going: the others do not
    // follow it (as players learn a map's bad edges by falling off them once).
    real_point3d fall_pos[16];
    float fall_dx[16], fall_dy[16];
    int fall_count;
    float bottom_z;          // nothing lower than this is ground (see nav_floor_bottom)
    int bottom_count;        // waypoint count when that was worked out
    float vantage_good;      // a vantage score in the top quarter of this map's waypoints
    float step;              // how far apart the graph is grown: 1.25 (small, tight maps) to 2.5 world units (big ones)
    int pruned_count;        // waypoint count when dead ends were last looked for
    bool surveyed;           // made by the survey of the level (mp_bots_survey.inl), not grown by probing
    bool phys_read; // the player physics (g_phys) has been read on this map
    bool portals_seen; // teleporters, lifts and man cannons put on this graph (mp_bots_lifts.inl)
    int count;
    s_bot_waypoint nodes[BOT_MAX_WAYPOINTS];
};

static s_bot_nav_graph g_nav;

// The links that take more than a walk (made by the survey, mp_bots_survey.inl): which way, what it takes, and where
// to take off and come down. A bot on one of these goes to the take-off point and jumps there on purpose.
enum {
    _nav_special_hop = 1,
    _nav_special_climb = 2,
    _nav_special_drop = 3,
    _nav_special_gap = 4,
    _nav_special_teleporter = 5,
    _nav_special_lift = 6,
    _nav_special_cannon = 7,
};
#define BOT_MAX_SPECIAL 3000
struct s_nav_special {
    short from, to;
    unsigned char kind, pad[3];
    real_point3d takeoff, land;
};
static s_nav_special g_nav_special[BOT_MAX_SPECIAL];
static int g_nav_special_count;

// Index special moves by departure. Route search and place construction ask
// about every link, so a linear scan through all jumps per link is too costly.
static int g_special_indexed = -1;
static const s_nav_special *nav_special_find(int from, int to)
{
    if (from < 0 || from >= g_nav.count || to < 0)
        return 0;
    static short head[BOT_MAX_WAYPOINTS], next[BOT_MAX_SPECIAL];
    if (g_special_indexed != g_nav_special_count) {
        memset(head, -1, sizeof(head));
        for (int i = g_nav_special_count - 1; i >= 0; --i) {
            int start = g_nav_special[i].from;
            if (start < 0 || start >= BOT_MAX_WAYPOINTS)
                continue;
            next[i] = head[start];
            head[start] = (short)i;
        }
        g_special_indexed = g_nav_special_count;
    }
    for (int i = head[from]; i >= 0; i = next[i])
        if (g_nav_special[i].to == to)
            return &g_nav_special[i];
    return 0;
}

// Map memory. A player learns a map once and knows it from then on; so do the bots. The first time a layout is
// played the graph is built as described above and written to a file in the data folder (bot_maps/). Every later
// match on that layout reads the file and the bots know the map from the first tick. What they find out while
// playing is kept too: places the graph had missed that a player turned out to stand on, edges bots fell off, and
// links and waypoints they gave up on.
//
// A layout is the map plus everything placed on it: a Forge variant is a different layout from the map it was made
// on, and so is the same variant under another game type (which decides what is put down).
static const unsigned long k_bot_map_file_magic = 0x50414D42ul; // "BMAP"
static const long k_bot_map_file_version = 3; // 3: the survey's special links after the training
// BUMP THIS whenever the way the graph is built changes (what counts as ground, a wall, a link, how positions are
// scored). Every remembered map is then learned afresh instead of being used as the old rules left it.
// 2: waypoints stand a body's width clear of walls. 3: no links down through a floor to the storey below.
static const long k_bot_map_builder_version = 10; // 10: body clearance and traversal corridors. 9: Forge variants surveyed where they are played (maps saved from 8 on those were of the wrong place). 4: ledges up to k_bot_hop are jumped. 5: the survey (mp_bots_survey.inl). 6: pre-built maps shipped in the game (mp_bots_shipped.inl). 7: player training no longer edits a surveyed map. 8: the floor kept for walking on (mp_bots_surface.inl)
#define BOT_MAP_MAX_DOUBTS 256

// Something bots gave up on: a link they kept getting stuck on, or a waypoint they could not reach. One match of
// that may be bad luck (a vehicle parked across it). It is only left out of the remembered map for good when it
// has happened in two different matches.
struct s_bot_map_doubt {
    short from, to;   // the link from -> to; with to == -1, the waypoint `from` itself
    short matches;    // matches before this one in which it was given up on
    short this_match; // and whether it has been in this one
};

struct s_bot_map_file_header {
    unsigned long magic;
    long file_version;
    long builder_version;
    long waypoint_size, max_neighbors;
    long map_id;
    unsigned long layout;
    long engine;
    long matches; // how many matches have been played on it
    long count, seeded_count;
    float step;
    float min_x, max_x, min_y, max_y, min_z, max_z;
    float vantage_good;
    long fall_count;
    real_point3d fall_pos[16];
    float fall_dx[16], fall_dy[16];
    long doubt_count;
    s_bot_map_doubt doubts[BOT_MAP_MAX_DOUBTS];
};

struct s_bot_map_memory {
    bool active;     // there is a file name for the layout being played
    bool from_file;  // the graph in use was read from it, not built this match
    bool saved;      // it has been written at least once (this match or before)
    bool dirty;      // something has been learned since
    bool baked;      // (bake mode) the pre-built map has been written out
    const char *source; // where the graph came from, for the log
    long map_id;
    unsigned long layout;
    unsigned long terrain; // bot_map_terrain_hash
    long engine;
    long matches;
    long saved_tick;
    int shadow_count;
    int floor_misses;
    long floor_check_tick;
    bool floor_checked;
    int doubt_count;
    s_bot_map_doubt doubts[BOT_MAP_MAX_DOUBTS];
    char name[64];
};

static s_bot_map_memory g_map_memory;
static bool g_map_force_survey; // the next map build surveys the level as it stands (see nav_ensure_built)
// The waypoints as the file has them: what the graph was before anything bots gave up on in this match.
static s_bot_waypoint g_map_shadow[BOT_MAX_WAYPOINTS];

// Training. The bots are taught how a map is played by watching one player play it: the one at this machine, and
// only on a machine marked as the trainer's (the file bot_maps/trainer.txt in the data folder, or HALO3_BOT_TRAINER=1).
// Nobody else's play is recorded anywhere. What is watched, kept with the map:
//   - the links the player travels, waypoint to waypoint, and how often. Bots' routes prefer them; one the graph did
//     not have is added to it (a way the map's builder could not see that a player demonstrably takes); one walked
//     more than once is never struck out because a bot got stuck on it.
//   - whether the player was in the air on the way (a jump).
//   - how often each waypoint is passed, and how long the player stands at it.
#define BOT_TRAIN_MAX_LINKS 6000
enum {
    _bot_train_link_jumped = 1,      // the player was off the ground on the way
    _bot_train_link_lift = 8,        // confirmed upward ride between grounded endpoints
    _bot_train_link_added = 2,       // the graph did not have it: it is there because the player went that way
    _bot_train_link_bots_cannot = 4, // bots gave up on it in two matches: not put back however often it is shown
};
struct s_bot_train_link {
    short from, to;
    unsigned short uses;
    unsigned char flags;
    unsigned char lift_offset; // previously reserved, zero on ordinary links
};

// Keep the observed lift entrance relative to its waypoint without changing
// the training file layout. Two signed quarter-unit offsets, zero at the node.
static unsigned char bot_lift_offset(const real_point3d &base, const real_point3d &entry)
{
    auto encode = [](float d) {
        int v = (int)(d * 4.0f + (d < 0 ? -0.5f : 0.5f));
        return (v < -7 ? -7 : v > 7 ? 7 : v) & 15;
    };
    return (unsigned char)(encode(entry.x - base.x) | (encode(entry.y - base.y) << 4));
}

static real_point3d bot_lift_entry(real_point3d base, unsigned char offset)
{
    auto decode = [](int n) { return (n < 8 ? n : n - 16) * 0.25f; };
    base.x += decode(offset & 15);
    base.y += decode(offset >> 4);
    return base;
}

struct s_bot_training {
    long seconds; // how long the player has been watched on this layout
    long link_count;
    s_bot_train_link links[BOT_TRAIN_MAX_LINKS];
    unsigned short visits[BOT_MAX_WAYPOINTS];
    unsigned short dwell[BOT_MAX_WAYPOINTS]; // seconds stood still there
};
static s_bot_training g_training;
// How often the player has used each link of the graph, laid out like neighbors[] for the route planner (worked out
// again from g_training whenever the graph's links change).
static unsigned char g_train_use[BOT_MAX_WAYPOINTS][BOT_MAX_NEIGHBORS];
static bool g_train_use_valid = false;
struct s_bot_trainer_state {
    int node;         // the waypoint the player was last at
    long node_tick;   // and when
    int air_ticks;    // ticks in a row off the ground
    bool jumped;      // off the ground for a while since leaving it
    int still_ticks;
    int ticks;
    long last_tick;
    real_point3d last_pos;
};
static s_bot_trainer_state g_trainer;

static unsigned char g_map_file_buffer[sizeof(s_bot_map_file_header) + sizeof(g_map_shadow) + sizeof(s_bot_training) +
    sizeof(long) + sizeof(g_nav_special) + 3000000];

// What the player showed on a layout whose graph has to be built again (the rules for building it changed). It is
// kept by position, and put onto the new graph once that is built (bot_train_carry_apply).
struct s_bot_train_carry {
    bool pending;
    int count;
    real_point3d pos[BOT_MAX_WAYPOINTS];
    unsigned char kind[BOT_MAX_WAYPOINTS];
    s_bot_training training;
};
static s_bot_train_carry g_train_carry;

// A rise greater than this between two waypoints is more than one jump: the player got up there in two hops, or
// was carried. It is remembered as a way the player went, and not given to the bots as a link.
static const float k_bot_train_jump_rise = 1.0f;

static s_bot_train_link *bot_train_find_link(int from, int to)
{
    for (long i = 0; i < g_training.link_count; i++) {
        if (g_training.links[i].from == from && g_training.links[i].to == to)
            return &g_training.links[i];
    }
    return 0;
}

static bool bot_nav_bake_enabled(void);
static void bot_telemetry_note_given_up(int from, int to);
static void bot_telemetry_note_flip(const real_point3d &pos);

static void bot_map_note_given_up(int from, int to)
{
    bot_telemetry_note_given_up(from, to);
    if (!g_map_memory.active)
        return;
    // (Not about a waypoint put on the map for a big vehicle: those are not remembered, see mp_bots_terrain.inl.)
    if ((from >= 0 && from < g_nav.count && g_nav.nodes[from].kind == 7) || (to >= 0 && to < g_nav.count && g_nav.nodes[to].kind == 7))
        return;
    g_map_memory.dirty = true;
    for (int i = 0; i < g_map_memory.doubt_count; i++) {
        s_bot_map_doubt &d = g_map_memory.doubts[i];
        if (d.from == from && d.to == to) {
            d.this_match = 1;
            return;
        }
    }
    if (g_map_memory.doubt_count < BOT_MAP_MAX_DOUBTS) {
        s_bot_map_doubt &d = g_map_memory.doubts[g_map_memory.doubt_count++];
        d.from = (short)from;
        d.to = (short)to;
        d.matches = 0;
        d.this_match = 1;
    }
}

// Shared live gunfire / combat sound awareness (fair audible/radar cues so bots converge on fights).
#define BOT_MAX_ACTION_SPOTS 12
struct s_bot_action_spot {
    real_point3d pos;
    long tick;
    long source_player_abs;
};
static s_bot_action_spot g_action_spots[BOT_MAX_ACTION_SPOTS];
static long g_action_scan_tick = -1;
static float g_action_last_vitality[16]; // shield + health of each player at the last scan, to tell who is being hit

#define BOT_VEH_ROUTE 32
#include "mp_bots_task.inl"

// Per-player (0..15) runtime AI brain state.
// A button prompt the bot has seen (mp_bots_reflex.inl): what it is, when it was last in reach, when the bot can
// answer it.
struct s_bot_prompt { long key; long seen_tick; long ready_tick; };

// Private to this bot and this life. Nothing here goes in a saved or shipped map.
struct s_motion_progress {
    long sample_tick, last_tick, active_ticks;
    real_point3d start, sample, destination;
    float walked;
};

struct s_travel_response {
    long sidestep_until, next_scan, vehicle;
    float sidestep_yaw;
    long move_until, next_move, next_replan, exposed_until, last_contact;
    int side, move_kind;
    real_point3d step, danger, support;
    bool supported, ahead;
    long lane_check, escort_check, wait_until, next_wait;
};

#include "mp_bots_portals.inl"
struct s_bot_motion {
    s_travel_response response;
    struct s_delay {
        short from, to;
        long until;
    } delay[4];
    s_portal_history crossing;
    s_motion_progress foot, drive;
    real_point3d foothold, previous;
    bool have_foothold, have_previous;
};

struct s_bot_brain {
    s_bot_motion motion;
    long last_unit_index;
    long last_tick;
    int skill_tier; // 0..3

    // Smooth steady look state (no rapid sinusoidal wobble)
    float yaw;
    float pitch;
    bool angles_initialized;
    float aim_drift_yaw;
    float aim_drift_pitch;
    float aim_drift_goal_yaw;
    float aim_drift_goal_pitch;
    long aim_drift_next_tick;

    // The hand (k_bot_hand): the wander of the crosshair off the point aimed for, in units of hand_amp.
    float hand_u_yaw, hand_u_pitch;
    float hand_goal_yaw, hand_goal_pitch;
    long hand_next_tick;
    float hand_amp;                 // radians: how wide the wander is just now
    float hand_settle_yaw, hand_settle_pitch; // what is left of the error of the swing onto this target
    bool hand_settle_due;           // a new target: the swing onto it has yet to be made
    float hand_lead, hand_lead_goal; // the share of a moving target's lead it is giving just now (1: exact)

    // Combat target & memory
    long target_player_index;
    long recent_target_player_index; // last player this bot had in sight (kept after losing them)
    long target_spotted_tick;
    long react_ticks;                // how long this sighting takes it to answer (mp_bots_reflex.inl)
    long target_lost_tick;           // last tick any enemy was in sight
    // What the bot has seen of its target over the last few ticks (newest at track_head). Aim works from a
    // slightly old sample so the bot reacts to direction changes late, like a person.
    real_point3d track_pos[BOT_TRACK_HISTORY];
    real_vector3d track_vel[BOT_TRACK_HISTORY];
    int track_head;
    int track_count;
    real_point3d last_known_enemy_pos;
    bool has_last_known_enemy;
    bool flushed_last_known;
    float last_shield;
    float last_body;
    long hurt_react_tick;             // reaction delay before turning toward incoming damage direction
    long hurt_turn_until_tick;
    real_point3d hurt_pos;            // about where the last hit came from (the same guess the cover search uses)
    bool retreat_early;               // broke off with shield to spare (mp_bots_cover.inl)
    bool settle_recharge;             // stopped somewhere out of sight after a fight until its shield is back
    float retreat_exit_shield;        // shield at which this retreat is over
    float hurt_yaw;

    // Movement & navigation
    int goal_node;
    int next_node;
    long path_recalc_tick;
    int route_step_node;  // waypoint currently being walked toward on the way to a destination out of reach (-1: none)
    int route_from_node;  // the waypoint that leg of the route starts from
    // The route being followed: the next dozen waypoints of it, which one the bot is walking to, and where the
    // route was planned to. Kept from tick to tick, so the bot commits to a way instead of thinking again every
    // third of a second (which had it running back and forth between two waypoints).
    short route_nodes[12];
    short route_lanes[12]; // directed crossing selected for each incoming leg, zero for ordinary graph
    int route_len;
    int route_idx;
    int route_goal_node;
    // Simulation runs: where the bot last had ground under it and what it was doing, to explain deaths by falling.
    real_point3d last_pos;
    real_point3d ground_pos;
    long ground_tick;
    int ground_branch;
    int last_jump_reason;
    long last_jump_tick;
    long edge_stop_tick;  // when the bot last pulled up short of walking off the map
    real_point3d stuck_last_pos; // where the bot last got stuck, and how many times running it has been there
    long stuck_last_tick;
    int stuck_streak;
    long approach_route_until_tick;   // the straight way at the enemy was off a ledge: go round by the graph till then
    long approach_blocked_until_tick; // no way round either: do not look for one again till then
    long approach_check_tick;         // when the bot last noted how far off the enemy it is closing on was
    long no_route_until_tick;         // gunfire it was drawn to turned out to be somewhere with no way to it
    int cover_repicks;                // cover spots tried and found wanting in this retreat
    short cover_tried[4];             // which they were (waypoint + 1; 0 = none)
    long no_cut_until_tick;           // just got stuck: keep to the links of the graph till then, no short cuts
    int cliff_held_ticks;             // how long the bot has been kept back from a drop its way leads over
    long cliff_held_tick;             // and when it last was
    int steer_side;                   // which way round the last obstacle the bot went (+1 left, -1 right)
    int slow_ticks;                   // ticks running that it has been walking somewhere and hardly moving
    long still_tick;                  // when it last stood still on purpose (just spawned, pulled up at an edge)
    bool jump_air;                    // in the air (or about to be) from a jump of its own
    bool launched;                    // in the air because something threw it (a man cannon, a lift, a blast)
    bool jump_dir_valid;              // that jump was a running one
    float jump_dir_yaw;               // and this is the way it was going
    // A link of the route that takes a jump or a drop (g_nav_special): what it takes, where to take off and land.
    int leap_kind;                    // 0 none, else _nav_special_*
    real_point3d leap_takeoff, leap_land;
    bool leap_go;                     // at the take-off point, facing the landing: jump now
    long leap_until_tick;             // on its way over: no stopping at the edge till then
    long leap_tick;                   // when it last jumped for one
    long ledge_try_tick;              // when it last jumped for a ledge, and how high up it was standing then
    float ledge_try_z;
    long ledge_retry_tick;            // that did not get it up: no more jumping at ledges till then
    long slow_tick;
    short dbg_ground_drop, dbg_ground_known; // simulation log: the drop ahead when last on the ground
    // Simulation log: where the bot was, where it was heading and which way it pushed, each of the last 26 ticks.
    short dbg_tr_x[26], dbg_tr_y[26], dbg_tr_tx[26], dbg_tr_ty[26], dbg_tr_step[26];
    signed char dbg_tr_mx[26], dbg_tr_my[26];
    unsigned char dbg_tr_br[26];
    long steer_side_until_tick;       // and until when it keeps to that side
    // Simulation runs: what steered the bot since the last stuck check (ticks of each), to explain stuck events.
    unsigned char dbg_cliff, dbg_whisker, dbg_vault, dbg_edge, dbg_replan, dbg_retarget, dbg_scrape;
    unsigned char dbg_branch_last, dbg_branch_switch; // what moved it last tick, and how often that changed
    unsigned char dbg_stop_why; // the last guard that stopped it (1 far edge, 2 near edge, 3 a fall here, 4 sliding off, 5 unknown floor below)
    real_point3d idle_watch_pos; // where it was when it last got anywhere (see "Getting nowhere")
    long idle_watch_tick;
    int dbg_last_step;
    float approach_check_dist;
    // Walking the floor itself (mp_bots_surface.inl): the line along it to where the route leads, pulled tight round
    // corners. surf_on: the bot is walking it this tick (the ray tests for drops ahead are not needed on it).
    bool surf_on;
    long surf_tick;               // when the line was last worked out
    real_point3d surf_goal;       // where it leads
    int surf_goal_idx;            // the route's waypoint it leads to (its index in route_nodes; -1 none)
    real_point3d surf_pts[8];     // its corners in turn, the last of them surf_goal
    int surf_pt_count;
    short surf_rects[64];         // the floor's rectangles it crosses
    int surf_rect_count;
    long surf_short_until;        // the line goes no further than the next waypoint until then (further failed)
    long route_tick;      // when route_step_node was last worked out
    real_point3d stuck_check_pos;
    int stuck_travel_ticks;  // ticks spent trying to walk somewhere since the last stuck check
    long stuck_check_tick;
    int stuck_escape_ticks;
    float stuck_escape_yaw;

    // Combat rhythm timers
    int strafe_dir;
    bool strafe_active;           // gated by skill.strafe_chance on each strafe beat
    long strafe_switch_tick;
    int strafe_style; // 0 = classic strafe, 1 = aggressive push-strafe, 2 = juke/crouch-strafe
    long jump_cooldown_tick;
    long gandhi_crouch_until_tick;
    long grenade_cooldown_tick;
    long nade_switch_wait_tick;   // brief pause when switching grenade slots before throwing
    long equip_cooldown_tick;     // cooldown after popping equipment
    long melee_cooldown_tick;
    long melee_since_tick;        // when the enemy came into what the bot takes for striking distance (0: not)
    long melee_seen_tick;         // the last tick they were in it
    long melee_press_tick;        // when the hand gets there
    float melee_judge;            // how the bot reads striking distance this time (1 = exactly)
    long melee_bait_until_tick;   // Hammer/Sword footsies bait-and-punish phase timer
    int melee_bait_phase;         // 0 = approach/punish, 1 = feint/backstep
    long would_break_tick;        // (simulation only) last time a bot with early breaks off would have made one
    long peek_until_tick;         // corner peek-shooting rhythm timer
    int peek_dir;                 // 0 = none, +1 = peek left, -1 = peek right
    long pp_overcharge_fired_tick;// when a charged Plasma Pistol bolt was released (for noob-combo swap)
    long charge_start_tick;       // when charging (Spartan Laser / PP) began
    long reload_cooldown_tick;
    long swap_cooldown_tick;
    long pickup_cooldown_tick;
    int burst_tick;
    long fire_burst_until_tick;       // at the edge of the weapon's range: firing until here,
    long fire_pause_until_tick;       // then nothing until here
    float usual_fight_dist;           // how far off fights have been on this map (0 until the first one)
    long pickup_scan_tick;
    bool pickup_wanted;               // a weapon or equipment/powerup lying about that is worth going over to
    bool pickup_is_equip;             // true when pickup_spot is equipment/powerup rather than a weapon
    bool pickup_is_powerup;           // true when pickup_spot is an auto-touch powerup (OS/Camo)
    float pickup_value;               // (what that one is worth: another has to beat it clearly to change the bot's mind)
    real_point3d pickup_spot;
    long pickup_since_tick;
    real_point3d pickup_ignore_spot;  // one the bot could not get to: left alone
    long pickup_ignore_until_tick;
    bool flush_decided;               // has made up its mind about a grenade after the enemy who just got away

    // Tactics
    bool alive;                       // had a body last tick (for noticing deaths)
    int side;                         // team in a team game, -1 in a free-for-all (everyone then counts as "same side"
                                      // for keeping out of each other's positions, as before)
    real_point3d answered_pos;        // a fight the bot heard, went to, and found nothing to shoot at
    long answered_until_tick;         // ... and leaves alone until then
    int mode;                         // e_bot_mode, what the bot is doing this tick
    float positional;                 // 0..1 how much this bot likes to take a good position and hold it
    float lone;                       // 0..1 how much it likes to go its own way rather than the way the team is going
    long last_damage_tick;
    long last_attacker_abs;           // absolute player index of whoever last hurt the bot, NONE if unknown
    long target_commit_tick;          // when the current target was chosen (no switching for a moment after)
    real_vector3d last_known_enemy_vel;
    bool last_known_enemy_weak;       // the enemy that got away had little or no shield left: worth hunting down
    long chase_until_tick;
    int chase_stage;                  // 0: go to where they were last seen, 1: carry on the way they were heading
    real_point3d chase_pos;
    // Falling back to recharge shields
    long retreat_until_tick;          // retreating while now < this
    long retreat_started_tick;
    bool cover_nade_pending;          // owes a grenade thrown back at the pursuer on the way out
    real_point3d threat_pos;          // where the danger is (what the cover has to block)
    real_point3d cover_pos;
    int cover_node;
    bool has_cover;
    bool cover_crouch;                // low-wall/crate cover that requires crouching to break LOS
    long cover_check_tick;
    // Holding a position
    bool hold_on_arrival;             // the roaming destination is a spot to hold once reached
    int hold_node;
    long hold_until_tick;
    float watch_yaw;
    long watch_next_tick;
    real_point3d hold_spot;           // where to stand around the held waypoint (shifts every few seconds)
    int fight_spot_node;              // higher ground nearby the bot is moving to mid-fight (-1: none)
    long overlook_check_tick;
    long fight_spot_check_tick;
    long fight_spot_since_tick;       // when the bot set off for the spot it is heading up to
    float last_known_enemy_shield;    // how much shield the enemy being fought had when last seen
    long hold_shift_tick;
    // Grenades and other things about to explode nearby
    long hazard_object;
    long hazard_seen_tick;
    long hazard_notice_ticks;        // how long that grenade takes it to notice
    s_bot_prompt prompt;             // the action prompt in reach (mp_bots_reflex.inl)
    long empty_since_tick, empty_ready_tick; // its gun ran dry then, and it answers that then
    // Motion tracker
    long radar_next_read_tick;        // when the bot next glances at its motion tracker
    long radar_player;                // whose dot the bot is minding (NONE: nobody's)
    long radar_first_tick;            // when it first noticed that dot
    long radar_seen_tick;             // when a glance last showed it
    real_point3d radar_pos;           // where the dot was then (the tracker gives no height: the bot's own is used)
    int radar_level;                  // 0: taken to be on the bot's own floor, 1: looked and nobody there, so above or below
    int radar_clear_looks;            // glances in a row with the dot's spot in plain view and nobody on it
    int radar_node;                   // the waypoint to go and look from (-1: none)
    bool radar_face;                  // no wall right in front of the bot that way: worth turning to look
    bool radar_logged;
    bool radar_hunting;               // has set off to find whoever the dot is
    long radar_ignore_player;         // a dot the bot went looking for and gave up on
    long radar_ignore_until_tick;
    real_point3d radar_ignore_pos;    // ... and where: other dots at that spot are left alone too (a team stands together)
    int radar_giveups;                // dots given up on in a row with no enemy seen in between (each is left longer)
    // The objective
    s_bot_task task;
    long task_tick;                   // when it is next thought about
    bool task_carrying;               // had a flag, bomb or ball in hand when it last was
    real_point3d task_spot;           // standing in an area: where in it (shifts every few seconds)
    long task_spot_tick;
    // Vehicles (mp_bots_vehicles.inl)
    long veh_want;                    // on foot: the vehicle it is walking to, or NONE
    long veh_seat_unit;               // ... the unit the seat is on (the vehicle, or a turret fixed to it)
    short veh_seat;                   // ... and which seat
    unsigned char veh_role;           // ... and what that seat is (driver, gunner, passenger)
    long veh_want_tick;
    long veh_think_tick;              // when it next looks for one
    long veh_door_tick;               // since when it has stood at the seat without being let in
    float veh_near;                   // the nearest it has got to it, and when it last got nearer
    long veh_near_tick;
    long veh_shun;                    // a vehicle it has given up on, or just got out of
    long veh_shun_until_tick;
    long veh_flip;                    // one that went over with the bot in it: to be put back on its wheels
    long veh_flip_until_tick;
    long veh_ahead_tick;              // driving: when it next looks whether the waypoint after next can be steered for
    long veh_in;                      // the vehicle it is in, or NONE
    long veh_in_tick;
    long veh_known_tick;              // when what it is in was last found among the vehicles on the map
    int veh_leave;                    // getting out: why (0 not getting out)
    long veh_leave_tick;
    long veh_alone_tick;              // riding: when there was last a driver, or one on the way
    short veh_route[BOT_VEH_ROUTE];   // driving: the waypoints to pass
    int veh_route_count, veh_route_at;
    bool veh_route_complete;          // the route reaches the goal (not just as near as a vehicle gets)
    long veh_route_tick;              // when it is next worked out
    long veh_route_made_tick;         // when it was last worked out
    long veh_probe_tick;              // the ground ahead: when it is next looked at
    float veh_probe_limit;            // ... and the speed it allows
    real_point3d veh_route_goal;
    int veh_goal_node;                // nothing else to go to: the waypoint it is driving to
    long veh_goal_tick;
    real_point3d veh_stuck_pos;
    long veh_stuck_tick, veh_stuck_last_tick;
    int veh_stuck_count;
    int veh_stuck_reverse;            // backing off something it ran into (not a turn in the road)
    long veh_reverse_until_tick;
    int veh_orbit;                    // which way round it circles an enemy: 1 or -1
    long veh_orbit_tick, veh_side_tick, veh_clear_tick;
    bool veh_clear;                   // nothing between the vehicle and the enemy at ground level
    int veh_air_state;                // flying vehicles: 0 takeoff, 1 cruise, 2 strafe, 3 pullup
    long veh_air_tick;                // flying state transition / pullup end tick
    real_point3d veh_air_goal;        // aerial patrol point
    long veh_air_goal_tick;           // when to pick a fresh aerial patrol point
    long veh_sec_cd_tick;             // secondary weapon cooldown (fuel-rod / rockets)
    long veh_human_wait_tick;         // when driver started waiting for an approaching human teammate
    long veh_board_start_tick;        // when bot started clinging to a boarding seat
    int veh_board_grenades;           // total grenades held when boarding began
    // Sizing up the enemy (mp_bots_threat.inl)
    float target_danger, target_value; // the one it is shooting at: what he can do to the bot, what stopping him is worth
    float target_relevance;            // and what fighting him does for winning (mp_bots_game.inl)
    int focus;                         // what it is putting first for now: the objective or the fight (mp_bots_game.inl)
    int focus_why;
    long focus_until_tick;             // ... decided until then, unless something forces a rethink
    long focus_hurt_tick;              // the hit it last rethought over
    real_point3d guard_alert_pos;      // guarding: where the side last saw the attack coming from, as the bot set up for it
    bool guard_alert;
    bool hunt_cutting_off;             // hunting a carrier: heading them off on the way to their goal
    long unreach_last_tick;
    float unreach_gap;
    // A failed approach applies to the reported position, not the player's next life.
    long hunt_blocked_until, hunt_blocked_unit;
    real_point3d hunt_blocked_at;
    int route_state;                   // last route planned: 1 to the target, 2 to the nearest reachable point, 3 none,
                                       // 4 to the nearest reachable point, which is inside the objective's area
    long big_tick;                    // when it last had in view an enemy vehicle it can do little to
    long big_vehicle;                 // ... which vehicle
    int big_kind;                     // ... what sort (light, heavy, in the air)
    float big_danger, big_speed, big_dist;
    real_point3d big_pos;
    long hide_until_tick;             // in cover from it: shields coming back does not end that
    long rush_tick;                   // when it last set off to board it
    // What it has decided to do between fights (mp_bots_plan.inl)
    int plan_kind;
    int plan_player;                  // the enemy it is about (-1 none)
    int plan_mate;                    // the teammate whose fight it is going to (-1 none)
    real_point3d plan_pos;            // where it leads
    long plan_pos_tick;               // when what that rests on was seen
    int plan_node;                    // the waypoint picked for it (-1: plan_pos as it is)
    int plan_stage;
    long plan_since, plan_review_tick, plan_think_tick;
    float plan_best_dist;             // the nearest it has got, and when it last got nearer
    long plan_progress_tick;
    int plan_failed_kind;             // the last plan that came to nothing, where, and until when that counts
    real_point3d plan_failed_pos;
    long plan_failed_until;
    // Map control & coordinated teamplay (mp_bots_control.inl)
    short control_pad_idx;            // power pad this bot is rotating to / contesting (-1 none)
    long spawn_tick;                  // when this life started (for anti-trickle regrouping)
    long regroup_until_tick;          // brief staging pause waiting for trailing teammate
    long regroup_cd_tick;             // cooldown so regroup never stalls repeatedly
    real_point3d regroup_pos;         // offset staging spot while regrouping
    short lane_node;                  // lateral Left/Right wing waypoint for wide pushes (-1 none)
    long lane_until_tick;             // brief commitment to the wing waypoint
    // Objective craft state (mp_bots_obj.inl)
    long juggle_drop_tick;            // pending tick to release CTF flag mid-juggle jump (0 none)
    long juggle_next_tick;            // cooldown before next CTF juggle jump
    long juggle_regrab_until;         // urgent self-regrab window after tossing own CTF flag
    long oddball_drop_until;          // duel window after dropping Oddball skull to fight with gun
    // Waypoints it could not get to from where it was (mp_bots_plan.inl)
    short unreach_node[8];
    long unreach_until[8];
    int unreach_next;
    long overunder_tick;              // since when the waypoint it is walking to has been right over or under it
    int stuck_last_step;              // the waypoint it was making for when it last got stuck, and when
    long stuck_last_step_tick;
    // Simulation log
    real_point3d tele_last_pos;
    float tele_distance;
    long tele_next_tick;
    struct {
        bool active, sampled;
        long start, retries, from, step, start_intent, intent, branch, layers;
        real_point3d origin, target;
        float distance;
    } travel_trace;
};

static s_bot_brain g_brains[16];

enum e_bot_mode { _bot_mode_roam = 0, _bot_mode_engage, _bot_mode_chase, _bot_mode_retreat, _bot_mode_hold };
static const char *const k_bot_mode_names[] = { "roam", "engage", "chase", "retreat", "hold" };

// Why a bot jumped (simulation log).
enum e_bot_jump_reason { _bot_jump_vault = 1, _bot_jump_evade, _bot_jump_grenade, _bot_jump_close_fight,
    _bot_jump_idle, _bot_jump_unstick, _bot_jump_ledge, _bot_jump_bump };

// Solid world collision flags: BSP structure + instanced geometry + Forge crates + scenery + machines + vehicles,
// ignoring bipeds, weapons, and projectiles.
// (What a player's feet and shoulders meet, not what a bullet meets: the game's k_collision_test_default, 0x6809,
// leaves out surfaces that are invisible or two-sided, which bullets pass and players do not. A grating to walk
// on, the invisible ramp over a flight of steps and the invisible wall at the edge of a map are all of that kind;
// without them a bot sees holes in the floor and runs into walls that are not there. 0x809 is what the game tests
// the ground under a biped with.)
static const s_collision_test_flags k_bot_world_solid_flags = { 0x0809u, 0x2985u };

// ---- 3D math helpers ----

static float vec_dist_sq(const real_point3d &a, const real_point3d &b)
{
    float dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
    return dx * dx + dy * dy + dz * dz;
}

static float vec_dist(const real_point3d &a, const real_point3d &b)
{
    return sqrtf(vec_dist_sq(a, b));
}

static float vec_dist_2d(const real_point3d &a, const real_point3d &b)
{
    float dx = b.x - a.x, dy = b.y - a.y;
    return sqrtf(dx * dx + dy * dy);
}

static float wrap_yaw(float a)
{
    while (a < 0.0f) a += k_two_pi;
    while (a >= k_two_pi) a -= k_two_pi;
    return a;
}

static float angle_diff(float from, float to)
{
    float d = to - from;
    while (d > k_pi) d -= k_two_pi;
    while (d < -k_pi) d += k_two_pi;
    return d;
}

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static bool bot_has_los(const real_point3d &from, const real_point3d &to, long ignore_a, long ignore_b)
{
    real_vector3d delta;
    delta.i = to.x - from.x;
    delta.j = to.y - from.y;
    delta.k = to.z - from.z;
    collision_result hit;
    memset(&hit, 0, sizeof(hit));
    return !collision_test_vector(k_ai_line_of_sight_default_flags, false, &from, &delta, ignore_a, ignore_b, NONE, &hit);
}

// How level the surface a ray hit is: 1 flat, 0 a wall. Ground steeper than a player can stand on (about 45
// degrees: the rocks and sloping rim round the outside of a map) slides them down it, and is not somewhere to walk
// or to land. (A surface that reports no direction counts as level.)
static const float k_bot_steep = 0.72f;

static const float k_bot_slip = 0.819f; // 35 degrees, the game's own limit for those (g_default_slip_surface_maximum_angle)

static float bot_hit_levelness(const collision_result &hit)
{
    float i = hit.plane.n.i, j = hit.plane.n.j, k = hit.plane.n.k;
    float len2 = i * i + j * j + k * k;
    if (len2 < 0.8f || len2 > 1.25f)
        return 1.0f;
    // What the level's makers marked as a surface to slide off (the game slides a player down one of those from
    // 35 degrees) is no floor at all.
    if ((hit.flags & (1 << 6)) != 0 && fabsf(k) < k_bot_slip)
        return 0.0f;
    return fabsf(k);
}

static bool bot_ray_solid(const real_point3d &from, const real_vector3d &delta, long ignore_unit, float *out_t,
    float *out_level = 0, real_vector3d *normal = nullptr)
{
    collision_result hit;
    memset(&hit, 0, sizeof(hit));
    if (collision_test_vector(k_bot_world_solid_flags, false, &from, &delta, ignore_unit, NONE, NONE, &hit)) {
        if (out_t)
            *out_t = hit.t;
        if (out_level)
            *out_level = bot_hit_levelness(hit);
        if (normal)
            *normal = hit.plane.n;
        return true;
    }
    return false;
}

// The map itself for building the waypoint graph: level geometry, Forge pieces, scenery and machines, but not
// vehicles (they drive away, and a Warthog parked on a route at the start of a match must not close it for good).
static const s_collision_test_flags k_bot_world_static_flags = { 0x0809u, 0x2981u };

static long g_static_rays; // how many have been cast (the graph builder spends a fixed number a tick)
// Set while a big vehicle is being put on the map (mp_bots_terrain.inl): the map's own tests then see vehicles too.
static bool g_nav_solid_vehicles = false;

static bool bot_ray_static(const real_point3d &from, const real_vector3d &delta, float *out_t, float *out_level = 0)
{
    g_static_rays++;
    collision_result hit;
    memset(&hit, 0, sizeof(hit));
    if (collision_test_vector(g_nav_solid_vehicles ? k_bot_world_solid_flags : k_bot_world_static_flags, false, &from,
            &delta, NONE, NONE, NONE, &hit))
    {
        if (out_t)
            *out_t = hit.t;
        if (out_level)
            *out_level = bot_hit_levelness(hit);
        return true;
    }
    return false;
}

// Test the world BSP at the body's radius, then sample across the diameter
// for placed scenery and Forge pieces which the BSP-only sphere query omits.
static bool nav_body_blocked(const real_point3d &p, float radius)
{
    ++g_static_rays;
    if (collision_test_sphere(k_bot_world_static_flags, &p, radius, NONE, NONE))
        return true;
    const float diameter = 2.f * radius;
    return bot_ray_static({p.x - radius, p.y, p.z}, {diameter, 0.f, 0.f}, nullptr) ||
        bot_ray_static({p.x, p.y - radius, p.z}, {0.f, diameter, 0.f}, nullptr) ||
        bot_ray_static({p.x, p.y, p.z - radius}, {0.f, 0.f, diameter}, nullptr);
}

static void record_action_spot(const real_point3d &pos, long tick, long source_abs)
{
    // Merge into an existing nearby spot if within 4.5 world units.
    int oldest_idx = 0;
    long oldest_tick = g_action_spots[0].tick;
    for (int i = 0; i < BOT_MAX_ACTION_SPOTS; i++) {
        if (g_action_spots[i].tick > 0 && tick - g_action_spots[i].tick < 180 &&
            vec_dist_sq(g_action_spots[i].pos, pos) < 20.25f)
        {
            g_action_spots[i].pos = pos;
            g_action_spots[i].tick = tick;
            g_action_spots[i].source_player_abs = source_abs;
            return;
        }
        if (g_action_spots[i].tick < oldest_tick) {
            oldest_tick = g_action_spots[i].tick;
            oldest_idx = i;
        }
    }
    g_action_spots[oldest_idx].pos = pos;
    g_action_spots[oldest_idx].tick = tick;
    g_action_spots[oldest_idx].source_player_abs = source_abs;
}

static void update_live_action_spots(long now_tick)
{
    if (now_tick == g_action_scan_tick)
        return;
    if (now_tick < g_action_scan_tick)
        memset(g_action_spots, 0, sizeof(g_action_spots));
    g_action_scan_tick = now_tick;
    if ((now_tick & 3) != 0) // scan at ~7.5 Hz
        return;

    s_data_array *players = tls_player_data();
    if (!players || !players->data)
        return;
    c_data_iterator<player_datum> it;
    it.begin(players);
    while (it.next()) {
        player_datum *pl = it.get_datum();
        if (!pl || (pl->flags & 2) != 0 || pl->unit_index == NONE)
            continue;
        unit_datum *u = (unit_datum *)object_try_and_get_unsafe_and_verify_type(pl->unit_index, _object_mask_unit);
        if (!u)
            continue;
        // A fight that can be heard: active firearm gunfire (never silent melee swings or hidden vitality drops).
        long abs_index = it.get_index() & 0xFFFF;
        if (u->unit.primary_trigger > 0.15f) {
            signed char ws = u->unit.current_weapon_set.weapon_indices[0];
            long w_idx = (ws >= 0 && ws < 4) ? u->unit.weapon_object_indices[ws] : NONE;
            if (w_idx != NONE && !weapon_is_melee_only(w_idx))
                record_action_spot(u->object.position, now_tick, abs_index);
        }
    }
}

// `been_there`: a place the bot has already gone to look at and found nothing to shoot (0: none). Fights heard from
// around there are left alone. Occluded gunfire is attenuated by walls and resolved to room-level bearing.
static bool find_nearest_action_spot(const real_point3d &my_pos, long my_abs, long now_tick, float max_dist,
    const real_point3d *been_there, real_point3d *out_pos)
{
    float best_score = 1e30f;
    bool found = false;
    real_point3d ear = { my_pos.x, my_pos.y, my_pos.z + 0.55f };
    for (int i = 0; i < BOT_MAX_ACTION_SPOTS; i++) {
        long age = now_tick - g_action_spots[i].tick;
        if (g_action_spots[i].tick <= 0 || age < 0 || age > 180) // 6s decay
            continue;
        if (g_action_spots[i].source_player_abs == my_abs)
            continue;
        const real_point3d &sp = g_action_spots[i].pos;
        float d = vec_dist(my_pos, sp);
        if (d < 2.2f || d > max_dist)
            continue;
        if (been_there && vec_dist_sq(*been_there, sp) < 9.0f * 9.0f)
            continue;
        // Fair acoustic attenuation: gunfire behind solid walls carries ~58% as far and carries slight room uncertainty.
        real_vector3d to_s = { sp.x - ear.x, sp.y - ear.y, (sp.z + 0.5f) - ear.z };
        bool occluded = bot_ray_static(ear, to_s, 0);
        if (occluded && d > max_dist * 0.58f)
            continue;
        float score = d * (occluded ? 1.25f : 1.0f) + (float)age * 0.08f;
        if (score < best_score) {
            best_score = score;
            *out_pos = sp;
            found = true;
        }
    }
    return found;
}

static bool bot_sim_enabled(void);
static bool bot_tele_on(void);
static void bot_tele_out(const char *line);
static int g_record_epoch;
static void journey_reset_match();
#include "mp_bots_reliability.inl"

static void diag_graph_update(int node, int dest, int added);
static void nav_add_edge(int a, int b)
{
    if (a == b || a < 0 || b < 0 || a >= g_nav.count || b >= g_nav.count)
        return;
    s_bot_waypoint &na = g_nav.nodes[a];
    for (int i = 0; i < na.neighbor_count; i++) {
        if (na.neighbors[i] == b)
            return;
    }
    g_train_use_valid = false;
    if (na.neighbor_count < BOT_MAX_NEIGHBORS) {
        na.neighbors[na.neighbor_count++] = (short)b;
        diag_graph_update(a, b, 1);
        return;
    }
    // Full: the new link takes the place of the longest one if it is shorter (the far end of a long link can
    // still be reached by way of the nearer waypoints).
    int longest = -1;
    float longest_d2 = vec_dist_sq(na.pos, g_nav.nodes[b].pos);
    for (int i = 0; i < na.neighbor_count; i++) {
        float d2 = vec_dist_sq(na.pos, g_nav.nodes[na.neighbors[i]].pos);
        if (d2 > longest_d2) {
            longest_d2 = d2;
            longest = i;
        }
    }
    if (longest >= 0) {
        na.neighbors[longest] = (short)b;
        diag_graph_update(a, b, 2);
    }
}

// The highest step a player gets up with a jump, crouching in the air to clear the edge (as the bots do: see
// _bot_jump_ledge). Playtests showed players jumping onto ledges 0.76-0.80 high (Cold Storage's and Epitaph's upper
// walkways) that an older limit of 0.72 refused, so the bots' map could drop off those walkways but never get back up.
static const float k_bot_hop = 0.86f;

// Given the floor heights read along a straight line, can a player travel it (in the given direction)? Each step
// may rise by a walkable slope, or by a hop no higher than a jump (at most two hops per edge, counting the things
// in the way that have to be jumped over); drops are fine up to a long fall.
static bool nav_profile_passable(const float *floor_z, int n, bool reverse, float walk_rise, int hops)
{
    for (int i = 1; i < n; i++) {
        float from = reverse ? floor_z[n - i] : floor_z[i - 1];
        float to = reverse ? floor_z[n - 1 - i] : floor_z[i];
        float rise = to - from;
        if (rise < -3.5f)
            return false;
        if (rise > walk_rise) {
            if (rise > k_bot_hop || ++hops > 2)
                return false;
        }
    }
    return hops <= 2;
}

// Why candidate waypoints and links were turned down while the graph grew (written to the log when it is done).
static int g_nav_why[8]; // 0 outside box, 1 no ground, 2 covered, 3 no headroom, 4 wall, 5 gap in floor, 6 too steep, 7 kept

// Is the way between two points clear at body width?
#include "mp_bots_bounds.inl"

static bool nav_segment_clear(const real_point3d &from, const real_point3d &to, float sx, float sy)
{
    real_vector3d ray = { to.x - from.x, to.y - from.y, to.z - from.z };
    real_point3d l = { from.x + sx, from.y + sy, from.z };
    real_point3d r = { from.x - sx, from.y - sy, from.z };
    return !bot_ray_static(from, ray, 0) && !bot_ray_static(l, ray, 0) && !bot_ray_static(r, ray, 0);
}

// Moves a spot a player could stand on away from whatever is within a body's width of it at the waist (a wall, a
// pillar, a railing), so that it is somewhere a player's middle can actually be: a player cannot walk with their
// centre against a wall. Waypoints left against walls have links that look blocked (the line between two of them
// runs inside the wall's width) where a player walks past freely. Between two walls closer together than that, the
// spot ends up between them. False when moving it took it off the ground it was on.
static const float k_bot_body_clear = 0.30f;

static bool nav_stand_clear(real_point3d *c)
{
    for (int pass = 0; pass < 2; pass++) {
        real_point3d waist = { c->x, c->y, c->z + 0.48f };
        float px = 0.0f, py = 0.0f, deepest = 0.0f;
        for (int d = 0; d < 8; d++) {
            float ang = (float)d * (k_two_pi / 8.0f);
            float cx = cosf(ang), cy = sinf(ang);
            real_vector3d out = { cx * k_bot_body_clear, cy * k_bot_body_clear, 0.0f };
            float t = 1.0f;
            if (!bot_ray_static(waist, out, &t))
                continue;
            float push = (1.0f - t) * k_bot_body_clear + 0.02f;
            px -= cx * push;
            py -= cy * push;
            if (push > deepest)
                deepest = push;
        }
        if (deepest <= 0.0f)
            return true;
        // (Several rays find the same wall: together they may not push further than a corner would need.)
        float len = sqrtf(px * px + py * py), most = deepest * 1.42f;
        if (len > most) {
            px *= most / len;
            py *= most / len;
        }
        if (len < 0.01f)
            return true; // held between two walls
        c->x += px;
        c->y += py;
        real_point3d from = { c->x, c->y, c->z + 0.5f };
        real_vector3d down = { 0.0f, 0.0f, -1.1f };
        float hit_t = 1.0f, level = 1.0f;
        if (!bot_ray_static(from, down, &hit_t, &level) || level < k_bot_steep)
            return false;
        c->z = from.z - 1.1f * hit_t;
    }
    return true;
}

// Why the last link tested was turned down, and how many steps along it (for the report on links a player has
// walked that this test refuses): 0 it was not, 1 out of range, 5 no floor under it, 44 another floor between the
// line and the far waypoint, 41 something in the way that cannot be jumped, 42 a third thing to jump, 43 no room over a step, 6 too high or too steep to climb,
// 45 it crosses the edge of the map.
static int g_nav_edge_why;
static int g_nav_edge_at;

// Tests the straight line between two waypoints and reports, separately for each direction, whether a player can
// travel it. The line is followed along the ground a short step at a time, as a player walking it would go: over
// the brow of a ramp, up and down steps, off ledges. There must be floor under all of it, and each step must be
// clear at body width, or have only something low enough to jump in the way (a railing, a kerb). The floor heights
// then decide direction: walking off a ledge is allowed, walking up a wall too tall to jump is not.
static void nav_test_edge(int a, int b, bool *a_to_b, bool *b_to_a)
{
    *a_to_b = false;
    *b_to_a = false;
    g_nav_edge_why = 1; // out of range, until it gets further
    g_nav_edge_at = 0;
    const real_point3d &na = g_nav.nodes[a].pos;
    const real_point3d &nb = g_nav.nodes[b].pos;
    float d2 = vec_dist_sq(na, nb);
    // Waypoints up to 6 world units apart.
    if (d2 > 36.0f || d2 < 0.25f || fabsf(na.z - nb.z) > 3.0f)
        return;
    float dx = nb.x - na.x, dy = nb.y - na.y;
    float hlen = sqrtf(dx * dx + dy * dy);
    if (hlen < 0.3f)
        return; // one above the other
    float sx = (-dy / hlen) * 0.24f;
    float sy = (dx / hlen) * 0.24f;

    int steps = (int)(hlen / 0.45f) + 1;
    if (steps > 16) steps = 16;
    float seg = hlen / (float)steps;
    float walk_rise = seg * 0.75f + 0.08f;

    // The floor along the line, each reading taken from a jump's height above the one before, so the line follows
    // the surface a player would be on and not a floor above or below it.
    float floor_z[18];
    floor_z[0] = na.z;
    for (int i = 1; i < steps; i++) {
        float t = (float)i / (float)steps;
        real_point3d from = { na.x + dx * t, na.y + dy * t, floor_z[i - 1] + 0.80f };
        real_vector3d down = { 0.0f, 0.0f, -4.4f };
        float hit_t = 1.0f;
        if (!bot_ray_static(from, down, &hit_t)) {
            g_nav_why[5]++;
            g_nav_edge_why = 5;
            g_nav_edge_at = i;
            return; // no floor under the line: a pit or the edge of the map
        }
        floor_z[i] = from.z - 4.4f * hit_t;
    }
    // The far end. Coming along the line, the floor found at the far waypoint has to be the one that waypoint is
    // on. If there is another floor above it there, the waypoint is on the storey below and the line does not lead
    // to it: it ends on the floor above, and a link down "through" that floor is one no player can take.
    {
        real_point3d from = { nb.x, nb.y, floor_z[steps - 1] + 0.80f };
        real_vector3d down = { 0.0f, 0.0f, -4.4f };
        float hit_t = 1.0f;
        if (bot_ray_static(from, down, &hit_t) && from.z - 4.4f * hit_t > nb.z + 0.35f) {
            g_nav_why[5]++;
            g_nav_edge_why = 44;
            g_nav_edge_at = steps;
            return;
        }
    }
    floor_z[steps] = nb.z;

    // Not across the edge of the map (a kill zone, or a barrier nothing shows: see mp_bots_bounds.inl).
    for (int i = 1; i <= steps; i += 2) {
        float t = (float)i / (float)steps;
        real_point3d at = { na.x + dx * t, na.y + dy * t, floor_z[i] };
        if (bot_out_of_bounds(at)) {
            g_nav_why[0]++;
            g_nav_edge_why = 45;
            g_nav_edge_at = i;
            return;
        }
    }

    // Room to get through each step of it.
    int obstacle_hops = 0;
    for (int i = 0; i < steps; i++) {
        float t0 = (float)i / (float)steps, t1 = (float)(i + 1) / (float)steps;
        float z0 = floor_z[i], z1 = floor_z[i + 1];
        real_point3d p0 = { na.x + dx * t0, na.y + dy * t0, z0 };
        real_point3d p1 = { na.x + dx * t1, na.y + dy * t1, z1 };
        if (fabsf(z1 - z0) <= walk_rise) {
            // Level or sloping ground: clear at the waist and at the head.
            real_point3d w0 = { p0.x, p0.y, z0 + 0.48f }, w1 = { p1.x, p1.y, z1 + 0.48f };
            real_point3d h0 = { p0.x, p0.y, z0 + 0.68f };
            real_vector3d head = { p1.x - p0.x, p1.y - p0.y, z1 - z0 };
            if (nav_segment_clear(w0, w1, sx, sy) && !bot_ray_static(h0, head, 0))
                continue;
            // Something in the way. If it is clear a little higher it can be jumped.
            real_point3d j0 = { p0.x, p0.y, z0 + 0.88f }, j1 = { p1.x, p1.y, z1 + 0.88f };
            bool over = nav_segment_clear(j0, j1, sx, sy);
            if (!over || ++obstacle_hops > 2) {
                g_nav_why[4]++;
                g_nav_edge_why = over ? 42 : 41;
                g_nav_edge_at = i;
                return;
            }
        } else {
            // A step up or a drop: clear across the top of it.
            float top = (z0 > z1 ? z0 : z1) + 0.48f;
            real_point3d w0 = { p0.x, p0.y, top }, w1 = { p1.x, p1.y, top };
            if (!nav_segment_clear(w0, w1, sx, sy)) {
                g_nav_why[4]++;
                g_nav_edge_why = 43;
                g_nav_edge_at = i;
                return;
            }
        }
    }

    *a_to_b = nav_profile_passable(floor_z, steps + 1, false, walk_rise, obstacle_hops);
    *b_to_a = nav_profile_passable(floor_z, steps + 1, true, walk_rise, obstacle_hops);
    if (!*a_to_b && !*b_to_a)
        g_nav_why[6]++;
    g_nav_edge_why = (*a_to_b || *b_to_a) ? 0 : 6;
}

static void nav_connect_pair(int a, int b)
{
    bool a_to_b = false, b_to_a = false;
    nav_test_edge(a, b, &a_to_b, &b_to_a);
    if (a_to_b)
        nav_add_edge(a, b);
    if (b_to_a)
        nav_add_edge(b, a);
}

// Connects a waypoint added after the graph was seeded to the waypoints within `radius` of it.
static void nav_connect_node(int idx, float radius)
{
    float r2 = radius * radius;
    for (int j = 0; j < g_nav.count; j++) {
        if (j != idx && vec_dist_sq(g_nav.nodes[idx].pos, g_nav.nodes[j].pos) <= r2)
            nav_connect_pair(idx, j);
    }
}

static void nav_remove_edge(int a, int b)
{
    if (a < 0 || b < 0 || a >= g_nav.count || b >= g_nav.count)
        return;
    s_bot_waypoint &na = g_nav.nodes[a];
    for (int i = 0; i < na.neighbor_count; i++) {
        if (na.neighbors[i] == b) {
            g_train_use_valid = false;
            na.neighbors[i] = na.neighbors[na.neighbor_count - 1];
            na.neighbor_count--;
            diag_graph_update(a, b, 0);
            return;
        }
    }
}

static void nav_tmp_cut(int a, int b, long object, long now_tick, long hold); // (mp_bots_terrain.inl)
static long g_strike_tick; // (the game tick, for the links closed for a while below)

#include "mp_bots_connectivity.inl"

// A bot got stuck walking the link a -> b. The first time may be bad luck (another player in the way). The second
// time the link is taken out of the graph, so routes stop using a way that does not work in practice.
// On a map made by the survey (or shipped with the game) every link was tested against the level with the player's
// own physics: a bot stuck on one was stopped by something else (a player, a scrum at a door, its own footing), so the
// link is only closed for a while, as for a thing in the way. Taken out for good, one stuck bot after another split
// the map in pieces in the course of a match, and bots found no way to the objective.
static bool nav_strike_edge(int a, int b)
{
    if (a < 0 || b < 0 || a == b || a >= g_nav.count || b >= g_nav.count)
        return false;
    // (Nothing a bot runs into while a map is being made to ship changes it: the survey alone goes in.)
    if (bot_nav_bake_enabled())
        return false;
    // (Not one the player has walked more than once: it works, and what stopped the bot was something else.)
    const s_bot_train_link *shown = bot_train_find_link(a, b);
    if (shown && shown->uses >= 2 && !(shown->flags & _bot_train_link_jumped))
        return false;
    for (int i = 0; i < 12; i++) {
        if (g_nav.strike_from[i] == a + 1 && g_nav.strike_to[i] == b + 1) {
            g_nav.strike_from[i] = 0;
            if (g_nav.surveyed) {
                // Never the last ways off a spot: closing those strands every bot standing there (on a ledge with
                // one way down, they all stood still until it opened again).
                if (g_nav.nodes[a].neighbor_count < 3)
                    return false;
                // Nor the only way to what is beyond it, however many other ways lead off here: closing a jump up to a
                // deck took the hill on it away from every bot at once. The bot's own delay on the leg still counts.
                if (!nav_has_way_round(a, b))
                    return false;
                nav_tmp_cut(a, b, NONE, g_strike_tick, 240);
                return true;
            }
            nav_remove_edge(a, b);
            bot_map_note_given_up(a, b);
            return true;
        }
    }
    g_nav.strike_from[g_nav.strike_next] = (short)(a + 1);
    g_nav.strike_to[g_nav.strike_next] = (short)(b + 1);
    g_nav.strike_next = (g_nav.strike_next + 1) % 12;
    return false;
}

// Grows the graph from waypoint i: looks a couple of world units out in twelve directions for ground a player can
// stand on, and keeps each spot that can be walked, hopped or dropped to from i and is not already covered by
// another waypoint. Where the full step finds nothing (the edge of a narrow walkway, a wall) a shorter step is
// tried, so the graph follows bridges and ledges narrower than its usual spacing. The new waypoints are grown from
// in their turn, so the graph spreads over everything reachable from the seeds: up ramps and stairs, onto ledges a
// jump high, down off drops.
static void nav_flood_expand(int i)
{
    const float k_steps[2] = { g_nav.step, g_nav.step * 0.56f };
    const float k_spacing[2] = { g_nav.step * 0.8f, g_nav.step * 0.48f };
    const float link_radius = g_nav.step * 1.5f;
    const real_point3d p = g_nav.nodes[i].pos;
    for (int d = 0; d < 12; d++) {
        float ang = (float)d * (k_two_pi / 12.0f) + 0.13f;
        for (int pass = 0; pass < 2; pass++) {
            if (g_nav.count >= BOT_MAX_WAYPOINTS - 24)
                return;
            real_point3d c = { p.x + cosf(ang) * k_steps[pass], p.y + sinf(ang) * k_steps[pass], p.z };
            if (c.x < g_nav.min_x || c.x > g_nav.max_x || c.y < g_nav.min_y || c.y > g_nav.max_y) {
                g_nav_why[0]++;
                continue;
            }
            // Ground under the spot, from a little above waypoint height down to a storey below.
            real_point3d from = { c.x, c.y, p.z + 1.0f };
            real_vector3d down = { 0.0f, 0.0f, -4.2f };
            float hit_t = 1.0f, level = 1.0f;
            if (!bot_ray_static(from, down, &hit_t, &level)) {
                g_nav_why[1]++;
                continue;
            }
            if (level < k_bot_steep) {
                g_nav_why[1]++;
                continue; // too steep to stand on
            }
            c.z = from.z - 4.2f * hit_t;
            if (c.z < g_nav.min_z || c.z > g_nav.max_z) {
                g_nav_why[0]++;
                continue;
            }
            bool covered = false;
            float spacing_sq = k_spacing[pass] * k_spacing[pass];
            for (int j = 0; j < g_nav.count && !covered; j++)
                covered = (vec_dist_sq(g_nav.nodes[j].pos, c) < spacing_sq);
            if (covered) {
                g_nav_why[2]++;
                break; // this direction is already taken care of
            }
            // Stood clear of the walls (which may bring it to where there is a waypoint already).
            if (!nav_stand_clear(&c)) {
                g_nav_why[1]++;
                continue;
            }
            for (int j = 0; j < g_nav.count && !covered; j++)
                covered = (vec_dist_sq(g_nav.nodes[j].pos, c) < spacing_sq);
            if (covered) {
                g_nav_why[2]++;
                break;
            }
            // Room to stand.
            real_point3d feet = { c.x, c.y, c.z + 0.12f };
            real_vector3d up = { 0.0f, 0.0f, 0.70f };
            if (bot_ray_static(feet, up, 0)) {
                g_nav_why[3]++;
                continue;
            }
            // Inside the map as its makers marked it.
            if (bot_out_of_bounds(c)) {
                g_nav_why[0]++;
                continue;
            }
            int idx = g_nav.count++;
            g_nav.nodes[idx].pos = c;
            g_nav.nodes[idx].neighbor_count = 0;
            g_nav.nodes[idx].kind = 4;
            g_nav.nodes[idx].sight = 0;
            g_nav.nodes[idx].vantage = 0.0f;
            bool out = false, back = false;
            nav_test_edge(i, idx, &out, &back);
            if (!out) {
                g_nav.count--;
                continue;
            }
            g_nav_why[7]++;
            nav_add_edge(i, idx);
            if (back)
                nav_add_edge(idx, i);
            for (int j = 0; j < idx; j++) {
                if (j != i && vec_dist_sq(g_nav.nodes[j].pos, c) < link_radius * link_radius)
                    nav_connect_pair(idx, j);
            }
            break;
        }
    }
}

// Takes one waypoint out of use: a bot keeps getting stuck trying to reach it.
static void nav_kill_node(int idx)
{
    if (idx < 0 || idx >= g_nav.count)
        return;
    for (int i = 0; i < g_nav.count; i++)
        nav_remove_edge(i, idx);
    g_nav.nodes[idx].neighbor_count = 0;
    g_nav.nodes[idx].kind = 5;
    bot_map_note_given_up(idx, -1);
}

// Can a player walk from the bots' map to this spot? The ground is followed from the waypoints nearest to it, the
// way the map's own links are tested: so a spot behind a fence, over a drop or past the edge of the map is not
// somewhere to set off for, however near it is.
static bool nav_can_walk_to(const real_point3d &spot)
{
    if (g_nav.count <= 0 || g_nav.count >= BOT_MAX_WAYPOINTS - 1)
        return false;
    real_point3d from = { spot.x, spot.y, spot.z + 0.6f };
    real_vector3d down = { 0.0f, 0.0f, -2.6f };
    float hit_t = 1.0f, level = 1.0f;
    if (!bot_ray_static(from, down, &hit_t, &level) || level < k_bot_steep)
        return false;
    real_point3d c = { spot.x, spot.y, from.z - 2.6f * hit_t };
    if (bot_out_of_bounds(c))
        return false;
    int near_node[4] = { -1, -1, -1, -1 };
    float near_d[4] = { 36.0f, 36.0f, 36.0f, 36.0f };
    for (int i = 0; i < g_nav.count; i++) {
        const s_bot_waypoint &wp = g_nav.nodes[i];
        if (wp.kind == 5 || wp.neighbor_count == 0)
            continue;
        float d = vec_dist_sq(wp.pos, c);
        for (int k = 0; k < 4; k++) {
            if (d < near_d[k]) {
                for (int m = 3; m > k; m--) {
                    near_d[m] = near_d[m - 1];
                    near_node[m] = near_node[m - 1];
                }
                near_d[k] = d;
                near_node[k] = i;
                break;
            }
        }
    }
    // (The spot stands in as a waypoint for the length of the test.)
    int idx = g_nav.count++;
    g_nav.nodes[idx].pos = c;
    g_nav.nodes[idx].neighbor_count = 0;
    g_nav.nodes[idx].kind = 4;
    bool ok = false;
    for (int k = 0; k < 4 && !ok; k++) {
        if (near_node[k] < 0)
            continue;
        if (near_d[k] < 0.3f) {
            ok = true;
            break;
        }
        bool out = false, back = false;
        nav_test_edge(near_node[k], idx, &out, &back);
        ok = out;
    }
    g_nav.count--;
    return ok;
}

static void bot_bounds_report(void)
{
    if (!bot_tele_on() && !bot_log_enabled())
        return;
    const scenario *sc = global_scenario;
    char line[200];
    csnzprintf(line, sizeof(line), "botsim B waypoints=%d kill_zones=%ld out_of_bounds=%d links_cut=%d\n", g_nav.count,
        sc ? (long)sc->kill_trigger_volume_indices.count : 0L, g_bounds_removed, g_bounds_cut);
    if (bot_tele_on())
        bot_tele_out(line);
    else
        bot_log(line);
}

// (For the simulation's report: one line for each waypoint taken out, 1, and each link cut, 2, and which of the
// game's marks it was: 1 a kill zone, 2 a soft barrier.)
static void bot_bounds_note(int what, const real_point3d &a, const real_point3d &b)
{
    if (!bot_tele_on())
        return;
    real_point3d waist = { a.x, a.y, a.z + 0.4f };
    char line[200];
    csnzprintf(line, sizeof(line), "botsim BX what=%d why=%d x=%ld y=%ld z=%ld bx=%ld by=%ld bz=%ld\n", what,
        bot_in_kill_zone(waist) ? 1 : 2, (long)(a.x * 100.0f), (long)(a.y * 100.0f), (long)(a.z * 100.0f),
        (long)(b.x * 100.0f), (long)(b.y * 100.0f), (long)(b.z * 100.0f));
    bot_tele_out(line);
}

// Goes over the map once for waypoints and links that are out of bounds by the game's own marks: a map remembered
// from before those were asked has them, and a map just grown has none (it asks as it grows).
static void nav_bounds_tick(void)
{
    if (g_bounds_scenario != g_nav.built_for_scenario) {
        g_bounds_scenario = g_nav.built_for_scenario;
        g_bounds_cursor = 0;
        g_bounds_checked = false;
        g_bounds_removed = 0;
        g_bounds_cut = 0;
    }
    if (g_bounds_checked || !g_nav.flood_done)
        return;
    int looked = 0;
    while (g_bounds_cursor < g_nav.count && looked < 24) {
        int i = g_bounds_cursor++;
        looked++;
        s_bot_waypoint &wp = g_nav.nodes[i];
        if (wp.kind == 5)
            continue;
        if (bot_out_of_bounds(wp.pos)) {
            bot_bounds_note(1, wp.pos, wp.pos);
            nav_kill_node(i);
            g_bounds_removed++;
            continue;
        }
        for (int k = wp.neighbor_count - 1; k >= 0; k--) {
            int b = wp.neighbors[k];
            if (b < 0 || b >= g_nav.count)
                continue;
            if (vec_dist_sq(wp.pos, g_nav.nodes[b].pos) > 1.0f && bot_line_out_of_bounds(wp.pos, g_nav.nodes[b].pos)) {
                bot_bounds_note(2, wp.pos, g_nav.nodes[b].pos);
                nav_remove_edge(i, b);
                g_bounds_cut++;
            }
        }
    }
    if (g_bounds_cursor >= g_nav.count) {
        g_bounds_checked = true;
        // (What was cut may leave places there is no way back from: those are looked for again.)
        if (g_bounds_removed > 0 || g_bounds_cut > 0)
            g_nav.pruned_count = 0;
        bot_bounds_report();
    }
}

// A survey starts on player starts, variant markers and actual players. An item on
// a roof can seed a bigger network than the playable floor, but is not a start.
#include "mp_bots_traversals.inl"

static bool nav_play_anchor(const s_bot_waypoint &wp)
{
    return wp.kind == 0 || wp.kind == 2 || wp.kind == 3;
}

// Topology is independent of today's movement traits and temporary
// blocks. A deck with a jump as its sole return must survive pruning.
template<class Visitor> static void nav_topology_exits(int i, Visitor visit)
{
    const auto &wp = g_nav.nodes[i];
    if (wp.kind == 5)
        return;
    for (int k = 0; k < wp.neighbor_count; ++k) {
        int to = wp.neighbors[k];
        if (to >= 0 && to < g_nav.count && g_nav.nodes[to].kind != 5)
            visit(to);
    }
    for (int id = g_nav_lanes.head[i]; id; id = g_nav_lanes.lanes[id].next) {
        const auto &e = g_nav_lanes.lanes[id].edge;
        if (nav_lane_node(e.from) && nav_lane_node(e.to))
            visit(e.to);
    }
}

// Keep directed paths from a playable start back to any playable start. This also
// preserves separate playable regions and one-way routes between them. The old
// largest-component estimate is only a fallback for a graph without anchors.
static int nav_prune_topology(int &best_size)
{
    static int rev_start[BOT_MAX_WAYPOINTS + 1];
    static int rev_fill[BOT_MAX_WAYPOINTS];
    static short rev_list[BOT_MAX_WAYPOINTS * BOT_MAX_NEIGHBORS + k_nav_lane_limit];
    static short queue[BOT_MAX_WAYPOINTS];
    static unsigned char fwd[BOT_MAX_WAYPOINTS], back[BOT_MAX_WAYPOINTS], can_return[BOT_MAX_WAYPOINTS];
    int n = g_nav.count;
    if (n < 8 || g_nav.seeded_count < 1)
        return 0;
    memset(rev_start, 0, sizeof(rev_start));
    for (int i = 0; i < n; i++) {
        nav_topology_exits(i, [&](int to) { ++rev_start[to + 1]; });
    }
    for (int i = 0; i < n; i++)
        rev_start[i + 1] += rev_start[i];
    for (int i = 0; i < n; i++)
        rev_fill[i] = rev_start[i];
    for (int i = 0; i < n; i++) {
        nav_topology_exits(i, [&](int to) { rev_list[rev_fill[to]++] = (short)i; });
    }

    best_size = 0;
    int stride = g_nav.seeded_count / 6;
    if (stride < 1)
        stride = 1;
    int anchors = 0;
    if (g_nav.surveyed) {
        for (int i = 0; i < n; ++i)
            if (nav_play_anchor(g_nav.nodes[i]) && (g_nav.nodes[i].neighbor_count || g_nav_lanes.head[i]))
                ++anchors;
    }
    for (int seed = 0; seed < g_nav.seeded_count; seed += stride) {
        memset(fwd, 0, n);
        memset(back, 0, n);
        int head = 0, tail = 0;
        for (int i = 0; i < n; ++i) {
            if (anchors ? (nav_play_anchor(g_nav.nodes[i]) && (g_nav.nodes[i].neighbor_count || g_nav_lanes.head[i])) : i == seed) {
                fwd[i] = back[i] = 1;
                queue[tail++] = (short)i;
            }
        }
        int roots = tail;
        while (head < tail) {
            int here = queue[head++];
            nav_topology_exits(here, [&](int nb) {
                if (!fwd[nb]) {
                    fwd[nb] = 1;
                    queue[tail++] = (short)nb;
                }
            });
        }
        // The first entries still contain the original roots.
        head = 0;
        tail = roots;
        while (head < tail) {
            int cur = queue[head++];
            for (int k = rev_start[cur]; k < rev_start[cur + 1]; k++) {
                int from = rev_list[k];
                if (!back[from]) {
                    back[from] = 1;
                    queue[tail++] = (short)from;
                }
            }
        }
        int size = 0;
        for (int i = 0; i < n; i++)
            size += (fwd[i] && back[i]);
        if (size > best_size) {
            best_size = size;
            for (int i = 0; i < n; ++i)
                can_return[i] = back[i] && (!g_nav.surveyed || fwd[i]);
        }
        if (anchors)
            break;
    }
    // A graph in small pieces says nothing about which piece is the map.
    if (best_size < (anchors ? 8 : n / 3))
        return 0;
    g_nav.bottom_count = 0;
    int dead = 0;
    for (int i = 0; i < n; i++) {
        s_bot_waypoint &wp = g_nav.nodes[i];
        if (!can_return[i]) {
            if (wp.kind != 5)
                dead++;
            wp.kind = 5;
            wp.neighbor_count = 0;
            continue;
        }
        for (int k = 0; k < wp.neighbor_count;) {
            if (!can_return[wp.neighbors[k]]) {
                g_train_use_valid = false;
                wp.neighbors[k] = wp.neighbors[--wp.neighbor_count];
            }
            else
                k++;
        }
    }
    return dead;
}

static void nav_prune_dead_ends(void)
{
    int best_size = 0;
    int dead = nav_prune_topology(best_size);
    const int n = g_nav.count;
    if (dead > 0 && bot_log_enabled()) {
        char line[128];
        csnzprintf(line, sizeof(line), "mp-bots: %d dead-end waypoints taken out of use (%d of %d reach one another)\n",
            dead, best_size, n);
        bot_log(line);
    }
}

// Adds a waypoint unless one already exists within min_spacing (then returns that one). With snap_to_floor the
// point is dropped onto the ground below it, and skipped (-1) when there is no ground just underneath: a weapon
// sitting on a wall rack or floating Forge piece is not somewhere a player can stand.
static int nav_try_add_point(const real_point3d &pos_in, unsigned char kind, float min_spacing, bool snap_to_floor)
{
    if (g_nav.count >= BOT_MAX_WAYPOINTS)
        return -1;
    real_point3d pos = pos_in;
    if (snap_to_floor) {
        real_point3d from = { pos.x, pos.y, pos.z + 0.35f };
        real_vector3d down = { 0.0f, 0.0f, -1.6f };
        float hit_t = 1.0f;
        if (bot_ray_static(from, down, &hit_t)) {
            pos.z = from.z - 1.6f * hit_t;
            real_point3d clear = pos;
            if (nav_stand_clear(&clear))
                pos = clear;
        }
        else if (kind != 0)
            return -1;
    }
    float min_sq = min_spacing * min_spacing;
    for (int i = 0; i < g_nav.count; i++) {
        if (vec_dist_sq(g_nav.nodes[i].pos, pos) < min_sq)
            return i;
    }
    int idx = g_nav.count++;
    g_nav.nodes[idx].pos = pos;
    g_nav.nodes[idx].neighbor_count = 0;
    g_nav.nodes[idx].kind = kind;
    return idx;
}

// Scores waypoint i as a position to hold: how far it stands above the ground around it, and how much of the
// rest of the map (a spread sample of the other waypoints 6..40 world units away) can be seen from it, ground
// below it counting for more.
static void nav_score_node(int i)
{
    const real_point3d &p = g_nav.nodes[i].pos;
    float sum_z = 0.0f;
    int n = 0;
    for (int j = 0; j < g_nav.count; j++) {
        if (vec_dist_2d(p, g_nav.nodes[j].pos) < 15.0f) {
            sum_z += g_nav.nodes[j].pos.z;
            n++;
        }
    }
    float prominence = (n > 0) ? p.z - sum_z / (float)n : 0.0f;

    int stride = g_nav.count / 40;
    if (stride < 1)
        stride = 1;
    float seen = 0.0f, possible = 0.0f;
    real_point3d from = { p.x, p.y, p.z + 0.6f };
    for (int j = (i * 7) % stride; j < g_nav.count; j += stride) {
        if (j == i)
            continue;
        const real_point3d &q = g_nav.nodes[j].pos;
        float d2 = vec_dist_sq(p, q);
        if (d2 < 36.0f || d2 > 1600.0f)
            continue;
        float weight = (q.z < p.z - 0.5f) ? 1.5f : 1.0f;
        possible += weight;
        real_vector3d ray = { q.x - from.x, q.y - from.y, q.z + 0.5f - from.z };
        if (!bot_ray_static(from, ray, 0))
            seen += weight;
    }
    float sight = (possible > 3.0f) ? seen / possible : 0.0f;
    g_nav.nodes[i].sight = (short)(sight * 100.0f);
    // Height over the surroundings counts most. Long sightlines add to it, but on flat open ground (a beach, a
    // field) they are worth little: everyone can see the bot there too.
    g_nav.nodes[i].vantage = clampf(prominence, -1.5f, 3.0f) * 1.5f +
        sight * 3.0f * clampf(0.35f + prominence * 0.65f, 0.35f, 1.0f);
}

static void nav_finish_vantage(void)
{
    // The score that the best sixth or so of this map's waypoints reach (and never less than clearly raised ground).
    float sorted[BOT_MAX_WAYPOINTS];
    int n = g_nav.count;
    for (int i = 0; i < n; i++) {
        float v = g_nav.nodes[i].vantage;
        int k = i;
        while (k > 0 && sorted[k - 1] > v) {
            sorted[k] = sorted[k - 1];
            k--;
        }
        sorted[k] = v;
    }
    g_nav.vantage_good = (n > 0) ? sorted[(n * 17) / 20] : 0.0f;
    if (g_nav.vantage_good < 1.6f)
        g_nav.vantage_good = 1.6f;
    if (bot_log_enabled() && !g_nav.vantage_ready) {
        char line[128];
        csnzprintf(line, sizeof(line), "mp-bots: positions scored: best %d/100, good from %d/100\n",
            (int)(n > 0 ? sorted[n - 1] * 100.0f : 0.0f), (int)(g_nav.vantage_good * 100.0f));
        bot_log(line);
    }
    // Simulation runs: write the whole graph out once, for port/tools/botsim/plot.py to draw.
    if (bot_tele_on() && !g_nav.vantage_ready) {
        char line[224];
        for (int i = 0; i < g_nav.count; i++) {
            const s_bot_waypoint &wp = g_nav.nodes[i];
            int len = 0;
            csnzprintf(line, sizeof(line), "botsim N i=%d x=%d y=%d z=%d k=%d v=%d s=%d to=", i, (int)(wp.pos.x * 100.0f),
                (int)(wp.pos.y * 100.0f), (int)(wp.pos.z * 100.0f), (int)wp.kind, (int)(wp.vantage * 100.0f), (int)wp.sight);
            while (line[len] != 0)
                len++;
            for (int k = 0; k < wp.neighbor_count && len < (int)sizeof(line) - 8; k++) {
                csnzprintf(line + len, sizeof(line) - len, k ? ",%d" : "%d", (int)wp.neighbors[k]);
                while (line[len] != 0)
                    len++;
            }
            line[len++] = '\n';
            line[len] = 0;
            bot_tele_out(line);
        }
    }
}

static unsigned long bot_map_hash_bytes(unsigned long h, const void *data, unsigned int size)
{
    const unsigned char *b = (const unsigned char *)data;
    for (unsigned int i = 0; i < size; i++)
        h = (h ^ b[i]) * 16777619ul;
    return h;
}

// What is placed on the map, as one number: every object of the map variant in play (what it is, where, which way
// up, and when the game type puts it down). Two matches with the same number are played on the same layout.
static unsigned long bot_map_layout_hash(const c_map_variant *variant)
{
    unsigned long h = 2166136261ul;
    for (int i = 0; i < 640; i++) {
        const s_variant_object_datum &o = variant->objects[i];
        if (!o.flags.test(_variant_object_placement_occupied_slot_bit))
            continue;
        long definition = (o.quota_index >= 0 && o.quota_index < 256) ? variant->quotas[o.quota_index].object_definition_index : -1;
        h = bot_map_hash_bytes(h, &definition, sizeof(definition));
        h = bot_map_hash_bytes(h, &o.position, sizeof(o.position));
        h = bot_map_hash_bytes(h, &o.forward, sizeof(o.forward));
        h = bot_map_hash_bytes(h, &o.up, sizeof(o.up));
        h = bot_map_hash_bytes(h, &o.properties, sizeof(o.properties));
    }
    return h;
}

// What the bots' map depends on beyond the level itself: the large solid objects standing on it (crates, walls,
// machines, scenery), each by what it is and where it stands to the nearest world unit. Weapons, flags, hills and
// spawn points do not count, so game types that place the same solid objects share one map. Taken in any order.
static unsigned long bot_map_terrain_hash(unsigned long *out_count = 0)
{
    s_data_array *objs = tls_object_header_data();
    if (!objs || !objs->data)
        return 0;
    long limit = objs->first_unallocated;
    if (limit > 2048)
        limit = 2048;
    unsigned long sum = 0, count = 0;
    for (long i = 0; i < limit; i++) {
        const s_object_header *hdr = (const s_object_header *)((const unsigned char *)objs->data + i * objs->size);
        if (!hdr || hdr->identifier == 0 || !hdr->datum)
            continue;
        if (hdr->object_type != _object_type_scenery && hdr->object_type != _object_type_crate &&
            hdr->object_type != _object_type_machine && hdr->object_type != _object_type_control)
            continue;
        const object_datum *obj = (const object_datum *)hdr->datum;
        if (obj->parent_object_index != NONE || obj->bounding_radius < 0.6f ||
            !(obj->object_flags & (1ul << _object_has_collision_model_bit)) ||
            (obj->object_flags & ((1ul << _object_hidden_bit) | (1ul << _object_in_limbo_bit))))
            continue;
        // (Not a game type's own marker - a flag stand, a hill, a bomb plate, a territory, a spawn point: those come
        // and go with the game type, and the ground is the same.)
        const s_multiplayer_object_properties *mp = (obj->multiplayer_data_offset != NONE) ?
            (const s_multiplayer_object_properties *)((const char *)obj + obj->multiplayer_properties.offset) : 0;
        if (mp && mp->object_type >= _multiplayer_object_type_spawn_point &&
            mp->object_type <= _multiplayer_object_type_juggernaut_destination)
            continue;
        long key[4] = {
            (long)(obj->definition_index & 0xFFFF),
            (long)floorf(obj->position.x + 0.5f),
            (long)floorf(obj->position.y + 0.5f),
            (long)floorf(obj->position.z + 0.5f),
        };
        sum += bot_map_hash_bytes(2166136261ul, key, sizeof(key));
        count++;
        if (getenv("HALO3_BOT_TERRAIN_LOG")) {
            char line[160];
            csnzprintf(line, sizeof(line), "botsim TO type=%d def=%ld x=%ld y=%ld z=%ld r=%ld\n", (int)hdr->object_type,
                key[0], key[1], key[2], key[3], (long)(obj->bounding_radius * 100.0f));
            port_write_error(line);
        }
    }
    if (out_count)
        *out_count = count;
    return bot_map_hash_bytes(2166136261ul ^ sum, &count, sizeof(count));
}

// The bots' maps that come with the game, one per level as it stands by default (made by navbake.py: the survey run
// once per level, the result kept as it was the moment the survey finished, before any match was played on it). Each
// is a map file without what a player showed: header, waypoints, special links.
struct s_bot_shipped_map {
    long map_id;
    unsigned long terrain;
    unsigned int bytes;
    const unsigned int *data;
};
#include "mp_bots_shipped.inl"
#include "mp_bots_traversal_io.inl"
#include "mp_bots_surface.inl"

// The oldest rules a shipped map may have been made under and still be used (6: the first shipped maps).
static const long k_bot_shipped_min_builder = 8; // (8: the floor, mp_bots_surface.inl)

// Older surveys sometimes saved the roof and deleted the playable storey.
// Deleted links cannot be recovered from the cache. Let the normal incremental
// survey rebuild those maps, including when the bundled copy has the same flaw.
static bool nav_lost_playable_floor(const s_bot_waypoint *nodes, int count)
{
    int dead = 0;
    for (int i = 0; i < count; ++i) {
        if (nav_play_anchor(nodes[i]) && nodes[i].neighbor_count)
            return false;
        dead += nodes[i].kind == 5;
    }
    return dead >= 8 && dead * 4 >= count;
}

static bool bot_map_shipped_usable(const s_bot_shipped_map &e)
{
    if (!e.data || e.bytes < sizeof(s_bot_map_file_header))
        return false;
    s_bot_map_file_header h;
    memcpy(&h, e.data, sizeof(h));
    if (h.count < 8 || h.count > BOT_MAX_WAYPOINTS || h.waypoint_size != sizeof(s_bot_waypoint) ||
        e.bytes < sizeof(h) + h.count * sizeof(s_bot_waypoint))
        return false;
    const auto *nodes = (const s_bot_waypoint *)((const unsigned char *)e.data + sizeof(h));
    return !nav_lost_playable_floor(nodes, h.count);
}

static bool bot_map_shipped_exists(void)
{
    for (int i = 0; i < k_bot_shipped_map_count; i++) {
        if (k_bot_shipped_maps[i].map_id == g_map_memory.map_id && k_bot_shipped_maps[i].terrain == g_map_memory.terrain &&
            bot_map_shipped_usable(k_bot_shipped_maps[i]))
            return true;
    }
    return false;
}

// Puts the shipped map for this level, if there is one for its solid objects as they stand, into g_map_file_buffer
// as a map file of no matches and nothing shown. Its size, or 0.
static unsigned int bot_map_shipped_fill(void)
{
    for (int i = 0; i < k_bot_shipped_map_count; i++) {
        const s_bot_shipped_map &e = k_bot_shipped_maps[i];
        if (e.map_id != g_map_memory.map_id || e.terrain != g_map_memory.terrain || !bot_map_shipped_usable(e))
            continue;
        const unsigned char *blob = (const unsigned char *)e.data;
        s_bot_map_file_header h;
        if (e.bytes < sizeof(h))
            continue;
        memcpy(&h, blob, sizeof(h));
        if (h.count < 8 || h.count > BOT_MAX_WAYPOINTS)
            continue;
        unsigned int nodes = (unsigned int)sizeof(s_bot_waypoint) * (unsigned int)h.count;
        if (e.bytes < sizeof(h) + nodes + sizeof(long))
            continue;
        long specials = 0;
        memcpy(&specials, blob + sizeof(h) + nodes, sizeof(specials));
        if (specials < 0 || specials > BOT_MAX_SPECIAL ||
            e.bytes < sizeof(h) + nodes + sizeof(long) + sizeof(s_nav_special) * (unsigned int)specials)
            continue;
        if (h.builder_version < k_bot_shipped_min_builder || h.builder_version > k_bot_map_builder_version)
            continue;
        h.builder_version = k_bot_map_builder_version;
        h.layout = g_map_memory.layout;
        h.engine = g_map_memory.engine;
        h.matches = 0;
        h.fall_count = 0;
        h.doubt_count = 0;
        unsigned char *p = g_map_file_buffer;
        memcpy(p, &h, sizeof(h));
        p += sizeof(h);
        memcpy(p, blob + sizeof(h), nodes);
        p += nodes;
        memset(p, 0, sizeof(s_bot_training));
        p += sizeof(s_bot_training);
        unsigned int tail = e.bytes - (unsigned int)(sizeof(h) + nodes); // (the special links, then the floor)
        if (tail > sizeof(g_map_file_buffer) - (sizeof(h) + nodes + sizeof(s_bot_training)))
            continue;
        memcpy(p, blob + sizeof(h) + nodes, tail);
        return (unsigned int)(sizeof(h) + nodes + sizeof(s_bot_training)) + tail;
    }
    return 0;
}

// Bake mode (HALO3_BOT_NAV_BAKE=1, navbake.py): the survey's map of each level is written out to be shipped.
static bool bot_nav_bake_enabled(void)
{
    static int on = -1;
    if (on < 0) {
        const char *v = getenv("HALO3_BOT_NAV_BAKE");
        on = (v && v[0] && v[0] != '0') ? 1 : 0;
    }
    return on != 0;
}

// Is the graph whole (grown, pruned and scored), so that what is written is a finished map?
static bool bot_map_graph_settled(void)
{
    return g_nav.flood_done && g_nav.vantage_ready && g_nav.flood_cursor >= g_nav.count &&
        g_nav.vantage_cursor >= g_nav.count && g_nav.count >= 8;
}

static bool bot_map_has_link(const s_bot_waypoint &wp, int to)
{
    for (int k = 0; k < wp.neighbor_count; k++) {
        if (wp.neighbors[k] == to)
            return true;
    }
    return false;
}

static void nav_objects_strip(s_bot_waypoint *out, int count); // (mp_bots_terrain.inl)
static void nav_tmp_cuts_strip(s_bot_waypoint *out, int count);
static void bot_portals_strip(s_bot_waypoint *out, int count, long *out_special_count); // (mp_bots_lifts.inl)
static float bot_portal_edge_cost(int from_wp, int to_wp, float default_cost);

static void bot_map_memory_save(long current_tick)
{
    if (!g_map_memory.active || !bot_map_graph_settled())
        return;
    s_bot_map_file_header *header = (s_bot_map_file_header *)g_map_file_buffer;
    s_bot_waypoint *out = (s_bot_waypoint *)(g_map_file_buffer + sizeof(s_bot_map_file_header));
    int count = g_nav.count;
    memset(header, 0, sizeof(*header));
    memcpy(out, g_nav.nodes, sizeof(s_bot_waypoint) * count);
    nav_objects_strip(out, count);
    nav_tmp_cuts_strip(out, count);
    long special_count_save = g_nav_special_count;
    bot_portals_strip(out, count, &special_count_save);

    // What bots gave up on in this match only goes back in as it was: it takes a second match to leave it out.
    int kept = 0;
    for (int i = 0; i < g_map_memory.doubt_count; i++) {
        const s_bot_map_doubt &d = g_map_memory.doubts[i];
        int total = d.matches + d.this_match;
        if (total >= 2) {
            // Left out for good. (If it was one the player showed, it is not to be put back by showing it again.)
            s_bot_train_link *shown = (d.to >= 0) ? bot_train_find_link(d.from, d.to) : 0;
            if (shown)
                shown->flags |= _bot_train_link_bots_cannot;
            continue;
        }
        if (d.this_match && d.from >= 0 && d.from < g_map_memory.shadow_count) {
            if (d.to >= 0) {
                s_bot_waypoint &wp = out[d.from];
                if (d.to < count && bot_map_has_link(g_map_shadow[d.from], d.to) && !bot_map_has_link(wp, d.to) &&
                    wp.kind != 5 && wp.neighbor_count < BOT_MAX_NEIGHBORS)
                {
                    wp.neighbors[wp.neighbor_count++] = d.to;
                }
            } else {
                out[d.from] = g_map_shadow[d.from];
                for (int j = 0; j < g_map_memory.shadow_count; j++) {
                    s_bot_waypoint &wp = out[j];
                    if (j != d.from && bot_map_has_link(g_map_shadow[j], d.from) && !bot_map_has_link(wp, d.from) &&
                        wp.kind != 5 && wp.neighbor_count < BOT_MAX_NEIGHBORS)
                    {
                        wp.neighbors[wp.neighbor_count++] = d.from;
                    }
                }
            }
        }
        header->doubts[kept] = d;
        header->doubts[kept].matches = (short)total;
        header->doubts[kept].this_match = 0;
        kept++;
    }
    header->doubt_count = kept;
    header->magic = k_bot_map_file_magic;
    header->file_version = k_bot_map_file_version;
    header->builder_version = k_bot_map_builder_version;
    header->waypoint_size = sizeof(s_bot_waypoint);
    header->max_neighbors = BOT_MAX_NEIGHBORS;
    header->map_id = g_map_memory.map_id;
    header->layout = g_map_memory.layout;
    header->engine = g_map_memory.engine;
    header->matches = g_map_memory.matches;
    header->count = count;
    header->seeded_count = g_nav.seeded_count;
    header->step = g_nav.step;
    header->min_x = g_nav.min_x; header->max_x = g_nav.max_x;
    header->min_y = g_nav.min_y; header->max_y = g_nav.max_y;
    header->min_z = g_nav.min_z; header->max_z = g_nav.max_z;
    header->vantage_good = g_nav.vantage_good;
    header->fall_count = g_nav.fall_count;
    memcpy(header->fall_pos, g_nav.fall_pos, sizeof(header->fall_pos));
    memcpy(header->fall_dx, g_nav.fall_dx, sizeof(header->fall_dx));
    memcpy(header->fall_dy, g_nav.fall_dy, sizeof(header->fall_dy));

    memcpy(out + count, &g_training, sizeof(g_training));
    unsigned char *tail = (unsigned char *)(out + count) + sizeof(g_training);
    long special_count = special_count_save;
    memcpy(tail, &special_count, sizeof(special_count));
    memcpy(tail + sizeof(special_count), g_nav_special, sizeof(s_nav_special) * (size_t)special_count);
    // Then the floor (mp_bots_surface.inl), when there is one.
    unsigned int surf_bytes = surf_file_write(tail + sizeof(special_count) + sizeof(s_nav_special) * (size_t)special_count);
    unsigned int tail_bytes = (unsigned int)(sizeof(special_count) + sizeof(s_nav_special) * (unsigned int)special_count) +
        surf_bytes;
    unsigned int size = (unsigned int)(sizeof(s_bot_map_file_header) + sizeof(s_bot_waypoint) * count + sizeof(g_training)) +
        tail_bytes;
    if (g_surf.ready && g_nav_lanes.complete) {
        const unsigned int lanes = nav_lane_write(g_map_file_buffer + size,
            (unsigned int)sizeof(g_map_file_buffer)-size,count);
        tail_bytes += lanes;
        size += lanes;
    }
    unsigned int status = port_storage_data_write(g_map_memory.name, g_map_file_buffer, size);
    g_map_memory.saved_tick = current_tick;
    if (status == 0) {
        g_map_memory.dirty = false;
        g_map_memory.saved = true;
        memcpy(g_map_shadow, out, sizeof(s_bot_waypoint) * count);
        g_map_memory.shadow_count = count;
    }
    // Bake mode: the map as the survey made it, to be shipped (the first save, before any match is played on it).
    // Written over the buffer just saved: header without matches, falls or doubts, the waypoints, the special links.
    if (bot_nav_bake_enabled() && !g_map_memory.baked && !g_map_memory.from_file && g_nav.surveyed && g_bounds_checked &&
        (!g_surf.ready || g_nav_lanes.complete) &&
        g_nav.pruned_count == g_nav.count) {
        g_map_memory.baked = true;
        char line[240];
        if (kept > 0 || g_training.link_count > 0 || g_nav.fall_count > 0) {
            csnzprintf(line, sizeof(line), "botsim BAKE map=%ld terrain=%08lx failed doubts=%d trained=%ld falls=%ld\n",
                g_map_memory.map_id, g_map_memory.terrain, kept, g_training.link_count, g_nav.fall_count);
        } else {
            header->matches = 0;
            header->fall_count = 0;
            header->doubt_count = 0;
            memset(header->doubts, 0, sizeof(header->doubts));
            header->layout = 0;
            header->engine = 0;
            memmove(out + count, tail, tail_bytes);
            unsigned int bake_size = (unsigned int)(sizeof(s_bot_map_file_header) + sizeof(s_bot_waypoint) * count) +
                tail_bytes;
            char name[80];
            csnzprintf(name, sizeof(name), "bot_nav_bake/map%ld_t%08lx.nav", g_map_memory.map_id, g_map_memory.terrain);
            unsigned int bake_status = port_storage_data_write(name, g_map_file_buffer, bake_size);
            int edges = 0;
            for (int i = 0; i < count; i++)
                edges += out[i].neighbor_count;
            csnzprintf(line, sizeof(line), "botsim BAKE map=%ld terrain=%08lx file=%s waypoints=%d links=%d specials=%ld rects=%ld portals=%ld bytes=%u status=%u\n",
                g_map_memory.map_id, g_map_memory.terrain, name, count, edges, special_count,
                g_surf.ready ? g_surf.h.rect_count : 0L, g_surf.ready ? g_surf.h.portal_count : 0L, bake_size, bake_status);
        }
        port_write_error(line);
    }
    if (bot_log_enabled()) {
        char line[200];
        csnzprintf(line, sizeof(line), "mp-bots: map memory: wrote %s, %d waypoints, %d falls, %d doubts, match %ld, status %u\n",
            g_map_memory.name, count, (int)(g_nav.fall_count < 16 ? g_nav.fall_count : 16), kept, g_map_memory.matches, status);
        bot_log(line);
        if (g_training.link_count > 0 || g_training.seconds > 0) {
            int added = 0, jumped = 0, cannot = 0;
            for (long i = 0; i < g_training.link_count; i++) {
                added += (g_training.links[i].flags & _bot_train_link_added) != 0;
                jumped += (g_training.links[i].flags & _bot_train_link_jumped) != 0;
                cannot += (g_training.links[i].flags & _bot_train_link_bots_cannot) != 0;
            }
            csnzprintf(line, sizeof(line), "mp-bots: training: player watched %ld s on this layout; %ld links travelled (%d new to the map, %d with a jump, %d bots cannot do)\n",
                g_training.seconds, g_training.link_count, added, jumped, cannot);
            bot_log(line);
        }
    }
}

// Works out which layout is being played and reads what is remembered of it. True when the graph came from the file.
static bool bot_map_memory_begin(long current_tick)
{
    ++g_record_epoch;
    memset(&g_map_memory, 0, sizeof(g_map_memory));
    memset(&g_training, 0, sizeof(g_training));
    memset(&g_trainer, 0, sizeof(g_trainer));
    g_trainer.node = -1;
    g_train_use_valid = false;
    g_train_carry.pending = false;
    s_game_engine_globals *ge = game_engine_globals;
    if (!ge)
        return false;
    const c_map_variant *variant = &ge->map_info;
    g_map_memory.map_id = variant->map_id;
    g_map_memory.layout = bot_map_layout_hash(variant);
    g_map_memory.engine = ge->game_engine_index;
    g_map_memory.terrain = bot_map_terrain_hash();
    g_map_memory.matches = 1;
    g_map_memory.source = "this machine";
    csnzprintf(g_map_memory.name, sizeof(g_map_memory.name), "bot_maps/map%ld_e%ld_%08lx.bin", g_map_memory.map_id,
        g_map_memory.engine, g_map_memory.layout);
    g_map_memory.active = true;

    unsigned int size = 0;
    unsigned int status = port_storage_data_read(g_map_memory.name, g_map_file_buffer, sizeof(g_map_file_buffer), &size);
    const s_bot_map_file_header *header = (const s_bot_map_file_header *)g_map_file_buffer;
    const s_bot_waypoint *in = (const s_bot_waypoint *)(g_map_file_buffer + sizeof(s_bot_map_file_header));
    // (Sims only, HALO3_BOT_SIM_SURVEY=1: neither this machine's file nor the shipped map, but the level surveyed as it
    // loads, as a Forge map variant is - to test the survey itself.)
    bool sim_survey = bot_sim_enabled() && getenv("HALO3_BOT_SIM_SURVEY") != 0;
    // (And after pieces of a Forge map appeared some seconds into the match - "place at start: no" - the map is
    // surveyed again as it now stands, whatever was saved or shipped: see nav_ensure_built.)
    const bool forced = g_map_force_survey;
    g_map_force_survey = false;
    // Validate a personal file even on a forced survey so training and fall history can carry over.
    const char *why = (status != 0) ? "not played before" : sim_survey ? "surveyed afresh (sim)" : 0;
    long file_specials = 0;
    // What is kept of an older file when the map comes with the game: matches played and where bots fell.
    static s_bot_map_file_header s_older;
    bool older = false;
    // The personal file first; if it cannot be used as it is, the shipped map (once).
    for (int pass = 0; pass < 2; pass++) {
    if (pass == 1) {
        if (!why || bot_nav_bake_enabled() || sim_survey || forced)
            break;
        unsigned int shipped = bot_map_shipped_fill();
        if (shipped == 0)
            break;
        if (older) {
            s_bot_map_file_header *h = (s_bot_map_file_header *)g_map_file_buffer;
            h->matches = s_older.matches;
            h->fall_count = s_older.fall_count;
            memcpy(h->fall_pos, s_older.fall_pos, sizeof(h->fall_pos));
            memcpy(h->fall_dx, s_older.fall_dx, sizeof(h->fall_dx));
            memcpy(h->fall_dy, s_older.fall_dy, sizeof(h->fall_dy));
        }
        size = shipped;
        why = 0;
        g_map_memory.source = "shipped with the game";
    }
    if (why)
        ;
    else if (size < sizeof(s_bot_map_file_header) || header->magic != k_bot_map_file_magic ||
        (header->file_version != k_bot_map_file_version && header->file_version != 2) ||
        header->waypoint_size != (long)sizeof(s_bot_waypoint) ||
        header->max_neighbors != BOT_MAX_NEIGHBORS)
        why = "file from another version";
    else if (header->map_id != g_map_memory.map_id || header->layout != g_map_memory.layout ||
        header->engine != g_map_memory.engine)
        why = "file is for another layout";
    else if (header->count < 8 || header->count > BOT_MAX_WAYPOINTS ||
        size < sizeof(s_bot_map_file_header) + sizeof(s_bot_waypoint) * (unsigned int)header->count + sizeof(s_bot_training) ||
        header->doubt_count < 0 || header->doubt_count > BOT_MAP_MAX_DOUBTS)
        why = "file damaged";
    file_specials = 0;
    // (A file of version 2 has no special links. Its builder version is older too, so only what the player showed
    // is taken from it, below.)
    if (!why && header->file_version == 2) {
        if (size != sizeof(s_bot_map_file_header) + sizeof(s_bot_waypoint) * (unsigned int)header->count + sizeof(s_bot_training))
            why = "file damaged";
    } else if (!why) {
        const unsigned char *tail = (const unsigned char *)(in + header->count) + sizeof(s_bot_training);
        memcpy(&file_specials, tail, sizeof(file_specials));
        if (file_specials < 0 || file_specials > BOT_MAX_SPECIAL ||
            size < sizeof(s_bot_map_file_header) + sizeof(s_bot_waypoint) * (unsigned int)header->count + sizeof(s_bot_training) +
                sizeof(long) + sizeof(s_nav_special) * (unsigned int)file_specials)
            why = "file damaged";
    }
    if (!why) {
        const s_bot_training *training = (const s_bot_training *)(in + header->count);
        if (training->link_count < 0 || training->link_count > BOT_TRAIN_MAX_LINKS)
            why = "file damaged";
        for (long i = 0; !why && i < training->link_count; i++) {
            if (training->links[i].from < 0 || training->links[i].from >= header->count ||
                training->links[i].to < 0 || training->links[i].to >= header->count)
                why = "file damaged";
        }
    }
    if (!why) {
        for (int i = 0; i < header->count && !why; i++) {
            if (in[i].neighbor_count > BOT_MAX_NEIGHBORS)
                why = "file damaged";
            for (int k = 0; k < in[i].neighbor_count && !why; k++) {
                if (in[i].neighbors[k] < 0 || in[i].neighbors[k] >= header->count)
                    why = "file damaged";
            }
        }
    }
    if (!why && header->builder_version != k_bot_map_builder_version && pass == 1) {
        why = "the map shipped with the game was made under other rules";
    } else if (!why && pass == 0 && (forced || header->builder_version != k_bot_map_builder_version ||
        nav_lost_playable_floor(in, header->count) || bot_map_shipped_exists())) {
        // The graph is built again under the new rules, or comes with the game (the same for everyone: what bots
        // on this machine learned does not change it). What does not depend on the graph is kept: how many
        // matches, where bots fell, and everything the player showed (by position, onto the new graph).
        why = forced ? "surveyed again: cached floor no longer fits the level" :
            (header->builder_version != k_bot_map_builder_version) ?
            "learned under older rules; what the player showed is kept" :
            nav_lost_playable_floor(in, header->count) ? "no playable starts survived pruning" :
            "the map comes with the game; what the player showed is kept";
        older = true;
        memcpy(&s_older, header, sizeof(s_older));
        g_map_memory.matches = header->matches + 1;
        g_nav.fall_count = header->fall_count;
        memcpy(g_nav.fall_pos, header->fall_pos, sizeof(g_nav.fall_pos));
        memcpy(g_nav.fall_dx, header->fall_dx, sizeof(g_nav.fall_dx));
        memcpy(g_nav.fall_dy, header->fall_dy, sizeof(g_nav.fall_dy));
        const s_bot_training *training = (const s_bot_training *)(in + header->count);
        if (training->link_count > 0 || training->seconds > 0) {
            g_train_carry.pending = true;
            g_train_carry.count = header->count;
            for (int i = 0; i < header->count; i++) {
                g_train_carry.pos[i] = in[i].pos;
                g_train_carry.kind[i] = in[i].kind;
            }
            memcpy(&g_train_carry.training, training, sizeof(s_bot_training));
        }
    }
    if (!why)
        break;
    }
    if (bot_tele_on()) {
        char line[160];
        csnzprintf(line, sizeof(line), "botsim MS map=%ld engine=%ld terrain=%08lx src=%s\n", g_map_memory.map_id,
            g_map_memory.engine, g_map_memory.terrain,
            why ? "survey" : (g_map_memory.source[0] == 's' ? "shipped" : "file"));
        bot_tele_out(line);
    }
    if (why) {
        if (bot_log_enabled()) {
            char line[240];
            csnzprintf(line, sizeof(line), "mp-bots: map memory: learning %s (%s; terrain %08lx)\n", g_map_memory.name, why,
                g_map_memory.terrain);
            bot_log(line);
        }
        return false;
    }

    int count = header->count;
    unsigned int lane_offset = size;
    memcpy(&g_training, in + count, sizeof(g_training));
    g_nav_special_count = (int)file_specials;
    memcpy(g_nav_special, (const unsigned char *)(in + count) + sizeof(s_bot_training) + sizeof(long),
        sizeof(s_nav_special) * (size_t)file_specials);
    g_nav.surveyed = (file_specials > 0) || header->builder_version >= 5;
    // The floor (mp_bots_surface.inl), after the special links, when the file has it.
    {
        unsigned int spec_end = (unsigned int)(sizeof(s_bot_map_file_header) + sizeof(s_bot_waypoint) * (unsigned int)count +
            sizeof(s_bot_training) + sizeof(long) + sizeof(s_nav_special) * (unsigned int)file_specials);
        surf_reset();
        if (size >= spec_end + 4) {
            unsigned int block = 0;
            memcpy(&block, g_map_file_buffer + spec_end, 4);
            if (block <= size - spec_end - 4 &&
                surf_file_read(g_map_file_buffer + spec_end, block + 4, count))
                lane_offset = spec_end + block + 4;
        }
        surf_log(g_map_memory.source[0] == 's' ? "shipped" : "file");
    }
    memcpy(g_nav.nodes, in, sizeof(s_bot_waypoint) * count);
    memcpy(g_map_shadow, in, sizeof(s_bot_waypoint) * count);
    g_map_memory.shadow_count = count;
    g_nav.count = count;
    if (g_surf.ready && lane_offset < size &&
        nav_lane_read(g_map_file_buffer + lane_offset, size - lane_offset) && bot_tele_on()) {
        char report[128];
        csnzprintf(report, sizeof(report), "botsim LANES t=%ld map=%ld count=%d cache=1\n",
            current_tick, g_map_memory.map_id, g_nav_lanes.count);
        bot_tele_out(report);
    }
    g_nav.seeded_count = header->seeded_count;
    g_nav.connect_cursor = g_nav.seeded_count;
    g_nav.flood_cursor = count;
    g_nav.flood_done = true;
    g_nav.pruned_count = count;
    g_nav.vantage_cursor = count;
    g_nav.vantage_ready = true;
    g_nav.vantage_good = header->vantage_good;
    g_nav.step = header->step;
    g_nav.min_x = header->min_x; g_nav.max_x = header->max_x;
    g_nav.min_y = header->min_y; g_nav.max_y = header->max_y;
    g_nav.min_z = header->min_z; g_nav.max_z = header->max_z;
    g_nav.fall_count = header->fall_count;
    memcpy(g_nav.fall_pos, header->fall_pos, sizeof(g_nav.fall_pos));
    memcpy(g_nav.fall_dx, header->fall_dx, sizeof(g_nav.fall_dx));
    memcpy(g_nav.fall_dy, header->fall_dy, sizeof(g_nav.fall_dy));
    g_map_memory.doubt_count = header->doubt_count;
    memcpy(g_map_memory.doubts, header->doubts, sizeof(s_bot_map_doubt) * header->doubt_count);
    g_map_memory.matches = header->matches + 1;
    g_map_memory.from_file = true;
    g_map_memory.saved = true;
    g_map_memory.dirty = true; // the count of matches played, if nothing else
    if (bot_log_enabled()) {
        int edges = 0;
        for (int i = 0; i < count; i++)
            edges += g_nav.nodes[i].neighbor_count;
        char line[300];
        csnzprintf(line, sizeof(line), "mp-bots: map memory: known map %s (%s, terrain %08lx), %d waypoints, %d links, %ld special, %d falls, %d doubts, match %ld; trained %ld s, %ld links\n",
            g_map_memory.name, g_map_memory.source, g_map_memory.terrain, count, edges, (long)g_nav_special_count,
            (int)(g_nav.fall_count < 16 ? g_nav.fall_count : 16),
            g_map_memory.doubt_count, g_map_memory.matches, g_training.seconds, g_training.link_count);
        bot_log(line);
    }
    return true;
}

// Is this the trainer's machine? (Decided once.)
static bool bot_trainer_enabled(void)
{
    static int checked = -1;
    if (checked == -1) {
        checked = 0;
        if (bot_sim_enabled()) {
            // A simulation has no player. (HALO3_BOT_SIM_TRAINER=1 has the bot playing for the host watched in
            // their place, to test the recording.)
            const char *v = getenv("HALO3_BOT_SIM_TRAINER");
            checked = (v && v[0] && v[0] != '0') ? 1 : 0;
        } else {
            const char *v = getenv("HALO3_BOT_TRAINER");
            char text[8];
            unsigned int size = 0;
            unsigned int status = port_storage_data_read("bot_maps/trainer.txt", text, sizeof(text), &size);
            if ((v && v[0] && v[0] != '0') || status == 0 || size > 0 || status == 122 /* there, and longer than that */)
                checked = 1;
        }
        if (bot_log_enabled())
            bot_log(checked ? "mp-bots: training: this machine's player is being watched\n" : "mp-bots: training: off\n");
    }
    return checked != 0;
}

// The unit of the player at this machine, or NONE.
static long bot_trainer_unit(void)
{
    s_user_globals *users = player_mapping_globals;
    if (!users)
        return NONE;
    for (int u = 0; u < 4; u++) {
        if (users->player_indices[u] != NONE)
            return users->unit_indices[u];
    }
    return NONE;
}

static void bot_train_use_rebuild(void)
{
    memset(g_train_use, 0, sizeof(g_train_use));
    for (long i = 0; i < g_training.link_count; i++) {
        const s_bot_train_link &l = g_training.links[i];
        if (l.from < 0 || l.from >= g_nav.count)
            continue;
        const s_bot_waypoint &wp = g_nav.nodes[l.from];
        for (int k = 0; k < wp.neighbor_count; k++) {
            if (wp.neighbors[k] == l.to)
                g_train_use[l.from][k] = (unsigned char)(l.uses > 255 ? 255 : l.uses);
        }
    }
    g_train_use_valid = true;
}

// The shortest way from a to b by at most three links and no longer than `limit`. Fills `way` with the waypoints
// after a, in order (b last) and returns how many; 0 when there is none.
static int nav_short_way(int a, int b, float limit, int *way)
{
    int best_n = 0;
    float best_len = limit;
    const s_bot_waypoint &wa = g_nav.nodes[a];
    for (int i = 0; i < wa.neighbor_count; i++) {
        int n1 = wa.neighbors[i];
        float d1 = vec_dist(wa.pos, g_nav.nodes[n1].pos);
        if (d1 > best_len)
            continue;
        if (n1 == b) {
            best_len = d1;
            best_n = 1;
            way[0] = b;
            continue;
        }
        const s_bot_waypoint &w1 = g_nav.nodes[n1];
        for (int j = 0; j < w1.neighbor_count; j++) {
            int n2 = w1.neighbors[j];
            if (n2 == a)
                continue;
            float d2 = d1 + vec_dist(w1.pos, g_nav.nodes[n2].pos);
            if (d2 > best_len)
                continue;
            if (n2 == b) {
                best_len = d2;
                best_n = 2;
                way[0] = n1;
                way[1] = b;
                continue;
            }
            const s_bot_waypoint &w2 = g_nav.nodes[n2];
            for (int k = 0; k < w2.neighbor_count; k++) {
                if (w2.neighbors[k] != b)
                    continue;
                float d3 = d2 + vec_dist(w2.pos, g_nav.nodes[b].pos);
                if (d3 <= best_len) {
                    best_len = d3;
                    best_n = 3;
                    way[0] = n1;
                    way[1] = n2;
                    way[2] = b;
                }
            }
        }
    }
    return best_n;
}

// The record of the player using the link from -> to (made if there is none), with `uses` more uses.
static s_bot_train_link *bot_train_count_link(int from, int to, long uses, unsigned char flags)
{
    s_bot_train_link *l = bot_train_find_link(from, to);
    if (!l) {
        if (g_training.link_count >= BOT_TRAIN_MAX_LINKS)
            return 0;
        l = &g_training.links[g_training.link_count++];
        l->from = (short)from;
        l->to = (short)to;
        l->uses = 0;
        l->flags = 0;
        l->lift_offset = 0;
    }
    uses += l->uses;
    l->uses = (unsigned short)(uses > 65535 ? 65535 : uses);
    l->flags |= flags;
    return l;
}

// The player went from one waypoint to another that the graph has no link between. The player was not walking the
// straight line between the two waypoints, only passing nearest each in turn: where the graph knows a short way
// between them, that is the way the player went, and its links are the ones used. (A straight link would be one
// the builder had turned down, as a rule for running too near a wall.) Not for a jump to another level: that is a
// way of its own. True when the use was counted along a way the graph has.
static bool bot_train_count_way(int from, int to, long uses, bool jumped)
{
    const real_point3d &a = g_nav.nodes[from].pos, &b = g_nav.nodes[to].pos;
    if (jumped && fabsf(b.z - a.z) >= 0.4f)
        return false;
    int way[3];
    int n = nav_short_way(from, to, vec_dist(a, b) * 1.7f + 0.6f, way);
    if (n < 2)
        return false;
    int at = from;
    for (int i = 0; i < n; i++) {
        bot_train_count_link(at, way[i], uses, 0);
        at = way[i];
    }
    return true;
}

// Is a way the player went one to give the bots as a link? (Not when bots have failed at it in two matches, and
// not when it climbs more than one jump can.)
static bool bot_train_link_for_bots(const s_bot_train_link &l)
{
    if (l.flags & _bot_train_link_bots_cannot)
        return false;
    if (g_nav.nodes[l.from].kind == 5 || g_nav.nodes[l.to].kind == 5)
        return false;
    return g_nav.nodes[l.to].pos.z - g_nav.nodes[l.from].pos.z <= k_bot_train_jump_rise;
}

static void nav_grow_box(const real_point3d &q)
{
    if (q.x - 5.0f < g_nav.min_x) g_nav.min_x = q.x - 5.0f;
    if (q.x + 5.0f > g_nav.max_x) g_nav.max_x = q.x + 5.0f;
    if (q.y - 5.0f < g_nav.min_y) g_nav.min_y = q.y - 5.0f;
    if (q.y + 5.0f > g_nav.max_y) g_nav.max_y = q.y + 5.0f;
    if (q.z - 3.0f < g_nav.min_z) g_nav.min_z = q.z - 3.0f;
    if (q.z + 5.0f > g_nav.max_z) g_nav.max_z = q.z + 5.0f;
}

// The waypoint of the graph now in use that stands for a place in the old one: the nearest on that level within
// `reach`, or -1.
static int bot_train_carry_near(const real_point3d &p, float reach)
{
    int best = -1;
    float best_d2 = reach * reach;
    for (int i = 0; i < g_nav.count; i++) {
        const s_bot_waypoint &wp = g_nav.nodes[i];
        if (wp.kind == 5 || fabsf(wp.pos.z - p.z) > 1.0f)
            continue;
        float dx = wp.pos.x - p.x, dy = wp.pos.y - p.y;
        float d2 = dx * dx + dy * dy;
        if (d2 < best_d2) {
            best_d2 = d2;
            best = i;
        }
    }
    return best;
}

// The same, exactly: a waypoint within half a pace of the place, added to the graph if there is none.
static int bot_train_carry_exact(const real_point3d &p, int *added)
{
    int n = bot_train_carry_near(p, 0.6f);
    if (n >= 0 && fabsf(g_nav.nodes[n].pos.z - p.z) <= 0.4f)
        return n;
    if (g_nav.count >= BOT_MAX_WAYPOINTS - 24)
        return -1;
    int prev = g_nav.count;
    n = nav_try_add_point(p, 3, 0.6f, false);
    if (n >= prev) {
        nav_connect_node(n, g_nav.step * 1.8f);
        nav_grow_box(g_nav.nodes[n].pos);
        (*added)++;
    }
    return (n >= 0 && g_nav.nodes[n].kind != 5) ? n : -1;
}

// Puts what the player showed on the old graph onto the one just built. A link between two old waypoints becomes
// the link between the new waypoints standing nearest them when the new graph has that link. When it has not (the
// player's way is one the builder still does not find), the old waypoints themselves go into the new graph, so the
// link is where the player walked and not somewhere near it.
static void bot_train_carry_apply(void)
{
    if (!g_train_carry.pending)
        return;
    g_train_carry.pending = false;
    static short near_node[BOT_MAX_WAYPOINTS];
    const s_bot_training &old = g_train_carry.training;
    int count = g_train_carry.count;
    float reach = g_nav.step * 0.9f;
    if (reach < 1.2f)
        reach = 1.2f;
    for (int i = 0; i < count; i++)
        near_node[i] = (short)((g_train_carry.kind[i] != 5) ? bot_train_carry_near(g_train_carry.pos[i], reach) : -1);

    g_training.seconds += old.seconds;
    for (int i = 0; i < count; i++) {
        int n = near_node[i];
        if (n < 0)
            continue;
        long v = (long)g_training.visits[n] + old.visits[i], d = (long)g_training.dwell[n] + old.dwell[i];
        g_training.visits[n] = (unsigned short)(v > 65535 ? 65535 : v);
        g_training.dwell[n] = (unsigned short)(d > 65535 ? 65535 : d);
    }

    int kept = 0, by_way = 0, same = 0, lacked = 0, lost = 0, added_nodes = 0;
    for (long i = 0; i < old.link_count; i++) {
        const s_bot_train_link &o = old.links[i];
        if (o.from < 0 || o.from >= count || o.to < 0 || o.to >= count ||
            g_train_carry.kind[o.from] == 5 || g_train_carry.kind[o.to] == 5)
        {
            lost++;
            continue;
        }
        int a = near_node[o.from], b = near_node[o.to];
        bool jumped = (o.flags & _bot_train_link_jumped) != 0;
        if (a >= 0 && a == b) {
            same++; // one place, on the new graph
            continue;
        }
        if (!(o.flags & _bot_train_link_lift) && a >= 0 && b >= 0 && !bot_map_has_link(g_nav.nodes[a], b) &&
            bot_train_count_way(a, b, o.uses, jumped)) {
            by_way++;
            continue;
        }
        // (Not onto a surveyed map: that has every way a player can go already, and is the same for everyone.)
        if (!g_nav.surveyed && (a < 0 || b < 0 || !bot_map_has_link(g_nav.nodes[a], b))) {
            a = bot_train_carry_exact(g_train_carry.pos[o.from], &added_nodes);
            b = bot_train_carry_exact(g_train_carry.pos[o.to], &added_nodes);
        }
        if (a < 0 || b < 0 || a == b) {
            lost++;
            continue;
        }
        s_bot_train_link *l = bot_train_count_link(a, b, o.uses,
            (unsigned char)(o.flags & (_bot_train_link_jumped | _bot_train_link_bots_cannot | _bot_train_link_lift)));
        if (!l) {
            lost++;
            continue;
        }
        if (o.flags & _bot_train_link_lift) {
            real_point3d entry = bot_lift_entry(g_train_carry.pos[o.from], o.lift_offset);
            l->lift_offset = bot_lift_offset(g_nav.nodes[a].pos, entry);
        }
        kept++;
        if (!bot_map_has_link(g_nav.nodes[a], b)) {
            lacked++;
            if (bot_train_link_for_bots(*l) && !g_nav.surveyed) {
                nav_add_edge(a, b);
                if (bot_map_has_link(g_nav.nodes[a], b))
                    l->flags |= _bot_train_link_added;
            }
        }
    }
    g_train_use_valid = false;
    g_map_memory.dirty = true;
    if (bot_log_enabled()) {
        char line[240];
        csnzprintf(line, sizeof(line), "mp-bots: training: carried onto the rebuilt map: of %ld ways the player went, %d are links of it, %d follow a short way it has, %d are one place now, %d it did not have (%d waypoints added), %d lost; %ld s\n",
            old.link_count, kept - lacked, by_way, same, lacked, added_nodes, lost, old.seconds);
        bot_log(line);
    }
}

// The player went from one waypoint to another.
static void bot_train_note_link(int from, int to, bool jumped)
{
    if (g_nav.nodes[from].kind == 7 || g_nav.nodes[to].kind == 7)
        return; // (on a big vehicle: somewhere else next match)
    g_train_use_valid = false;
    g_map_memory.dirty = true;
    if (!bot_map_has_link(g_nav.nodes[from], to) && !bot_train_find_link(from, to) &&
        bot_train_count_way(from, to, 1, jumped))
        return;
    s_bot_train_link *l = bot_train_count_link(from, to, 1, jumped ? _bot_train_link_jumped : 0);
    if (!l)
        return;
    // A way the graph did not have: it does now.
    if (bot_train_link_for_bots(*l) && !bot_map_has_link(g_nav.nodes[from], to) && !g_nav.surveyed) {
        nav_add_edge(from, to);
        if (bot_map_has_link(g_nav.nodes[from], to)) {
            l->flags |= _bot_train_link_added;
            if (bot_log_enabled()) {
                char line[160];
                csnzprintf(line, sizeof(line), "mp-bots: training: new link %d -> %d (%d,%d,%d to %d,%d,%d)%s\n", from, to,
                    (int)(g_nav.nodes[from].pos.x * 100.0f), (int)(g_nav.nodes[from].pos.y * 100.0f),
                    (int)(g_nav.nodes[from].pos.z * 100.0f), (int)(g_nav.nodes[to].pos.x * 100.0f),
                    (int)(g_nav.nodes[to].pos.y * 100.0f), (int)(g_nav.nodes[to].pos.z * 100.0f), jumped ? ", a jump" : "");
                bot_log(line);
            }
            // The play log: the way the player showed, and why the bots' own test of it says no (g_nav_edge_why: 1
            // out of range, 5 no floor, 44 a floor in between, 41 blocked, 42 a third thing to jump, 43 no room over a
            // step, 6 too high or steep, 45 the map's edge; `at` how many steps along).
            if (bot_tele_on()) {
                bool ab = false, ba = false;
                nav_test_edge(from, to, &ab, &ba);
                const real_point3d &a = g_nav.nodes[from].pos, &b = g_nav.nodes[to].pos;
                char line[224];
                csnzprintf(line, sizeof(line), "botsim TL from=%d fx=%d fy=%d fz=%d to=%d tx=%d ty=%d tz=%d jumped=%d why=%d at=%d ab=%d ba=%d\n",
                    from, (int)(a.x * 100.0f), (int)(a.y * 100.0f), (int)(a.z * 100.0f), to, (int)(b.x * 100.0f),
                    (int)(b.y * 100.0f), (int)(b.z * 100.0f), jumped ? 1 : 0, g_nav_edge_why, g_nav_edge_at, ab ? 1 : 0,
                    ba ? 1 : 0);
                bot_tele_out(line);
            }
        }
    }
    g_train_use_valid = false;
    g_map_memory.dirty = true;
}

// Watches the player for a tick.
static void bot_train_tick(long now_tick)
{
    if (!bot_trainer_enabled() || !g_map_memory.active || !bot_map_graph_settled())
        return;
    long unit_index = bot_trainer_unit();
    unit_datum *unit = (unit_index != NONE)
        ? (unit_datum *)object_try_and_get_unsafe_and_verify_type(unit_index, _object_mask_unit) : 0;
    bool fresh = (now_tick - g_trainer.last_tick != 1);
    g_trainer.last_tick = now_tick;
    // Dead, or riding in something: nothing to learn about walking.
    if (!unit || unit->object.parent_object_index != NONE) {
        g_trainer.node = -1;
        return;
    }
    const real_point3d pos = unit->object.position;
    float moved = sqrtf(vec_dist_sq(pos, g_trainer.last_pos));
    g_trainer.last_pos = pos;
    if (fresh || moved > 1.2f) { // spawned, or carried somewhere by a teleporter
        g_trainer.node = -1;
        g_trainer.air_ticks = 0;
        g_trainer.jumped = false;
        return;
    }
    if (++g_trainer.ticks >= 30) {
        g_trainer.ticks = 0;
        g_training.seconds++;
    }
    real_point3d feet = { pos.x, pos.y, pos.z + 0.3f };
    real_vector3d under = { 0.0f, 0.0f, -0.6f };
    if (!bot_ray_solid(feet, under, unit_index, 0)) {
        if (++g_trainer.air_ticks >= 6)
            g_trainer.jumped = true;
        return;
    }
    g_trainer.air_ticks = 0;

    // The waypoint the player is at: the nearest one on this level, staying with the one they were at until
    // another is clearly nearer.
    float r = g_nav.step * 0.9f;
    if (r < 1.2f)
        r = 1.2f;
    int best = -1;
    float best_d2 = r * r, held_d2 = 1.0e30f;
    for (int i = 0; i < g_nav.count; i++) {
        const s_bot_waypoint &wp = g_nav.nodes[i];
        if (wp.kind == 5 || fabsf(wp.pos.z - pos.z) > 1.0f)
            continue;
        float dx = wp.pos.x - pos.x, dy = wp.pos.y - pos.y;
        float d2 = dx * dx + dy * dy;
        if (i == g_trainer.node)
            held_d2 = d2;
        if (d2 < best_d2) {
            best_d2 = d2;
            best = i;
        }
    }
    if (best >= 0 && g_trainer.node >= 0 && best != g_trainer.node && held_d2 < r * r &&
        sqrtf(held_d2) - sqrtf(best_d2) < 0.25f)
    {
        best = g_trainer.node;
    }
    if (best < 0) {
        // Ground the graph does not know (it is added from the player's position, below). The link from where
        // they left it is still good for a few seconds.
        if (g_trainer.node >= 0 && now_tick - g_trainer.node_tick > 150)
            g_trainer.node = -1;
        return;
    }
    if (best != g_trainer.node) {
        if (g_trainer.node >= 0 && now_tick - g_trainer.node_tick <= 150) {
            const real_point3d &a = g_nav.nodes[g_trainer.node].pos, &b = g_nav.nodes[best].pos;
            float dx = b.x - a.x, dy = b.y - a.y;
            float reach = g_nav.step * 2.4f;
            // (Further apart than that and it was not one stride of a route: a man cannon, a lift.)
            if (dx * dx + dy * dy <= reach * reach && fabsf(b.z - a.z) <= 3.2f)
                bot_train_note_link(g_trainer.node, best, g_trainer.jumped);
        }
        if (g_training.visits[best] < 65535)
            g_training.visits[best]++;
        g_trainer.node = best;
        g_trainer.still_ticks = 0;
        g_map_memory.dirty = true;
    }
    g_trainer.node_tick = now_tick;
    g_trainer.jumped = false;
    if (moved < 0.01f) {
        if (++g_trainer.still_ticks >= 30) {
            g_trainer.still_ticks = 0;
            if (g_training.dwell[best] < 65535)
                g_training.dwell[best]++;
            g_map_memory.dirty = true;
        }
    }
}

// In a simulation started on a map the player has been watched on: what the builder's own link test makes of each
// way the player went, and of each link bots gave up on. ("botsim L" and "botsim Q" lines, read by linkdiag.py.)
static void bot_train_log_links(void)
{
    if (!bot_sim_enabled() || !bot_log_enabled())
        return;
    char line[240];
    for (long i = 0; i < g_training.link_count; i++) {
        const s_bot_train_link &l = g_training.links[i];
        const real_point3d &a = g_nav.nodes[l.from].pos, &b = g_nav.nodes[l.to].pos;
        bool ab = false, ba = false;
        nav_test_edge(l.from, l.to, &ab, &ba);
        csnzprintf(line, sizeof(line), "botsim L %d %d %d %d %d %d %d %d uses=%d flags=%d why=%d at=%d ab=%d ba=%d nb=%d\n", l.from, l.to,
            (int)(a.x * 100.0f), (int)(a.y * 100.0f), (int)(a.z * 100.0f), (int)(b.x * 100.0f), (int)(b.y * 100.0f),
            (int)(b.z * 100.0f), l.uses, l.flags, g_nav_edge_why, g_nav_edge_at, ab ? 1 : 0, ba ? 1 : 0,
            g_nav.nodes[l.from].neighbor_count);
        bot_log(line);
    }
    for (int i = 0; i < g_map_memory.doubt_count; i++) {
        const s_bot_map_doubt &d = g_map_memory.doubts[i];
        if (d.from < 0 || d.from >= g_nav.count || d.to >= g_nav.count)
            continue;
        const real_point3d &a = g_nav.nodes[d.from].pos;
        if (d.to < 0) {
            csnzprintf(line, sizeof(line), "botsim Q %d -1 %d %d %d 0 0 0 matches=%d walked=0 why=0 at=0 ab=0 ba=0\n", d.from,
                (int)(a.x * 100.0f), (int)(a.y * 100.0f), (int)(a.z * 100.0f), d.matches);
        } else {
            const real_point3d &b = g_nav.nodes[d.to].pos;
            bool ab = false, ba = false;
            nav_test_edge(d.from, d.to, &ab, &ba);
            const s_bot_train_link *shown = bot_train_find_link(d.from, d.to);
            csnzprintf(line, sizeof(line), "botsim Q %d %d %d %d %d %d %d %d matches=%d walked=%d why=%d at=%d ab=%d ba=%d\n", d.from, d.to,
                (int)(a.x * 100.0f), (int)(a.y * 100.0f), (int)(a.z * 100.0f), (int)(b.x * 100.0f), (int)(b.y * 100.0f),
                (int)(b.z * 100.0f), d.matches, shown ? shown->uses : 0, g_nav_edge_why, g_nav_edge_at, ab ? 1 : 0, ba ? 1 : 0);
        }
        bot_log(line);
    }
}

// Does the map carry the campaign AI's own pathfinding data? (Logged once a match: the answer decides whether the
// engine's pathfinder could be used here at all.)
static void bot_map_log_engine_pathfinding(void)
{
    if (!bot_log_enabled() || !global_scenario)
        return;
    for (long b = 0; b < 16; b++) {
        if (!structure_bsp_is_active(b))
            continue;
        const structure_bsp *bsp = global_structure_bsp_get(b);
        if (!bsp)
            continue;
        long sectors = 0, links = 0, hints = 0;
        if (bsp->pathfinding_data.count > 0 && bsp->pathfinding_data.address) {
            const pathfinding_data *data = (const pathfinding_data *)bsp->pathfinding_data.address;
            sectors = data->sectors.count;
            links = data->links.count;
            hints = data->hints.count;
        }
        char line[200];
        csnzprintf(line, sizeof(line), "mp-bots: engine pathfinding: bsp %ld has %ld data block(s): %ld sectors, %ld links, %ld hints; scenario ai pathfinding blocks %ld\n",
            b, (long)bsp->pathfinding_data.count, sectors, links, hints, (long)global_scenario->ai_pathfinding_data.count);
        bot_log(line);
    }
}

// The old way of making the bots' map, kept for when the survey cannot be made (no player start to spread from):
// waypoints seeded at the player starts and weapons, grown outwards by probing the ground a step at a time.
static void nav_seed_probe(void)
{
    // 1. Seed from all player starting locations in the scenario.
    if (global_scenario->player_starting_locations.address && global_scenario->player_starting_locations.count > 0) {
        const s_scenario_player_starting_location *locs =
            (const s_scenario_player_starting_location *)global_scenario->player_starting_locations.address;
        long n = global_scenario->player_starting_locations.count;
        for (long i = 0; i < n && g_nav.count < 150; i++)
            nav_try_add_point(locs[i].position, 0, 2.0f, true);
    }

    // 2. Seed from loose weapons and equipment on the map (places players actually go).
    s_data_array *objs = tls_object_header_data();
    if (objs && objs->data) {
        long limit = objs->first_unallocated;
        if (limit > 2048) limit = 2048;
        for (long i = 0; i < limit && g_nav.count < 220; i++) {
            const s_object_header *hdr = (const s_object_header *)((const unsigned char *)objs->data + i * objs->size);
            if (!hdr || hdr->identifier == 0 || !hdr->datum)
                continue;
            if (hdr->object_type == _object_type_weapon || hdr->object_type == _object_type_equipment) {
                const object_datum *obj = (const object_datum *)hdr->datum;
                if (obj->parent_object_index == NONE)
                    nav_try_add_point(obj->position, 1, 2.0f, true);
            }
        }
    }
    g_nav.seeded_count = g_nav.count;
    g_nav.connect_cursor = 0;
    // The graph grows from the seeds but stays inside a box around them: the playable part of the map.
    if (g_nav.count > 0) {
        g_nav.min_x = g_nav.max_x = g_nav.nodes[0].pos.x;
        g_nav.min_y = g_nav.max_y = g_nav.nodes[0].pos.y;
        g_nav.min_z = g_nav.max_z = g_nav.nodes[0].pos.z;
        for (int i = 1; i < g_nav.count; i++) {
            const real_point3d &q = g_nav.nodes[i].pos;
            if (q.x < g_nav.min_x) g_nav.min_x = q.x;
            if (q.x > g_nav.max_x) g_nav.max_x = q.x;
            if (q.y < g_nav.min_y) g_nav.min_y = q.y;
            if (q.y > g_nav.max_y) g_nav.max_y = q.y;
            if (q.z < g_nav.min_z) g_nav.min_z = q.z;
            if (q.z > g_nav.max_z) g_nav.max_z = q.z;
        }
        // A small map of walkways and rooms needs its waypoints close together to follow them; a big open one
        // does not, and has too much ground for that.
        float area = (g_nav.max_x - g_nav.min_x) * (g_nav.max_y - g_nav.min_y);
        g_nav.step = clampf(sqrtf(area / 1000.0f), 1.25f, 2.5f);
        g_nav.min_x -= 5.0f; g_nav.max_x += 5.0f;
        g_nav.min_y -= 5.0f; g_nav.max_y += 5.0f;
        g_nav.min_z -= 3.0f; g_nav.max_z += 5.0f;
    }
}

#include "mp_bots_survey.inl"
#include "mp_bots_discovery.inl"

// The survey is done: its waypoints and links are the bots' map. The rest of the way a map is made (dead ends left
// out, positions scored, the player's training put on, written to the map memory) follows as for any other.
static void nav_survey_install(void)
{
    surf_build();
    g_nav.surveyed = true;
    g_nav.step = g_sv.spacing;
    g_nav.seeded_count = g_nav.count;
    g_nav.connect_cursor = g_nav.count;
    g_nav.flood_cursor = g_nav.count;
    g_nav.flood_done = true;
    g_nav.pruned_count = 0;
    g_nav.vantage_cursor = 0;
    g_nav.vantage_ready = false;
    if (g_nav.count > 0) {
        g_nav.min_x = g_nav.max_x = g_nav.nodes[0].pos.x;
        g_nav.min_y = g_nav.max_y = g_nav.nodes[0].pos.y;
        g_nav.min_z = g_nav.max_z = g_nav.nodes[0].pos.z;
        for (int i = 1; i < g_nav.count; i++) {
            const real_point3d &q = g_nav.nodes[i].pos;
            if (q.x < g_nav.min_x) g_nav.min_x = q.x;
            if (q.x > g_nav.max_x) g_nav.max_x = q.x;
            if (q.y < g_nav.min_y) g_nav.min_y = q.y;
            if (q.y > g_nav.max_y) g_nav.max_y = q.y;
            if (q.z < g_nav.min_z) g_nav.min_z = q.z;
            if (q.z > g_nav.max_z) g_nav.max_z = q.z;
        }
        g_nav.min_x -= 5.0f; g_nav.max_x += 5.0f;
        g_nav.min_y -= 5.0f; g_nav.max_y += 5.0f;
        g_nav.min_z -= 3.0f; g_nav.max_z += 5.0f;
    }
}

static void director_invalidate();
static void spatial_reset();

static void nav_ensure_built(long current_tick)
{
    long scenario_key = (long)(size_t)global_scenario;
    if (scenario_key == 0)
        return;
    // Rebuild on new map or new match (game_time restarted). The clock is watched here, every tick: on a surveyed map
    // nothing else moves last_trail_tick on, so two matches in a row on one level (two Forge variants of Sandbox) were
    // played on the first one's map.
    static long s_seen_tick = -1;
    bool restarted = (s_seen_tick >= 0 && current_tick < s_seen_tick - 60);
    s_seen_tick = current_tick;
    // More of the map some seconds in: a Forge map's pieces set not to be placed at the start (floors and walls that
    // appear in mid-air 10-15 s into the match) were not there when the map was made. In the first minute, every
    // three seconds, the solid objects are counted again (from 1.5 s in, when everything placed at the start is
    // there); more of them than before, and the map is made again from the level as it now stands. (A count, not the
    // hash: a crate knocked about by a grenade is not a new piece of the map.) At most three times a match.
    static unsigned long s_solid_base;
    static int s_regrowths;
    if (restarted || g_nav.built_for_scenario != scenario_key) {
        s_regrowths = 0;
        g_map_force_survey = false;
    }
    bool grown = false;
    if (!restarted && g_nav.built_for_scenario == scenario_key && g_map_memory.active && !bot_nav_bake_enabled() &&
        current_tick >= 45 && current_tick <= 1800 && (current_tick % 90) == 45 && s_regrowths < 3)
    {
        unsigned long n = 0;
        bot_map_terrain_hash(&n);
        if (current_tick == 45) {
            s_solid_base = n;
        } else if (n >= s_solid_base + 5) {
            // (Five or more: a player's deployable cover is a solid object too, one at a time; a Forge map's late
            // pieces come in by the dozen.)
            if (bot_tele_on()) {
                char line[120];
                csnzprintf(line, sizeof(line), "botsim REGROW t=%ld solids=%lu was=%lu\n", current_tick, n, s_solid_base);
                bot_tele_out(line);
            }
            s_solid_base = n;
            s_regrowths++;
            g_map_force_survey = true;
            grown = true;
        }
    }
    if (g_nav.built_for_scenario != scenario_key || current_tick < g_nav.last_trail_tick - 60 || restarted || grown ||
        g_map_force_survey) {
        // (What was learned in the match just left, if it never got written.)
        if (g_map_memory.active && g_map_memory.dirty && g_map_memory.saved)
            bot_map_memory_save(current_tick);
        memset(&g_nav, 0, sizeof(g_nav));
        leg_reset();
        journey_reset_match();
        g_special_indexed = -1;
        g_phys.read = false;
        spatial_reset();
        director_invalidate();
        g_bounds_scenario = 0; // same level can have a different graph on the next layout
        for (auto &b : g_brains) {
            b.motion = {};
            b.route_len = b.surf_rect_count = b.surf_pt_count = b.veh_route_count = 0;
            b.route_tick = b.veh_route_tick = b.hold_until_tick = b.regroup_until_tick = 0;
            b.hold_node = b.fight_spot_node = b.lane_node = -1;
            b.veh_route_at = b.stuck_escape_ticks = b.leap_kind = 0;
            b.veh_route_complete = b.hold_on_arrival = b.surf_on = false;
            memset(b.unreach_until, 0, sizeof(b.unreach_until));
            b.route_from_node = b.route_step_node = b.goal_node = b.veh_goal_node = -1;
        }
        g_nav_special_count = 0;
        nav_lanes_clear();
        nav_discovery_reset();
        surf_reset();
        g_sv.phase = 0;
        memset(g_nav_why, 0, sizeof(g_nav_why));
        memset(g_action_spots, 0, sizeof(g_action_spots));
        g_action_scan_tick = -1;
        g_nav.built_for_scenario = scenario_key;
        g_nav.step = 2.5f;
        g_nav.last_trail_tick = current_tick;
        g_nav.last_connect_tick = current_tick - 1;
        bot_map_log_engine_pathfinding();
        // A map the bots have played before: they know it already.
        if (bot_map_memory_begin(current_tick)) {
            // (What the player showed on an older map of this layout, put onto the shipped one.)
            bot_train_carry_apply();
            bot_train_log_links();
            return;
        }

        // The bots' map is made by surveying the level (mp_bots_survey.inl), a few milliseconds a tick.
        sv_begin(current_tick);
        return;
    }

    // The survey, until it is done. If it cannot be made, the old way.
    if (g_sv.phase >= 1 && g_sv.phase <= 3) {
        if (!sv_step(current_tick))
            return;
        if (g_sv.phase == 4) {
            nav_survey_install();
        } else {
            g_nav.count = 0;
            g_nav_special_count = 0;
            nav_seed_probe();
        }
    }

    // 3. Work out which seeded waypoints connect, a few per tick so a big map does not hitch the start of the
    //    match (each pair costs a dozen or so collision rays). Bots walk straight at their goals until it is done,
    //    about half a second.
    if (g_nav.connect_cursor < g_nav.seeded_count) {
        if (g_nav.last_connect_tick != current_tick) {
            g_nav.last_connect_tick = current_tick;
            for (int budget = 0; budget < 4 && g_nav.connect_cursor < g_nav.seeded_count; budget++) {
                int idx = g_nav.connect_cursor++;
                for (int j = idx + 1; j < g_nav.seeded_count; j++)
                    nav_connect_pair(idx, j);
            }
            if (g_nav.connect_cursor >= g_nav.seeded_count && bot_log_enabled()) {
                int edges = 0, isolated = 0;
                for (int i = 0; i < g_nav.count; i++) {
                    edges += g_nav.nodes[i].neighbor_count;
                    if (g_nav.nodes[i].neighbor_count == 0)
                        isolated++;
                }
                char line[128];
                csnzprintf(line, sizeof(line), "mp-bots: nav graph ready: %d waypoints, %d one-way links, %d unconnected\n",
                    g_nav.count, edges, isolated);
                bot_log(line);
            }
        }
        return;
    }

    // 3a. Grow the graph over the walkable ground around the seeds, two waypoints' worth per tick (a few hundred
    //     collision rays). A large map takes ten to twenty seconds; bots use what there is so far meanwhile. Later
    //     additions (step 4) are grown from in the same way.
    bool worked = false;
    long rays_before = g_static_rays;
    while (g_nav.flood_cursor < g_nav.count && g_nav.count < BOT_MAX_WAYPOINTS - 24 &&
        g_static_rays - rays_before < 500)
    {
        worked = true;
        nav_flood_expand(g_nav.flood_cursor++);
    }
    if (!g_nav.flood_done) {
        if (g_nav.flood_cursor < g_nav.count && g_nav.count < BOT_MAX_WAYPOINTS - 24)
            return;
        g_nav.flood_done = true;
        if (bot_log_enabled()) {
            int edges = 0, isolated = 0;
            for (int i = 0; i < g_nav.count; i++) {
                edges += g_nav.nodes[i].neighbor_count;
                if (g_nav.nodes[i].neighbor_count == 0)
                    isolated++;
            }
            char line[288];
            csnzprintf(line, sizeof(line), "mp-bots: nav graph grown: %d waypoints (%d seeds) %d/100 apart, %d one-way links, %d unconnected, tick %ld; turned down: box %d, no ground %d, covered %d, headroom %d, wall %d, gap %d, steep %d; kept %d\n",
                g_nav.count, g_nav.seeded_count, (int)(g_nav.step * 100.0f), edges, isolated, current_tick, g_nav_why[0], g_nav_why[1],
                g_nav_why[2], g_nav_why[3], g_nav_why[4], g_nav_why[5], g_nav_why[6], g_nav_why[7]);
            bot_log(line);
        }
    }

    // The boundary pass can be the only route to an apparently isolated
    // platform. Do not destroy its owner before that pass can inspect it.
    const bool awaiting_lanes = g_nav.surveyed && g_surf.ready && g_phys.read && !g_nav_lanes.complete;
    if (!awaiting_lanes && g_nav.flood_cursor >= g_nav.count && g_nav.pruned_count != g_nav.count) {
        g_nav.pruned_count = g_nav.count;
        nav_prune_dead_ends();
        if (g_nav.vantage_ready && !g_map_memory.saved)
            bot_map_memory_save(current_tick);
    }

    // 3b. Score each waypoint as a position to hold, a few per tick (and any added later, as they come).
    if (!worked && g_nav.vantage_cursor < g_nav.count) {
        worked = true;
        while (g_nav.vantage_cursor < g_nav.count && g_static_rays - rays_before < 400)
            nav_score_node(g_nav.vantage_cursor++);
        if (g_nav.vantage_cursor >= g_nav.count) {
            nav_finish_vantage();
            g_nav.vantage_ready = true;
            // (What the player showed on the graph this one replaces. It may add waypoints: they are grown from
            // and scored in their turn, and this is come back to.)
            bot_train_carry_apply();
            // A map just learned is written down at once.
            if (!g_map_memory.saved && !awaiting_lanes)
                bot_map_memory_save(current_tick);
        }
    }
    if (!g_nav.vantage_ready)
        return;
    // The player physics, for a map that was not surveyed this match (read once; logged as "botsim PH").
    if (!g_nav.phys_read)
        g_nav.phys_read = g_phys.read || bot_physics_read();
    // Bake mode: the map is written out once it has also been gone over for the edges of the map (and pruned again).
    if (bot_nav_bake_enabled() && !g_map_memory.baked && g_bounds_checked &&
        (!g_surf.ready || g_nav_lanes.complete) && g_nav.pruned_count == g_nav.count)
        bot_map_memory_save(current_tick);

    // 4. Periodically sample live moving grounded players to enrich the graph with real corridors, doorways & ramps!
    // (Not on a surveyed map: the survey has every place a player can get to already.)
    if (!g_nav.surveyed && current_tick - g_nav.last_trail_tick >= 30 && g_nav.count < BOT_MAX_WAYPOINTS) {
        g_nav.last_trail_tick = current_tick;
        s_data_array *players = tls_player_data();
        if (players && players->data) {
            c_data_iterator<player_datum> it;
            it.begin(players);
            while (it.next() && g_nav.count < BOT_MAX_WAYPOINTS) {
                player_datum *pl = it.get_datum();
                if (!pl || pl->unit_index == NONE)
                    continue;
                // (On the trainer's machine the map is added to from the trainer's steps alone.)
                if (bot_trainer_enabled() && pl->unit_index != bot_trainer_unit())
                    continue;
                object_datum *obj = (object_datum *)object_try_and_get_unsafe_and_verify_type(pl->unit_index, _object_mask_unit);
                if (!obj || obj->parent_object_index != NONE)
                    continue;
                // Only add if standing on solid ground (structure or Forge crate/platform).
                real_point3d check = obj->position;
                check.z += 0.3f;
                real_vector3d down = { 0.0f, 0.0f, -0.6f };
                if (bot_ray_solid(check, down, pl->unit_index, 0)) {
                    int prev_count = g_nav.count;
                    int idx = nav_try_add_point(obj->position, 3, g_nav.step * 0.88f, false);
                    if (idx >= prev_count) {
                        // A spot a player actually stood on that the graph had missed (a spawn area with no
                        // weapons near it, a ledge, a rooftop): link it in. The graph then grows on from it
                        // (step 3a) and it is scored as a position (step 3b).
                        nav_connect_node(idx, g_nav.step * 1.8f);
                        g_map_memory.dirty = true;
                        nav_grow_box(g_nav.nodes[idx].pos);
                    }
                }
            }
        }
    }
}

// Is this somewhere players walk: a waypoint in use close by and on the same level? Used before stepping or jumping
// down onto lower ground. Solid ground under a ray is not enough: the sloping outside of a map is solid too, and
// slides a player off into the void. (While the graph is still being grown, everywhere counts.)
static bool nav_floor_known(const real_point3d &p, float level = 1.0f)
{
    if (g_nav.count < 8 || g_nav.flood_cursor < g_nav.count)
        return true;
    if (g_surf.ready) {
        float below = level < 0.45f ? level : 0.45f;
        float above = level < 0.55f ? level : 0.55f;
        float margin = g_phys.radius > 0.05f ? clampf(g_phys.radius, 0.18f, 0.28f) : 0.22f;
        if (surf_find_support(p, margin, below, above) >= 0)
            return true;
        // Dynamic vehicle decks (kind 7) and runtime-trained waypoints outside the static survey.
        float r = clampf(g_nav.step * 0.6f, 0.9f, 1.2f);
        float dyn_z = level < 0.65f ? level : 0.65f;
        for (int i = 0; i < g_nav.count; i++) {
            const s_bot_waypoint &wp = g_nav.nodes[i];
            if (wp.kind == 5 || (wp.kind != 7 && i < g_nav.seeded_count) || fabsf(wp.pos.z - p.z) > dyn_z)
                continue;
            float dx = wp.pos.x - p.x, dy = wp.pos.y - p.y;
            if (dx * dx + dy * dy < r * r)
                return true;
        }
        return false;
    }
    float r = g_nav.step * 0.9f;
    if (r < 1.2f)
        r = 1.2f;
    for (int i = 0; i < g_nav.count; i++) {
        const s_bot_waypoint &wp = g_nav.nodes[i];
        if (wp.kind == 5 || fabsf(wp.pos.z - p.z) > level)
            continue;
        float dx = wp.pos.x - p.x, dy = wp.pos.y - p.y;
        if (dx * dx + dy * dy < r * r)
            return true;
    }
    return false;
}

// The bottom of the map: a short fall below the lowest place players walk. Solid things further down (the rocks
// under a map hung in the air, a sea bed) are below where a falling player is killed: a ray finding them has not
// found ground. (Nothing is ruled out while the graph is still being grown.)
static float nav_floor_bottom()
{
    if (g_nav.count < 8 || g_nav.flood_cursor < g_nav.count)
        return -1.0e30f;
    if (g_nav.bottom_count != g_nav.count) {
        float low = 1.0e30f;
        for (int i = 0; i < g_nav.count; i++) {
            if (g_nav.nodes[i].kind != 5 && g_nav.nodes[i].pos.z < low)
                low = g_nav.nodes[i].pos.z;
        }
        g_nav.bottom_z = low - 1.5f;
        g_nav.bottom_count = g_nav.count;
    }
    return g_nav.bottom_z;
}

static int nav_find_nearest(const real_point3d &pos, bool walking = false)
{
    // A newly surveyed vehicle deck can sit just above the static floor.
    // Prefer a connected deck patch only when the goal is on that patch.
    if (walking && g_nav.count > g_nav.seeded_count) {
        int deck = -1;
        float best = 0.8f * 0.8f;
        for (int i = g_nav.seeded_count; i < g_nav.count; ++i) {
            const auto &w = g_nav.nodes[i];
            if (w.kind != 7 || !w.neighbor_count || fabsf(pos.z - w.pos.z) > 0.3f)
                continue;
            float d = vec_dist_sq(pos, w.pos);
            if (d < best) {
                best = d;
                deck = i;
            }
        }
        if (deck >= 0)
            return deck;
    }
    // On stacked floors, prefer the waypoint owning the destination's actual patch of floor.
    if (walking && g_surf.ready) {
        int rect = surf_find(pos, 0, 0.75f);
        int owner = rect >= 0 ? g_surf.rects[rect].owner : -1;
        if (owner >= 0 && owner < g_nav.count && g_nav.nodes[owner].kind != 5 &&
            fabsf(g_nav.nodes[owner].pos.z - pos.z) < 0.85f)
            return owner;
    }
    int best = -1;
    float best_d2 = 1e30f;
    for (int i = 0; i < g_nav.count; i++) {
        if (g_nav.nodes[i].kind == 5)
            continue; // a dead end
        float d2 = vec_dist_sq(pos, g_nav.nodes[i].pos);
        if (walking) {
            float dz = pos.z - g_nav.nodes[i].pos.z;
            d2 += 3.0f * dz * dz;
        }
        if (d2 < best_d2) {
            best_d2 = d2;
            best = i;
        }
    }
    return best;
}

static bool bot_ground_between(const real_point3d &a, const real_point3d &b, long ignore_unit, float max_drop = 1.7f);

// Looking over a low rail or down into a shallow trough does not prove
// it is possible to walk straight to a target. Use the same clearance
// gate for picking up a route and for cutting its corners. Keep smooth
// ramps and deliberate, supported descents available.
static bool nav_walk_clear(const real_point3d &start, const real_point3d &q, long unit, float max_drop)
{
    const real_vector3d d = {q.x-start.x, q.y-start.y, q.z-start.z};
    const float length = sqrtf(d.i*d.i+d.j*d.j);
    if (length < .05f)
        return fabsf(d.k) < .25f;
    const float sx = -d.j / length;
    const float sy = d.i / length;
    const bool measured = g_surf.ready && g_phys.read;
    for (int side = 0; side < 3; ++side) {
        const float sign = side == 0 ? 0.f : side == 1 ? -1.f : 1.f;
        const real_point3d shoulder = {start.x+sx*.26f*sign,start.y+sy*.26f*sign,start.z+.48f};
        if (bot_ray_solid(shoulder, d, unit, nullptr))
            return false;
        if (measured) {
            const float r = clampf(g_phys.radius,.10f,.26f);
            const real_point3d knee = {start.x+sx*r*sign,start.y+sy*r*sign,start.z+.16f};
            if (bot_ray_solid(knee,d,unit,nullptr))
                return false;
        }
    }
    if (!measured)
        return bot_ground_between(start,q,unit,max_drop);
    // Check the playable floor, not just any triangle under the chord.
    // A stride of .6 can skip an entire slot between two platforms.
    // Bound the work on long legs. Those still have a surface route.
    const float stride=clampf(g_phys.radius*1.30f,.16f,.29f);
    int n=(int)ceilf(length/stride);
    if (n>48) n=48;
    const bool descending=d.k<-.20f;
    const float depth=descending ? max_drop : clampf(max_drop,0.f,.35f);
    const float step=length/(float)n;
    float z=start.z, prev_k=1.f;
    for (int j=1;j<n;++j) {
        const float t=(float)j/(float)n;
        real_point3d at={start.x+t*d.i,start.y+t*d.j,start.z+t*d.k+.5f};
        float f=0.f,k=0.f;
        if (!bot_ray_solid(at,{0,0,-(.5f+depth)},unit,&f,&k) || k<g_phys.walk_k)
            return false;
        const float next=at.z-f*(.5f+depth);
        const float rise=next-z;
        // A ramp is fine. A rail, or stepping back out of a trench,
        // requires a real transition even if both ends look level.
        if (rise>.17f && ((prev_k>.97f && k>.97f) || rise>step*g_phys.slope_tan+.07f))
            return false;
        z=next;
        prev_k=k;
    }
    return q.z-z<=.19f || (prev_k<=.97f && q.z-z<=step*g_phys.slope_tan+.07f);
}

// A waypoint this bot found it could not get to from where it was (mp_bots_plan.inl), within the last twenty seconds.
static bool bot_node_unreachable(const s_bot_brain *b, int node, long now_tick)
{
    if (!b)
        return false;
    for (int i = 0; i < 8; i++) {
        if (b->unreach_node[i] == node && now_tick < b->unreach_until[i] && b->unreach_until[i] - now_tick <= 600)
            return true;
    }
    return false;
}

// The nearest waypoint the bot can walk straight to. The plain nearest one is often on the other side of a wall or
// on the floor above, and starting a route from there walks the bot into that wall.
static int nav_find_nearest_reachable(const real_point3d &pos, long ignore_unit, const s_bot_brain *who = 0,
    long now_tick = 0)
{
    int best[3] = { -1, -1, -1 };
    float best_d2[3] = { 1e30f, 1e30f, 1e30f };
    for (int i = 0; i < g_nav.count; i++) {
        if (g_nav.nodes[i].kind == 5 || bot_node_unreachable(who, i, now_tick))
            continue; // a dead end, or one this bot could not get to
        float d2 = vec_dist_sq(pos, g_nav.nodes[i].pos);
        float dz = g_nav.nodes[i].pos.z - pos.z;
        if (dz > 0.55f || dz < -1.6f)
            d2 += 36.0f; // up on a ledge or on another level: only as a last resort
        for (int k = 0; k < 3; k++) {
            if (d2 < best_d2[k]) {
                for (int m = 2; m > k; m--) {
                    best_d2[m] = best_d2[m - 1];
                    best[m] = best[m - 1];
                }
                best_d2[k] = d2;
                best[k] = i;
                break;
            }
        }
    }
    // A clear centre ray can see over a low rail or across an opening.
    // Starting on its far side would omit the very first required jump.
    auto can_start = [&](const real_point3d &np, float max_drop) {
        if (g_surf.ready && g_phys.read)
            return nav_walk_clear(pos, np, ignore_unit, max_drop);
        const real_point3d from = {pos.x,pos.y,pos.z+.48f};
        const real_vector3d d = {np.x-pos.x, np.y-pos.y, np.z-pos.z};
        return !bot_ray_solid(from,d,ignore_unit,0) && bot_ground_between(pos,np,ignore_unit,max_drop);
    };
    for (int k = 0; k < 3 && best[k] >= 0; k++) {
        const real_point3d &np = g_nav.nodes[best[k]].pos;
        if (can_start(np, 1.7f))
            return best[k];
    }
    // None of them: the bot is up on something the graph does not cover (thrown there, or it jumped). Look wider for
    // a waypoint, level with it or below, that it has a clear line to with ground all the way (a hop down counts),
    // nearest first.
    {
        int near_node[10];
        float near_d2[10];
        int near_count = 0;
        for (int i = 0; i < g_nav.count; i++) {
            const s_bot_waypoint &wp = g_nav.nodes[i];
            if (wp.kind == 5 || wp.pos.z > pos.z + 0.4f || wp.pos.z < pos.z - 6.0f || bot_node_unreachable(who, i, now_tick))
                continue;
            float d2 = vec_dist_sq(pos, wp.pos);
            if (d2 > 7.0f * 7.0f || i == best[0] || i == best[1] || i == best[2])
                continue;
            int k = near_count < 10 ? near_count : 9;
            if (near_count == 10 && d2 >= near_d2[9])
                continue;
            while (k > 0 && near_d2[k - 1] > d2) {
                near_d2[k] = near_d2[k - 1];
                near_node[k] = near_node[k - 1];
                k--;
            }
            near_d2[k] = d2;
            near_node[k] = i;
            if (near_count < 10)
                near_count++;
        }
        for (int k = 0; k < near_count; k++) {
            const real_point3d &np = g_nav.nodes[near_node[k]].pos;
            if (can_start(np, 6.2f))
                return near_node[k];
        }
    }
    // Without a verified approach, never start a route on a different floor.
    if (best[0] >= 0 && fabsf(g_nav.nodes[best[0]].pos.z - pos.z) > 0.85f)
        return -1;
    return best[0];
}

// Is a bot at `pos` on the leg a -> b of its route: within `beside` of the line between the two waypoints, and at
// the height of it? A bot that has been knocked or has fallen off its route is somewhere else, and what stops it
// there says nothing about that link.
static bool bot_on_leg(const real_point3d &pos, int a, int b, float beside)
{
    if (a < 0 || b < 0 || a >= g_nav.count || b >= g_nav.count)
        return false;
    const real_point3d &pa = g_nav.nodes[a].pos, &pb = g_nav.nodes[b].pos;
    float abx = pb.x - pa.x, aby = pb.y - pa.y;
    float ab2 = abx * abx + aby * aby;
    float t = (ab2 > 0.01f) ? ((pos.x - pa.x) * abx + (pos.y - pa.y) * aby) / ab2 : 0.0f;
    t = clampf(t, 0.0f, 1.0f);
    float px = pa.x + abx * t - pos.x, py = pa.y + aby * t - pos.y;
    if (px * px + py * py > beside * beside)
        return false;
    float lo = (pa.z < pb.z ? pa.z : pb.z) - 0.7f, hi = (pa.z > pb.z ? pa.z : pb.z) + 0.7f;
    return pos.z >= lo && pos.z <= hi;
}

#include "mp_bots_places.inl"
#include "mp_bots_journey.inl"
static void journey_reset_match()
{
    memset(g_journey_pursuit,0,sizeof(g_journey_pursuit));
}
static int bot_know_side(long abs_index);
static void tele_event(long tick, long player_abs, const char *ev, long a, long b);
static void leg_result(int slot,int from,int to,long now,bool landed,int lane)
{
    int side=bot_know_side(slot);
    if (lane) {
        nav_lane_result(side, lane, now, landed);
        // A real miss also gives this bot time to get off the lip. Other
        // players may still use this lane, and parallel approaches stay open.
        if (!landed)
            nav_lane_veto(slot, lane, now);
        tele_event(now, slot, landed ? "laneland" : "lanemiss", lane, to);
        return;
    }
    const auto *edge=nav_special_find(from,to);
    float before=leg_cost(side,edge,now);
    leg_observe(side,slot,from,to,now,landed);
    float after=leg_cost(side,edge,now);
    if (after!=before)
        tele_event(now,slot,landed ? "legopen" : after>=9.f ? "legavoid" : "legmiss",from,to);
}
#include "mp_bots_motion.inl"
#include "mp_bots_traversal_runtime.inl"
#include "mp_bots_profile_steer.inl"

// Personal travel history, independent of where the bot planned to go. Decays over 45 seconds.
static long g_motion_visit[16][PLACE_MAX];
static float motion_recent_visit(int player, int place, long now)
{
    if (player < 0 || player >= 16 || place < 0 || place >= PLACE_MAX)
        return 0.0f;
    long last = g_motion_visit[player][place];
    if (last <= 0 || now < last || now - last >= 1350)
        return 0.0f;
    return 1.0f - (float)(now - last) / 1350.0f;
}

// ---- Choosing between ways to get somewhere ----
// Left to the shortest path, every bot takes the same way to the same place every time: all of them over the top of
// the bridge, into the same guns, for the whole match. Players do not. Three things bend a bot's routes:
//   - what its side has learned this match about where it gets hurt (g_side_danger): ground where it and its
//     teammates have been shot and killed lately counts as longer, the more so the worse it has gone there, and
//     fades back over a minute or so. A team that keeps dying on the bridge starts coming round underneath it.
//   - where its teammates are going (g_route_mark): a way several of them have already picked counts as longer,
//     much longer for a bot that likes to go its own way, so a team arrives from more than one side.
//   - its own mood this life (route_taste): each time it spawns, a bot fancies some parts of the map a little more
//     than others.
// In a free-for-all a bot's "side" is itself: it remembers where it was hurt, and nobody's plans but its own.
static float g_side_danger[16][BOT_MAX_WAYPOINTS];
static long g_side_danger_tick = 0;
static long g_route_mark[16][BOT_MAX_WAYPOINTS]; // the stamp of the plan that last ran through each waypoint
static long g_route_stamp[16];                   // each bot's current plan (0: none)
static long g_route_stamp_tick[16];              // and when it was made
static long g_route_stamp_next = 1;
static const float *director_heat(int self);
static unsigned long g_bot_lives[16];            // how many times each bot has spawned (its mood changes each time)

struct s_route_prefs {
    bool adaptive_crossings;
    int self;            // the bot's player number
    int side;            // whose danger memory it goes by: its team's, or its own in a free-for-all
    bool team_game;
    long now_tick;
    float danger_weight; // how much longer ground counts for each point of danger on it
    float crowd_weight;  // ... and for each teammate already going that way
    float taste;         // how much its mood this life sways it (0: not at all)
    unsigned long taste_seed;
    const s_bot_brain *who; // waypoints this bot could not get to count as a long way round (0: none)
    int avoid_count;     // parts of the map it means to keep clear of this time (where its own last lives ended)
    real_point3d avoid_pos[4];
    float avoid_weight[4];
    const float *traffic;
    const float *place_cost; // per place (mp_bots_places.inl): how much enemy it reckons can see into it (0: not asked)
    bool exploring;
    bool cautious;
    const s_travel_response *response;
    float jump_reach, gap_reach;
    float gravity, jump_velocity, run_speed, tuck_height, caution;
    float place_weight;      // route penalty per point of perceived exposure
};

// Which danger memory a bot goes by.
static int bot_know_side(long abs_index)
{
    if (abs_index < 0 || abs_index >= 16)
        return 0;
    int side = g_brains[abs_index].side;
    return (side >= 0 && side < 16) ? side : (int)abs_index;
}

// Someone on `side` was hurt (or killed) at `pos`: that spot and the ground a couple of steps around it.
static void danger_note(int side, const real_point3d &pos, float amount)
{
    if (side < 0 || side >= 16 || g_nav.count <= 0)
        return;
    int best = -1;
    float best_d2 = 6.0f * 6.0f;
    for (int i = 0; i < g_nav.count; i++) {
        float d2 = vec_dist_sq(pos, g_nav.nodes[i].pos);
        if (d2 < best_d2) {
            best_d2 = d2;
            best = i;
        }
    }
    if (best < 0)
        return;
    float *danger = g_side_danger[side];
    auto add = [&](int node, float a) {
        danger[node] += a;
        if (danger[node] > 5.0f)
            danger[node] = 5.0f;
    };
    add(best, amount);
    const s_bot_waypoint &wp = g_nav.nodes[best];
    for (int k = 0; k < wp.neighbor_count; k++) {
        int nb = wp.neighbors[k];
        if (nb < 0 || nb >= g_nav.count || nb == best)
            continue;
        add(nb, amount * 0.6f);
        const s_bot_waypoint &wp2 = g_nav.nodes[nb];
        for (int j = 0; j < wp2.neighbor_count; j++) {
            int nb2 = wp2.neighbors[j];
            if (nb2 >= 0 && nb2 < g_nav.count && nb2 != best)
                add(nb2, amount * 0.15f);
        }
    }
}

// Once a second: what was learned fades (half of it gone in 40 seconds). A new match starts with none.
static void danger_tick(long now_tick)
{
    if (now_tick < g_side_danger_tick) {
        memset(g_side_danger, 0, sizeof(g_side_danger));
        memset(g_route_stamp, 0, sizeof(g_route_stamp));
        g_side_danger_tick = now_tick;
        return;
    }
    if (now_tick - g_side_danger_tick < 30)
        return;
    g_side_danger_tick = now_tick;
    for (int side = 0; side < 16; side++) {
        float *danger = g_side_danger[side];
        for (int i = 0; i < g_nav.count; i++) {
            if (danger[i] > 0.0f)
                danger[i] = (danger[i] < 0.02f) ? 0.0f : danger[i] * 0.9828f;
        }
    }
}

// 0..1: how little a bot fancies the part of the map `p` is in, this life. The same for every waypoint in a block
// five world units square and one storey high, so whole passages are in or out of favour, not single steps.
static float route_taste(unsigned long seed, const real_point3d &p)
{
    long cx = (long)floorf(p.x / 5.0f), cy = (long)floorf(p.y / 5.0f), cz = (long)floorf(p.z / 2.0f);
    unsigned long h = seed ^ ((unsigned long)cx * 73856093ul) ^ ((unsigned long)cy * 19349663ul) ^
        ((unsigned long)cz * 83492791ul);
    h ^= h >> 13;
    h *= 0x5bd1e995ul;
    h ^= h >> 15;
    return (float)(h & 0xFFFFul) / 65535.0f;
}

// Both the main search and the nearest-reachable fallback must agree on which
// deck a bot can reach with its current movement traits.
static bool route_can_use_lane(const s_nav_lane &lane, const s_route_prefs *prefs)
{
    if (!nav_lane_node(lane.edge.from) || !nav_lane_node(lane.edge.to))
        return false;
    if (!prefs)
        return g_nav_lanes.now >= lane.blocked_until;
    if (nav_lane_vetoed(prefs->self, lane, prefs->now_tick))
        return false;
    if (prefs->run_speed <= 0.f && prefs->jump_reach > 0.f &&
        (lane.edge.land.z - lane.edge.takeoff.z > prefs->jump_reach ||
         vec_dist_2d(lane.edge.takeoff, lane.edge.land) > prefs->gap_reach + .35f))
        return false;
    return nav_lane_usable(lane, prefs->now_tick, prefs->gravity, prefs->jump_velocity, prefs->run_speed, prefs->tuck_height);
}

// A measured lane can run alongside a straight waypoint edge that the
// body cannot actually walk. Charge for the detour only when this player
// can take the measured alternative now. Leave ordinary open paths alone.
static bool route_walk_obstructed(int a, int b, const s_route_prefs *prefs)
{
    for (int id = g_nav_lanes.head[a]; id; id = g_nav_lanes.lanes[id].next) {
        const auto &lane = g_nav_lanes.lanes[id];
        if (lane.edge.to == b && lane.walk_obstructed && route_can_use_lane(lane, prefs))
            return true;
    }
    return false;
}

static bool route_can_cross(const s_nav_special *cross, const s_route_prefs *prefs)
{
    if (!cross || !prefs || prefs->jump_reach <= 0.0f)
        return true;
    float climb = cross->land.z - cross->takeoff.z;
    if (cross->kind == _nav_special_climb || cross->kind == _nav_special_hop)
        return climb <= prefs->jump_reach + 0.15f;
    if (cross->kind == _nav_special_gap && climb >= -0.25f)
        return vec_dist_2d(cross->takeoff, cross->land) <= prefs->gap_reach + 0.35f;
    return true;
}

// The shortest way along the graph from start_node to goal_node (by distance, a climb counting a little extra,
// raised ground counting as nearer by up to height_pref, and the way bent by `prefs`, see above): returns the first
// waypoint to walk to, or -1 when the goal cannot be reached from here.
// The first few waypoints of the route the last call found (the first of them is what it returned).
static int g_route_ahead[11];
static short g_route_lanes[11];
static int g_route_ahead_count;

static int nav_next_step(int start_node, int goal_node, float height_pref = 0.0f, const s_route_prefs *prefs = 0)
{
    g_route_ahead_count = 0;
    if (start_node < 0 || goal_node < 0 || start_node >= g_nav.count || goal_node >= g_nav.count)
        return -1;
    if (start_node == goal_node)
        return goal_node;

    // How much longer each waypoint counts for this bot, this time.
    static float weight[BOT_MAX_WAYPOINTS];
    if (prefs) {
        static unsigned char crowd[BOT_MAX_WAYPOINTS];
        memset(crowd, 0, (size_t)g_nav.count);
        if (prefs->team_game && prefs->crowd_weight > 0.0f && prefs->self >= 0 && prefs->self < 16) {
            for (int b = 0; b < 16; b++) {
                if (b == prefs->self || !g_brains[b].alive || g_brains[b].side != g_brains[prefs->self].side ||
                    g_route_stamp[b] == 0 || prefs->now_tick - g_route_stamp_tick[b] > 150)
                {
                    continue;
                }
                const long *mark = g_route_mark[b];
                long stamp = g_route_stamp[b];
                for (int i = 0; i < g_nav.count; i++) {
                    if (mark[i] == stamp && crowd[i] < 4)
                        crowd[i]++;
                }
            }
        }
        const float *danger = g_side_danger[(prefs->side >= 0 && prefs->side < 16) ? prefs->side : 0];
        // The way it is already going counts as a quarter shorter: a bot changes its mind when another way has
        // become clearly better, not every time two ways come out about even (it ran back and forth between them).
        const long *own_mark = 0;
        long own_stamp = 0;
        if (prefs->self >= 0 && prefs->self < 16 && g_route_stamp[prefs->self] != 0 &&
            prefs->now_tick - g_route_stamp_tick[prefs->self] <= 150)
        {
            own_mark = g_route_mark[prefs->self];
            own_stamp = g_route_stamp[prefs->self];
        }
        for (int i = 0; i < g_nav.count; i++) {
            float w = 1.0f + prefs->danger_weight * (danger[i] > 3.0f ? 3.0f : danger[i]) +
                prefs->crowd_weight * (float)crowd[i];
            for (int a = 0; a < prefs->avoid_count; a++) {
                // (All of it at the spot, none nine world units off.)
                float d2 = vec_dist_sq(g_nav.nodes[i].pos, prefs->avoid_pos[a]);
                if (d2 < 9.0f * 9.0f)
                    w += prefs->avoid_weight[a] * (1.0f - sqrtf(d2) / 9.0f);
            }
            if (prefs->place_cost && g_places.ready && i < g_places.nav_count && g_places.of_node[i] < g_places.count) {
                float seen = prefs->place_cost[g_places.of_node[i]];
                w += prefs->place_weight * (seen > 2.0f ? 2.0f : seen);
            }
            // Penalise the exposed part of a trip, not its endpoint. A nearby
            // friendly screen can make a slightly longer approach worthwhile.
            if (prefs->response && i != goal_node && i != start_node) {
                const auto &r = *prefs->response;
                const auto &wp = g_nav.nodes[i];
                float d2 = vec_dist_sq(wp.pos, r.danger);
                if (d2 < 100.0f)
                    w += (prefs->cautious ? 2.4f : 1.3f) * (1.0f - d2 * 0.01f);
                if (wp.neighbor_count < 3 && wp.kind != 7)
                    w += 0.35f;
                if (r.supported && r.ahead && vec_dist_sq(wp.pos, r.support) < 36.0f)
                    w *= 0.86f;
            }
            if (prefs->traffic && i != goal_node && i != start_node) {
                int place = place_of_node(i);
                if (place >= 0)
                    w += clampf(prefs->traffic[place], 0.0f, 1.15f);
            }
            if (prefs->exploring && i != goal_node)
                w += 0.32f * motion_recent_visit(prefs->self, place_of_node(i), prefs->now_tick);
            if (prefs->who && bot_node_unreachable(prefs->who, i, prefs->now_tick))
                w += 40.0f;
            if (prefs->taste > 0.0f)
                w *= 1.0f + prefs->taste * route_taste(prefs->taste_seed, g_nav.nodes[i].pos);
            if (own_mark && own_mark[i] == own_stamp && !prefs->response)
                w *= 0.75f;
            weight[i] = w;
        }
    }

    if (g_training.link_count > 0 && !g_train_use_valid)
        bot_train_use_rebuild();
    const bool trained = (g_training.link_count > 0);
    static float dist[BOT_MAX_WAYPOINTS];
    static short parent[BOT_MAX_WAYPOINTS], parent_lane[BOT_MAX_WAYPOINTS];
    struct s_entry { float d; short node; };
    constexpr int capacity = BOT_MAX_WAYPOINTS * BOT_MAX_NEIGHBORS + k_nav_lane_limit;
    static s_entry heap[capacity + 1];
    int heap_count = 0;
    for (int i = 0; i < g_nav.count; i++) {
        dist[i] = 1e30f;
        parent[i] = -1;
        parent_lane[i] = 0;
    }
    dist[start_node] = 0.0f;
    heap[heap_count].d = 0.0f;
    heap[heap_count++].node = (short)start_node;

    bool found = false;
    while (heap_count > 0) {
        s_entry top = heap[0];
        // Pop the nearest.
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
            continue; // an out-of-date entry
        if (cur == goal_node) {
            found = true;
            break;
        }
        const s_bot_waypoint &wp = g_nav.nodes[cur];
        int next_lane = g_nav_lanes.head[cur];
        for (int k = 0; k < wp.neighbor_count || next_lane; k++) {
            const int id = k < wp.neighbor_count ? 0 : next_lane;
            const auto *lane = id ? &g_nav_lanes.lanes[id] : nullptr;
            if (lane)
                next_lane = lane->next;
            int nb = lane ? lane->edge.to : wp.neighbors[k];
            if (nb < 0 || nb >= g_nav.count || g_nav.nodes[nb].kind == 5)
                continue;
            const auto *cross = lane ? &lane->edge : nav_special_find(cur, nb);
            if (lane ? !route_can_use_lane(*lane, prefs) : !route_can_cross(cross, prefs))
                continue;
            float rise = g_nav.nodes[nb].pos.z - wp.pos.z;
            float leg = vec_dist(wp.pos, g_nav.nodes[nb].pos) + (rise > 0.3f ? rise * 0.8f : 0.0f);
            // Prefer a walk-in approach to a deck over scrambling up its side.
            // Keep steep ways available when they are the sole connection.
            if (!cross && (wp.kind == 7 || g_nav.nodes[nb].kind == 7) && rise > 0.28f &&
                rise > 0.36f * vec_dist_2d(wp.pos, g_nav.nodes[nb].pos))
                leg += 2.4f;
            if (lane) {
                leg = nav_lane_cost(*lane, leg, prefs ? prefs->gravity : 0.f,
                    prefs ? prefs->jump_velocity : 0.f, prefs ? prefs->run_speed : 0.f, prefs ? prefs->tuck_height : 0.f,
                    prefs && prefs->caution > 0.f ? prefs->caution : 1.f);
            } else if (!cross && route_walk_obstructed(cur, nb, prefs)) {
                leg += 3.f;
            } else if (cross) {
                leg += nav_cross_setup(*cross, leg);
                // Both exits require a physical manoeuvre. Prefer a
                // measured runway over a point sample unless the latter
                // shortens the route or the measured jump has failed.
                if (cross->kind <= _nav_special_gap) {
                    for (int i = g_nav_lanes.head[cur]; i; i = g_nav_lanes.lanes[i].next) {
                        const auto &other = g_nav_lanes.lanes[i];
                        if (other.edge.to == nb && route_can_use_lane(other, prefs)) {
                            leg += cross->kind == _nav_special_drop ? .85f : 1.35f;
                            break;
                        }
                    }
                }
                leg = bot_portal_edge_cost(cur, nb, leg);
                if (leg >= 1e6f)
                    continue;
            }
            // The ways the player goes count as shorter (up to a third, for one taken half a dozen times): given
            // two routes of much the same length, a bot takes the one players take.
            if (!lane && trained && g_train_use[cur][k] > 0)
                leg *= 1.0f - 0.33f * (float)(g_train_use[cur][k] > 6 ? 6 : g_train_use[cur][k]) / 6.0f;
            // A bot that likes high ground counts raised waypoints as closer, so its routes run along the upper
            // levels when that is not much of a detour.
            if (height_pref > 0.0f && g_nav.vantage_ready && g_nav.vantage_good > 0.1f)
                leg *= 1.0f - height_pref * clampf(g_nav.nodes[nb].vantage / g_nav.vantage_good, 0.0f, 1.0f);
            if (prefs)
                leg *= weight[nb];
            if (prefs && prefs->who) {
                float local = lane ? 0.f : motion_delay(prefs->who->motion, cur, nb, prefs->now_tick);
                float learned = lane ? nav_lane_delay(prefs->side, id, prefs->now_tick)
                                     : leg_cost(prefs->side,cross,prefs->now_tick,prefs->adaptive_crossings);
                leg += learned > local ? learned : local;
            }
            float nd = top.d + leg;
            if (nd < dist[nb]) {
                dist[nb] = nd;
                parent[nb] = (short)cur;
                parent_lane[nb] = (short)id;
                // Guard Dijkstra heap capacity so dense graphs can never overrun static storage!
                if (heap_count < capacity) {
                    int slot = heap_count++;
                    while (slot > 0) {
                        int up = (slot - 1) / 2;
                        if (heap[up].d <= nd)
                            break;
                        heap[slot] = heap[up];
                        slot = up;
                    }
                    heap[slot].d = nd;
                    heap[slot].node = (short)nb;
                }
            }
        }
    }
    if (!found)
        return -1;

    int step = goal_node;
    int guard = 0;
    int ring[16];
    ring[0] = goal_node;
    int walked = 0;
    // The whole of the way is put down as this bot's plan, for its teammates to see when they make theirs.
    long *mark = 0;
    long stamp = 0;
    if (prefs && prefs->self >= 0 && prefs->self < 16) {
        mark = g_route_mark[prefs->self];
        stamp = g_route_stamp_next++;
        g_route_stamp[prefs->self] = stamp;
        g_route_stamp_tick[prefs->self] = prefs->now_tick;
        mark[goal_node] = stamp;
    }
    while (parent[step] != start_node && parent[step] >= 0 && guard++ < BOT_MAX_WAYPOINTS) {
        step = parent[step];
        ring[++walked & 15] = step;
        if (mark)
            mark[step] = stamp;
    }
    g_route_ahead_count = (walked + 1 < 11) ? walked + 1 : 11;
    for (int k = 0; k < g_route_ahead_count; k++) {
        g_route_ahead[k] = ring[(walked - k) & 15];
        g_route_lanes[k] = parent_lane[g_route_ahead[k]];
    }
    return step;
}

static bool obj_in_area(const c_area *area, const real_point3d &feet);

// Of everywhere the map leads to from start_node, the waypoint nearest a point (a climb or a drop counting double):
// where to go for something there is no way to along the map (on a deck the map has no way up to, behind a fence).
// -1 when start_node leads nowhere. *gap: how far that waypoint is from the point.
static int nav_closest_reachable(int start_node, const real_point3d &target, const c_area *area, float *gap,
    const s_route_prefs *prefs)
{
    *gap = 1e30f;
    if (start_node < 0 || start_node >= g_nav.count)
        return -1;
    static unsigned char seen[BOT_MAX_WAYPOINTS];
    static short queue[BOT_MAX_WAYPOINTS];
    memset(seen, 0, (size_t)g_nav.count);
    int head = 0, tail = 0;
    queue[tail++] = (short)start_node;
    seen[start_node] = 1;
    int best = -1;
    float best_score = 1e30f;
    bool inside = false;
    while (head < tail) {
        int cur = queue[head++];
        const s_bot_waypoint &wp = g_nav.nodes[cur];
        float dx = wp.pos.x - target.x, dy = wp.pos.y - target.y, dz = (wp.pos.z - target.z) * 2.0f;
        float score = dx * dx + dy * dy + dz * dz;
        bool enters = area && (!inside || score < best_score) && obj_in_area(area, wp.pos);
        if ((enters && !inside) || (enters == inside && score < best_score)) {
            inside = enters;
            best_score = score;
            best = cur;
        }
        for (int id = g_nav_lanes.head[cur]; id; id = g_nav_lanes.lanes[id].next) {
            const auto &lane = g_nav_lanes.lanes[id];
            const int nb = lane.edge.to;
            if (!seen[nb] && route_can_use_lane(lane, prefs)) {
                seen[nb] = 1;
                queue[tail++] = (short)nb;
            }
        }
        for (int k = 0; k < wp.neighbor_count; k++) {
            int nb = wp.neighbors[k];
            if (nb >= 0 && nb < g_nav.count && !seen[nb] && g_nav.nodes[nb].kind != 5) {
                const auto *cross = nav_special_find(cur, nb);
                if (!route_can_cross(cross, prefs) || (cross && bot_portal_edge_cost(cur, nb, 0.0f) >= 1e6f))
                    continue;
                seen[nb] = 1;
                queue[tail++] = (short)nb;
            }
        }
    }
    if (best >= 0)
        *gap = vec_dist(g_nav.nodes[best].pos, target);
    return best;
}

// How many waypoints can be walked to from `start` (forward), or can walk to it (backward), over the map as it is now.
static int nav_reach_count(int start, bool backward, unsigned char *seen)
{
    if (start < 0 || start >= g_nav.count)
        return 0;
    static short queue[BOT_MAX_WAYPOINTS];
    // (Backward goes by the links turned round, listed afresh each time: [first[i], first[i + 1]) come into i.)
    static int first[BOT_MAX_WAYPOINTS + 1];
    static short into[BOT_MAX_WAYPOINTS * BOT_MAX_NEIGHBORS + k_nav_lane_limit];
    // Diagnostic floods describe standard-trait connectivity. Count a
    // discovered lane in both directions of the search, never as a reverse jump.
    auto active = [](const s_nav_lane &lane) {
        return g_phys.read && nav_lane_node(lane.edge.from) && nav_lane_node(lane.edge.to) &&
            nav_lane_usable(lane, g_nav_lanes.now, nd_effective_gravity(), nd_jump_velocity(),
                nd_run_speed(), nd_stand_height() - nd_crouch_height());
    };
    if (backward) {
        memset(first, 0, sizeof(int) * (size_t)(g_nav.count + 1));
        for (int i = 0; i < g_nav.count; i++) {
            const s_bot_waypoint &wp = g_nav.nodes[i];
            for (int k = 0; k < wp.neighbor_count; k++) {
                if (wp.neighbors[k] >= 0 && wp.neighbors[k] < g_nav.count)
                    first[wp.neighbors[k] + 1]++;
            }
        }
        for (int id = 1; id <= g_nav_lanes.count; ++id)
            if (active(g_nav_lanes.lanes[id]))
                ++first[g_nav_lanes.lanes[id].edge.to + 1];
        for (int i = 0; i < g_nav.count; i++)
            first[i + 1] += first[i];
        static int fill[BOT_MAX_WAYPOINTS];
        memcpy(fill, first, sizeof(int) * (size_t)g_nav.count);
        for (int i = 0; i < g_nav.count; i++) {
            const s_bot_waypoint &wp = g_nav.nodes[i];
            for (int k = 0; k < wp.neighbor_count; k++) {
                int nb = wp.neighbors[k];
                if (nb >= 0 && nb < g_nav.count)
                    into[fill[nb]++] = (short)i;
            }
        }
        for (int id = 1; id <= g_nav_lanes.count; ++id) {
            const auto &lane = g_nav_lanes.lanes[id];
            if (active(lane))
                into[fill[lane.edge.to]++] = lane.edge.from;
        }
    }
    memset(seen, 0, (size_t)g_nav.count);
    int head = 0, tail = 0;
    queue[tail++] = (short)start;
    seen[start] = 1;
    while (head < tail) {
        int cur = queue[head++];
        if (!backward) {
            const s_bot_waypoint &wp = g_nav.nodes[cur];
            for (int k = 0; k < wp.neighbor_count; k++) {
                int nb = wp.neighbors[k];
                if (nb >= 0 && nb < g_nav.count && !seen[nb] && g_nav.nodes[nb].kind != 5) {
                    seen[nb] = 1;
                    queue[tail++] = (short)nb;
                }
            }
            for (int id = g_nav_lanes.head[cur]; id; id = g_nav_lanes.lanes[id].next) {
                const auto &lane = g_nav_lanes.lanes[id];
                if (active(lane) && !seen[lane.edge.to]) {
                    seen[lane.edge.to] = 1;
                    queue[tail++] = lane.edge.to;
                }
            }
        } else {
            for (int k = first[cur]; k < first[cur + 1]; k++) {
                int nb = into[k];
                if (!seen[nb] && g_nav.nodes[nb].kind != 5) {
                    seen[nb] = 1;
                    queue[tail++] = (short)nb;
                }
            }
        }
    }
    return tail;
}

// The log, when a bot finds no way along the map to where it is going: where from and to, how much of the map each end
// connects to (a small "out" means the bot stands somewhere it cannot leave; a small "in" means the target is
// somewhere nothing leads to: a level the map can drop from but not climb to).
static void nav_noroute_log(long now_tick, long player_abs, int from, int to, int alt, float gap)
{
    if (!bot_tele_on() || from < 0 || to < 0)
        return;
    static unsigned char seen[BOT_MAX_WAYPOINTS];
    int out = nav_reach_count(from, false, seen);
    int in = nav_reach_count(to, true, seen);
    const real_point3d &a = g_nav.nodes[from].pos, &b = g_nav.nodes[to].pos;
    const real_point3d &c = g_nav.nodes[alt >= 0 ? alt : from].pos;
    char line[256];
    csnzprintf(line, sizeof(line), "botsim NR t=%ld p=%ld from=%d fx=%d fy=%d fz=%d to=%d tx=%d ty=%d tz=%d out=%d in=%d "
        "alive=%d alt=%d ax=%d ay=%d az=%d gap=%d\n", now_tick, player_abs, from, (int)(a.x * 100.0f), (int)(a.y * 100.0f),
        (int)(a.z * 100.0f), to, (int)(b.x * 100.0f), (int)(b.y * 100.0f), (int)(b.z * 100.0f), out, in,
        g_nav.count, alt, (int)(c.x * 100.0f), (int)(c.y * 100.0f), (int)(c.z * 100.0f), (int)(gap * 100.0f));
    bot_tele_out(line);
}

// The shape of the bots' map, every thirty seconds and whenever it changes size: how much of it hangs together both
// ways, how much can be left but not got back to ("in only": ledges and levels with no way up the map knows), how
// much can be got to but not left. Up to eight spots of the one-way parts, a few world units apart, say where.
static void nav_health_log(long now_tick)
{
    static long last_tick = -100000, last_links = -1;
    if (!bot_tele_on() || g_nav.count <= 0 || !g_nav.vantage_ready)
        return;
    long links = 0;
    int alive = 0, seed = -1;
    for (int i = 0; i < g_nav.count; i++) {
        if (g_nav.nodes[i].kind == 5)
            continue;
        alive++;
        links += g_nav.nodes[i].neighbor_count;
        if (seed < 0 || (g_nav.nodes[i].kind == 0 && g_nav.nodes[seed].kind != 0))
            seed = i;
    }
    if (now_tick < last_tick)
        last_tick = -100000; // (a new match)
    if (links == last_links && now_tick - last_tick < 900)
        return;
    last_tick = now_tick;
    last_links = links;
    // The main part: what the seed reaches and is reached from, tried from a few seeds for the largest.
    static unsigned char fwd[BOT_MAX_WAYPOINTS], back[BOT_MAX_WAYPOINTS], best_fwd[BOT_MAX_WAYPOINTS],
        best_back[BOT_MAX_WAYPOINTS];
    int best_main = -1;
    for (int s = 0; s < 4; s++) {
        int start = (s == 0) ? seed : (int)(((long)s * g_nav.count) / 4);
        while (start < g_nav.count && g_nav.nodes[start].kind == 5)
            start++;
        if (start >= g_nav.count)
            continue;
        nav_reach_count(start, false, fwd);
        nav_reach_count(start, true, back);
        int main_size = 0;
        for (int i = 0; i < g_nav.count; i++)
            main_size += (fwd[i] && back[i]) ? 1 : 0;
        if (main_size > best_main) {
            best_main = main_size;
            memcpy(best_fwd, fwd, (size_t)g_nav.count);
            memcpy(best_back, back, (size_t)g_nav.count);
        }
    }
    int in_only = 0, out_only = 0, apart = 0;
    char spots[160];
    int len = 0, nspots = 0;
    real_point3d shown[8];
    spots[0] = 0;
    for (int i = 0; i < g_nav.count; i++) {
        if (g_nav.nodes[i].kind == 5 || (best_fwd[i] && best_back[i]))
            continue;
        // (best_back: it can walk to the main part. best_fwd: the main part can walk to it.)
        bool leaves = best_back[i] != 0, entered = best_fwd[i] != 0;
        if (leaves && !entered)
            in_only++;
        else if (entered && !leaves)
            out_only++;
        else
            apart++;
        const real_point3d &p = g_nav.nodes[i].pos;
        bool near_shown = false;
        for (int k = 0; k < nspots && !near_shown; k++)
            near_shown = vec_dist(shown[k], p) < 4.0f;
        if (!near_shown && nspots < 8 && len < (int)sizeof(spots) - 24) {
            shown[nspots++] = p;
            csnzprintf(spots + len, sizeof(spots) - len, "%s%d:%d:%d:%d", nspots > 1 ? "," : "",
                leaves && !entered ? 1 : (entered && !leaves ? 2 : 3), (int)(p.x * 10.0f), (int)(p.y * 10.0f),
                (int)(p.z * 10.0f));
            len = (int)strlen(spots);
        }
    }
    char line[320];
    csnzprintf(line, sizeof(line), "botsim NG t=%ld nodes=%d alive=%d links=%ld main=%d inonly=%d outonly=%d apart=%d hop=%d spots=%s\n",
        now_tick, g_nav.count, alive, links, best_main, in_only, out_only, apart,
        (int)((g_phys.hop > 0.0f ? g_phys.hop : k_bot_hop) * 100.0f),
        spots[0] ? spots : "-");
    bot_tele_out(line);
}

static int resolve_bot_skill_tier(long player_abs_index, const s_player_identifier &pid)
{
    // Baked-in per-bot skill from its persona (0=Casual, 1=Solid, 2=Competitive, 3=Ace).
    int persona_idx = (int)pid.data[4];
    int tier = (persona_idx >= 0 && persona_idx < k_bot_persona_count)
        ? (int)k_bot_personas[persona_idx].skill_tier
        : (int)((player_abs_index + 1) & 3);

    // Ranked playlists naturally raise the skill floor so bots stay competitive.
    const c_hopper_configuration *hopper = multiplayer_game_hoppers_get_current_hopper_configuration();
    if (hopper && hopper->is_ranked() && tier < 1)
        tier = 1;

    if (tier < 0) tier = 0;
    if (tier > 3) tier = 3;
    return tier;
}

// ---- Motion tracker ----
// A bot reads the same motion tracker a player has on screen, by the game's own rules for what shows on it
// (c_chud_motion_sensor, tu/interfacelibxbox/chud_motion_sensor.cpp): an enemy within the tracker's range, measured
// flat (it shows people on the floors above and below just the same, and not which), who is moving faster than a
// crouch-walk, firing, or in the middle of some action. Standing still or creeping about crouched keeps them off
// it. Walls make no difference to it. Whether there is a tracker at all, and how far it reaches, comes from the
// game type, as it does for a player.

static const long k_bot_radar_memory = 90; // ticks a dot that has gone out is still kept in mind

// The tracker's range in world units: 0 when the game type gives no tracker, or one that shows no enemies.
static float bot_radar_range(const player_datum *me, bool *always)
{
    long setting = me->traits.m_sensor_traits.m_motion_tracker;
    long range_setting = me->traits.m_sensor_traits.m_motion_tracker_range;
    if (setting == 0)
        setting = 3;
    *always = (setting == 4); // "enhanced": everyone in range shows, moving or not
    if (setting != 3 && setting != 4)
        return 0.0f; // off, or allies only
    float meters = range_setting == 0 ? 25.0f : me->traits.m_sensor_traits.get_motion_tracker_range();
    return meters * 0.328084f;
}

// Standing inside a radar jammer's field the tracker fills with false dots: nothing on it can be trusted.
static bool bot_radar_jammed(const real_point3d &head)
{
    if (!g_chud_scripting_globals)
        return false;
    return chud_find_slot_containing_point(g_chud_scripting_globals->equipment_slots, &head, false) != -1;
}

// Does this enemy show as a dot on a tracker of that range held at my_pos, and where (flat position only)?
static bool bot_radar_shows(long unit_index, const real_point3d &my_pos, float range, bool always, real_point3d *out_pos)
{
    object_datum *unit = (object_datum *)object_try_and_get_unsafe_and_verify_type(unit_index, _object_mask_unit);
    if (!unit)
        return false;
    real_point3d at;
    object_get_origin(unit_index, &at);
    float dx = at.x - my_pos.x, dy = at.y - my_pos.y;
    if (dx * dx + dy * dy >= range * range)
        return false;
    if ((unit->flags & 1) != 0 || (unit->damage_flags & (1 << 2)) != 0)
        return false; // hidden, or dead
    *out_pos = at;
    if (always)
        return true;
    const unit_datum *u = (const unit_datum *)unit;
    if (u->unit.dual_error_ticks[0] || u->unit.dual_error_ticks[1])
        return true; // fired in the last third of a second
    const s_player_equipment_action_state *act = (u->unit.action.offset > 0 &&
        u->unit.action.size >= (short)sizeof(s_player_equipment_action_state))
        ? (const s_player_equipment_action_state *)((const char *)unit + u->unit.action.offset) : 0;
    if (act && act->active != 0 && act->active != 3)
        return true; // in the middle of an action
    if (object_velocity_exceeds_threshold(unit_index))
        return true;
    // Riding in something: what it is riding in is the dot.
    long root = object_get_ultimate_parent(unit_index);
    if (root != NONE && root != unit_index && object_try_and_get_unsafe_and_verify_type(root, 0xFFFFFFFFul) &&
        object_velocity_exceeds_threshold(root))
    {
        return true;
    }
    return false;
}

// Where to go to look for whoever a dot is. The tracker says where on the plan, not which floor: the waypoint
// nearest the dot is taken, on the bot's own floor if there is one there (a player's first guess), and once the bot
// has looked and seen nobody (level 1), on the nearest floor above or below instead.
static int bot_radar_node(const real_point3d &dot, float my_z, int level)
{
    int best = -1;
    float best_score = 1e30f;
    for (int i = 0; i < g_nav.count; i++) {
        if (g_nav.nodes[i].kind == 5)
            continue;
        const real_point3d &p = g_nav.nodes[i].pos;
        float dx = p.x - dot.x, dy = p.y - dot.y;
        float d2 = dx * dx + dy * dy;
        if (d2 > 2.5f * 2.5f)
            continue;
        float dz = fabsf(p.z - my_z);
        if (level != 0 && dz < 1.2f)
            continue;
        float score = dz * 2.0f + sqrtf(d2);
        if (score < best_score) {
            best_score = score;
            best = i;
        }
    }
    return best;
}

// ---- The objective ----
// What a game type asks of a player, worked out the same way on every map from what the game itself knows: where its
// flags, bombs, balls, hills, territories and zones are (the objects the map's maker put down, Forge included), who
// holds what, and whose turn it is to attack. A bot has one task at a time (s_bot_task): take something, carry it,
// stand in an area, guard a place, escort a teammate or hunt a marked enemy. Who does which is shared out by the
// kind of player each bot is: the ones that like holding positions stay back and guard, the roamers go forward.
// Everything a task is built on is something the game shows every player on screen (the waypoints over a flag, its
// carrier, the hill, the VIP): nothing here tells a bot where an unmarked enemy is.

extern "C" bool port_is_virtual_bot_player_id(const void *player_identifier);

#include "mp_bots_character.inl"

// Everyone in the game, as this code sees them (looked up once a tick).
struct s_obj_player {
    bool present, alive, bot, public_waypoint;
    int team; // the game's team number
    int side; // who is with whom (obj_side_of)
    long handle, unit, respawn_ticks;
    real_point3d pos;
    float positional;
};
static s_obj_player g_obj_players[16];
static long g_obj_tick = -1;

// 0.25 (a roamer) .. 0.9 (a position player): each bot's own taste, the same all match.
static float bot_style_positional(const player_datum *pl, int abs)
{
    long seed = port_is_virtual_bot_player_id(&pl->player_identifier) ? (long)pl->player_identifier.data[4] : (long)abs;
    // (Its patience, for a bot that has its character: mp_bots_character.inl.)
    if (g_char[abs & 15].set && !bot_ab_off(abs, k_bot_ab_character)) {
        s_bot_temper t;
        bot_char_temper(abs, &t);
        return 0.575f + 0.325f * t.patient;
    }
    return 0.25f + 0.65f * (float)((seed * 37 + 11) % 100) / 100.0f;
}

// Who is with whom. Teams in a team game. In Infection the living against the dead. In Juggernaut, where the game
// type says so, everyone against the juggernaut. Otherwise every player is a side of their own.
static int obj_side_of(int abs, const player_datum *pl)
{
    s_game_engine_globals *ge = game_engine_globals;
    if (ge && ge->game_engine_index == _game_engine_infection) {
        const game_engine_infection_state &inf = ((game_engine_infection_engine_globals *)ge)->infection;
        return (inf.zombies & (1 << abs)) != 0 ? 100 : 101;
    }
    if (ge && ge->game_engine_index == _game_engine_juggernaut && g_juggernaut_variant &&
        g_juggernaut_variant->get_allied_against_juggernaut())
    {
        const s_juggernaut_spawn_state &js = ge->juggernaut();
        if (js.player_index != NONE)
            return (js.state_status <= 0 && (js.player_index & 0xFFFF) == abs) ? 100 : 101;
    }
    if (game_engine_has_teams())
        return (int)pl->configuration.host.team_index;
    return 200 + abs;
}

static int player_abs_of(const player_datum *pl)
{
    s_data_array *players = tls_player_data();
    if (!players || !players->data || !pl || players->size <= 0)
        return -1;
    return (int)(((const char *)pl - (const char *)players->data) / players->size);
}

static bool is_enemy_player(const player_datum *me, const player_datum *other, bool team_game)
{
    (void)team_game;
    if (!me || !other || me == other)
        return false;
    if ((other->flags & 2) != 0) // left game
        return false;
    if (other->unit_index == NONE)
        return false;
    return obj_side_of(player_abs_of(me), me) != obj_side_of(player_abs_of(other), other);
}

static void obj_update_roster(long now_tick, s_data_array *players)
{
    if (g_obj_tick == now_tick)
        return;
    g_obj_tick = now_tick;
    for (int i = 0; i < 16; i++)
        g_obj_players[i].present = false;
    c_data_iterator<player_datum> it;
    it.begin(players);
    while (it.next()) {
        player_datum *pl = it.get_datum();
        int abs = (int)(it.get_index() & 0xFFFF);
        if (!pl || (pl->flags & 2) != 0 || abs < 0 || abs >= 16)
            continue;
        s_obj_player &o = g_obj_players[abs];
        o.present = true;
        o.handle = it.get_index();
        o.team = (int)pl->configuration.host.team_index;
        o.side = obj_side_of(abs, pl);
        o.bot = port_is_virtual_bot_player_id(&pl->player_identifier) || bot_sim_enabled();
        o.positional = bot_style_positional(pl, abs);
        o.unit = pl->unit_index;
        o.respawn_ticks = pl->respawn_timer;
        // Same enemy permission as c_game_engine::should_draw_nav_point.
        o.public_waypoint = pl->traits.get_appearance_traits()->get_waypoint_setting() == _waypoint_everyone;
        o.alive = false;
        if (o.unit != NONE && object_try_and_get_unsafe_and_verify_type(o.unit, _object_mask_unit)) {
            o.alive = true;
            object_get_origin(o.unit, &o.pos);
        }
    }
}

static bool team_area_ready(int self);
static bool team_area_claim(int self, int kind, const real_point3d &target, const c_area *area,
    int subject, bool contested, bool fallback, bool *covered = nullptr);
static void team_watch_sector(s_bot_task *t, int self, const real_point3d &centre, real_point3d front);

// Dynamic, human-aware attacker/defender role split:
//   - Counts ALL teammates on `me.side` (humans + bots) when sizing the defensive line.
//   - Counts human teammates already defending near `defend_pos` (within 14 wu) and subtracts them from
//     the bots needed on defense, so bots push when humans defend and anchor defense when humans push.
//   - Blends `positional` taste with proximity to `defend_pos` so the bot nearest home naturally stays back
//     rather than pulling a bot deep in enemy territory back across the map.
static bool obj_stays_back(int abs, float share, int at_least, const real_point3d *defend_pos = 0)
{
    const s_obj_player &me = g_obj_players[abs];
    int total_team = 0;
    int bot_count = 0;
    int human_defending = 0;
    for (int i = 0; i < 16; i++) {
        const s_obj_player &o = g_obj_players[i];
        if (!o.present || o.side != me.side)
            continue;
        total_team++;
        if (o.bot) {
            bot_count++;
        } else if (defend_pos && o.alive && vec_dist_2d(o.pos, *defend_pos) < 14.0f) {
            human_defending++;
        }
    }
    if (bot_count <= 0)
        return false;
    int want_total = (int)((float)total_team * share + 0.5f);
    if (want_total < at_least)
        want_total = at_least;
    if (want_total > total_team - 1)
        want_total = total_team - 1;
    int want_bots = want_total - human_defending;
    if (want_bots <= 0)
        return false;
    if (want_bots > bot_count)
        want_bots = bot_count;
    // Never hold every single bot back if there are no humans attacking either.
    if (total_team == bot_count && want_bots > bot_count - 1)
        want_bots = bot_count - 1;

    auto def_affinity = [&](int idx) -> float {
        const s_obj_player &o = g_obj_players[idx];
        float aff = o.positional;
        if (defend_pos && o.alive) {
            float d = vec_dist_2d(o.pos, *defend_pos);
            aff += clampf((22.0f - d) / 40.0f, -0.35f, 0.45f);
        }
        return aff;
    };
    float my_aff = def_affinity(abs);
    int ahead = 0;
    for (int i = 0; i < 16; i++) {
        const s_obj_player &o = g_obj_players[i];
        if (i == abs || !o.present || !o.bot || o.side != me.side)
            continue;
        float oa = def_affinity(i);
        if (oa > my_aff || (oa == my_aff && i < abs))
            ahead++;
    }
    return ahead < want_bots;
}

// How many living players on this bot's side are nearer to a point than it is.
static int obj_nearer_friends(int abs, const real_point3d &pos)
{
    const s_obj_player &me = g_obj_players[abs];
    float mine = vec_dist_sq(me.pos, pos);
    int nearer = 0;
    for (int i = 0; i < 16; i++) {
        const s_obj_player &o = g_obj_players[i];
        if (i != abs && o.present && o.alive && o.side == me.side && vec_dist_sq(o.pos, pos) < mine)
            nearer++;
    }
    return nearer;
}

// The middle of the living players on this bot's side, itself left out. False when there are none.
static bool obj_friends_middle(int abs, real_point3d *out)
{
    const s_obj_player &me = g_obj_players[abs];
    float x = 0.0f, y = 0.0f, z = 0.0f;
    int n = 0;
    for (int i = 0; i < 16; i++) {
        const s_obj_player &o = g_obj_players[i];
        if (i == abs || !o.present || !o.alive || o.side != me.side)
            continue;
        x += o.pos.x;
        y += o.pos.y;
        z += o.pos.z;
        n++;
    }
    if (n == 0)
        return false;
    out->x = x / (float)n;
    out->y = y / (float)n;
    out->z = z / (float)n;
    return true;
}

// Where a flag, bomb or ball is: with whoever carries it, or where it lies.
static bool obj_tracker_pos(const s_multiplayer_weapon_tracker &tr, real_point3d *out)
{
    if (tr.weapon_index == NONE)
        return false;
    if (tr.carrier_unit_index != NONE && object_try_and_get_unsafe_and_verify_type(tr.carrier_unit_index, _object_mask_unit)) {
        object_get_origin(tr.carrier_unit_index, out);
        return true;
    }
    if (!object_try_and_get_unsafe_and_verify_type(tr.weapon_index, _object_mask_all))
        return false;
    object_get_origin(tr.weapon_index, out);
    return true;
}

static bool director_reported_player(int self, int other, long now, real_point3d *out);

// Only fresh reports permit a direct hunt. Older evidence can still
// guide a room search through the Director's movement advice.
static bool obj_reported_position(int self, long now, const s_multiplayer_weapon_tracker &tr, real_point3d *out)
{
    if (tr.carrier_player_index == NONE)
        return tr.carrier_unit_index == NONE && obj_tracker_pos(tr, out);
    int other = (int)(tr.carrier_player_index & 0xffff);
    if (other >= 16)
        return false;
    if (other == self || (g_obj_players[other].present && g_obj_players[other].side == g_obj_players[self].side))
        return obj_tracker_pos(tr, out);
    return director_reported_player(self, other, now, out);
}

// The flag, bomb or ball this player is carrying, if any.
static const s_multiplayer_weapon_tracker *bot_carried_objective(long player_handle)
{
    s_game_engine_globals *ge = game_engine_globals;
    if (!ge)
        return 0;
    long engine = ge->game_engine_index;
    if (engine != _game_engine_ctf && engine != _game_engine_assault && engine != _game_engine_oddball)
        return 0;
    long count = ge->multiplayer_weapon_count;
    if (count > 8)
        count = 8;
    for (long i = 0; i < count; i++) {
        const s_multiplayer_weapon_tracker &tr = ge->multiplayer_weapons[i];
        if (tr.weapon_index != NONE && tr.carrier_player_index == player_handle)
            return &tr;
    }
    return 0;
}

// The game's record of a flag, bomb or ball, from the object itself.
static const s_multiplayer_weapon_tracker *bot_objective_tracker(long weapon_index)
{
    s_game_engine_globals *ge = game_engine_globals;
    if (!ge || weapon_index == NONE)
        return 0;
    long count = ge->multiplayer_weapon_count;
    if (count > 8)
        count = 8;
    for (long i = 0; i < count; i++) {
        if (ge->multiplayer_weapons[i].weapon_index == weapon_index)
            return &ge->multiplayer_weapons[i];
    }
    return 0;
}

template <class t_area, long k_count>
static const t_area *obj_nearest_area(c_area_set<t_area, k_count> &set, const real_point3d &from, real_point3d *out_pos,
    float *out_dist = 0)
{
    const t_area *best = 0;
    float best_d = 1e30f;
    long n = set.m_area_count;
    if (n > k_count)
        n = k_count;
    for (long i = 0; i < n; i++) {
        const t_area &a = set.m_areas[i];
        if (a.m_object_index == NONE)
            continue;
        real_point3d c;
        a.get_center(&c);
        float d = vec_dist(from, c);
        if (d < best_d) {
            best_d = d;
            best = &a;
            *out_pos = c;
        }
    }
    if (best && out_dist)
        *out_dist = best_d;
    return best;
}

// The one of a set of areas that is in play now (the hill, the zone to get to, the safe haven).
template <class t_area, long k_count>
static const t_area *obj_selected_area(c_area_set<t_area, k_count> &set)
{
    long n = set.m_area_count;
    if (n > k_count)
        n = k_count;
    for (long i = 0; i < n; i++) {
        const t_area &a = set.m_areas[i];
        if (a.m_object_index != NONE && a.is_selected())
            return &a;
    }
    return 0;
}

static bool obj_in_area(const c_area *area, const real_point3d &feet)
{
    real_point3d body = { feet.x, feet.y, feet.z + 0.35f };
    return area->point_inside(&feet) || area->point_inside(&body);
}

// Forward declarations for Halo 3 Objective Craft helpers (mp_bots_obj.inl / mp_bots_game.inl)
static void tele_event(long tick, long player_abs, const char *ev, long a, long b);
static long world_time_left_ticks(void);
static int world_hill_allies_inside(int side, bool *out_ours_only);
static bool plan_side_threat_near(int side, const real_point3d &place, float range, long now_tick, long max_age,
    real_point3d *out);
static bool bot_obj_enemy_near_site(int side, const real_point3d &site_pos, float radius, long now_tick, long max_age);
static bool bot_obj_pick_safe_pocket(int self_abs, int side, const real_point3d &anchor, float min_r, float max_r,
    long now_tick, real_point3d *out_pos);
static real_point3d bot_obj_lead_point(int self_abs, const real_point3d &carrier_pos, const real_point3d &goal_pos,
    float lead_dist);
static bool bot_ctf_flag_at_home_to_score(void);
static const c_area *bot_king_next_ordered_hill(long *out_ticks_left, bool *out_is_random);
static bool bot_infection_stronghold(const game_engine_infection_state &inf, long now_tick, real_point3d *out_pos);

// Capture the Flag. A flag's number is the team it belongs to (8: one nobody owns). A team scores by carrying an
// enemy flag into its own return area; its own flag, dropped, goes home when a teammate stands by it.
static void obj_choose_ctf(int abs, long my_handle, const real_point3d &my_pos, long now_tick, s_bot_task *t)
{
    s_game_engine_globals *ge = game_engine_globals;
    const s_obj_player &me = g_obj_players[abs];
    int team = me.team;
    int des = (int)game_engine_team_index_to_team_designator((e_game_team)team);
    long count = ge->multiplayer_weapon_count;
    if (count > 8)
        count = 8;
    const s_multiplayer_weapon_tracker *own = 0, *held = 0;
    for (long i = 0; i < count; i++) {
        const s_multiplayer_weapon_tracker &tr = ge->multiplayer_weapons[i];
        if (tr.weapon_index == NONE || tr.id < 0 || tr.id > 8)
            continue;
        if (tr.carrier_player_index == my_handle)
            held = &tr;
        if (tr.id == team)
            own = &tr;
    }
    real_point3d home = my_pos;
    const c_area *home_area = (des >= 0 && des < 9) ? obj_nearest_area(ge->assault_goal_areas[des], my_pos, &home) : 0;
    bool own_away = (own && team >= 0 && team < 9 && (ge->flag_state[team] & 1) != 0);
    if (held) {
        if (home_area) {
            // Own-flag-away discipline: when flag-at-home-to-score is active and our flag is away,
            // hold a safe defensive pocket near home base instead of standing exposed on the cap plate!
            if (own_away && bot_ctf_flag_at_home_to_score() && vec_dist_2d(my_pos, home) < 18.0f) {
                real_point3d pocket = home;
                bot_obj_pick_safe_pocket(abs, me.side, home, 4.5f, 13.0f, now_tick, &pocket);
                obj_task(t, _bot_task_guard, 2, pocket);
                t->radius = 5.5f;
                t->shy = true;
            } else {
                obj_task(t, _bot_task_carry, 2, home);
                t->area = home_area;
            }
        }
        return;
    }
    // Just juggled an enemy flag forward: immediately re-grab our own tossed flag with top priority!
    if (abs >= 0 && abs < 16 && now_tick < g_brains[abs].juggle_regrab_until) {
        for (long i = 0; i < count; i++) {
            const s_multiplayer_weapon_tracker &tr = ge->multiplayer_weapons[i];
            if (tr.weapon_index == NONE || tr.id < 0 || tr.id > 8 || tr.id == team || tr.carrier_player_index != NONE)
                continue;
            real_point3d p;
            if (obj_reported_position(abs, now_tick, tr, &p) && vec_dist(my_pos, p) < 10.0f) {
                obj_task(t, _bot_task_take, 3, p);
                t->object_index = tr.weapon_index;
                return;
            }
        }
    }
    // With a flag of their own to mind and one to go and get, a third stay back. With only one to mind (the
    // defenders of a one-flag game), two thirds do.
    bool anything_to_take = false;
    for (long i = 0; i < count; i++) {
        const s_multiplayer_weapon_tracker &tr = ge->multiplayer_weapons[i];
        if (tr.weapon_index != NONE && tr.id >= 0 && tr.id <= 8 && tr.id != team)
            anything_to_take = true;
    }
    real_point3d ctf_def_pos = home;
    if (own && !own_away)
        obj_reported_position(abs, now_tick, *own, &ctf_def_pos);
    bool back = own ? obj_stays_back(abs, anything_to_take ? 0.34f : 0.67f, 1, &ctf_def_pos) : false;
    if (own_away) {
        real_point3d fp;
        if (obj_reported_position(abs, now_tick, *own, &fp)) {
            if (own->carrier_player_index != NONE) {
                // Someone is running off with our flag: prioritize returning it (up to 3 teammates collapse!).
                if (back || vec_dist(my_pos, fp) < 38.0f || obj_nearer_friends(abs, fp) < 3) {
                    obj_task(t, _bot_task_hunt, 2, fp);
                    t->object_index = own->carrier_unit_index;
                    t->player_abs = own->carrier_player_index & 0xFFFF;
                    int c = (int)t->player_abs;
                    if (c >= 0 && c < 16 && g_obj_players[c].present) {
                        int cdes = (int)game_engine_team_index_to_team_designator((e_game_team)g_obj_players[c].team);
                        if (cdes >= 0 && cdes < 9 && obj_nearest_area(ge->assault_goal_areas[cdes], fp, &t->dest))
                            t->has_dest = true;
                    }
                    return;
                }
            } else if (back || obj_nearer_friends(abs, fp) < 3 || vec_dist(my_pos, fp) < 16.0f) {
                // Lying where it was dropped: return it urgently (especially if our carrier is waiting to cap!).
                obj_task(t, _bot_task_stand, 2, fp);
                t->radius = 0.45f;
                return;
            }
        }
    }
    // An enemy flag: one a teammate is bringing home, or one to go and get.
    const s_multiplayer_weapon_tracker *friend_carry = 0, *target = 0;
    real_point3d friend_pos = my_pos, target_pos = my_pos;
    float target_d = 1e30f;
    for (long i = 0; i < count; i++) {
        const s_multiplayer_weapon_tracker &tr = ge->multiplayer_weapons[i];
        if (tr.weapon_index == NONE || tr.id < 0 || tr.id > 8 || tr.id == team)
            continue;
        real_point3d p;
        if (!obj_reported_position(abs, now_tick, tr, &p))
            continue;
        if (tr.carrier_player_index != NONE) {
            int c = (int)(tr.carrier_player_index & 0xFFFF);
            if (c >= 0 && c < 16 && g_obj_players[c].present && g_obj_players[c].side == me.side) {
                friend_carry = &tr;
                friend_pos = p;
                continue;
            }
        }
        float d = vec_dist(my_pos, p);
        if (d < target_d) {
            target_d = d;
            target = &tr;
            target_pos = p;
        }
    }
    if (back) {
        real_point3d post = home;
        if (!own_away)
            obj_reported_position(abs, now_tick, *own, &post);
        else if (des >= 0 && des < 9)
            obj_nearest_area(ge->assault_bomb_spawn_areas[des], my_pos, &post);
        obj_task(t, _bot_task_guard, 1, post);
        t->radius = 9.0f;
        return;
    }
    if (friend_carry) {
        // Lead 7 wu AHEAD of our flag carrier toward home to block & clear interceptors!
        real_point3d lead = home_area ? bot_obj_lead_point(abs, friend_pos, home, 7.5f) : friend_pos;
        obj_task(t, _bot_task_escort, 1, lead);
        t->object_index = friend_carry->carrier_unit_index;
        t->has_dest = home_area != 0;
        if (t->has_dest)
            t->dest = home;
        t->radius = 6.5f;
        return;
    }
    if (target) {
        if (target->carrier_player_index != NONE) {
            obj_task(t, _bot_task_hunt, 1, target_pos);
            t->object_index = target->carrier_unit_index;
            t->player_abs = target->carrier_player_index & 0xFFFF;
        } else {
            obj_task(t, _bot_task_take, target_d < 35.0f ? 2 : 1, target_pos);
            t->object_index = target->weapon_index;
        }
    }
}

// Assault. A bomb's number is the team that plants it (8: anybody's). It is armed by standing with it in an enemy
// goal for a few seconds, then goes off after its fuse unless a defender stands in that goal long enough first.
static void obj_choose_assault(int abs, long my_handle, const real_point3d &my_pos, long now_tick, s_bot_task *t)
{
    s_game_engine_globals *ge = game_engine_globals;
    const s_obj_player &me = g_obj_players[abs];
    int team = me.team;
    int des = (int)game_engine_team_index_to_team_designator((e_game_team)team);
    long count = ge->multiplayer_weapon_count;
    if (count > 8)
        count = 8;
    const s_multiplayer_weapon_tracker *held = 0, *ours = 0, *theirs = 0;
    for (long i = 0; i < count; i++) {
        const s_multiplayer_weapon_tracker &tr = ge->multiplayer_weapons[i];
        if (tr.weapon_index == NONE || tr.id < 0 || tr.id > 8)
            continue;
        if (tr.carrier_player_index == my_handle)
            held = &tr;
        if (tr.id == team || tr.id == 8)
            ours = &tr;
        else
            theirs = &tr;
    }
    auto goal_near = [&](const real_point3d &from, bool enemy_only, real_point3d *out_pos, int *out_des) -> const c_area * {
        const c_area *best = 0;
        float best_d = 1e30f;
        for (int d = 0; d < 8; d++) {
            if (enemy_only && d == des)
                continue;
            real_point3d c;
            float dist = 0.0f;
            const c_area *a = obj_nearest_area(ge->assault_goal_areas[d], from, &c, &dist);
            if (a && dist < best_d) {
                best_d = dist;
                best = a;
                *out_pos = c;
                if (out_des)
                    *out_des = d;
            }
        }
        return best;
    };
    if (held) {
        real_point3d goal = my_pos;
        const c_area *area = goal_near(my_pos, true, &goal, 0);
        if (area) {
            obj_task(t, _bot_task_stand, 2, goal);
            t->area = area;
        }
        return;
    }
    // A bomb that is armed: in our goal, nearest 1-2 teammates defuse urgently while excess teammates clear
    // defenders right on site so a single grenade doesn't wipe all defusers; in theirs, guard until detonation.
    for (long i = 0; i < count; i++) {
        const s_multiplayer_weapon_tracker &tr = ge->multiplayer_weapons[i];
        if (tr.weapon_index == NONE || tr.id < 0 || tr.id > 8 || (ge->bomb_weapon_flags[tr.id] & 4) == 0)
            continue;
        real_point3d bomb, goal = my_pos;
        if (!obj_reported_position(abs, now_tick, tr, &bomb))
            continue;
        int at_des = -1;
        const c_area *area = goal_near(bomb, false, &goal, &at_des);
        if (!area)
            continue;
        if (at_des == des) {
            long tl = world_time_left_ticks();
            bool urgent_clock = (tl >= 0 && tl < 900);
            if (urgent_clock || obj_nearer_friends(abs, goal) < 2 || !bot_obj_enemy_near_site(me.side, goal, 9.0f, now_tick, 90)) {
                obj_task(t, _bot_task_stand, 2, goal);
                t->area = area;
            } else {
                // Already 2 teammates closer to defuse and enemies contesting: clear attackers around site!
                obj_task(t, _bot_task_guard, 2, goal);
                t->radius = 8.0f;
            }
        } else {
            obj_task(t, _bot_task_guard, 1, goal);
            t->radius = 7.5f;
        }
        return;
    }
    real_point3d assault_own_goal = my_pos;
    bool has_assault_own_goal = (des >= 0 && des < 9 && obj_nearest_area(ge->assault_goal_areas[des], my_pos, &assault_own_goal) != 0);
    const real_point3d *assault_def_ptr = has_assault_own_goal ? &assault_own_goal : 0;
    bool back = ours ? (theirs != 0 && obj_stays_back(abs, 0.34f, 1, assault_def_ptr)) : obj_stays_back(abs, 0.67f, 1, assault_def_ptr);
    if (ours && !back) {
        real_point3d p;
        if (obj_reported_position(abs, now_tick, *ours, &p)) {
            if (ours->carrier_player_index != NONE) {
                int c = (int)(ours->carrier_player_index & 0xFFFF);
                if (c >= 0 && c < 16 && g_obj_players[c].present && g_obj_players[c].side == me.side) {
                    // Blocker/runner coordination: escorts lead 8 wu AHEAD of our bomb carrier toward the plant site
                    // to clear defenders before the carrier arrives!
                    real_point3d enemy_goal = p;
                    const c_area *eg = goal_near(p, true, &enemy_goal, 0);
                    real_point3d lead = eg ? bot_obj_lead_point(abs, p, enemy_goal, 8.5f) : p;
                    // If defenders are spotted right on the plant site and carrier is within 18 wu, push hard to clear!
                    int w = (eg && vec_dist_2d(p, enemy_goal) < 18.0f &&
                        bot_obj_enemy_near_site(me.side, enemy_goal, 9.5f, now_tick, 90)) ? 2 : 1;
                    obj_task(t, _bot_task_escort, w, lead);
                    t->object_index = ours->carrier_unit_index;
                    t->has_dest = eg != 0;
                    t->dest = enemy_goal;
                    t->radius = 6.5f;
                } else {
                    obj_task(t, _bot_task_hunt, 2, p);
                    t->object_index = ours->carrier_unit_index;
                    t->player_abs = c;
                }
            } else {
                obj_task(t, _bot_task_take, vec_dist(my_pos, p) < 9.0f ? 2 : 1, p);
                t->object_index = ours->weapon_index;
            }
            return;
        }
    }
    real_point3d post = my_pos;
    const c_area *own_goal = (des >= 0 && des < 9) ? obj_nearest_area(ge->assault_goal_areas[des], my_pos, &post) : 0;
    if (!own_goal)
        return;
    if (theirs && theirs->carrier_player_index != NONE) {
        real_point3d p;
        if (obj_reported_position(abs, now_tick, *theirs, &p) && vec_dist(p, post) < 30.0f) {
            obj_task(t, _bot_task_hunt, 2, p);
            t->object_index = theirs->carrier_unit_index;
            t->player_abs = theirs->carrier_player_index & 0xFFFF;
            t->has_dest = true;
            t->dest = post;
            return;
        }
    }
    if (back) {
        obj_task(t, _bot_task_guard, 1, post);
        t->radius = 9.0f;
    }
}

// Oddball. Holding the ball scores. Carrier sets up in a defensible backline pocket (or drops skull to win a
// winnable 1v1 and re-grabs after); teammates screen chokes between the carrier and approaching enemies.
static void obj_choose_oddball(int abs, long my_handle, const real_point3d &my_pos, long now_tick, s_bot_task *t)
{
    s_game_engine_globals *ge = game_engine_globals;
    const s_obj_player &me = g_obj_players[abs];
    long count = ge->multiplayer_weapon_count;
    if (count > 8)
        count = 8;
    const s_multiplayer_weapon_tracker *best = 0;
    real_point3d best_pos = my_pos;
    float best_d = 1e30f, best_rank = 1e30f;
    for (long i = 0; i < count; i++) {
        const s_multiplayer_weapon_tracker &tr = ge->multiplayer_weapons[i];
        if (tr.weapon_index == NONE)
            continue;
        if (tr.carrier_player_index == my_handle) {
            real_point3d anchor = my_pos;
            bool with_team = game_engine_has_teams() && obj_friends_middle(abs, &anchor);
            // Keep our existing safe pocket if it is still safe and near our team (prevents carrier reversals!).
            real_point3d pocket = anchor;
            bool keep_prev = (abs >= 0 && abs < 16 && g_brains[abs].task.kind == _bot_task_guard &&
                g_brains[abs].task.shy && vec_dist_2d(g_brains[abs].task.pos, anchor) < (with_team ? 14.0f : 18.0f) &&
                !bot_obj_enemy_near_site(me.side, g_brains[abs].task.pos, 7.5f, now_tick, 90));
            if (keep_prev)
                pocket = g_brains[abs].task.pos;
            else
                bot_obj_pick_safe_pocket(abs, me.side, anchor, 2.0f, with_team ? 11.0f : 16.0f, now_tick, &pocket);
            obj_task(t, _bot_task_guard, 2, pocket);
            t->radius = with_team ? 6.5f : 11.0f;
            t->shy = true;
            return;
        }
        real_point3d p;
        if (!obj_reported_position(abs, now_tick, tr, &p))
            continue;
        float d = vec_dist(my_pos, p);
        // With several balls, do not leave a holder who has settled for one that is only slightly nearer.
        float rank = d;
        if (tr.carrier_player_index != NONE) {
            s_bot_temper tp;
            bot_char_temper(abs, &tp);
            rank -= 6.0f * journey_drive(g_journey_pursuit[abs], tr.carrier_unit_index, now_tick, tp.objective, tp.bold);
        }
        if (rank < best_rank) {
            best_rank = rank;
            best_d = d;
            best = &tr;
            best_pos = p;
        }
    }
    if (!best)
        return;
    if (best->carrier_player_index != NONE) {
        int c = (int)(best->carrier_player_index & 0xFFFF);
        if (c >= 0 && c < 16 && g_obj_players[c].present && g_obj_players[c].side == me.side) {
            // Screen exterior chokes 7.5 wu outward from our carrier toward the nearest recent enemy sighting!
            real_point3d screen = best_pos;
            real_point3d threat = best_pos;
            if (plan_side_threat_near(me.side, best_pos, 32.0f, now_tick, 210, &threat))
                screen = bot_obj_lead_point(abs, best_pos, threat, 7.5f);
            if (!team_area_claim(abs, _team_protect, best_pos, nullptr, c, false, true)) {
                team_watch_sector(t, abs, best_pos, threat);
                return;
            }
            obj_task(t, _bot_task_escort, 1, screen);
            t->object_index = best->carrier_unit_index;
            t->radius = 7.5f;
        } else {
            if (best_d > 7.0f && !team_area_claim(abs, _team_hunter, best_pos, nullptr, c, false, true)) {
                team_watch_sector(t, abs, best_pos, best_pos);
                return;
            }
            obj_task(t, _bot_task_hunt, best_d < 12.0f ? 2 : 1, best_pos);
            t->object_index = best->carrier_unit_index;
            t->player_abs = c;
        }
    } else {
        // Just intentionally dropped the skull to win a 1v1: stay in fight mode briefly if an enemy is right here!
        if (abs >= 0 && abs < 16 && now_tick < g_brains[abs].oddball_drop_until &&
            bot_obj_enemy_near_site(me.side, my_pos, 14.0f, now_tick, 45))
        {
            obj_task(t, _bot_task_guard, 1, best_pos);
            t->radius = 7.0f;
            return;
        }
        if (!team_area_claim(abs, _team_loose, best_pos, nullptr, -1, false, true)) {
            team_watch_sector(t, abs, best_pos, best_pos);
            return;
        }
        obj_task(t, _bot_task_take, (best_d < 12.0f || obj_nearer_friends(abs, best_pos) < 2) ? 2 : 1, best_pos);
        t->object_index = best->weapon_index;
    }
}

static float world_king_guard_share(int side); // (mp_bots_game.inl)

// King of the Hill. 1-2 players score inside while teammates guard exterior sightlines/chokes.
// When the gametype uses ordered hills (`_area_cycle_in_order`) and the legal HUD timer has <= 9s left,
// non-scoring guards / distant players pre-rotate to the next ordered hill (never cheats random hills!).
static void obj_choose_king(int abs, const real_point3d &my_pos, long now_tick, s_bot_task *t)
{
    s_game_engine_globals *ge = game_engine_globals;
    const c_area *hill = obj_selected_area(ge->king().areas);
    if (!hill)
        return;
    real_point3d centre;
    hill->get_center(&centre);
    int side = g_obj_players[abs].side;
    bool ours_only = false;
    int allies_in_hill = world_hill_allies_inside(side, &ours_only);
    bool inside_now = obj_in_area(hill, my_pos);
    float d_hill = vec_dist(my_pos, centre);

    long ticks_left = -1;
    bool is_random = false;
    const c_area *next_hill = bot_king_next_ordered_hill(&ticks_left, &is_random);
    bool guard_role = game_engine_has_teams() && obj_stays_back(abs, world_king_guard_share(side), 0, &centre);
    // Anti-grenade-pile cap + role hysteresis: if 2+ teammates are already scoring, distant teammates (> 9 wu)
    // hold exterior chokes; keep bots already committed to standing/guarding near the hill from flipping every second.
    if (game_engine_has_teams() && !inside_now && d_hill > 9.0f && allies_in_hill >= 2 && ours_only)
        guard_role = true;
    if (abs >= 0 && abs < 16 && !inside_now && d_hill <= 12.0f &&
        g_brains[abs].task.kind == _bot_task_stand && g_brains[abs].task.area == hill && allies_in_hill < 3)
        guard_role = false;

    // Keep live scorers on the point. With no scorer, keep a designated
    // entrant until the switch is closer than their likely arrival.
    guard_role = !team_area_claim(abs, _team_hill, centre, hill, -1, !ours_only, !guard_role);

    // Fair legal pre-rotation on ordered hills (~9s before move):
    if (next_hill && ticks_left > 0 && ticks_left <= 270) {
        bool peel_early = team_area_ready(abs)
            ? guard_role || (!inside_now && d_hill*10.0f > ticks_left)
            : guard_role || (d_hill > 14.0f && !inside_now) ||
                (ticks_left <= 150 && allies_in_hill >= 2 && (abs & 1) == 0);
        if (peel_early) {
            real_point3d next_c;
            next_hill->get_center(&next_c);
            obj_task(t, _bot_task_guard, 2, next_c);
            t->radius = 8.0f;
            if ((now_tick % 60) == 0)
                tele_event(now_tick, abs, "hillrot", ticks_left / 30, 0);
            return;
        }
    } else if (is_random && ticks_left > 0 && ticks_left <= 150 && d_hill > 16.0f && !inside_now) {
        // Random hill order with <= 5s left and we're too far to score: don't sprint into a dead hill; take map control.
        return;
    }

    if (guard_role) {
        obj_task(t, _bot_task_guard, 1, centre);
        t->radius = 12.0f;
        return;
    }
    obj_task(t, _bot_task_stand, 2, centre);
    t->area = hill;
}

// Territories. A territory is taken by standing in it with no enemy in it, faster with more players. One being
// taken from this side is saved by standing in it.
static void obj_choose_territories(int abs, const real_point3d &my_pos, s_bot_task *t)
{
    s_game_engine_globals *ge = game_engine_globals;
    const s_obj_player &me = g_obj_players[abs];
    s_territories_globals &tg = ge->territories();
    int des = (int)game_engine_team_index_to_team_designator((e_game_team)me.team);
    long n = tg.count;
    if (n > 8)
        n = 8;
    bool one_sided = false;
    {
        const c_game_variant *gv = current_game_variant();
        const c_game_engine_territories_variant *v = 0;
        if (gv && gv->get_active_variant()->can_be_cast_to(_game_engine_territories, (const void **)&v) && v)
            one_sided = v->get_one_sided();
    }
    int owned = 0;
    // 1. One of this side's being taken, or with the enemy standing in it.
    int save = -1;
    float save_d = 1e30f;
    for (long i = 0; i < n; i++) {
        const s_territory_data &a = tg.areas[i];
        if (a.m_object_index == NONE || a.team_designator != des)
            continue;
        if (a.flags != 1)
            owned++;
        if (a.flags != 2 && a.flags != 3)
            continue;
        real_point3d c;
        a.get_center(&c);
        float d = vec_dist(my_pos, c);
        if (d < save_d && team_area_claim(abs, _team_territory, c, &a, -1, true,
                d < 15.0f || obj_nearer_friends(abs, c) < 2)) {
            save_d = d;
            save = (int)i;
        }
    }
    if (save >= 0) {
        real_point3d c;
        tg.areas[save].get_center(&c);
        obj_task(t, _bot_task_stand, 2, c);
        t->area = &tg.areas[save];
        t->key = save;
        return;
    }
    // 2. One to take: the nearest, the ones teammates are already going for counting as further off.
    int take = -1;
    bool guard_capture = false;
    float take_score = 1e30f, take_d = 0.0f;
    for (long i = 0; i < n; i++) {
        const s_territory_data &a = tg.areas[i];
        if (a.m_object_index == NONE || a.team_designator == des || a.flags == 1)
            continue;
        real_point3d c;
        a.get_center(&c);
        float d = vec_dist(my_pos, c);
        int going = 0;
        for (int b = 0; b < 16; b++) {
            if (b != abs && g_obj_players[b].present && g_obj_players[b].side == me.side && g_brains[b].alive &&
                g_brains[b].task.kind == _bot_task_stand && g_brains[b].task.key == (int)i)
            {
                going++;
            }
        }
        bool covered = false;
        bool entrant = team_area_claim(abs, _team_territory, c, &a, -1, a.flags == 3, true, &covered);
        float score = d + 9.0f * (float)going;
        if (!entrant) score += covered ? 22.0f : 7.0f;
        if (des >= 0 && des < 8 && a.capture_progress[des] > 0)
            score *= 0.7f;
        if (score < take_score) {
            take_score = score;
            take = (int)i;
            take_d = d;
            guard_capture = covered;
        }
    }
    real_point3d terr_def_pos = my_pos;
    bool has_terr_def = false;
    if (owned > 0) {
        for (long i = 0; i < n; i++) {
            const s_territory_data &a = tg.areas[i];
            if (a.m_object_index != NONE && a.team_designator == des && a.flags != 1) {
                a.get_center(&terr_def_pos);
                has_terr_def = true;
                break;
            }
        }
    }
    bool back = (!one_sided && owned > 0 && obj_stays_back(abs, 0.3f, 0, has_terr_def ? &terr_def_pos : 0));
    if (take >= 0 && !back) {
        real_point3d c;
        tg.areas[take].get_center(&c);
        if (guard_capture) {
            team_watch_sector(t, abs, c, c);
            t->key = take;
            return;
        }
        obj_task(t, _bot_task_stand, take_d < 10.0f ? 2 : 1, c);
        t->area = &tg.areas[take];
        t->key = take;
        return;
    }
    // 3. Nothing to take: hold one of this side's, the bots spreading themselves over them.
    if (owned > 0) {
        int pick = abs % owned;
        for (long i = 0; i < n; i++) {
            const s_territory_data &a = tg.areas[i];
            if (a.m_object_index == NONE || a.team_designator != des || a.flags == 1)
                continue;
            if (pick-- == 0) {
                real_point3d c;
                a.get_center(&c);
                obj_task(t, _bot_task_guard, 1, c);
                t->radius = 7.0f;
                t->key = 100 + (int)i;
                return;
            }
        }
    }
}

// VIP. A team scores by killing the other side's VIP (and, where the game type has them, by getting its own to
// the marked zones).
static void obj_choose_vip(int abs, long my_handle, const real_point3d &my_pos, long now_tick, s_bot_task *t)
{
    s_game_engine_globals *ge = game_engine_globals;
    const s_obj_player &me = g_obj_players[abs];
    s_vip_globals &vg = ge->vip();
    int des = (int)game_engine_team_index_to_team_designator((e_game_team)me.team);
    long my_vip = (des >= 0 && des < 8) ? vg.vip_player_indices[des] : NONE;
    bool zones = (g_game_engine_vip_variant && g_game_engine_vip_variant->get_destination_zones_enabled());
    if (my_vip != NONE && my_vip == my_handle) {
        if (zones) {
            const c_destination_zone *zone = obj_selected_area(vg.destination_zones);
            if (zone && !zone->has_team_visited((e_multiplayer_team_designator)des)) {
                real_point3d c;
                zone->get_center(&c);
                obj_task(t, _bot_task_stand, 1, c);
                t->area = zone;
                return;
            }
        }
        real_point3d middle = my_pos;
        if (obj_friends_middle(abs, &middle)) {
            obj_task(t, _bot_task_guard, 1, middle);
            t->radius = 6.0f;
            t->shy = true;
        }
        return;
    }
    // The other side's VIP, the nearest if there are several.
    int quarry = -1;
    float quarry_d = 1e30f;
    real_point3d quarry_pos = {};
    for (int d = 0; d < 8; d++) {
        long h = vg.vip_player_indices[d];
        if (d == des || h == NONE)
            continue;
        int c = (int)(h & 0xFFFF);
        if (c < 0 || c >= 16 || !g_obj_players[c].present || !g_obj_players[c].alive || g_obj_players[c].side == me.side)
            continue;
        real_point3d report;
        if (!director_reported_player(abs, c, now_tick, &report))
            continue;
        float dist = vec_dist(my_pos, report);
        if (dist < quarry_d) {
            quarry_pos = report;
            quarry_d = dist;
            quarry = c;
        }
    }
    int own = (my_vip != NONE) ? (int)(my_vip & 0xFFFF) : -1;
    bool own_alive = (own >= 0 && own < 16 && g_obj_players[own].present && g_obj_players[own].alive);
    // (Dynamic human-aware VIP escort: screen outward toward the nearest threat rather than trailing passively.)
    bool escort = own_alive && team_area_claim(abs, _team_protect, g_obj_players[own].pos, nullptr,
        own, false, quarry < 0 || obj_stays_back(abs, 0.34f, 1, &g_obj_players[own].pos));
    if (own_alive && quarry < 0 && !escort) {
        real_point3d front = g_obj_players[own].pos;
        const auto *next = zones ? obj_selected_area(vg.destination_zones) : nullptr;
        if (next && !next->has_team_visited((e_multiplayer_team_designator)des))
            next->get_center(&front);
        team_watch_sector(t, abs, g_obj_players[own].pos, front);
        return;
    }
    if (escort) {
        real_point3d screen = g_obj_players[own].pos;
        if (quarry >= 0)
            screen = bot_obj_lead_point(abs, g_obj_players[own].pos, quarry_pos, 6.5f);
        obj_task(t, _bot_task_escort, 1, screen);
        t->object_index = g_obj_players[own].unit;
        t->radius = 6.0f;
        if (quarry >= 0 && team_area_ready(abs)) {
            t->has_dest = true;
            t->dest = quarry_pos;
        }
        return;
    }
    if (quarry >= 0) {
        // (Close on them: through whoever is in the way.)
        obj_task(t, _bot_task_hunt, quarry_d < 25.0f ? 2 : 1, quarry_pos);
        t->object_index = g_obj_players[quarry].unit;
        t->player_abs = quarry;
    }
}

// Juggernaut. Everyone goes for the juggernaut; the juggernaut goes for everyone (and for its zones, if it has any).
static void obj_choose_juggernaut(int abs, long now_tick, s_bot_task *t)
{
    s_game_engine_globals *ge = game_engine_globals;
    s_juggernaut_spawn_state &js = ge->juggernaut();
    if (js.player_index == NONE || js.state_status > 0)
        return;
    int jug = (int)(js.player_index & 0xFFFF);
    if (jug == abs) {
        if (g_juggernaut_variant && g_juggernaut_variant->get_destination_zones_enabled()) {
            const c_area *zone = obj_selected_area(js.areas);
            if (zone) {
                real_point3d c;
                zone->get_center(&c);
                obj_task(t, _bot_task_stand, 1, c);
                t->area = zone;
            }
        }
        return;
    }
    real_point3d report;
    if (director_reported_player(abs, jug, now_tick, &report)) {
        obj_task(t, _bot_task_hunt, 1, report);
        t->object_index = g_obj_players[jug].unit;
        t->player_abs = jug;
    }
}

// Infection. Zombies hunt the nearest reachable survivor with pack spreading & flank lanes (never empty-centroid
// suicide runs). Survivors hold Safe Havens or form a cohesive high-ground stronghold together (no solo shy fleeing!).
// Price a detour through the directed room graph without running another waypoint
// search per candidate. Room centres overestimate short routes across a threshold.
// Unknown floors retain the direct estimate. A missing connection is soft evidence.
static int bot_surface_place(const real_point3d &pos)
{
    if (!places_ready())
        return -1;
    int rect = surf_find_support(pos, 0.0f, 0.30f, 0.75f);
    if (rect < 0)
        return -1;
    int node = g_surf.rects[rect].owner;
    return node >= 0 && node < g_nav.count && g_nav.nodes[node].kind != 7 ? place_of_node(node) : -1;
}

static float bot_approach_cost(int from, const real_point3d &goal, float direct)
{
    if (from < 0 || direct < 1.5f)
        return direct;
    int to = bot_surface_place(goal);
    if (to < 0 || from == to)
        return direct;
    float walk = g_places.walk[from][to];
    if (walk > 1e29f)
        return direct + 14.0f;
    float extra = walk - g_places.p[from].radius - g_places.p[to].radius - direct;
    return direct + (extra > 0.0f ? (extra > 24.0f ? 24.0f : extra) * 0.75f : 0.0f);
}

// Optimistic travel time with a quarter off for shortcuts and faster traits.
static float bot_trip_ticks(const real_point3d &pos, const real_point3d &goal)
{
    float distance = bot_approach_cost(bot_surface_place(pos), goal, vec_dist(pos, goal));
    float speed = g_phys.read && g_phys.run_speed > 2.25f ? g_phys.run_speed : 2.25f;
    return distance * 22.5f / speed;
}

static void obj_choose_infection(int abs, const real_point3d &my_pos, long now_tick, s_bot_task *t)
{
    s_game_engine_globals *ge = game_engine_globals;
    game_engine_infection_state &inf = ((game_engine_infection_engine_globals *)ge)->infection;
    if ((inf.zombies & (1 << abs)) != 0) {
        // Infected: hunt the nearest reachable living survivor (with mild pack spreading across zombies).
        int best_surv = -1;
        const int from = bot_surface_place(my_pos);
        const auto &hunter = g_brains[abs];
        real_point3d survivor_pos = {};
        float best_score = 1e30f;
        for (int p = 0; p < 16; p++) {
            const s_obj_player &o = g_obj_players[p];
            if (!o.present || !o.alive || (inf.zombies & (1 << p)) != 0)
                continue;
            real_point3d report;
            if (!director_reported_player(abs, p, now_tick, &report))
                continue;
            float d = vec_dist(my_pos, report);
            int other_z = 0;
            for (int z = 0; z < 16; z++) {
                if (z != abs && (inf.zombies & (1 << z)) != 0 && g_brains[z].alive &&
                    g_brains[z].task.kind == _bot_task_hunt && g_brains[z].task.player_abs == p)
                    other_z++;
            }
            float score = bot_approach_cost(from, report, d) + 6.5f * (float)other_z;
            if (now_tick < hunter.hunt_blocked_until && hunter.hunt_blocked_unit == o.unit &&
                vec_dist_sq(report, hunter.hunt_blocked_at) < 4.0f && d > 1.5f)
                score += 30.0f;
            if (score < best_score) {
                best_score = score;
                best_surv = p;
                survivor_pos = report;
            }
        }
        if (best_surv >= 0) {
            obj_task(t, _bot_task_hunt, 2, survivor_pos);
            t->object_index = g_obj_players[best_surv].unit;
            t->player_abs = best_surv;
        }
        return;
    }
    if (g_infection_variant && g_infection_variant->m_safe_havens != 0) {
        const c_area *haven = obj_selected_area(inf.safe_havens);
        if (haven) {
            real_point3d c;
            haven->get_center(&c);
            obj_task(t, _bot_task_stand, vec_dist(my_pos, c) < 12.0f ? 2 : 1, c);
            t->area = haven;
            return;
        }
    }
    // Cohesive survivor stronghold: hold high ground / chokepoints together with outward crossfire!
    real_point3d fort = my_pos;
    bool has_fort = bot_infection_stronghold(inf, now_tick, &fort);
    if (!has_fort)
        obj_friends_middle(abs, &fort);
    obj_task(t, _bot_task_guard, 1, fort);
    t->radius = 6.5f;
    t->shy = false; // hold crossfire together instead of panic-fleeing solo into corners!
}

static void bot_choose_task(int abs, long my_handle, const real_point3d &my_pos, long now_tick, s_bot_task *t)
{
    obj_task(t, _bot_task_none, 0, my_pos);
    s_game_engine_globals *ge = game_engine_globals;
    if (!ge || !game_engine_in_round() || abs < 0 || abs >= 16 || !g_obj_players[abs].present)
        return;
    switch (ge->game_engine_index) {
    case _game_engine_ctf: obj_choose_ctf(abs, my_handle, my_pos, now_tick, t); break;
    case _game_engine_assault: obj_choose_assault(abs, my_handle, my_pos, now_tick, t); break;
    case _game_engine_oddball: obj_choose_oddball(abs, my_handle, my_pos, now_tick, t); break;
    case _game_engine_king: obj_choose_king(abs, my_pos, now_tick, t); break;
    case _game_engine_territories: obj_choose_territories(abs, my_pos, t); break;
    case _game_engine_vip: obj_choose_vip(abs, my_handle, my_pos, now_tick, t); break;
    case _game_engine_juggernaut: obj_choose_juggernaut(abs, now_tick, t); break;
    case _game_engine_infection: obj_choose_infection(abs, my_pos, now_tick, t); break;
    default: break;
    }
}

// Find a nearby loose weapon on the ground worth picking up when out of ammo or seeking power weapons.
// ---- What a weapon is good for ----
// The campaign's enemies are told this in their character files: for every weapon a range to fight at and a range
// past which they do not fire (character_weapon_properties: the normal combat range, the maximum firing range).
// Those files are not in multiplayer maps, so the same figures are worked out here from the weapon's own tag, which
// is: the distance its aim assist is complete to is where it does all it can, the distance the reticle turns red
// at is as far as it is worth firing, a scope carries both out by its magnification, and a slow projectile cuts
// them back to what it can cover before the target has moved. Any weapon on any map gets its figures this way,
// and everything a bot decides about a weapon (when to fire, which of two to hold, what to pick up, when a
// grenade is the better answer) reads them from here.
enum e_bot_melee_class {
    _bot_melee_none = 0,
    _bot_melee_objective,   // Flag, Oddball, Bomb (multiplayer_weapon_type != 0)
    _bot_melee_sword,       // Energy Sword: single-target lunge melee weapon
    _bot_melee_hammer,      // Gravity Hammer: AoE shockwave / knockback melee weapon
};

enum e_bot_charge_kind {
    _bot_charge_none = 0,
    _bot_charge_auto_fire,  // Spartan Laser: hold continuously until full charge auto-fires
    _bot_charge_release,    // Plasma Pistol: hold to charge EMP bolt, release to fire; tap for bolt
};

struct s_bot_weapon_use {
    bool valid;
    bool melee_only;
    bool scoped;            // has a scope: full and reach are with it in use
    short zoom_levels;      // zoom_level_count (1 or 2+)
    float zoom_min;         // zoom_magnification_minimum
    float zoom_max;         // zoom_magnification_maximum
    bool automatic;         // sprays (trigger behavior 0): toward the edge of its range it is fired in bursts
    bool support;           // carried in both hands (a detached turret, a missile pod): changing weapon drops it
    bool headshot_capable;  // projectile damage has headshot flag (1 << 1)
    bool headshot_through_shields; // Sniper/Beam: single-projectile headshot lethal through full shields
    bool explosive;         // detonation damage has meaningful splash radius >= 1.2 wu
    float splash_radius;    // detonation splash radius (or Hammer shockwave radius)
    int charge_kind;        // e_bot_charge_kind
    float charge_time;      // trigger charging_time in seconds
    int melee_class;        // e_bot_melee_class
    float melee_lunge;      // effective strike/lunge range for melee-only weapons
    float full;             // within this distance it does all it can
    float reach;            // past this, shots are wasted
    float unscoped_reach;   // past this the scope is needed
    float ideal;            // where to stand to fight with it
    float power;            // how fast it kills at its best, about (kills a second): for choosing between weapons
    float shot_damage;      // what one pull of the trigger does when it all lands (0 unknown)
    float shots_a_second;
    float shot_speed;       // world units a second (0 unknown or instant)
};

static const float k_bot_player_vitality = 115.0f; // a Spartan's shields and body together, in damage points

static bool bot_weapon_use(long def_index, bool melee_only, s_bot_weapon_use *out)
{
    memset(out, 0, sizeof(*out));
    out->full = 3.4f;
    out->reach = 9.0f;
    out->unscoped_reach = 9.0f;
    out->ideal = 3.4f;
    out->power = 0.5f;
    out->zoom_min = 1.0f;
    out->zoom_max = 1.0f;
    if (def_index == NONE)
        return false;
    const weapon_definition *wd = (const weapon_definition *)tag_get(0, def_index);
    if (!wd)
        return false;
    out->valid = true;
    out->melee_only = melee_only;
    out->support = wd->m_flags.test(_weapon_definition_support_weapon) || wd->m_flags.test(_weapon_definition_must_be_readied);
    if (melee_only) {
        if (wd->multiplayer_weapon_type != 0) {
            out->melee_class = _bot_melee_objective;
            out->melee_lunge = 1.15f;
            out->full = 1.0f;
            out->reach = 1.25f;
            out->unscoped_reach = 1.25f;
            out->ideal = 0.45f;
            out->power = 1.0f;
            return true;
        }
        // Distinguish Gravity Hammer (AoE shockwave radius on melee damage) from Energy Sword (single-target
        // lunge blade with longer autoaim_range and zero AoE blast radius).
        float max_radius = 0.0f;
        bool sword_lunge_trigger = (wd->trigger_count > 0 && wd->triggers && wd->triggers[0].behavior == 7);
        auto scan_melee_de = [&](long de_idx) {
            if (de_idx == NONE)
                return;
            const s_damage_effect_definition *de = (const s_damage_effect_definition *)tag_get(0, de_idx);
            if (!de)
                return;
            float r = de->radius.upper;
            if (de->damage.aoe_core_radius > r && de->damage.aoe_core_radius < 20.0f)
                r = de->damage.aoe_core_radius;
            if (de->forward_radius > r && de->forward_radius < 20.0f)
                r = de->forward_radius;
            if (de->outward_radius > r && de->outward_radius < 20.0f)
                r = de->outward_radius;
            if (r > max_radius && r < 20.0f)
                max_radius = r;
        };
        scan_melee_de(wd->melee_damage);
        for (int mi = 0; mi < 6; mi++)
            scan_melee_de(wd->melee_damage_parameters[mi].damage.index);
        if (wd->barrel_count > 0 && wd->barrels)
            scan_melee_de(wd->barrels[0].damage_effect_index);

        if (!sword_lunge_trigger && (max_radius >= 0.8f || (wd->autoaim_range > 0.1f && wd->autoaim_range < 2.0f && wd->magnetism_range >= 4.0f))) {
            out->melee_class = _bot_melee_hammer;
            out->splash_radius = (max_radius >= 1.2f) ? max_radius : 1.95f;
            out->melee_lunge = clampf(out->splash_radius, 1.70f, 2.25f);
            out->ideal = clampf(out->melee_lunge * 0.85f, 1.40f, 1.90f);
        } else {
            out->melee_class = _bot_melee_sword;
            float aa = (wd->autoaim_range >= 1.4f && wd->autoaim_range <= 3.0f) ? wd->autoaim_range : 2.20f;
            out->melee_lunge = clampf(aa, 1.90f, 2.40f);
            out->ideal = 1.40f;
        }
        out->full = out->melee_lunge * 0.85f;
        out->reach = out->melee_lunge;
        out->unscoped_reach = out->melee_lunge;
        out->power = 1.6f; // one swing kills, once in reach
        return true;
    }
    float falloff = clampf(wd->autoaim_falloff_range, 1.5f, 60.0f);
    float range = clampf(wd->autoaim_range, falloff, 80.0f);
    out->zoom_levels = wd->zoom_level_count;
    out->scoped = (wd->zoom_level_count >= 1);
    out->unscoped_reach = range;
    if (out->scoped) {
        out->zoom_min = clampf(wd->zoom_magnification_minimum, 1.0f, 10.0f);
        out->zoom_max = clampf(wd->zoom_magnification_maximum, out->zoom_min, 10.0f);
        out->full = clampf(falloff * out->zoom_max, falloff, 45.0f);
        out->reach = clampf(range * out->zoom_max, range, 60.0f);
        out->ideal = (out->zoom_levels >= 2 || out->zoom_max >= 4.0f) ? 11.5f : 7.0f;
    } else {
        out->full = falloff;
        out->reach = range;
        out->ideal = clampf(falloff * 0.45f, 1.5f, 3.4f);
    }

    // Trigger behavior & charge classification (Spartan Laser vs Plasma Pistol vs automatic vs latch/burst).
    short trig_behavior = -1;
    short charge_barrel = -1;
    if (wd->trigger_count > 0 && wd->triggers) {
        const s_weapon_trigger_definition &tr = wd->triggers[0];
        trig_behavior = tr.behavior;
        if ((tr.behavior == 3 || tr.behavior == 6) && tr.charging_time > 0.25f) {
            out->charge_kind = _bot_charge_auto_fire;
            out->charge_time = tr.charging_time;
            charge_barrel = tr.barrel_index;
        } else if (tr.behavior == 2 && tr.secondary_action == 1 && tr.charging_time > 0.15f) {
            out->charge_kind = _bot_charge_release;
            out->charge_time = tr.charging_time;
            charge_barrel = tr.barrel_index;
        }
    }

    // Inspect the firing barrel (and for auto-fire charge weapons like Spartan Laser, prefer the charged barrel
    // if barrel 0 is the targeting beam or has lower damage).
    auto inspect_barrel = [&](int bi, float *b_dmg, float *b_single, float *b_rate, float *b_speed,
                              bool *b_hs, bool *b_expl, float *b_splash) {
        *b_dmg = 0.0f; *b_single = 0.0f; *b_rate = 0.0f; *b_speed = 0.0f;
        *b_hs = false; *b_expl = false; *b_splash = 0.0f;
        if (bi < 0 || bi >= wd->barrel_count || !wd->barrels)
            return;
        const s_weapon_barrel_definition &b = wd->barrels[bi];
        float rate = b.rounds_per_second_upper;
        if (rate < 0.5f)
            rate = (b.recovery_time > 0.15f && b.recovery_time < 4.0f) ? 1.0f / b.recovery_time : 2.5f;
        *b_rate = rate;
        float pellets = (b.projectile_count > 1) ? (float)b.projectile_count : 1.0f;
        const projectile_definition *pd = (b.projectile_index != NONE)
            ? (const projectile_definition *)tag_get(0, b.projectile_index) : 0;
        if (pd && pd->conical_distribution.count > 0) {
            const short *cone = (const short *)pd->conical_distribution.address;
            if (cone && cone[0] >= 1 && cone[0] <= 30 && cone[1] >= 1 && cone[1] <= 30)
                pellets = (float)(cone[0] * cone[1]);
        }
        float single = 0.0f;
        if (pd) {
            const long refs[3] = { pd->collision_damage.index, pd->detonation_damage.index, pd->impact_damage.index };
            for (int i = 0; i < 3; i++) {
                const s_damage_effect_definition *de = (refs[i] != NONE)
                    ? (const s_damage_effect_definition *)tag_get(0, refs[i]) : 0;
                if (!de)
                    continue;
                if ((de->damage.flags & (1UL << 1)) != 0)
                    *b_hs = true;
                if (i < 2 && de->damage.damage_upper_bound.lower > 0.0f && de->damage.damage_upper_bound.lower < 100000.0f)
                    single += de->damage.damage_upper_bound.lower;
                if (i == 1 && de->radius.upper >= 0.80f && de->radius.upper < 25.0f &&
                    de->damage.damage_upper_bound.lower >= 35.0f)
                {
                    *b_expl = true;
                    *b_splash = de->radius.upper;
                }
            }
            if (single <= 0.0f && pd->impact_damage.index != NONE) {
                const s_damage_effect_definition *de = (const s_damage_effect_definition *)tag_get(0, pd->impact_damage.index);
                if (de && de->damage.damage_upper_bound.lower > 0.0f && de->damage.damage_upper_bound.lower < 100000.0f)
                    single = de->damage.damage_upper_bound.lower;
            }
            float speed = pd->initial_velocity;
            if (speed > 0.5f && speed < 100000.0f)
                *b_speed = speed;
        }
        if (b.damage_effect_index != NONE) {
            const s_damage_effect_definition *de = (const s_damage_effect_definition *)tag_get(0, b.damage_effect_index);
            if (de) {
                if ((de->damage.flags & (1UL << 1)) != 0)
                    *b_hs = true;
                if (single <= 0.0f && de->damage.damage_upper_bound.lower > 0.0f && de->damage.damage_upper_bound.lower < 100000.0f)
                    single = de->damage.damage_upper_bound.lower;
                if (de->radius.upper >= 1.2f && de->radius.upper < 25.0f && de->damage.damage_upper_bound.lower >= 35.0f) {
                    *b_expl = true;
                    if (de->radius.upper > *b_splash)
                        *b_splash = de->radius.upper;
                }
            }
        }
        *b_single = single;
        *b_dmg = single * pellets;
    };

    int main_barrel = 0;
    float b_dmg = 0.0f, b_single = 0.0f, b_rate = 0.0f, b_speed = 0.0f, b_splash = 0.0f;
    bool b_hs = false, b_expl = false;
    if (wd->barrel_count > 0) {
        inspect_barrel(0, &b_dmg, &b_single, &b_rate, &b_speed, &b_hs, &b_expl, &b_splash);
        if (out->charge_kind == _bot_charge_auto_fire && charge_barrel >= 0 && charge_barrel < wd->barrel_count && charge_barrel != 0) {
            float c_dmg = 0.0f, c_single = 0.0f, c_rate = 0.0f, c_speed = 0.0f, c_splash = 0.0f;
            bool c_hs = false, c_expl = false;
            inspect_barrel(charge_barrel, &c_dmg, &c_single, &c_rate, &c_speed, &c_hs, &c_expl, &c_splash);
            if (c_dmg > b_dmg) {
                main_barrel = charge_barrel;
                b_dmg = c_dmg; b_single = c_single; b_rate = c_rate; b_speed = c_speed;
                b_hs = c_hs; b_expl = c_expl; b_splash = c_splash;
            }
        }
        out->shots_a_second = b_rate;
        // True automatic weapons use trigger behavior 0 (hold-to-spray); burst/semi-auto latch weapons (e.g. BR,
        // Carbine, Sniper, Magnum) use behavior 1 even if a 3-round burst has high intra-burst RPS.
        out->automatic = (trig_behavior >= 0) ? (trig_behavior == 0) : (out->shots_a_second >= 5.0f);
        out->shot_damage = b_dmg;
        out->shot_speed = b_speed;
        out->headshot_capable = b_hs;
        out->explosive = b_expl;
        out->splash_radius = b_splash;
        // Single-projectile precision power rifles (Sniper / Beam Rifle) kill through full shields on headshot.
        out->headshot_through_shields = (out->headshot_capable && !out->explosive &&
            out->charge_kind != _bot_charge_auto_fire && b_single >= 60.0f);
    }

    // Keep explosive users outside their own blast radius, and Spartan Laser users at mid-long sightlines.
    if (out->explosive) {
        out->ideal = clampf(out->splash_radius * 2.2f, 5.0f, 9.0f);
    } else if (out->charge_kind == _bot_charge_auto_fire) {
        out->ideal = 14.0f;
        if (out->reach < 30.0f)
            out->reach = 45.0f;
        if (out->full < 20.0f)
            out->full = 30.0f;
    }

    // A slow shot (a rocket, a brute shot grenade, a needle) is only good as far as it gets before the target is
    // somewhere else: the ranges come in to what the game itself reckons the shot covers in that time.
    if (wd->barrel_count > main_barrel && wd->barrels[main_barrel].projectile_index != NONE &&
        out->charge_kind != _bot_charge_auto_fire)
    {
        long projectile = wd->barrels[main_barrel].projectile_index;
        const float limits[2] = { 0.40f, 0.85f };
        float *ranges[2] = { &out->full, &out->reach };
        for (int i = 0; i < 2; i++) {
            float t = projectile_estimate_time_to_target(projectile, *ranges[i]);
            if (!(t > limits[i]) || t > 60.0f)
                continue;
            float lo = 1.0f, hi = *ranges[i];
            for (int step = 0; step < 8; step++) {
                float mid = (lo + hi) * 0.5f;
                float tm = projectile_estimate_time_to_target(projectile, mid);
                if (tm > limits[i])
                    hi = mid;
                else
                    lo = mid;
            }
            *ranges[i] = lo;
        }
        if (out->full < 2.0f)
            out->full = 2.0f;
        if (out->reach < out->full + 1.0f)
            out->reach = out->full + 1.0f;
        if (out->unscoped_reach > out->reach)
            out->unscoped_reach = out->reach;
    }
    // How fast it kills when everything lands: the trigger pulls a kill takes, at the rate it fires.
    if (out->charge_kind == _bot_charge_auto_fire) {
        out->power = 1.55f; // Spartan Laser: one-shot kill on players and vehicles
    } else if (out->headshot_through_shields) {
        out->power = 1.50f; // Sniper / Beam Rifle: instant headshot through full shields
    } else if (out->shot_damage > 0.5f) {
        float rate = out->shots_a_second >= 0.5f ? out->shots_a_second : 2.5f;
        float pulls = ceilf(k_bot_player_vitality / out->shot_damage);
        float seconds = (pulls - 1.0f) / rate + 0.35f;
        out->power = clampf(1.0f / seconds, 0.2f, 1.6f);
    }
    return true;
}

// How much good a weapon does at a distance, 0..1: all of it inside its full range, little at the edge of its
// reach, next to nothing past that. A long scope is a handicap in someone's face.
static float bot_weapon_effect(const s_bot_weapon_use &use, float dist)
{
    if (use.melee_only)
        return dist < use.reach ? 1.0f : (dist < 4.0f ? 0.35f : 0.02f);
    float effect;
    if (dist <= use.full)
        effect = 1.0f;
    else if (dist <= use.reach)
        effect = 1.0f - 0.7f * (dist - use.full) / (use.reach - use.full > 0.1f ? use.reach - use.full : 0.1f);
    else
        effect = 0.04f;
    if (use.scoped && use.reach > 45.0f && dist < 4.0f)
        effect *= 0.5f;
    return effect;
}

// What a weapon is worth having, whatever the distance: how fast it kills, more so the further it reaches.
// (And by the taste of the bot doing the weighing, set while it thinks: one that likes its distance rates what
// reaches far up to 15% higher and what does not that much lower, a brawler the other way about. Enough to choose
// between two weapons much alike, not enough to take a pistol over a rocket launcher.)
static float g_bot_weapon_taste = 0.0f; // -1 close .. 1 far (mp_bots_character.inl: reach)
static float bot_weapon_value(const s_bot_weapon_use &use)
{
    float far_reach = use.reach < 40.0f ? use.reach : 40.0f;
    float value = use.power * (0.35f + 0.65f * far_reach / 40.0f);
    return value * (1.0f + 0.15f * g_bot_weapon_taste * (far_reach / 20.0f - 1.0f));
}

static bool bot_weapon_has_shots(const weapon_datum *w)
{
    return (w->magazines[0].rounds_loaded > 0 || w->magazines[0].rounds_inventory > 0 || w->age < 0.85f);
}

// A weapon lying about that is worth going over to: better than the worse of the two carried (or anything at
// all, with a hand free or nothing left to fire), near enough for what it is. High-value power weapons
// (Sniper, Rocket, Laser, Sword, Hammer, Shotgun, Brute Shot) are sought across floors & rooms!
static bool find_weapon_worth_taking(int self_abs, int side, const real_point3d &my_pos, float max_dist,
                                     float worth_more_than, long carried_def_a, long carried_def_b,
                                     const real_point3d *ignore_pos, real_point3d *out_pos, float *out_value)
{
    s_data_array *objs = tls_object_header_data();
    if (!objs || !objs->data)
        return false;
    float best_score = 0.0f;
    bool found = false;
    long limit = objs->first_unallocated;
    if (limit > 2048) limit = 2048;
    for (long i = 0; i < limit; i++) {
        const s_object_header *hdr = (const s_object_header *)((const unsigned char *)objs->data + i * objs->size);
        if (!hdr || hdr->identifier == 0 || !hdr->datum || hdr->object_type != _object_type_weapon)
            continue;
        const weapon_datum *w = (const weapon_datum *)hdr->datum;
        if (w->item.object.parent_object_index != NONE || !bot_weapon_has_shots(w))
            continue;
        long def = w->item.object.definition_index;
        if (def == carried_def_a || def == carried_def_b)
            continue; // (walking over one of those tops up the ammunition by itself)
        const real_point3d &p = w->item.object.position;
        float d2d = vec_dist_2d(my_pos, p);
        float dz = fabsf(p.z - my_pos.z);
        float eff_d = d2d + dz * 1.35f;
        if (eff_d > max_dist || dz > 8.5f)
            continue;
        if (ignore_pos && vec_dist_sq(*ignore_pos, p) < 1.0f)
            continue;
        s_bot_weapon_use use;
        long weapon_index = ((long)(unsigned short)hdr->identifier << 16) | (i & 0xFFFF);
        if (!bot_weapon_use(def, weapon_is_melee_only(weapon_index), &use))
            continue;
        if (use.support)
            continue; // (two-handed and dropped on a change of weapon: not something the bots can make use of yet)
        float value = bot_weapon_value(use);
        bool power_wep = (use.headshot_through_shields || use.explosive || use.charge_kind == _bot_charge_auto_fire ||
            (use.melee_only && (use.melee_class == _bot_melee_sword || use.melee_class == _bot_melee_hammer)) ||
            value >= 0.68f);
        if (power_wep && value < 0.90f)
            value = 0.90f; // ensure Sword/Hammer/Shotgun beat starter rifles across rooms
        if (value <= worth_more_than)
            continue;
        // Ordinary weapons stay on the local floor; power weapons are worth climbing stairs/lifts for!
        if (!power_wep && dz > 1.8f)
            continue;
        float reach_cap = power_wep ? 34.0f : (4.0f + 12.0f * clampf((value - 0.35f) / 0.5f, 0.0f, 1.0f));
        if (eff_d > reach_cap)
            continue;
        if (dz > 1.5f && g_nav.count > 0) {
            int nn = nav_find_nearest(p);
            if (nn < 0 || vec_dist(p, g_nav.nodes[nn].pos) > 4.5f)
                continue;
        }
        // Avoid sending two teammates across the map for the exact same dropped weapon.
        bool mate_claimed = false;
        for (int b = 0; b < 16; b++) {
            if (b == self_abs || !g_brains[b].alive || g_brains[b].side != side)
                continue;
            if (g_brains[b].pickup_wanted && !g_brains[b].pickup_is_equip &&
                vec_dist_sq(g_brains[b].pickup_spot, p) < 4.0f)
            {
                mate_claimed = true;
                break;
            }
        }
        if (mate_claimed)
            continue;
        float score = value / (eff_d + 2.0f);
        if (score > best_score) {
            best_score = score;
            *out_pos = p;
            if (out_value)
                *out_value = value;
            found = true;
        }
    }
    return found;
}

static bool find_nearby_weapon_pickup(const real_point3d &my_pos, float max_dist, real_point3d *out_pos)
{
    s_data_array *objs = tls_object_header_data();
    if (!objs || !objs->data)
        return false;
    float best_d2 = max_dist * max_dist;
    bool found = false;
    long limit = objs->first_unallocated;
    if (limit > 2048) limit = 2048;
    for (long i = 0; i < limit; i++) {
        const s_object_header *hdr = (const s_object_header *)((const unsigned char *)objs->data + i * objs->size);
        if (!hdr || hdr->identifier == 0 || !hdr->datum || hdr->object_type != _object_type_weapon)
            continue;
        const weapon_datum *w = (const weapon_datum *)hdr->datum;
        if (w->item.object.parent_object_index != NONE)
            continue;
        // Skip completely empty weapons.
        bool has_ammo = (w->magazines[0].rounds_loaded > 0 || w->magazines[0].rounds_inventory > 0 || w->age < 0.85f);
        if (!has_ammo)
            continue;
        float d2 = vec_dist_sq(my_pos, w->item.object.position);
        float dz = fabsf(w->item.object.position.z - my_pos.z);
        if (d2 < best_d2 && dz < 1.2f) {
            best_d2 = d2;
            *out_pos = w->item.object.position;
            found = true;
        }
    }
    return found;
}

// ---- Simulation mode and its log ----
//
// HALO3_BOT_SIM=1 (set by port/tools/botsim, never by a player's launch) makes the bot AI drive every player in
// the match, the host's own included, so a match can run with nobody at the controls, and writes what the bots do
// to the error stream as "botsim ..." lines for port/tools/botsim/analyze.py to turn into numbers.

static bool bot_sim_enabled(void)
{
    static int checked = -1;
    if (checked == -1) {
        const char *v = getenv("HALO3_BOT_SIM");
        checked = (v && v[0] && v[0] != '0') ? 1 : 0;
    }
    return checked != 0;
}

// The playtest log. The lines a simulation writes (what each bot is doing once a second, the things it decides, the
// score), written to a file during a person's own matches with the bots, so what the bots did in a playtest can be
// looked at afterwards (port/tools/botsim's scripts read it as they read a simulation's log). Only on a machine where
// the data folder holds a file named bot_logs.on; a file a session, in bot_logs/ there.
static FILE *g_play_log;
static int g_play_log_state = -1; // -1 not yet asked, 0 off, 1 on
static long g_play_log_bytes;
static int g_record_number;

static bool bot_play_log_on(void)
{
    if (g_play_log_state == -1) {
        g_play_log_state = 0;
        char path[PORT_STORAGE_PATH];
        if (!bot_sim_enabled() && port_storage_data_file("bot_logs.on", path)) {
            FILE *f = fopen(path, "rb");
            if (f) {
                fclose(f);
                g_play_log_state = 1;
            }
        }
    }
    return g_play_log_state == 1;
}

static void bot_play_log_write(const char *line)
{
    if (!bot_play_log_on())
        return;
    if (!g_play_log) {
        // (The next number not yet used: play_0001.log, play_0002.log, ...)
        char name[96];
        char path[PORT_STORAGE_PATH];
        name[0] = 0;
        int n = 1;
        for (; n < 10000; n++) {
            csnzprintf(name, sizeof(name), "bot_logs/play_%04d.log", n);
            if (!port_storage_data_file(name, path)) {
                g_play_log_state = 0;
                return;
            }
            FILE *f = fopen(path, "rb");
            if (!f) {
                char frames_name[96];
                csnzprintf(frames_name,sizeof(frames_name),"bot_logs/play_%04d.frames",n);
                if (!port_storage_data_file(frames_name,path) || !(f=fopen(path,"rb")))
                    break;
            }
            fclose(f);
        }
        if (n>=10000) { g_play_log_state=0; return; }
        g_record_number = n;
        if (!port_storage_data_file(name, path) || (g_play_log = fopen(path, "ab")) == 0) {
            g_play_log_state = 0;
            return;
        }
    }
    size_t n = strlen(line);
    g_play_log_bytes += (long)n;
    if (g_play_log_bytes > 200L * 1024L * 1024L)
        return; // (a session left running for days: enough is enough)
    fwrite(line, 1, n, g_play_log);
}

static void bot_play_log_flush(void)
{
    if (g_play_log)
        fflush(g_play_log);
}

// Whether the simulation's lines are wanted (a simulation, or the playtest log), and where they go.
static bool bot_tele_on(void)
{
    return bot_sim_enabled() || bot_play_log_on();
}

static void bot_tele_out(const char *line)
{
    if (bot_sim_enabled())
        port_write_error(line);
    else
        bot_play_log_write(line);
}

// A foot ray reaches below a rising or descending biped. The active
// movement program is authoritative while the engine is still flying it.
// Use the ray alone for units without a motor, including during spawn.
static bool bot_motor_airborne(const unit_datum *unit)
{
    const auto &ref = unit->unit.motor_program;
    if (ref.offset <= 0 || ref.size < (short)sizeof(c_motor_program_state))
        return false;
    const auto *state = (const c_motor_program_state *)((const unsigned char *)unit + ref.offset);
    return state->program == _motor_program_airborne;
}

#include "mp_bots_sim_journey.inl"

// Experiments. HALO3_BOT_SIM_AB=<sum of the numbers below> turns those behaviours off for the odd-numbered
// players of a simulation run, so the two halves of one match can be compared (analyze.py prints both halves'
// kills and deaths). Never set outside simulation runs.
enum {
    _bot_ab_retreat = 1,      // falling back to cover when losing a fight
    _bot_ab_dodge = 2,        // getting away from grenades
    _bot_ab_evade_jump = 4,   // jumping when under fire
    _bot_ab_high_ground = 8,  // stepping up to higher ground, overlooking fights, preferring raised routes
    _bot_ab_pursuit = 16,     // staying on an enemy who slips out of view
    _bot_ab_radar = 32,       // turning to and going after dots on the motion tracker
    _bot_ab_routes = 64,      // routes bent by danger, teammates' plans and mood (off: always the shortest way)
    _bot_ab_weapon_sense = 128, // firing only where the weapon is good, holding the better of two, going for better ones
    _bot_ab_grenade_sense = 256, // grenades only where a grenade is the better answer
    _bot_ab_melee_sense = 512, // melee by a player's rules: the game's own lunge reach, a person's timing and misjudging
    _bot_ab_aim_assist = 1024, // the game's aim assist, as every player has it (off: shots fly dead straight)
    _bot_ab_objective = 2048, // playing the game type: flags, bombs, balls, hills, territories, VIPs (off: fights only)
    _bot_ab_vehicles = 4096,  // getting into vehicles and driving, gunning and riding in them
    _bot_ab_threat = 8192,    // sizing enemies up: who matters most, what to hide from, what to board (off: the nearest)
    _bot_ab_adapt = 16384,    // keeping clear of where its own last lives ended
    _bot_ab_plan = 32768,     // plans between fights, kept to (hunt, back up a teammate, push, relocate); off: as before
    _bot_ab_hand = 65536,     // a person's hand: wander by how hard the shot is, a hit rate held to people's (off: as before)
    _bot_ab_spread = 131072,  // who to shoot: nearness counts, no third on a man two of the side are on (off: as before)
    _bot_ab_break = 262144,   // out of a fight it is well behind in while there is shield left, if cover is near (off: as before)
    _bot_ab_character = 524288, // each bot its own leanings, form and mood (mp_bots_character.inl; off: all alike, as before)
    _bot_ab_blade = 1048576,  // the sword by the game's own lunge rule: swing when the game gives the lunge (off: from 2.4 wu, as before)
    _bot_ab_reflex = 4194304, // reaction times that differ by bot and each time, a ping, prompts answered late (mp_bots_reflex.inl)
    _bot_ab_places = 2097152, // the map as places and a picture of where the enemy is (mp_bots_places.inl, mp_bots_picture.inl; off: as before)
    _bot_ab_patterns = 8388608, // match history, tactical openings and concealed approaches
    _bot_ab_team = 16777216,  // full simulation control match, since teammates share one set of jobs
};

static int bot_sim_ab_mask(void)
{
    static int mask = -1;
    if (mask == -1) {
        mask = 0;
        const char *v = bot_sim_enabled() ? getenv("HALO3_BOT_SIM_AB") : 0;
        for (; v && *v >= '0' && *v <= '9'; v++)
            mask = mask * 10 + (*v - '0');
    }
    return mask;
}

static bool bot_ab_off(long player_abs, int feature)
{
    return (player_abs & 1) != 0 && (bot_sim_ab_mask() & feature) != 0;
}

#include "mp_bots_recorder.inl"

// One thing a bot did: "botsim E t=<tick> p=<player> ev=<what> a=<n> b=<n>".
static void bot_research_event(const char *what, long a, long b);
static void tele_event(long tick, long player_abs, const char *what, long a, long b)
{
    extern void rec_incident(long, long, const char *, long, long);
    rec_incident(tick, player_abs, what, a, b);
    if (port_diag_enabled() && what[0] == 'c') {
        const int outcome = !strcmp(what, "crossstart") ? 1 : !strcmp(what, "crossland") ? 2 :
                            !strcmp(what, "crossfail") ? 3 : 0;
        if (outcome) {
            if (outcome == 1) PD_ADD(PM_CROSSINGS, 1);
            if (outcome == 2) PD_ADD(PM_CROSS_LANDED, 1);
            if (outcome == 3) PD_ADD(PM_CROSS_FAILED, 1);
            PD_EVENT(PD_TRAVERSAL, outcome, player_abs, a, b);
        }
    }
    bot_research_event(what, a, b);
    if (!bot_tele_on())
        return;
    char line[160];
    csnzprintf(line, sizeof(line), "botsim E t=%ld p=%ld ev=%s a=%ld b=%ld\n", tick, player_abs, what, a, b);
    if (bot_play_log_on())
        record_event(tick, player_abs, what, a, b);
    bot_tele_out(line);
}

// ---- Grenades and other things about to explode ----

#define BOT_MAX_HAZARDS 12
struct s_bot_hazard {
    real_point3d pos;      // where it will be in about a third of a second
    float radius;          // how far to get from it
    long object_index;
};
static s_bot_hazard g_hazards[BOT_MAX_HAZARDS];
static int g_hazard_count;
static long g_hazard_tick = -1;

// Simulation log: what else is alive on the map besides the players (a map's own creatures and empty vehicles),
// once a minute. For finding out what a map has that the bots or the game's aiming might take for an enemy.
static long g_strangers_slot = -1;
static void sim_log_strangers(long now_tick)
{
    if (now_tick / 1800 == g_strangers_slot)
        return;
    g_strangers_slot = now_tick / 1800;
    s_data_array *objs = tls_object_header_data();
    if (!objs || !objs->data)
        return;
    long limit = objs->first_unallocated;
    if (limit > 2048) limit = 2048;
    int lines = 0;
    for (long i = 0; i < limit && lines < 48; i++) {
        const s_object_header *hdr = (const s_object_header *)((const unsigned char *)objs->data + i * objs->size);
        if (!hdr || hdr->identifier == 0 || !hdr->datum)
            continue;
        if (hdr->object_type != _object_type_biped && hdr->object_type != _object_type_vehicle &&
            hdr->object_type != _object_type_creature)
            continue;
        const object_datum *obj = (const object_datum *)hdr->datum;
        long team = -9, owner = -9;
        if (hdr->object_type != _object_type_creature) {
            const unit_datum *u = (const unit_datum *)hdr->datum;
            team = (long)u->unit.team;
            owner = u->unit.player_index;
            if (owner != NONE)
                continue;
        }
        char line[200];
        csnzprintf(line, sizeof(line), "botsim O t=%ld type=%d def=%ld team=%ld x=%ld y=%ld z=%ld r=%ld parent=%ld\n",
            now_tick, (int)hdr->object_type, obj->definition_index & 0xFFFF, team, (long)(obj->position.x * 100.0f),
            (long)(obj->position.y * 100.0f), (long)(obj->position.z * 100.0f), (long)(obj->bounding_radius * 100.0f),
            obj->parent_object_index == NONE ? -1L : (obj->parent_object_index & 0xFFFF));
        port_write_error(line);
        lines++;
    }
}

// Finds the live explosives on the map, once per tick for all bots: projectiles that are slow enough to get away
// from (a thrown or resting grenade, not a rocket in flight) and whose tag gives them a danger radius, which is
// what the game's own AI flees from.
static void update_hazards(long now_tick)
{
    if (now_tick == g_hazard_tick)
        return;
    g_hazard_tick = now_tick;
    g_hazard_count = 0;
    s_data_array *objs = tls_object_header_data();
    if (!objs || !objs->data)
        return;
    long limit = objs->first_unallocated;
    if (limit > 2048) limit = 2048;
    for (long i = 0; i < limit && g_hazard_count < BOT_MAX_HAZARDS; i++) {
        const s_object_header *hdr = (const s_object_header *)((const unsigned char *)objs->data + i * objs->size);
        if (!hdr || hdr->identifier == 0 || !hdr->datum || hdr->object_type != _object_type_projectile)
            continue;
        const object_datum *obj = (const object_datum *)hdr->datum;
        const real_vector3d &v = obj->linear_velocity;
        if (v.i * v.i + v.j * v.j + v.k * v.k > 16.0f * 16.0f)
            continue;
        if (obj->definition_index == NONE)
            continue;
        const projectile_definition *def = (const projectile_definition *)tag_get(0, obj->definition_index);
        if (!def || def->ai_radius < 0.9f || def->ai_radius > 12.0f)
            continue;
        real_point3d pos = obj->position;
        if (obj->parent_object_index != NONE) {
            // Stuck to someone or something: it is wherever that is.
            const object_datum *parent =
                (const object_datum *)object_try_and_get_unsafe_and_verify_type(obj->parent_object_index, _object_mask_all);
            if (!parent)
                continue;
            pos = parent->position;
        } else {
            pos.x += v.i * 0.33f;
            pos.y += v.j * 0.33f;
        }
        s_bot_hazard &h = g_hazards[g_hazard_count++];
        h.pos = pos;
        h.radius = clampf(def->ai_radius, 1.6f, 3.2f);
        h.object_index = ((long)(unsigned short)hdr->identifier << 16) | (i & 0xFFFF);
    }
}

// The explosive this bot most needs to get away from, if fairly perceived via FOV+LOS or short-range bounce/hiss audio.
// Never telepathically dodges silent grenades thrown behind the bot's back or through solid walls!
static const s_bot_hazard *find_threatening_hazard(const real_point3d &my_pos, const real_point3d &my_eye, float my_yaw)
{
    const s_bot_hazard *worst = 0;
    float worst_margin = 0.0f;
    for (int i = 0; i < g_hazard_count; i++) {
        const s_bot_hazard &h = g_hazards[i];
        if (fabsf(h.pos.z - my_pos.z) > 1.6f)
            continue;
        float d2d = vec_dist_2d(my_pos, h.pos);
        float margin = h.radius - d2d;
        if (margin <= worst_margin)
            continue;
        real_vector3d to_h = { h.pos.x - my_eye.x, h.pos.y - my_eye.y, (h.pos.z + 0.12f) - my_eye.z };
        bool clear_los = (d2d < 0.6f) || !bot_ray_static(my_eye, to_h, 0);
        float hyaw = atan2f(h.pos.y - my_pos.y, h.pos.x - my_pos.x);
        bool in_fov = (fabsf(angle_diff(my_yaw, hyaw)) <= 1.32f); // ~±75 deg forward cone
        // Fair perception: saw it in FOV+LOS, OR heard loud bounce/hiss right nearby in open room (<= 4.5 wu) or doorway lip (<= 2.2 wu).
        bool perceived = (clear_los && (in_fov || d2d <= 4.5f)) || (d2d <= 2.2f);
        if (!perceived)
            continue;
        worst_margin = margin;
        worst = &h;
    }
    return worst;
}

// ---- Cover ----

// A nearby waypoint the threat cannot see, to fall back to when hurt: close, not on the far side of the threat,
// and a few steps along the waypoint graph from where the bot is (so it is somewhere it can actually get to).
static bool find_cover_position(const real_point3d &my_pos, const real_point3d &threat_pos, int from_node,
    int exclude_node, real_point3d *out_pos, int *out_node, const short *tried = 0, const real_point3d *keep_near = 0,
    const float *place_threat = 0)
{
    // Waypoints within five steps of from_node.
    signed char steps[BOT_MAX_WAYPOINTS];
    memset(steps, -1, sizeof(steps));
    if (from_node >= 0 && from_node < g_nav.count) {
        short queue[BOT_MAX_WAYPOINTS];
        int head = 0, tail = 0;
        steps[from_node] = 0;
        queue[tail++] = (short)from_node;
        while (head < tail) {
            int cur = queue[head++];
            if (steps[cur] >= (int)(12.5f / g_nav.step + 0.5f)) // about 12 world units of route
                continue;
            const s_bot_waypoint &wp = g_nav.nodes[cur];
            for (int k = 0; k < wp.neighbor_count; k++) {
                int nb = wp.neighbors[k];
                if (nb >= 0 && nb < g_nav.count && steps[nb] < 0) {
                    steps[nb] = (signed char)(steps[cur] + 1);
                    queue[tail++] = (short)nb;
                }
            }
        }
    }

    real_point3d threat_eye = { threat_pos.x, threat_pos.y, threat_pos.z + 0.55f };
    float tx = threat_pos.x - my_pos.x, ty = threat_pos.y - my_pos.y;
    float tlen = sqrtf(tx * tx + ty * ty);
    if (tlen > 0.01f) {
        tx /= tlen;
        ty /= tlen;
    }
    // Where the threat will be looking from in a moment: a few steps nearer, or a couple of steps to either side.
    // Cover that is only cover from where they stand now stops being cover as soon as they move.
    float adv = (tlen > 6.0f) ? 3.0f : tlen * 0.5f;
    const real_point3d peek[3] = {
        { threat_eye.x - tx * adv, threat_eye.y - ty * adv, threat_eye.z },
        { threat_eye.x - ty * 2.5f, threat_eye.y + tx * 2.5f, threat_eye.z },
        { threat_eye.x + ty * 2.5f, threat_eye.y - tx * 2.5f, threat_eye.z },
    };
    bool peek_ok[3];
    for (int k = 0; k < 3; k++) {
        // (Only places the threat can actually step to: not through the wall beside them.)
        real_vector3d to_peek = { peek[k].x - threat_eye.x, peek[k].y - threat_eye.y, 0.0f };
        peek_ok[k] = !bot_ray_static(threat_eye, to_peek, 0);
    }
    float best = 1e30f;
    bool found = false;
    for (int i = 0; i < g_nav.count; i++) {
        if (i == exclude_node)
            continue;
        if (tried && (tried[0] == i + 1 || tried[1] == i + 1 || tried[2] == i + 1 || tried[3] == i + 1))
            continue;
        if (from_node >= 0 && steps[i] < 0)
            continue;
        const real_point3d &np = g_nav.nodes[i].pos;
        float d = vec_dist_2d(my_pos, np);
        if (d > 9.0f || d < 0.8f || fabsf(np.z - my_pos.z) > 2.4f)
            continue;
        float d_threat = vec_dist_2d(threat_pos, np);
        if (d_threat < 2.5f)
            continue;
        // Running at the threat to reach cover is rarely survivable.
        float toward = (np.x - my_pos.x) * tx + (np.y - my_pos.y) * ty;
        float score = d + (toward > 0.0f ? toward * 1.6f : 0.0f) - (d_threat > 12.0f ? 12.0f : d_threat) * 0.15f;
        if (keep_near) {
            // With the objective first: cover that gives up ground on the way to it costs, cover on the way is free.
            float lost = vec_dist_2d(np, *keep_near) - vec_dist_2d(my_pos, *keep_near);
            if (lost > 0.0f)
                score += lost * 0.9f;
        }
        // Out of this one's sight and into someone else's is no cover: what the bot reckons can see into the place
        // the spot is in counts against it (mp_bots_picture.inl).
        if (place_threat && g_places.ready && i < g_places.nav_count && g_places.of_node[i] < g_places.count) {
            float seen = place_threat[g_places.of_node[i]];
            score += 1.8f * (seen > 2.0f ? 2.0f : seen);
        }
        if (score >= best)
            continue;
        real_vector3d low = { np.x - threat_eye.x, np.y - threat_eye.y, np.z + 0.30f - threat_eye.z };
        real_vector3d high = { np.x - threat_eye.x, np.y - threat_eye.y, np.z + 0.62f - threat_eye.z };
        if (!bot_ray_static(threat_eye, low, 0) || !bot_ray_static(threat_eye, high, 0))
            continue;
        for (int k = 0; k < 3 && score < best; k++) {
            if (!peek_ok[k])
                continue;
            real_vector3d see = { np.x - peek[k].x, np.y - peek[k].y, np.z + 0.62f - peek[k].z };
            if (!bot_ray_static(peek[k], see, 0))
                score += 2.2f; // in plain view from there: worth a longer run to somewhere better
        }
        if (score >= best)
            continue;
        best = score;
        *out_pos = np;
        *out_node = i;
        found = true;
    }
    return found;
}

// ---- Keeping out of each other's positions ----

// How much of waypoint `node` another teammate (bot OR human!) on the same side has already claimed or is
// standing on: 1 when occupied/targeted directly, falling off to 0 at `radius` world units from it.
static float bot_spot_claimed(int node, long self_abs, long now_tick, float radius)
{
    if (node < 0 || node >= g_nav.count || self_abs < 0 || self_abs >= 16)
        return 0.0f;
    const real_point3d &np = g_nav.nodes[node].pos;
    int my_side = g_brains[self_abs].side;
    float most = 0.0f;
    for (int b = 0; b < 16; b++) {
        if (b == self_abs)
            continue;
        // Respect live positions of ALL living teammates (including human teammates!) so bots form real
        // defensive lines and spacing rather than piling onto a human's corner.
        const s_obj_player &op = g_obj_players[b];
        if (op.present && op.alive && op.side == my_side && fabsf(op.pos.z - np.z) <= 2.0f) {
            float dp = vec_dist_2d(op.pos, np);
            if (dp < radius) {
                float w = (1.0f - dp / radius) * (op.bot ? 0.85f : 1.0f);
                if (w > most)
                    most = w;
            }
        }
        const s_bot_brain &other = g_brains[b];
        if (!other.alive || other.side != my_side)
            continue;
        int claims[3] = { other.goal_node, other.fight_spot_node,
            (now_tick < other.hold_until_tick) ? other.hold_node : -1 };
        for (int k = 0; k < 3; k++) {
            int c = claims[k];
            if (c < 0 || c >= g_nav.count)
                continue;
            if (c == node)
                return 1.0f;
            const real_point3d &cp = g_nav.nodes[c].pos;
            if (fabsf(cp.z - np.z) > 2.0f)
                continue; // another floor
            float d = vec_dist_2d(cp, np);
            if (d < radius && 1.0f - d / radius > most)
                most = 1.0f - d / radius;
        }
    }
    return most;
}

// ---- Overlooking a fight ----

// A raised waypoint with a clear view down onto `target` (where the shooting is), not too far for the bot to get
// to: somewhere to go and shoot from instead of running in at ground level. -1 when there is none.
static int find_overlook(const real_point3d &my_pos, const real_point3d &target, long self_abs, long now_tick)
{
    if (!g_nav.vantage_ready)
        return -1;
    real_point3d chest = { target.x, target.y, target.z + 0.5f };
    int best = -1;
    float best_score = -1e9f;
    for (int i = 0; i < g_nav.count; i++) {
        const s_bot_waypoint &wp = g_nav.nodes[i];
        if (wp.neighbor_count == 0 || wp.vantage < g_nav.vantage_good * 0.75f || wp.pos.z < target.z + 0.7f)
            continue;
        float to_target = vec_dist_2d(wp.pos, target);
        if (to_target < 5.0f || to_target > 17.0f)
            continue;
        float to_me = vec_dist(wp.pos, my_pos);
        if (to_me > 24.0f)
            continue;
        float score = wp.vantage - to_me * 0.14f - fabsf(to_target - 9.0f) * 0.12f;
        if (score <= best_score)
            continue;
        if (bot_spot_claimed(i, self_abs, now_tick, 3.0f) > 0.0f)
            continue;
        real_point3d eye = { wp.pos.x, wp.pos.y, wp.pos.z + 0.6f };
        real_vector3d ray = { chest.x - eye.x, chest.y - eye.y, chest.z - eye.z };
        if (bot_ray_static(eye, ray, 0))
            continue;
        best_score = score;
        best = i;
    }
    return best;
}

// ---- Higher ground mid-fight ----

// A waypoint a few steps away along the graph that is clearly higher than both the bot and its enemy and has a
// clear view of the enemy: somewhere worth stepping up to and shooting from. -1 when there is nothing better
// than where the bot stands.
static int find_fight_spot(const real_point3d &my_pos, const real_point3d &enemy_pos, int from_node, long self_abs,
    long now_tick)
{
    if (from_node < 0 || from_node >= g_nav.count)
        return -1;
    static signed char steps[BOT_MAX_WAYPOINTS];
    static short queue[BOT_MAX_WAYPOINTS];
    memset(steps, -1, sizeof(steps));
    int head = 0, tail = 0;
    steps[from_node] = 0;
    queue[tail++] = (short)from_node;
    float enemy_dist = vec_dist_2d(my_pos, enemy_pos);
    real_point3d enemy_chest = { enemy_pos.x, enemy_pos.y, enemy_pos.z + 0.5f };
    int best = -1;
    float best_score = 0.6f;
    while (head < tail) {
        int cur = queue[head++];
        const s_bot_waypoint &wp = g_nav.nodes[cur];
        if (steps[cur] > 0) {
            float rise = wp.pos.z - my_pos.z;
            float over_enemy = wp.pos.z - enemy_pos.z;
            float d_enemy = vec_dist_2d(wp.pos, enemy_pos);
            if (rise >= 0.40f && over_enemy >= 0.5f && d_enemy >= 3.5f && d_enemy <= enemy_dist + 4.0f) {
                float score = clampf(rise, 0.0f, 2.5f) * 2.0f + clampf(wp.vantage, -1.0f, 5.0f) * 0.4f -
                    (float)steps[cur] * 0.22f * g_nav.step;
                if (score > best_score) {
                    bool taken = (bot_spot_claimed(cur, self_abs, now_tick, 2.0f) > 0.0f);
                    real_point3d eye = { wp.pos.x, wp.pos.y, wp.pos.z + 0.6f };
                    real_vector3d ray = { enemy_chest.x - eye.x, enemy_chest.y - eye.y, enemy_chest.z - eye.z };
                    if (!taken && !bot_ray_static(eye, ray, 0)) {
                        best_score = score;
                        best = cur;
                    }
                }
            }
        }
        if (steps[cur] >= (int)(10.0f / g_nav.step + 0.5f)) // about 10 world units of route
            continue;
        for (int k = 0; k < wp.neighbor_count; k++) {
            int nb = wp.neighbors[k];
            if (nb >= 0 && nb < g_nav.count && steps[nb] < 0) {
                steps[nb] = (signed char)(steps[cur] + 1);
                queue[tail++] = (short)nb;
            }
        }
    }
    return best;
}

// Is there ground all the way along a straight line between two points? (A clear line of sight across a gap is
// not a way across it.)
static bool bot_ground_between(const real_point3d &a, const real_point3d &b, long ignore_unit, float max_drop)
{
    float dx = b.x - a.x, dy = b.y - a.y;
    int n = (int)(sqrtf(dx * dx + dy * dy) / 0.6f);
    for (int i = 1; i <= n; i++) {
        float t = (float)i / (float)(n + 1);
        real_point3d from = { a.x + dx * t, a.y + dy * t, a.z + (b.z - a.z) * t + 0.5f };
        real_vector3d down = { 0.0f, 0.0f, -(max_drop + 0.5f) };
        if (!bot_ray_solid(from, down, ignore_unit, 0))
            return false;
    }
    return true;
}

} // namespace

// ============================================================================================================
// Exported C Interface
// ============================================================================================================

extern "C" bool port_is_virtual_bot_address(const void *secure_address)
{
    if (!secure_address)
        return false;
    const s_transport_secure_address *addr = (const s_transport_secure_address *)secure_address;
    return memcmp(addr->identifier, k_bot_mac_magic, 5) == 0 && addr->identifier[5] != 0;
}

extern "C" bool port_is_virtual_bot_machine_id(const void *machine_identifier)
{
    if (!machine_identifier)
        return false;
    const unsigned char *bytes = (const unsigned char *)machine_identifier;
    return memcmp(bytes, k_bot_mac_magic, 5) == 0 && bytes[5] != 0;
}

extern "C" bool port_is_virtual_bot_player_id(const void *player_identifier)
{
    if (!player_identifier)
        return false;
    const unsigned char *bytes = (const unsigned char *)player_identifier;
    return memcmp(bytes, k_bot_pid_magic, 4) == 0;
}

extern "C" bool port_is_virtual_bot_xuid(unsigned __int64 xuid)
{
    return (xuid & k_bot_xuid_mask) == k_bot_xuid_base && (xuid & 0xFFFFULL) != 0;
}

// The gamer card's name for a player who is not on this console (guide_ui.cpp, XShowGamerCardUI): this console holds
// only its own players' profiles, but the lobby and the match's group session name every player in them, people and
// bots alike, so a bot's card reads like anyone else's. UTF-8 into out (at most size bytes, ended); false when the
// player is in neither session. Run on the game's thread, as the title's call is.
static bool session_player_gamertag(const c_network_session *session, unsigned __int64 xuid, char *out,
                                    unsigned int size)
{
    if (!session || session->disconnected())
        return false;
    const c_network_session_membership *membership = session->get_session_membership();
    if (!membership || !membership->has_membership())
        return false;
    for (long p = membership->get_first_player(); p != -1; p = membership->get_next_player(p)) {
        const s_network_session_player *pl = membership->get_player(p);
        if (!pl || membership->get_player_xuid(p) != xuid)
            continue;
        const wchar_t *name = pl->configuration.host.name[0] != 0 ? pl->configuration.host.name
                                                                   : pl->configuration.client.name;
        unsigned int n = 0;
        for (int i = 0; i < 16 && name[i] != 0; i++) {
            const unsigned int c = (unsigned int)(unsigned short)name[i];
            const unsigned int len = c < 0x80 ? 1 : c < 0x800 ? 2 : 3;
            if (n + len >= size)
                break;
            if (len == 1) {
                out[n++] = (char)c;
            } else if (len == 2) {
                out[n++] = (char)(0xC0 | (c >> 6));
                out[n++] = (char)(0x80 | (c & 0x3F));
            } else {
                out[n++] = (char)(0xE0 | (c >> 12));
                out[n++] = (char)(0x80 | ((c >> 6) & 0x3F));
                out[n++] = (char)(0x80 | (c & 0x3F));
            }
        }
        out[n] = 0;
        return n != 0;
    }
    return false;
}

extern "C" bool port_session_player_gamertag(unsigned __int64 xuid, char *out, unsigned int size)
{
    if (!out || size == 0 || xuid == 0)
        return false;
    out[0] = 0;
    const s_life_cycle_globals *life_cycle = network_life_cycle_globals_get();
    if (!life_cycle->initialized)
        return false;
    return session_player_gamertag(life_cycle->manager.m_group_session, xuid, out, size) ||
           session_player_gamertag(life_cycle->manager.m_active_squad_session, xuid, out, size);
}

extern "C" bool port_session_has_virtual_bots(const void *network_session)
{
    if (!network_session)
        return false;
    const c_network_session *session = (const c_network_session *)network_session;
    const c_network_session_membership *membership = session->get_session_membership();
    if (!membership || !membership->has_membership())
        return false;
    return count_virtual_bot_peers(membership) > 0;
}

// Leaving a lobby the host filled with bots (issue #10): the leave hands the session to another peer, and a bot
// can't take it, so the host sat in the lobby trying each bot in turn. The bots go first; then the session passes
// to a real player if there is one, or simply closes.
extern "C" void port_bots_host_leaving(void *network_session)
{
    c_network_session *session = (c_network_session *)network_session;
    if (session && port_session_has_virtual_bots(session))
        remove_all_virtual_bot_peers(session);
}

extern "C" long port_squad_session_human_peer_count(void)
{
    long peer_count = 0;
    unsigned long peer_valid_mask = 0;
    const s_network_session_peer *peers = 0;
    if (!network_squad_session_get_membership(0, 0, 0, 0, &peer_count, &peer_valid_mask, &peers, 0, 0, 0) || !peers)
        return peer_count;
    long humans = 0;
    for (long p = 0; p < 16; p++) {
        if ((peer_valid_mask & (1ul << p)) && !port_is_virtual_bot_address(&peers[p].secure_address))
            humans++;
    }
    return humans;
}

// ---- A change of host with bots in the session ----
//
// A bot is a peer with no machine behind it: the host's game plays it. Before a matchmaking game the host looks
// for a better-placed machine and hands the session over. The old host waits for every peer to acknowledge that,
// and the new host asks every peer to check in with it (the old host last) and drops the ones that do not. A bot
// can do neither. The old host sat out its timeout for them, the new host waited longer for them than the old
// host waits for the new one, the old host took the session back, and the group fell apart: about 25 seconds of
// nothing, then one player back in the lobby and the other in an empty match that ended at once.
//
// In a matchmaking group that is choosing its host, the bots now count as having answered on both machines and
// stay in the session; the new host plays them from then on. Hosting is only offered to a game that does this,
// which it says with the network version its peer carries in the membership (nothing else reads that number;
// retail TU2 games report 12070, this port one more: TU0 builds of this port reported 11856). Anywhere else (a Custom Games lobby, a game in progress) a session with bots keeps
// its host: c_network_session::host_delegate_host.

static const long k_peer_network_version_bots_follow_host = 12071;

extern "C" long port_local_peer_network_version(void)
{
    return k_peer_network_version_bots_follow_host;
}

extern "C" bool port_peer_keeps_bots_as_host(const void *network_session, long peer_index)
{
    if (!network_session || peer_index < 0 || peer_index >= 16)
        return false;
    const c_network_session_membership *membership = ((const c_network_session *)network_session)->get_session_membership();
    if (!membership || !membership->has_membership() || !membership->is_peer_valid(peer_index))
        return false;
    return membership->get_peer(peer_index)->peer_version >= k_peer_network_version_bots_follow_host;
}

extern "C" unsigned long port_virtual_bot_peer_mask(const void *network_session)
{
    unsigned long mask = 0;
    if (!network_session)
        return 0;
    const c_network_session_membership *membership = ((const c_network_session *)network_session)->get_session_membership();
    if (!membership || !membership->has_membership())
        return 0;
    for (long p = membership->get_first_peer(); p != -1; p = membership->get_next_peer(p)) {
        if (port_is_virtual_bot_address(&membership->get_peer(p)->secure_address))
            mask |= 1ul << p;
    }
    return mask;
}

extern "C" bool port_bots_follow_host_change(const void *network_session)
{
    if (!port_session_has_virtual_bots(network_session))
        return false;
    c_network_session *session = (c_network_session *)network_session;
    if (session->m_session_type != _network_session_type_group)
        return false;
    c_network_session_parameters *params = session->get_session_parameters();
    return params && params->m_parameters.session_mode.get() == _network_session_mode_setup;
}

extern "C" void port_bots_note_host_change(const void *network_session, unsigned long bot_peer_mask)
{
    (void)network_session;
    if (bot_log_enabled()) {
        char line[96];
        csnzprintf(line, sizeof(line), "mp-bots: this game is the new host; its bots stay (peers %04lx)\n", bot_peer_mask);
        bot_log(line);
    }
}

extern "C" void port_bots_make_room_for_join(void *network_session, long incoming_players)
{
    if (!network_session || incoming_players <= 0)
        return;
    c_network_session *session = (c_network_session *)network_session;
    if (!session->is_host() || !session->established())
        return;
    const c_network_session_membership *membership = session->get_session_membership();
    if (!membership || !membership->has_membership())
        return;

    long max_players = 16;
    if (session->m_session_type == _network_session_type_group) {
        const c_hopper_configuration *hopper = multiplayer_game_hoppers_get_current_hopper_configuration();
        if (hopper)
            max_players = hopper->get_maximum_player_count();
    } else {
        long pub_priv = membership->m_current_membership.public_slot_count + membership->m_current_membership.private_slot_count;
        if (pub_priv > 0 && pub_priv <= 16)
            max_players = pub_priv;
    }

    // Drop virtual bots until the incoming human party fits cleanly (and always leave room for humans over bots).
    while ((membership->get_player_count() + incoming_players > max_players ||
            membership->get_peer_count() + 1 > 16) &&
           count_virtual_bot_peers(membership) > 0)
    {
        if (!remove_one_virtual_bot_peer(session))
            break;
    }
}

extern "C" void port_bots_session_idle(void *network_session)
{
    if (!network_session)
        return;
    c_network_session *session = (c_network_session *)network_session;
    if (!session->is_host() || !session->established())
        return;

    const c_network_session_membership *roster = session->get_session_membership();
    if (!roster || !roster->has_membership() || (unsigned long)roster->local_peer_index() >= 16 ||
        !roster->is_peer_valid(roster->local_peer_index()))
        return;

    // 1. Always keep virtual bot peer properties (map status, connectivity, arbitration flags) synced to host.
    sync_virtual_bot_peer_properties(session);
    bot_profiles_session_update(session); // and each bot's own statistics (mp_bots_profiles.inl)

    // 2. Matchmaking group session: if player switched Bot Backfill to Humans Only while gathering, drop bots.
    if (session->m_session_type == _network_session_type_group) {
        c_network_session_parameters *params = session->get_session_parameters();
        if (params && params->m_parameters.session_mode.get() == _network_session_mode_matchmaking_gathering) {
            const c_network_session_membership *membership = session->get_session_membership();
            if (port_config_bot_backfill() == 2 ||
                (membership && membership->has_membership() && lobby_has_other_port_player(membership) == 1))
                remove_all_virtual_bot_peers(session);
            if (membership && membership->has_membership())
                report_lobby_bots(session, membership);
        }
        return;
    }

    // 3. Squad session: manage Custom Games bots (Start Menu > Settings > Network > Custom Game Bots).
    if (session->m_session_type == _network_session_type_squad) {
        c_network_session_parameters *params = session->get_session_parameters();
        if (!params || !params->m_parameters.session_mode.get_allowed())
            return;
        long mode = params->m_parameters.session_mode.get();
        // Only modify roster while sitting idle in pre-game lobby (mode == 1).
        if (mode != _network_session_mode_idle)
            return;

        unsigned long now_ms = bot_time_ms();
        if (now_ms - g_last_custom_sync_ms < 250)
            return;
        g_last_custom_sync_ms = now_ms;

        // Unpublished parameters during a lobby transition do not mean the player left.
        if (!params->m_parameters.ui_game_mode.get_allowed())
            return;
        const e_gui_game_mode *ui_mode = params->m_parameters.ui_game_mode.get();
        if (!ui_mode)
            return;

        const c_network_session_membership *membership = session->get_session_membership();
        int cur_bots = count_virtual_bot_peers(membership);

        if (*ui_mode != _gui_game_mode_multiplayer) {
            // Left Custom Games (e.g. switched to Matchmaking, Campaign, Forge, or Theater): remove Custom Games bots!
            if (cur_bots > 0)
                remove_all_virtual_bot_peers(session);
            return;
        }

        int desired_bots = port_config_custom_bots();
        // The UI can already say Custom Games while the new session's rules are
        // still unavailable. Never balance against a previous screen's variant.
        const c_game_variant *variant = params->m_parameters.game_variant.get_allowed()
            ? params->m_parameters.game_variant.get() : 0;
        // cross-play: no bots in a lobby with another port's player (none added while it is not known yet). A Local
        // lobby has nobody else in it, so there is nothing to ask.
        const int other_port = session->m_session_class == _network_session_class_offline
            ? 0 : lobby_has_other_port_player(membership);
        if (other_port == 1)
            desired_bots = 0;
        else if (other_port == -1 && desired_bots > cur_bots)
            desired_bots = cur_bots;
        int humans = count_human_players(membership);
        if (desired_bots && (!variant || variant->engine_type <= _game_engine_type_none ||
            variant->engine_type >= k_game_engine_type_count || !humans))
            return;
        long slots = membership->m_current_membership.public_slot_count +
                     membership->m_current_membership.private_slot_count;
        desired_bots = port_custom_bot_target(desired_bots, slots, humans);

        if (cur_bots < desired_bots)
            add_virtual_bot_peer(session, 0, true);
        else if (cur_bots > desired_bots)
            remove_one_virtual_bot_peer(session);
        else if (cur_bots)
            balance_custom_bot_teams(session, variant); // the lobby has all its bots: keep the teams even

        // For the simulation director: when the Custom Games lobby was last seen, and since when it has had all
        // of its bots.
        unsigned long wall_ms = GetTickCount() | 1;
        g_sim_lobby_seen_ms = wall_ms;
        if (cur_bots != desired_bots || g_sim_lobby_full_since_ms == 0)
            g_sim_lobby_full_since_ms = wall_ms;
    }
}

static const c_network_session_membership *matchmaking_fill_candidates(c_network_session *group,
    const c_hopper_configuration *hopper)
{
    if (!hopper || !group || !group->is_host() || !group->established())
        return 0;
    const c_network_session_membership *membership = group->get_session_membership();
    if (!membership || !membership->has_membership() || !membership->all_peers_established() ||
        membership->get_peer_count() >= 16)
        return 0;
    long target = compute_matchmaking_target_players(hopper, count_human_players(membership));
    return membership->get_player_count() < target ? membership : 0;
}

extern "C" bool port_bots_matchmaking_fill_pending(void *group_session)
{
    if (!port_matchmaking_within_fill_window(port_config_bot_backfill(), port_matchmaking_search_elapsed_ms()))
        return false;
    const c_network_session_membership *membership = matchmaking_fill_candidates(
        (c_network_session *)group_session, multiplayer_game_hoppers_get_current_hopper_configuration());
    // A pending cross-play lookup may finish during the grace period. A known
    // mixed lobby must follow the human-only playlist rules immediately.
    return membership && lobby_has_other_port_player(membership) != 1;
}

static void matchmaking_fill(c_network_session *group, long elapsed_ms, bool finding)
{
    if (!group || !group->is_host() || !group->established())
        return;
    const int backfill = port_config_bot_backfill();
    if (backfill == 2) {
        if (!finding)
            remove_all_virtual_bot_peers(group);
        return;
    }
    const c_hopper_configuration *hopper = multiplayer_game_hoppers_get_current_hopper_configuration();
    const c_network_session_membership *membership = matchmaking_fill_candidates(group, hopper);
    if (!membership)
        return;
    const int bots = count_virtual_bot_peers(membership);
    if (!port_matchmaking_backfill_due(backfill, finding, bots != 0, elapsed_ms))
        return;

    const int other_port = lobby_has_other_port_player(membership);
    if (other_port != 0) {
        if (other_port == 1 && bots)
            remove_all_virtual_bot_peers(group);
        return;
    }
    const unsigned long now_ms = bot_time_ms();
    if (now_ms - g_last_backfill_add_ms < (finding ? 600ul : 750ul))
        return;
    g_last_backfill_add_ms = now_ms;
    if (!bots)
        g_bot_generation = (unsigned char)((g_bot_generation % 250) + 1);

    // The retail validator rejects a singleton in a big-squads-only search.
    // Add the complete opposing party before the next validation, using the
    // size of the actual party, not the total number of humans in the lobby.
    long party_size = MAX(1L, hopper->get_minimum_party_size());
    if (hopper->get_hopper_type() == 3) {
        s_network_session_matchmaking_composition composition;
        if (network_session_build_matchmaking_composition(group, &composition) !=
            _network_session_matchmaking_composition_build_result_success)
            return;
        if (composition.big_squad_count > 0 && composition.big_squad_count < hopper->get_team_count())
            for (long i = 0; i < composition.party_count; ++i)
                party_size = MAX(party_size, composition.parties[i].player_count);
    }
    if (party_size == 1) {
        add_virtual_bot_peer(group, 0, false);
        return;
    }
    if (party_size > hopper->get_maximum_party_size() ||
        party_size > hopper->get_maximum_player_count() - membership->get_player_count() ||
        party_size > 16 - membership->get_peer_count())
        return;

    unsigned long original_peers = 0;
    for (long p = membership->get_first_peer(); p != -1; p = membership->get_next_peer(p))
        original_peers |= 1ul << p;
    const unsigned __int64 party = 0xB075483300000000ULL | bot_rand();
    for (long i = 0; i < party_size; ++i) {
        if (!add_virtual_bot_peer(group, party, false)) {
            // Never leave half a party for the next composition check.
            for (long p = 0; p < 16; ++p)
                if (!(original_peers & (1ul << p)) && membership->is_peer_valid(p) &&
                    port_is_virtual_bot_address(membership->get_peer_address(p)))
                    group->get_session_membership_for_update()->remove_peer(p);
            sync_virtual_bot_peer_properties(group);
            break;
        }
    }
}

extern "C" void port_bots_matchmaking_find_update(void *group_session, void *squad_session, long elapsed_ms)
{
    c_network_session *squad = (c_network_session *)squad_session;
    if (squad && squad->is_host())
        matchmaking_fill((c_network_session *)group_session, elapsed_ms, true);
}

extern "C" void port_bots_matchmaking_assemble_update(void *group_session, long elapsed_ms)
{
    matchmaking_fill((c_network_session *)group_session, elapsed_ms, false);
}

// ============================================================================================================
// Part C: In-Game 30 Hz Bot AI Action Generation
// ============================================================================================================

extern "C" bool port_bot_sim_enabled(void)
{
    return bot_sim_enabled();
}

// The simulation director. From the main menu it opens the Custom Games lobby (the same call the menu entry
// makes); once the lobby has had its bots for a few seconds it starts the countdown (the same call Start Game
// makes). After a match the game returns to the lobby and the next match starts the same way.
extern "C" void port_bot_sim_director_tick(void)
{
    if (!bot_sim_enabled())
        return;
    static unsigned long first_ms = 0;
    static unsigned long last_ms = 0;
    static unsigned long last_open_ms = 0;
    unsigned long now_ms = GetTickCount() | 1;
    if (first_ms == 0)
        first_ms = now_ms;
    if (now_ms - last_ms < 1000)
        return;
    last_ms = now_ms;
    static bool journey_rejected = false;
    if (journey_rejected)
        return;
    static bool setup_applied = false;
    static int match_number = 0;
    if (game_in_progress() && !game_is_ui_shell()) {
        if (setup_applied)
            match_number++;
        setup_applied = false; // in a match: the next visit to the lobby sets up the next one
    }
    if (!game_in_progress() || !game_is_ui_shell() || now_ms - first_ms < 6000)
        return; // loading, in a match, or the menus are not up yet

    // HALO3_BOT_SIM_MM=<playlist id, or 1 for the one the lobby opens on>: Matchmaking instead of Custom Games. Opens
    // the Matchmaking lobby and starts the search, and again whenever the game has been back in the menus a while
    // (the search itself, once running, restarts on its own). For testing matchmaking against a local server.
    {
        static int mm_id = -1;
        if (mm_id == -1) {
            const char *mm = getenv("HALO3_BOT_SIM_MM");
            mm_id = 0;
            for (; mm && *mm >= '0' && *mm <= '9'; mm++)
                mm_id = mm_id * 10 + (*mm - '0');
        }
        if (mm_id > 0) {
            static unsigned long mm_open_ms = 0;
            static int mm_stage = 0;
            char line[128];
            if (mm_stage == 0) {
                bool ok = gui_pregame_setup_manager_initialize_squad_for_mode(_gui_game_mode_matchmaking);
                csnzprintf(line, sizeof(line), "botsim D ev=open_matchmaking ok=%d\n", ok ? 1 : 0);
                port_write_error(line);
                mm_open_ms = now_ms;
                mm_stage = 1;
            } else if (mm_stage == 1 && now_ms - mm_open_ms > 12000) {
                bool set = (mm_id > 1) ? user_interface_matchmaking_set_hopper((short)mm_id) : true;
                csnzprintf(line, sizeof(line), "botsim D ev=set_playlist id=%d ok=%d\n", mm_id, set ? 1 : 0);
                port_write_error(line);
                mm_open_ms = now_ms;
                mm_stage = 2;
            } else if (mm_stage == 2 && now_ms - mm_open_ms > 4000) {
                bool ok = user_interface_squad_start_countdown_timer(_controller_index0, 6, 4);
                csnzprintf(line, sizeof(line), "botsim D ev=start_search ok=%d\n", ok ? 1 : 0);
                port_write_error(line);
                mm_open_ms = now_ms;
                if (ok)
                    mm_stage = 3;
            }
            return;
        }
    }

    bool in_lobby = (g_sim_lobby_seen_ms != 0 && now_ms - g_sim_lobby_seen_ms < 3000);
    if (!in_lobby) {
        g_sim_lobby_full_since_ms = 0;
        if (last_open_ms == 0 || now_ms - last_open_ms > 8000) {
            last_open_ms = now_ms;
            bool ok = gui_pregame_setup_manager_initialize_squad_for_mode(_gui_game_mode_multiplayer);
            port_write_error(ok ? "botsim D ev=open_lobby ok=1\n" : "botsim D ev=open_lobby ok=0\n");
        }
        return;
    }
    // Before the first countdown of each visit to the lobby: the game type and map this run asked for.
    //   HALO3_BOT_SIM_TEAMS=1        team game (the lobby's game type with teams switched on)
    //   HALO3_BOT_SIM_MAPS=30,320    map ids, one per match in turn (30 Last Resort, 300 Construct, 310 High
    //                                Ground, 320 Guardian, 330 Isolation, 340 Valhalla, 350 Epitaph, 360 Snowbound,
    //                                380 Narrows, 390 The Pit, 400 Sandtrap, 410 Standoff)
    if (!setup_applied && g_sim_lobby_full_since_ms != 0 && now_ms - g_sim_lobby_full_since_ms > 3000) {
        setup_applied = true;
        char line[128];
        const char *teams = getenv("HALO3_BOT_SIM_TEAMS");
        // HALO3_BOT_SIM_ENGINE=<n>: the game type, as the game's own default variant of it (1 Capture the Flag,
        // 2 Slayer, 3 Oddball, 4 King of the Hill, 6 VIP, 7 Juggernaut, 8 Territories, 9 Assault, 10 Infection).
        int engine_id = 0;
        for (const char *e = getenv("HALO3_BOT_SIM_ENGINE"); e && *e >= '0' && *e <= '9'; e++)
            engine_id = engine_id * 10 + (*e - '0');
        const c_game_variant *current = user_interface_game_settings_get_game_variant();
        if (engine_id > 0 && engine_id < k_game_engine_type_count && engine_id != _game_engine_sandbox) {
            static c_game_variant variant;
            game_engine_variant_initialize_default(&variant, engine_id);
            if (teams && teams[0] && variant.has_teams() != (teams[0] != '0'))
                variant.m_variant_storage[0x100 + sizeof(void *) - 4] ^= 1;
            // HALO3_BOT_SIM_WEAPON=<n>[,<m>]: what everyone starts with, as numbers in the game's own list of
            // starting weapons (the list the custom game menu shows); m = -1 for no second weapon. For matches
            // that test one weapon, such as everyone on swords.
            if (const char *w = getenv("HALO3_BOT_SIM_WEAPON")) {
                int picks[2] = { -2, -2 };
                for (int k = 0; k < 2 && *w; k++) {
                    bool minus = (*w == '-');
                    if (minus)
                        w++;
                    int v = 0;
                    while (*w >= '0' && *w <= '9')
                        v = v * 10 + (*w++ - '0');
                    picks[k] = minus ? -v : v;
                    if (*w == ',')
                        w++;
                }
                c_player_trait_weapons *start = (c_player_trait_weapons *)&variant.m_variant_storage[0x100 + sizeof(void *) - 4 + 0x38];
                start->set_initial_primary_weapon_absolute_index((char)picks[0], true);
                start->set_initial_secondary_weapon_absolute_index((char)picks[1], true);
            }
            bool ok = user_interface_squad_set_game_variant_with_verify(&variant);
            csnzprintf(line, sizeof(line), "botsim D ev=set_engine engine=%d teams=%d ok=%d\n", engine_id,
                variant.has_teams() ? 1 : 0, ok ? 1 : 0);
            port_write_error(line);
        } else if (teams && teams[0] && current) {
            static c_game_variant variant;
            game_variant_set_from(&variant, current);
            bool want_teams = (teams[0] != '0');
            if (variant.has_teams() != want_teams) {
                variant.m_variant_storage[0x100 + sizeof(void *) - 4] ^= 1;
                bool ok = user_interface_squad_set_game_variant_with_verify(&variant);
                csnzprintf(line, sizeof(line), "botsim D ev=set_teams teams=%d ok=%d\n", want_teams ? 1 : 0, ok ? 1 : 0);
                port_write_error(line);
            }
        }
        const char *maps = getenv("HALO3_BOT_SIM_MAPS");
        if (maps && maps[0]) {
            int ids[16];
            int count = 0;
            for (const char *c = maps; *c && count < 16;) {
                int id = 0;
                while (*c >= '0' && *c <= '9')
                    id = id * 10 + (*c++ - '0');
                if (id > 0)
                    ids[count++] = id;
                while (*c && (*c < '0' || *c > '9'))
                    c++;
            }
            if (count > 0) {
                int id = ids[match_number % count];
                static c_map_variant map_variant;
                map_variant.create_default((e_map_id)id);
                bool ok = user_interface_squad_set_map_variant_with_verify(
                    (s_user_interface_session_privacy_request *)&map_variant);
                csnzprintf(line, sizeof(line), "botsim D ev=set_map map=%d ok=%d\n", id, ok ? 1 : 0);
                port_write_error(line);
                if (!ok && sim_journey_enabled()) {
                    // A failed map selection leaves the lobby on its default
                    // level. Do not run a destination test against that map.
                    journey_rejected = true;
                    g_sim_lobby_full_since_ms = 0;
                    return;
                }
            }
        }
        g_sim_lobby_full_since_ms = now_ms; // time for the map to load before the countdown
        return;
    }
    if (setup_applied && g_sim_lobby_full_since_ms != 0 && now_ms - g_sim_lobby_full_since_ms > 7000) {
        if (user_interface_squad_start_countdown_timer(_controller_index0, 6, 4))
            port_write_error("botsim D ev=countdown\n");
    }
}

namespace {

static long g_shared_tick = -1;
static bool g_sim_round_seen = false;
static bool g_sim_round_over_logged = false;

// Work shared by every bot, done once per tick by whichever bot runs first: the waypoint graph, where the
// fighting is, live explosives, and the simulation log's match-level lines.
#include "mp_bots_reflex.inl"
#include "mp_bots_game.inl"
// What a bot has been told by a teammate (mp_bots_orders.inl, below), as the vehicles and the coach ask it.
static bool bot_order_holds(int abs);
static bool bot_order_driver_expected(int abs, long vehicle);
static bool bot_order_wait_for_issuer(int abs, long vehicle);
static bool bot_order_wants_out(int abs, long vehicle, int role);
#include "mp_bots_vehicles.inl"
#include "mp_bots_terrain.inl"
#include "mp_bots_threat.inl"
#include "mp_bots_combat.inl"
#include "mp_bots_control.inl"
#include "mp_bots_plan.inl"
static void director_observe(int self, int other, const real_point3d &pos, long tick, int source);
#include "mp_bots_picture.inl"
#include "mp_bots_obj.inl"
#include "mp_bots_lifts.inl"
#include "mp_bots_gaze.inl"
#include "mp_bots_cover.inl"
#include "mp_bots_intent.inl"

// A team's score in the game being played (flags taken, bombs set off, seconds in the hill).
static long bot_team_score(int team)
{
    c_game_statborg *stats = game_engine_get_statborg();
    if (!stats || team < 0 || team >= 8)
        return 0;
    const s_statborg_team &t = stats->teams[team];
    return t.round_locked ? (long)t.total : (long)t.total + (long)t.pending;
}

// Sanity check the cached floor against actual feet once players have spawned.
// Require a majority near discarded nodes on two separate samples. A jump,
// vehicle ride or one player on a prop must not invalidate the whole graph.
static void nav_check_spawn_floor(long now)
{
    if (!g_map_memory.from_file || g_map_memory.floor_checked || now < g_map_memory.floor_check_tick ||
        bot_nav_bake_enabled() || !g_nav.surveyed)
        return;
    g_map_memory.floor_check_tick = now + 30;
    int supported = 0, missing = 0;
    for (const auto &p : g_obj_players) {
        if (!p.present || !p.alive)
            continue;
        const auto *u = (const unit_datum *)object_try_and_get_unsafe_and_verify_type(p.unit, _object_mask_unit);
        if (!u || u->object.parent_object_index != NONE)
            continue;
        bool live = false, dead = false;
        for (int i = 0; i < g_nav.count && !live; ++i) {
            const auto &wp = g_nav.nodes[i];
            if (fabsf(wp.pos.z - p.pos.z) > 0.85f)
                continue;
            float dx = wp.pos.x - p.pos.x, dy = wp.pos.y - p.pos.y;
            if (dx * dx + dy * dy > 4.0f)
                continue;
            if (wp.kind == 5)
                dead = true;
            else
                live = true;
        }
        supported += live;
        missing += dead && !live;
    }
    if (supported >= 2 && supported >= missing)
        g_map_memory.floor_checked = true;
    if (missing < 2 || missing <= supported) {
        g_map_memory.floor_misses = 0;
        return;
    }
    if (++g_map_memory.floor_misses >= 2) {
        g_map_force_survey = true;
        g_map_memory.dirty = false;
        tele_event(now, -1, "resurvey", missing, supported);
    }
}

#include "mp_bots_spawn_runtime.inl"
#include "mp_bots_spatial.inl"
#include "mp_bots_tactical.inl"
static int reason_mode();
#include "mp_bots_director.inl"
#include "mp_bots_orders.inl"
#include "mp_bots_reason.inl"
#include "mp_bots_horizon.inl"
#include "mp_bots_reason_live.inl"

static const float *director_heat(int self)
{
    return g_director.heat[self & 15];
}

static void bots_shared_tick(long now_tick, s_data_array *players)
{
    if (now_tick == g_shared_tick)
        return;
    bool restarted = (now_tick < g_shared_tick);
    g_shared_tick = now_tick;
    nav_ensure_built(now_tick);
    places_tick(now_tick);
    obj_update_roster(now_tick, players);
    if (bot_play_log_on() && !g_record_stopped)
        record_poll(now_tick);
    nav_check_spawn_floor(now_tick);
    {
        bool present[16], alive[16], is_bot[16];
        for (int p = 0; p < 16; p++) {
            present[p] = g_obj_players[p].present;
            alive[p] = g_obj_players[p].alive;
            is_bot[p] = g_obj_players[p].bot;
        }
        bot_char_people_tick(now_tick, present, alive, is_bot);
    }
    nav_bounds_tick();
    nav_lanes_tick(now_tick);
    if (bot_sim_enabled())
        sim_journey_profile();
    veh_scan(now_tick);
    veh_graph_tick(now_tick);
    nav_objects_tick(now_tick);
    nav_tmp_cuts_tick(now_tick);
    bot_portals_tick(now_tick);
    bot_train_tick(now_tick);
    spatial_tick(now_tick);
    spawn_audit_tick(now_tick,restarted);
    update_live_action_spots(now_tick);
    update_hazards(now_tick);
    danger_tick(now_tick);
    plan_scan_fights(now_tick);
    picture_shared_tick(now_tick);
    game_sense_tick(now_tick);
    game_world_tick(now_tick);
    bot_orders_tick(now_tick);
    reason_tick(now_tick, restarted || g_director_reset || g_director.engine!=g_game.engine);
    director_tick(now_tick);
    bot_control_tick(now_tick);
    game_world_log(now_tick);
    nav_objects_log(now_tick);
    surf_tick_log(now_tick);
    nav_health_log(now_tick);
    {
        static bool round_seen = false;
        bool playing = game_engine_in_round();
        if (restarted)
            round_seen = false;
        if (playing)
            round_seen = true;
        if (g_map_memory.active && g_map_memory.saved && g_map_memory.dirty &&
            ((!playing && round_seen) || (bot_sim_enabled() && now_tick - g_map_memory.saved_tick >= 1800)))
        {
            bot_map_memory_save(now_tick);
        }
    }

    if (!bot_tele_on())
        return;
    if (restarted) {
        g_sim_round_seen = false;
        g_sim_round_over_logged = false;
    }
    char line[192];
    bool in_round = game_engine_in_round();
    if (in_round && !g_sim_round_seen) {
        g_sim_round_seen = true;
        csnzprintf(line, sizeof(line), "botsim M t=%ld ev=start teams=%d ab=%d engine=%d map=%ld\n", now_tick,
            game_engine_has_teams() ? 1 : 0, bot_sim_ab_mask(),
            game_engine_globals ? (int)game_engine_globals->game_engine_index : -1, g_map_memory.map_id);
        bot_tele_out(line);
    }
    if (!in_round && g_sim_round_seen && !g_sim_round_over_logged) {
        g_sim_round_over_logged = true;
        csnzprintf(line, sizeof(line), "botsim M t=%ld ev=end\n", now_tick);
        bot_tele_out(line);
    }
    if ((now_tick % 300) == 0 || (!in_round && g_sim_round_over_logged && (now_tick % 30) == 0)) {
        c_data_iterator<player_datum> it;
        it.begin(players);
        while (it.next()) {
            player_datum *pl = it.get_datum();
            if (!pl || (pl->flags & 2) != 0)
                continue;
            long abs_index = it.get_index() & 0xFFFF;
            if (abs_index < 0 || abs_index >= 16)
                continue;
            // (kills= is what the game engine calls kills, which in some game types is the score; rk/rd/ra are the
            // kills, deaths and assists on the scoreboard.)
            c_game_statborg *sb = game_engine_get_statborg();
            csnzprintf(line, sizeof(line), "botsim K t=%ld p=%ld kills=%ld team=%ld tier=%d pos=%d nodes=%d score=%ld rk=%d rd=%d ra=%d human=%d\n",
                now_tick, abs_index, game_engine_get_player_kills(it.get_index()),
                (long)pl->configuration.host.team_index, g_brains[abs_index].skill_tier,
                (int)(g_brains[abs_index].positional * 100.0f), g_nav.count,
                game_engine_get_player_score(it.get_index(), true),
                sb ? (int)sb->get_player_stat(it.get_index(), _statborg_entry_kills) : -1,
                sb ? (int)sb->get_player_stat(it.get_index(), _statborg_entry_deaths) : -1,
                sb ? (int)sb->get_player_stat(it.get_index(), _statborg_entry_assists) : -1,
                g_obj_players[abs_index].bot ? 0 : 1);
            bot_tele_out(line);
        }
        // The score of the game itself (flags, bombs, time in the hill), by team.
        if (game_engine_has_teams() && game_engine_globals) {
            csnzprintf(line, sizeof(line), "botsim R t=%ld engine=%d s0=%ld s1=%ld\n", now_tick,
                (int)game_engine_globals->game_engine_index, bot_team_score(0), bot_team_score(1));
            bot_tele_out(line);
        }
        bot_play_log_flush();
    }
}

#include "mp_bots_shots.inl"
#include "mp_bots_telemetry.inl"

// ============================================================================================================
// Play recorder: the training beyond movement
// ============================================================================================================
// Everything the watched player does in a multiplayer match, and what was around them while they did it: their
// input every tick (where they look, move, fire, jump, crouch, melee, throw, reload, zoom, swap), their state (place,
// speed, shields, weapon, ammunition, grenades, vehicle), and ten times a second every other player (place, facing,
// shields, weapon, firing, in sight or not). Enabled by local training or Full recording permission.
// Written to bot_training/ in the data folder, at least one chunk a minute, read by
// port/tools/botsim/playrec.py. Nothing here changes how a bot plays: it is the material the bots' fighting is
// measured against and set from.

#pragma pack(push, 1)
struct s_rec_header {
    unsigned long magic;          // "BREC"
    unsigned short version;
    unsigned short header_size;
    long map_id;
    unsigned long layout;         // bot_map_layout_hash
    long engine;                  // game type
    long started;                 // unix time the recording of this match began
    unsigned short chunk;         // 0, 1, 2 ... through the match
    unsigned char team_game;
    unsigned char authority;      // hosted on this machine
    long first_tick;
    unsigned long bytes;          // of records after this header
    unsigned char self_abs;
    unsigned char sizes[5];       // bytes of a self, world, other, event and weapon record
    unsigned char shot_size;      // bytes of a shot record (type 5, mp_bots_shots.inl); 0 in files from before it
    unsigned char evidence_version; // writer capability, even when the tail is absent
};
struct s_rec_self {               // type 1: every tick the player is alive
    unsigned char type;
    unsigned char state;          // 1 on the ground, 2 in a vehicle, 4 crouched, 8 zoomed, 16 second weapon, 32 has
                                  // equipment, 64 something to pick up or use in reach
    unsigned short action_flags;  // the buttons, as the game sends them
    long tick;
    real_point3d pos;
    real_vector3d vel;
    float yaw, pitch;             // where the input faces
    signed char move_x, move_y;   // forward and left, -127..127
    unsigned char primary, secondary; // triggers, 0..255
    unsigned long flags;
    signed char zoom, grenade;
    signed char weapon_slots[2];
    unsigned char shield, body;   // 0..255
    unsigned short weapon_def, weapon2_def; // 0xFFFF none
    short rounds_loaded, rounds_reserve;
    unsigned char heat, age;
    signed char grenades[4];
    unsigned short vehicle_def;
    signed char seat;
    unsigned char team;
    short kills;
};
struct s_rec_world {              // type 2: ten times a second, followed by `count` others
    unsigned char type;
    unsigned char count;
    short pad;
    long tick;
};
struct s_rec_other {
    unsigned char abs;
    unsigned char state;          // 1 enemy, 2 in sight, 4 in a vehicle, 8 crouched, 16 firing, 32 zoomed, 64 a bot
    short pos[3];                 // 1/50 world unit
    signed char yaw, pitch;       // 128 steps a half turn
    unsigned char shield, body;
    unsigned short weapon_def;
    short kills;
};
struct s_rec_event {              // type 3
    unsigned char type;
    unsigned char kind;           // 1 spawned, 2 died (a: who by), 3 hurt (a: who by, amount: 255 = a full bar)
    signed char a;
    unsigned char amount;
    long tick;
    real_point3d pos;
};
struct s_rec_weapon {             // type 4: what a weapon number in this file stands for, from its tag
    unsigned char type;
    unsigned char zoom_levels;
    unsigned char melee_only;
    unsigned char pad;
    unsigned short def;
    short magazine_rounds;        // a full magazine (0: a weapon without one)
    short magazine_total;         // the most it carries
    short multiplayer_type;
    float rounds_per_second;      // first barrel, at full rate
    float zoom_max, autoaim_angle, autoaim_range, autoaim_falloff, magnetism_range, deviation_angle;
};
#pragma pack(pop)

static const unsigned long k_rec_magic = 0x43455242ul; // "BREC"
static const unsigned short k_rec_version = 1;
#define BOT_REC_BUFFER (512 * 1024)
#define BOT_REC_FLUSH_BYTES (384 * 1024)
#define BOT_REC_FLUSH_TICKS 1800

struct s_bot_recorder {
    bool active;                  // a match is being recorded
    bool can_share;               // Full permission held continuously since recording began
    unsigned consent_epoch;
    unsigned record_key[2];
    long next_marker_tick;
    long last_tick;
    long chunk_tick;              // when this chunk began
    s_rec_header header;
    unsigned long used;           // bytes of records in the buffer
    unsigned short weapons[64];   // already described in this chunk
    int weapon_count;
    long self_unit;
    float last_shield, last_body;
    bool alive;
    long files, bytes_written;
    bool failed;
};
static s_bot_recorder g_rec;
static unsigned char g_rec_buffer[sizeof(s_rec_header) + BOT_REC_BUFFER];

static void rec_put(const void *record, unsigned int size)
{
    if (g_rec.failed) return;
    if (size <= BOT_REC_BUFFER - g_rec.used) {
        memcpy(g_rec_buffer + sizeof(s_rec_header) + g_rec.used, record, size);
        g_rec.used += size;
    } else {
        // Some records have a variable tail. Losing even one write can make the rest ambiguous.
        g_rec.failed = true;
        PD_ADD(PM_RECORD_DROPS, 1);
        PD_EVENT(PD_CAPTURE, 9, g_rec.used, size, BOT_REC_BUFFER);
    }
}

static void rec_flush(void)
{
    if (!g_rec.active || g_rec.used == 0)
        return;
    // A broken base chain can never be uploaded. Keep the explicit trainer's local
    // recording limit independent of the maximum accepted by the Live worker.
    if (!g_rec.failed && g_rec.files >= 64 && !bot_trainer_enabled()) {
        g_rec.failed = true;
        PD_ADD(PM_RECORD_DROPS, 1);
        PD_EVENT(PD_CAPTURE, 10, g_rec.files, g_rec.used, 64);
    }
    if (g_rec.failed) {
        g_rec.used = 0;
        return;
    }
    g_rec.header.bytes = g_rec.used;
    memcpy(g_rec_buffer, &g_rec.header, sizeof(g_rec.header));
    char name[96];
    csnzprintf(name, sizeof(name), "bot_training/m%ld_%08lx_%03d.rec", g_rec.header.map_id,
        (unsigned long)g_rec.header.started, (int)g_rec.header.chunk);
    unsigned int status = port_storage_data_write(name, g_rec_buffer, (unsigned int)(sizeof(s_rec_header) + g_rec.used));
    if (status == 0) {
        g_rec.files++;
        g_rec.bytes_written += (long)g_rec.used;
        ++g_rec.header.chunk;
    } else {
        g_rec.failed = true;
        PD_ADD(PM_RECORD_DROPS, 1);
        PD_EVENT(PD_CAPTURE, 11, g_rec.header.chunk, status, g_rec.used);
        char line[160];
        csnzprintf(line, sizeof(line), "mp-bots: play recorder: could not write %s (error %u)\n", name, status);
        port_write_error(line);
    }
    g_rec.used = 0;
    g_rec.weapon_count = 0;
}

#include "mp_bots_evidence.inl"
#include "mp_bots_diagnostic.inl"

void rec_incident(long tick, long slot, const char *event, long a, long b)
{
    const bool capture = slot >= 0 && slot < 16 && g_rec.active && g_rec.header.authority &&
                         tick >= g_evidence.incident_tick[slot];
    if (!capture && !port_diag_enabled()) return;
    static const char *const labels[] = {"crossfail", "navstall", "crossfalse", "stuck", "intdrop",
        "planend", "legavoid", "coachpass", "pursuit", "press", "crossblock", "noroute"};
    for (int i = 0; i < (int)(sizeof(labels) / sizeof(labels[0])); ++i) {
        if (strcmp(event, labels[i]) != 0) continue;
        if (i <= 3 || i == 11) {
            PD_ADD(PM_BOT_FAILURES, 1);
            if (capture) diag_graph_snapshot(tick, slot, i);
            PD_EVENT(PD_FAILURE, 2 + i, slot, a, b);
        }
        if (!capture) return;
        g_evidence.incident_tick[slot] = tick + 30;
        hit_evidence::record(13, tick, -1, -1, hit_evidence::incident{(int)slot, i, (int)a, (int)b});
        break;
    }
}

static void rec_end(void)
{
    if (!g_rec.active)
        return;
    bot_shots_close_all(); // shots still out when the round ended go in its last file
    rec_flush();
    // Snapshot before optional tails. A failed tail leaves an intact baseline.
    const bool complete = g_rec.files > 0 && !g_rec.failed;
    const bool evidence = rec_evidence_flush();
    const bool graph = diag_graph_flush();
    if (graph) PD_EVENT(PD_CAPTURE, 6, g_bot_diag.meta.nodes, g_bot_diag.meta.choices, g_bot_diag.meta.discarded);
    if (complete) PD_ADD(PM_RECORD_COMPLETE, 1);
    if (g_rec.failed && complete) PD_EVENT(PD_CAPTURE, 12, g_rec.files, evidence, graph);
    PD_EVENT(PD_CAPTURE, 2, g_rec.failed, g_rec.files, evidence);
    PD_EVENT(PD_QUALITY, g_evidence.counts.written, g_evidence.counts.dropped,
             g_evidence.used, g_evidence.timeline_used);
    if (!evidence && (g_evidence.used || g_evidence.timeline_used)) PD_ADD(PM_RECORD_OMISSIONS, 1);
    if (bot_log_enabled()) {
        char line[160];
        csnzprintf(line, sizeof(line), "mp-bots: play recorder: map %ld baseline %s, %ld files, %ld KB\n",
            g_rec.header.map_id, complete ? "complete" : "incomplete", g_rec.files, g_rec.bytes_written / 1024);
        bot_log(line);
    }
    if (g_rec.files > 0) {
        bool is_trainer = bot_trainer_enabled();
        int duration_sec = (int)((g_rec.last_tick - g_rec.header.first_tick) / 30);
        PD_EVENT(PD_CAPTURE, 3, port_config_bot_telemetry(), duration_sec, bot_telemetry_min_seconds());
        if (complete && g_rec.files <= 64 && g_rec.can_share &&
            g_rec.consent_epoch == port_config_bot_telemetry_epoch() &&
            port_config_bot_telemetry() >= 2 && duration_sec >= bot_telemetry_min_seconds()) {
            port_live_bot_recording_upload(g_rec.header.map_id, g_rec.header.layout, g_rec.header.engine,
                g_rec.header.started, (int)g_rec.files, duration_sec, is_trainer ? 0 : 1, (evidence ? 1 : 0) | (graph ? 2 : 0));
        } else if (!is_trainer) {
            if (g_rec.can_share) PD_ADD(PM_RECORD_OMISSIONS, 1);
            for (long i = 0; i < g_rec.files && i < 64; i++) {
                char name[96];
                csnzprintf(name, sizeof(name), "bot_training/m%ld_%08lx_%03d.rec", g_rec.header.map_id,
                    (unsigned long)g_rec.header.started, (int)i);
                port_storage_data_remove(name);
            }
        }
    }
    g_rec.active = false;
}

static unsigned short rec_weapon(long weapon_index)
{
    weapon_datum *weapon = (weapon_index != NONE)
        ? (weapon_datum *)object_try_and_get_unsafe_and_verify_type(weapon_index, _object_mask_weapon) : 0;
    if (!weapon)
        return 0xFFFF;
    long def_index = ((const object_datum *)weapon)->definition_index;
    unsigned short def = (unsigned short)(def_index & 0xFFFF);
    for (int i = 0; i < g_rec.weapon_count; i++)
        if (g_rec.weapons[i] == def)
            return def;
    if (g_rec.weapon_count < 64) {
        const weapon_definition *wd = (const weapon_definition *)tag_get(0, def_index);
        if (wd) {
            g_rec.weapons[g_rec.weapon_count++] = def;
            s_rec_weapon w;
            memset(&w, 0, sizeof(w));
            w.type = 4;
            w.zoom_levels = (unsigned char)wd->zoom_level_count;
            w.melee_only = weapon_is_melee_only(weapon_index) ? 1 : 0;
            w.def = def;
            if (wd->magazines.count() > 0) {
                w.magazine_rounds = wd->magazines[0].rounds_loaded_maximum;
                w.magazine_total = wd->magazines[0].rounds_total_maximum;
            }
            w.multiplayer_type = wd->multiplayer_weapon_type;
            if (wd->barrel_count > 0 && wd->barrels)
                w.rounds_per_second = wd->barrels[0].rounds_per_second_upper;
            w.zoom_max = wd->zoom_magnification_maximum;
            w.autoaim_angle = wd->autoaim_angle;
            w.autoaim_range = wd->autoaim_range;
            w.autoaim_falloff = wd->autoaim_falloff_range;
            w.magnetism_range = wd->magnetism_range;
            w.deviation_angle = wd->deviation_angle;
            rec_put(&w, sizeof(w));
        }
    }
    return def;
}

static unsigned char rec_unit_byte(float v)
{
    return (unsigned char)(clampf(v, 0.0f, 1.0f) * 255.0f + 0.5f);
}

static long rec_held_weapon(const unit_datum *unit, int which)
{
    signed char slot = unit->unit.current_weapon_set.weapon_indices[which];
    return (slot >= 0 && slot < 4) ? unit->unit.weapon_object_indices[slot] : NONE;
}

// The shot counter's records (mp_bots_shots.inl), when a match is being recorded.
static void rec_shot_weapon(long weapon_index)
{
    if (g_rec.active)
        rec_weapon(weapon_index);
}

static void rec_shot_write(const s_rec_shot &rec)
{
    if (g_rec.active)
        rec_put(&rec, sizeof(rec));
}

static void rec_tick(const player_action *actions, unsigned long valid_mask, bool authority)
{
    // (Not a saved film being watched: that is not the player playing.)
    const bool sharing = port_config_bot_telemetry() >= 2;
    if (g_rec.active && (!sharing || g_rec.consent_epoch != port_config_bot_telemetry_epoch())) g_rec.can_share = false;
    bool want_rec = bot_trainer_enabled() || sharing;
    bool playing = want_rec && !game_is_ui_shell() && tls_game_globals()->options.game_playback == 0 &&
        game_engine_running() && game_engine_in_round() &&
        game_engine_globals && player_mapping_globals;
    long now_tick = playing ? game_time_get() : 0;
    if (!playing || (g_rec.active && now_tick < g_rec.last_tick)) {
        rec_end();
        if (!playing)
            return;
    }
    if (now_tick == g_rec.last_tick && g_rec.active)
        return;

    // The player at this machine.
    long self_handle = NONE;
    for (int u = 0; u < 4 && self_handle == NONE; u++)
        self_handle = player_mapping_globals->player_indices[u];
    s_data_array *players = tls_player_data();
    long self_abs = self_handle & 0xFFFF;
    if (self_handle == NONE || self_abs >= 16 || !players || !players->data)
        return;
    player_datum *me = (player_datum *)datum_try_and_get_absolute(players, self_abs);
    if (!me || (me->flags & 2) != 0)
        return;

    if (!g_rec.active) {
        memset(&g_rec, 0, sizeof(g_rec));
        const c_map_variant *variant = &game_engine_globals->map_info;
        ++g_diagnostic_epoch;
        memset(&g_evidence, 0, sizeof(g_evidence));
        g_rec.active = true;
        g_rec.can_share = sharing;
        g_rec.consent_epoch = port_config_bot_telemetry_epoch();
        diag_graph_begin(authority);
        g_rec.header.magic = k_rec_magic;
        g_rec.header.version = k_rec_version;
        g_rec.header.header_size = (unsigned short)sizeof(s_rec_header);
        g_rec.header.map_id = variant->map_id;
        g_rec.header.layout = bot_map_layout_hash(variant);
        g_rec.header.engine = game_engine_globals->game_engine_index;
        g_rec.header.started = (long)_time64(0);
        g_rec.header.team_game = game_engine_has_teams() ? 1 : 0;
        g_rec.header.authority = authority ? 1 : 0;
        g_rec.header.first_tick = now_tick;
        g_rec.header.self_abs = (unsigned char)self_abs;
        g_rec.header.sizes[0] = (unsigned char)sizeof(s_rec_self);
        g_rec.header.sizes[1] = (unsigned char)sizeof(s_rec_world);
        g_rec.header.sizes[2] = (unsigned char)sizeof(s_rec_other);
        g_rec.header.sizes[3] = (unsigned char)sizeof(s_rec_event);
        g_rec.header.sizes[4] = (unsigned char)sizeof(s_rec_weapon);
        g_rec.header.shot_size = (unsigned char)sizeof(s_rec_shot);
        g_rec.header.evidence_version = 1;
        if (port_diag_recording(g_rec.record_key, sharing, bot_trainer_enabled()))
            hit_evidence::record(19, now_tick, -1, -1, hit_evidence::recording_key{g_rec.record_key[0], g_rec.record_key[1]});
        g_rec.next_marker_tick = now_tick + 120;
        PD_ADD(PM_RECORD_ATTEMPTS, 1);
        PD_EVENT(PD_CAPTURE, 1, g_rec.header.map_id, g_rec.header.engine, authority);
        g_rec.chunk_tick = now_tick;
        g_rec.self_unit = NONE;
        if (bot_log_enabled())
            bot_log("mp-bots: play recorder: recording this match\n");
    }
    // A subsequent page must be able to prove which recording its rows belong to
    // even after the original start marker has rolled out of the bounded history.
    if (now_tick >= g_rec.next_marker_tick && !g_rec.failed &&
        (g_rec.record_key[0] || g_rec.record_key[1]) && port_diag_enabled() &&
        g_rec.consent_epoch == port_config_bot_telemetry_epoch()) {
        PD_EVENT(PD_CAPTURE, 8, g_rec.record_key[0], g_rec.record_key[1], 1);
        g_rec.next_marker_tick = now_tick + 120;
    }
    g_rec.last_tick = now_tick;

    unit_datum *my_unit = (me->unit_index != NONE)
        ? (unit_datum *)object_try_and_get_unsafe_and_verify_type(me->unit_index, _object_mask_unit) : 0;
    s_rec_event event;
    memset(&event, 0, sizeof(event));
    event.type = 3;
    event.tick = now_tick;
    event.a = -1;
    if (!my_unit) {
        if (g_rec.alive) {
            g_rec.alive = false;
            event.kind = 2;
            rec_put(&event, sizeof(event));
        }
    } else {
        real_point3d my_pos = my_unit->object.position;
        if (my_unit->object.parent_object_index != NONE)
            object_get_origin(me->unit_index, &my_pos);
        float shield = my_unit->object.shield_vitality, body = my_unit->object.body_vitality;
        if (!g_rec.alive || g_rec.self_unit != me->unit_index) {
            g_rec.alive = true;
            g_rec.self_unit = me->unit_index;
            g_rec.last_shield = shield;
            g_rec.last_body = body;
            event.kind = 1;
            event.pos = my_pos;
            rec_put(&event, sizeof(event));
        }
        float lost = (shield < g_rec.last_shield ? g_rec.last_shield - shield : 0.0f) +
            (body < g_rec.last_body ? g_rec.last_body - body : 0.0f);
        if (lost > 0.02f) {
            event.kind = 3;
            event.pos = my_pos;
            event.amount = rec_unit_byte(lost * 0.5f);
            if (my_unit->object.damage_owner.player_index != NONE)
                event.a = (signed char)(my_unit->object.damage_owner.player_index & 0xF);
            rec_put(&event, sizeof(event));
        }
        g_rec.last_shield = shield;
        g_rec.last_body = body;

        bool in_vehicle = (my_unit->object.parent_object_index != NONE && my_unit->unit.parent_seat_index != NONE);
        long weapon_index = rec_held_weapon(my_unit, 0), weapon2_index = rec_held_weapon(my_unit, 1);
        weapon_datum *weapon = (weapon_index != NONE)
            ? (weapon_datum *)object_try_and_get_unsafe_and_verify_type(weapon_index, _object_mask_weapon) : 0;

        s_rec_self self;
        memset(&self, 0, sizeof(self));
        self.type = 1;
        self.tick = now_tick;
        self.pos = my_pos;
        self.vel = my_unit->object.translational_velocity;
        real_point3d feet = { my_pos.x, my_pos.y, my_pos.z + 0.3f };
        real_vector3d under = { 0.0f, 0.0f, -0.6f };
        self.state = (unsigned char)((!in_vehicle && bot_ray_solid(feet, under, me->unit_index, 0) ? 1 : 0) |
            (in_vehicle ? 2 : 0) | (my_unit->unit.crouch_amount > 0.5f && !in_vehicle ? 4 : 0) |
            (my_unit->unit.zoom_level >= 0 ? 8 : 0) | (weapon2_index != NONE && weapon2_index != weapon_index ? 16 : 0) |
            (my_unit->unit.equipment_object_index != NONE ? 32 : 0));
        self.yaw = wrap_yaw(atan2f(my_unit->unit.aiming_vector.j, my_unit->unit.aiming_vector.i));
        {
            float horiz = sqrtf(my_unit->unit.aiming_vector.i * my_unit->unit.aiming_vector.i +
                my_unit->unit.aiming_vector.j * my_unit->unit.aiming_vector.j);
            self.pitch = atan2f(my_unit->unit.aiming_vector.k, horiz > 0.001f ? horiz : 0.001f);
        }
        self.primary = rec_unit_byte(my_unit->unit.primary_trigger);
        self.secondary = rec_unit_byte(my_unit->unit.secondary_trigger);
        if (actions && (valid_mask & (1ul << self_abs)) != 0) {
            // What the player asked for this tick, before the game acts on it.
            const player_action &a = actions[self_abs];
            self.action_flags = a.action_flags;
            self.yaw = a.facing.yaw;
            self.pitch = a.facing.pitch;
            self.move_x = (signed char)(clampf(a.move.x, -1.0f, 1.0f) * 127.0f);
            self.move_y = (signed char)(clampf(a.move.y, -1.0f, 1.0f) * 127.0f);
            self.primary = rec_unit_byte(a.primary);
            self.secondary = rec_unit_byte(a.secondary);
            self.flags = a.flags;
            self.zoom = (signed char)a.zoom;
            self.grenade = (signed char)a.grenade;
            if (a.action_context.interaction.object_index != NONE)
                self.state |= 64;
        } else {
            self.zoom = my_unit->unit.zoom_level;
            self.grenade = my_unit->unit.current_grenade_index;
        }
        self.weapon_slots[0] = my_unit->unit.current_weapon_set.weapon_indices[0];
        self.weapon_slots[1] = my_unit->unit.current_weapon_set.weapon_indices[1];
        self.shield = rec_unit_byte(shield);
        self.body = rec_unit_byte(body);
        self.weapon_def = rec_weapon(weapon_index);
        self.weapon2_def = (weapon2_index != weapon_index) ? rec_weapon(weapon2_index) : 0xFFFF;
        self.rounds_loaded = weapon ? weapon->magazines[0].rounds_loaded : 0;
        self.rounds_reserve = weapon ? weapon->magazines[0].rounds_inventory : 0;
        self.heat = weapon ? rec_unit_byte(weapon->heat) : 0;
        self.age = weapon ? rec_unit_byte(weapon->age) : 0;
        memcpy(self.grenades, my_unit->unit.grenade_counts, sizeof(self.grenades));
        self.vehicle_def = 0xFFFF;
        self.seat = -1;
        if (in_vehicle) {
            const object_datum *vehicle = (const object_datum *)object_try_and_get_unsafe_and_verify_type(
                my_unit->object.parent_object_index, _object_mask_unit);
            if (vehicle)
                self.vehicle_def = (unsigned short)(vehicle->definition_index & 0xFFFF);
            self.seat = (signed char)my_unit->unit.parent_seat_index;
        }
        self.team = (unsigned char)me->configuration.host.team_index;
        self.kills = (short)game_engine_get_player_kills(self_handle);
        rec_put(&self, sizeof(self));

        // Everyone else, ten times a second.
        if ((now_tick % 3) == 0) {
            real_point3d my_eye = my_pos;
            my_eye.z += 0.52f;
            bool team_game = game_engine_has_teams();
            s_rec_other others[16];
            int count = 0;
            c_data_iterator<player_datum> it;
            it.begin(players);
            while (it.next() && count < 16) {
                player_datum *pl = it.get_datum();
                long abs_index = it.get_index() & 0xFFFF;
                if (!pl || pl == me || (pl->flags & 2) != 0 || abs_index >= 16 || pl->unit_index == NONE)
                    continue;
                unit_datum *unit = (unit_datum *)object_try_and_get_unsafe_and_verify_type(pl->unit_index, _object_mask_unit);
                if (!unit)
                    continue;
                real_point3d pos = unit->object.position;
                bool riding = (unit->object.parent_object_index != NONE);
                if (riding)
                    object_get_origin(pl->unit_index, &pos);
                real_point3d eye = pos;
                eye.z += 0.52f;
                s_rec_other &o = others[count++];
                memset(&o, 0, sizeof(o));
                o.abs = (unsigned char)abs_index;
                o.state = (unsigned char)((is_enemy_player(me, pl, team_game) ? 1 : 0) |
                    (bot_has_los(my_eye, eye, me->unit_index, pl->unit_index) ? 2 : 0) | (riding ? 4 : 0) |
                    (unit->unit.crouch_amount > 0.5f && !riding ? 8 : 0) | (unit->unit.primary_trigger > 0.1f ? 16 : 0) |
                    (unit->unit.zoom_level >= 0 ? 32 : 0) | (port_is_virtual_bot_player_id(&pl->player_identifier) ? 64 : 0));
                if (authority && (o.state & 64) && now_tick % 150 == (abs_index % 16) * 3) {
                    const auto &brain = g_brains[abs_index];
                    const auto &task = brain.task;
                    const auto &v = unit->object.translational_velocity;
                    hit_evidence::record(12, now_tick, -1, -1, hit_evidence::decision{
                        (short)abs_index, (short)brain.mode, (short)task.kind, (short)task.weight,
                        (short)brain.target_player_index, (short)brain.route_goal_node, (short)brain.route_from_node,
                        (short)brain.route_step_node, (short)brain.route_idx, (short)brain.route_len,
                        (short)brain.skill_tier, (short)riding, {task.pos.x, task.pos.y, task.pos.z}, {v.i, v.j, v.k}});
                }
                o.pos[0] = (short)clampf(pos.x * 50.0f, -32767.0f, 32767.0f);
                o.pos[1] = (short)clampf(pos.y * 50.0f, -32767.0f, 32767.0f);
                o.pos[2] = (short)clampf(pos.z * 50.0f, -32767.0f, 32767.0f);
                // (Where they mean to aim: on some units the settled aiming vector is never brought up to date and
                // reads as straight down the x axis for the whole match.)
                const real_vector3d &aim = unit->unit.desired_aiming_vector;
                float horiz = sqrtf(aim.i * aim.i + aim.j * aim.j);
                o.yaw = (signed char)clampf(wrap_yaw(atan2f(aim.j, aim.i)) * (127.0f / k_pi), -127.0f, 127.0f);
                o.pitch = (signed char)clampf(atan2f(aim.k, horiz > 0.001f ? horiz : 0.001f) *
                    (127.0f / k_pi), -127.0f, 127.0f);
                o.shield = rec_unit_byte(unit->object.shield_vitality);
                o.body = rec_unit_byte(unit->object.body_vitality);
                o.weapon_def = rec_weapon(rec_held_weapon(unit, 0));
                o.kills = (short)game_engine_get_player_kills(it.get_index());
            }
            s_rec_world world;
            memset(&world, 0, sizeof(world));
            world.type = 2;
            world.count = (unsigned char)count;
            world.tick = now_tick;
            rec_put(&world, sizeof(world));
            rec_put(others, (unsigned int)(sizeof(s_rec_other) * count));
        }
    }

    if (g_rec.used >= BOT_REC_FLUSH_BYTES || now_tick - g_rec.chunk_tick >= BOT_REC_FLUSH_TICKS) {
        rec_flush();
        g_rec.chunk_tick = now_tick;
    }
}

// Who each bot in the match is (mp_bots_character.inl), into the recording once a minute and so into every file of
// it: two events a bot, in the place a position would be. Kind 4: a = the bot, amount = its kind + 16 x its approach
// (0 easing off, 1 as it comes, 2 leaning in), then bold, reach, patient. Kind 5: a = the bot, amount = its form
// (0..200 for -1..1), then team, objective, flank. Only the machine hosting the match has bots to describe.
static void rec_characters(bool authority)
{
    static long last_tick = -1000000;
    if (!authority || !g_rec.active)
        return;
    long now_tick = game_time_get();
    if (now_tick >= last_tick && now_tick - last_tick < 1800)
        return;
    last_tick = now_tick;
    for (int abs = 0; abs < 16; abs++) {
        const s_bot_character &c = g_char[abs];
        if (!c.set || !g_obj_players[abs].present || !g_obj_players[abs].bot || now_tick < c.last_tick ||
            now_tick - c.last_tick > 600)
            continue;
        s_rec_event event;
        memset(&event, 0, sizeof(event));
        event.type = 3;
        event.tick = now_tick;
        event.a = (signed char)abs;
        event.kind = 4;
        event.amount = (unsigned char)(c.archetype + 16 * (c.stance + 1));
        event.pos.x = c.lean.bold;
        event.pos.y = c.lean.reach;
        event.pos.z = c.lean.patient;
        rec_put(&event, sizeof(event));
        event.kind = 5;
        event.amount = (unsigned char)((c.form + 1.0f) * 100.0f);
        event.pos.x = c.lean.team;
        event.pos.y = c.lean.objective;
        event.pos.z = c.lean.flank;
        rec_put(&event, sizeof(event));
    }
}

} // namespace

// Called once a tick with every player's input for it, on the host and on a machine that joined.
extern "C" void port_bot_record_tick(const void *actions, unsigned long valid_mask, bool authority)
{
    rec_tick((const player_action *)actions, valid_mask, authority);
    bot_telemetry_tick((const player_action *)actions, valid_mask, authority);
    bot_shots_tick(authority);
    rec_characters(authority);
}

// Called by the game's damage code (objects/damage.cpp) when a player's numbered shot does damage to another
// player's body or vehicle. Counted only; the game is left as it is.
extern "C" void port_bot_shot_landed(long owner_player_index, long victim_player_index, short shot_id)
{
    bot_shot_landed(owner_player_index, victim_player_index, (unsigned short)shot_id);
    bot_char_note_hit((int)(owner_player_index & 0xFFFF), (int)(victim_player_index & 0xFFFF), game_time_get());
}

// The game's own aim assist, for a bot. Every player's shots are drawn a little toward an enemy the crosshair is
// near enough to (a few degrees, by weapon, inside the weapon's range): the game works it out for each person from
// where they are aiming and sends it along with their buttons. A bot's input had nothing there, so its shots flew
// dead straight where anyone else's would have been bent onto the target, and a bot that was aiming as well as a
// player hit a good deal less. This fills it in the way the game does for a player (aim_assist_compute_control),
// and only ever for an enemy player: a map's own creatures, which the game counts as enemies too, are left alone.
bool aim_assist_compute(const aim_assist_parameters *parameters, const real_point3d *point, const real_vector3d *direction,
    long object_index, e_game_team team, long flag, s_aim_assist_target *target);
bool unit_get_aim_assist_parameters(long unit_index, c_flags<e_aim_assist_flags, unsigned char, 2> flags,
    short zoom_level, aim_assist_parameters *parameters);

// Where a unit is in the world and how it is moving, and what it is riding in (NONE: nothing).
static void bot_unit_world(long unit_index, const unit_datum *unit, real_point3d *pos, real_vector3d *vel, long *vehicle_index)
{
    *pos = unit->object.position;
    *vel = unit->object.linear_velocity;
    *vehicle_index = NONE;
    if (unit->object.parent_object_index == NONE)
        return;
    object_get_origin(unit_index, pos);
    long root = object_get_ultimate_parent(unit_index);
    const object_datum *ro = (root != NONE && root != unit_index)
        ? (const object_datum *)object_try_and_get_unsafe_and_verify_type(root, 0xFFFFFFFFul) : 0;
    if (ro) {
        *vel = ro->linear_velocity;
        *vehicle_index = root;
    }
}

static void bot_aim_assist(long player_index, const player_datum *me, const real_euler_angles2d *facing, short zoom_level,
    long enemy_unit_index, s_aim_assist_targeting_result *out)
{
    aim_assist_targeting_clear(out);
    long aiming_unit = unit_get_aiming_unit_index(me->unit_index);
    if (aiming_unit == NONE || enemy_unit_index == NONE)
        return;
    c_flags<e_aim_assist_flags, unsigned char, 2> flags;
    flags.clear();
    flags.set(_aim_assist_multiplayer_bit, true);
    aim_assist_parameters parameters;
    if (!unit_get_aim_assist_parameters(aiming_unit, flags, zoom_level, &parameters))
        return;
    real_vector3d aiming;
    player_build_aiming_vector_from_facing(player_index, facing, &aiming);
    real_point3d camera;
    real_vector3d camera_forward;
    first_person_camera_deterministic(me->unit_index, &camera, &camera_forward);
    float along = ((parameters.position.x - camera.x) * aiming.i + (parameters.position.y - camera.y) * aiming.j +
        (parameters.position.z - camera.z) * aiming.k) * 0.9f;
    real_point3d aim_point = { camera.x + aiming.i * along, camera.y + aiming.j * along, camera.z + aiming.k * along };
    long source = object_accepted_local_physics_object_get(object_get_root_object(aiming_unit));
    s_aim_assist_target target;
    if (!aim_assist_compute(&parameters, &aim_point, &aiming, source, (e_game_team)unit_ignore_object_index_get(me->unit_index),
            (long)me->configuration.host.team_index, &target))
        return;
    if (target.friendly || (target.primary_score <= 0.0f && target.secondary_score <= 0.0f))
        return;
    const unit_datum *aimed = (const unit_datum *)object_try_and_get_unsafe_and_verify_type(target.object_index, _object_mask_unit);
    if (!aimed || (target.object_index != enemy_unit_index && aimed->unit.player_index == NONE))
        return;
    out->primary_autoaim_level = target.primary_score;
    out->secondary_autoaim_level = target.secondary_score;
    out->target_object_index = target.object_index;
    out->model_target = target.model_target;
    out->target_player_index = aimed->unit.player_index;
}

extern "C" bool port_bot_ai_generate_action(long player_absolute_index, void *out_player_action)
{
    if (player_absolute_index < 0 || player_absolute_index >= 16 || !out_player_action)
        return false;

    player_action *action = (player_action *)out_player_action;
    player_action_clear(action);
    if (game_is_ui_shell())
        return false; // the main menu's backdrop is a map with a player in it too: nothing to play there

    s_data_array *players = tls_player_data();
    if (!players || !players->data)
        return false;
    player_datum *me = (player_datum *)datum_try_and_get_absolute(players, player_absolute_index);
    if (!me || (me->flags & 2) != 0)
        return false;

    // Build full datum handle for engine APIs.
    long my_player_index = ((long)(unsigned short)me->identifier << 16) | (player_absolute_index & 0xFFFF);

    long now_tick = game_time_get();
    s_bot_brain &brain = g_brains[player_absolute_index];
    bots_shared_tick(now_tick, players);

    unit_datum *my_unit = (me->unit_index != NONE)
        ? (unit_datum *)object_try_and_get_unsafe_and_verify_type(me->unit_index, _object_mask_unit)
        : 0;
    // Who this bot is (mp_bots_character.inl): by its name, or by its seat for a stand-in.
    bot_char_ensure((int)player_absolute_index, port_is_virtual_bot_player_id(&me->player_identifier)
        ? (long)me->player_identifier.data[4] : 1000 + player_absolute_index, now_tick);
    if (!my_unit) {
        if (brain.alive) {
            brain.alive = false;
            long killer = (now_tick - brain.last_damage_tick <= 90) ? brain.last_attacker_abs : NONE;
            // (Killed outright, by a sword, a rocket or a head shot, the bot never had a tick alive and hurt to
            // note who did it. The body the game leaves behind still says.)
            if (me->dead_unit_index != NONE) {
                unit_datum *body = (unit_datum *)object_try_and_get_unsafe_and_verify_type(me->dead_unit_index, _object_mask_unit);
                if (body && body->object.damage_owner.player_index != NONE) {
                    long owner_abs = body->object.damage_owner.player_index & 0xFFFF;
                    player_datum *by = (owner_abs < 16) ? (player_datum *)datum_try_and_get_absolute(players, owner_abs) : 0;
                    if (by && by != me && (!game_engine_has_teams() ||
                        by->configuration.host.team_index != me->configuration.host.team_index))
                    {
                        killer = owner_abs;
                    }
                }
            }
            if (brain.travel_trace.active)
                travel_finish(brain, now_tick, player_absolute_index, "traveldeath");
            tele_event(now_tick, player_absolute_index, "death", killer, brain.mode);
            bot_char_note_death((int)player_absolute_index, killer != NONE ? (int)(killer & 15) : -1, now_tick);
            if (killer != NONE && g_obj_players[killer & 15].bot)
                bot_char_note_kill((int)(killer & 15), (int)player_absolute_index, now_tick);
            if (killer != NONE) {
                danger_note(bot_know_side(player_absolute_index), brain.last_pos, 1.0f);
                // ... and for itself: the same part of the map again is a way that is not working.
                int alike = bot_adapt_note_death((int)player_absolute_index, brain.last_pos, now_tick);
                if (alike > 0)
                    tele_event(now_tick, player_absolute_index, "adapt", alike, brain.mode);
            }
            // Nobody killed it and it had been in the air a second or more, well below where it left the ground:
            // it fell. Remember the place.
            if (killer == NONE && now_tick - brain.ground_tick > 30 && now_tick - brain.ground_tick < 300 &&
                brain.ground_pos.z - brain.last_pos.z > 2.5f)
            {
                float fx = brain.last_pos.x - brain.ground_pos.x, fy = brain.last_pos.y - brain.ground_pos.y;
                float fl = sqrtf(fx * fx + fy * fy);
                if (fl > 0.3f) {
                    int slot = g_nav.fall_count % 16;
                    g_nav.fall_pos[slot] = brain.ground_pos;
                    g_nav.fall_dx[slot] = fx / fl;
                    g_nav.fall_dy[slot] = fy / fl;
                    g_nav.fall_count++;
                    g_map_memory.dirty = true;
                    bot_telemetry_note_fall(brain.ground_pos);
                    auto &history=g_record_history[player_absolute_index & 15];
                    if (bot_play_log_on() && history.active && history.epoch==g_record_epoch &&
                        now_tick>history.last_tick && now_tick-history.last_tick<=3) {
                        // End marker only. No new movement sample exists after death.
                        auto end=history.ring[(history.next+90)%91];
                        end.tick=now_tick;
                        end.reasons=32;
                        end.bookmark=0;
                        end.state=0;
                        record_push(history,end,record_write);
                    }
                }
            }
            if (bot_tele_on()) {
                char line[224];
                csnzprintf(line, sizeof(line), "botsim F t=%ld p=%ld x=%d y=%d z=%d gx=%d gy=%d gz=%d air=%ld br=%d jr=%d jt=%ld k=%ld dr=%d nk=%d\n",
                    now_tick, player_absolute_index, (int)(brain.last_pos.x * 100.0f), (int)(brain.last_pos.y * 100.0f),
                    (int)(brain.last_pos.z * 100.0f), (int)(brain.ground_pos.x * 100.0f),
                    (int)(brain.ground_pos.y * 100.0f), (int)(brain.ground_pos.z * 100.0f),
                    now_tick - brain.ground_tick, brain.ground_branch, brain.last_jump_reason,
                    now_tick - brain.last_jump_tick, killer, (int)brain.dbg_ground_drop, (int)brain.dbg_ground_known);
                bot_tele_out(line);
            }
        }
        return false;
    }

    float dt = game_time_globals ? game_time_globals->tick_length : (1.0f / 30.0f);
    if (dt <= 0.001f || dt > 0.25f)
        dt = 1.0f / 30.0f;

    if (!brain.alive || brain.last_unit_index != me->unit_index || now_tick < brain.last_tick) {
        memset(&brain, 0, sizeof(brain));
        brain.alive = true;
        brain.last_unit_index = me->unit_index;
        brain.target_player_index = NONE;
        brain.recent_target_player_index = NONE;
        brain.last_attacker_abs = NONE;
        brain.hazard_object = NONE;
        brain.radar_player = NONE;
        brain.radar_ignore_player = NONE;
        brain.answered_until_tick = 0;
        brain.radar_node = -1;
        brain.goal_node = -1;
        brain.next_node = -1;
        brain.route_step_node = -1;
        brain.route_from_node = -1;
        brain.cover_node = -1;
        brain.hold_node = -1;
        brain.fight_spot_node = -1;
        brain.veh_want = NONE;
        brain.veh_in = NONE;
        brain.veh_shun = NONE;
        brain.veh_air_state = 0;
        brain.veh_air_tick = 0;
        brain.veh_air_goal_tick = 0;
        brain.veh_sec_cd_tick = 0;
        brain.veh_human_wait_tick = 0;
        brain.veh_board_start_tick = 0;
        brain.veh_board_grenades = 0;
        brain.veh_flip = NONE;
        brain.veh_goal_node = -1;
        brain.plan_player = -1;
        brain.plan_mate = -1;
        brain.plan_node = -1;
        brain.control_pad_idx = -1;
        brain.spawn_tick = now_tick;
        brain.regroup_until_tick = 0;
        brain.regroup_cd_tick = 0;
        brain.lane_node = -1;
        brain.lane_until_tick = 0;
        brain.juggle_drop_tick = 0;
        brain.juggle_next_tick = now_tick + 30;
        brain.juggle_regrab_until = 0;
        brain.oddball_drop_until = 0;
        brain.stuck_last_step = -1;
        for (int u = 0; u < 8; u++)
            brain.unreach_node[u] = -1;
        brain.last_damage_tick = now_tick - 100000;
        brain.retreat_started_tick = now_tick - 100000;
        brain.strafe_dir = (bot_rand() & 1) ? 1 : -1;
        brain.strafe_active = true;
        brain.strafe_style = (int)(bot_rand() % 3u);
        brain.stuck_check_pos = my_unit->object.position;
        brain.stuck_check_tick = now_tick;
        brain.tele_last_pos = my_unit->object.position;
        brain.last_shield = my_unit->object.shield_vitality;
        brain.last_body = my_unit->object.body_vitality;
        // Each bot keeps its own taste for taking and holding positions (0.25 roamer .. 0.9 position player).
        long style_seed = port_is_virtual_bot_player_id(&me->player_identifier)
            ? (long)me->player_identifier.data[4] : player_absolute_index;
        brain.positional = 0.25f + 0.65f * (float)((style_seed * 37 + 11) % 100) / 100.0f;
        brain.lone = (float)((style_seed * 53 + 29) % 100) / 100.0f;
        if (!bot_ab_off(player_absolute_index, k_bot_ab_character)) {
            // (Its character's, as they stand at the start of this life: mood moves them a little.)
            s_bot_temper born;
            bot_char_temper((int)player_absolute_index, &born);
            brain.positional = 0.575f + 0.325f * born.patient;
            brain.lone = 0.5f - 0.5f * born.team;
            // The way it moves in a fight is a habit: its own way two times in three.
            if (bot_rand_float() < 0.66f)
                brain.strafe_style = g_char[player_absolute_index & 15].strafe_habit;
        }
        g_bot_lives[player_absolute_index & 15]++;
        g_route_stamp[player_absolute_index & 15] = 0;
        // Initialize facing from current unit aiming vector.
        float fx = my_unit->unit.aiming_vector.i;
        float fy = my_unit->unit.aiming_vector.j;
        float fz = my_unit->unit.aiming_vector.k;
        float horiz = sqrtf(fx * fx + fy * fy);
        brain.yaw = (horiz > 0.001f) ? wrap_yaw(atan2f(fy, fx)) : 0.0f;
        brain.pitch = clampf(atan2f(fz, horiz > 0.001f ? horiz : 1.0f), -1.35f, 1.35f);
        brain.angles_initialized = true;
        if (bot_log_enabled()) {
            char line[128];
            csnzprintf(line, sizeof(line), "mp-bots: spawned slot=%ld unit=0x%08lx nav=%d\n",
                player_absolute_index, (unsigned long)me->unit_index, g_nav.count);
            bot_log(line);
        }
        tele_event(now_tick, player_absolute_index, "spawn", 0, 0);
        brain.still_tick = now_tick;
    }
    brain.last_tick = now_tick;
    brain.skill_tier = resolve_bot_skill_tier(player_absolute_index, me->player_identifier);
    // Its leanings as they stand this tick (all zero with the experiment off).
    bot_char_settle(g_char[player_absolute_index & 15], now_tick);
    g_char[player_absolute_index & 15].urgency = clampf(world_urgency(g_obj_players[player_absolute_index & 15].side), 0.0f, 1.0f);
    s_bot_temper temper;
    bot_char_temper((int)player_absolute_index, &temper);
    g_bot_weapon_taste = temper.reach;
    // Its tier's habits, bent a little its own way: how much it jumps and ducks in a fight, how free it is with
    // grenades. (What its hands can do, how fast it turns and reacts, is the tier's and nobody's to bend.)
    s_bot_skill_profile own_skill = k_skill_profiles[brain.skill_tier];
    own_skill.jump_combat_chance = clampf(own_skill.jump_combat_chance * (1.0f + 0.40f * temper.flair), 0.0f, 1.0f);
    own_skill.crouch_strafe_chance = clampf(own_skill.crouch_strafe_chance * (1.0f + 0.40f * temper.flair), 0.0f, 1.0f);
    own_skill.grenade_chance = clampf(own_skill.grenade_chance * (1.0f + 0.25f * temper.bold), 0.0f, 1.0f);
    const s_bot_skill_profile &skill = own_skill;

    real_point3d my_pos = my_unit->object.position;
    bool in_vehicle = (my_unit->object.parent_object_index != NONE && my_unit->unit.parent_seat_index != NONE);
    // (Riding in something, the unit's own position is measured from the seat: where it is in the world is asked for.)
    if (my_unit->object.parent_object_index != NONE)
        object_get_origin(me->unit_index, &my_pos);
    real_point3d my_eye = my_pos;
    my_eye.z += 0.52f; // Spartan eye height (~5.2 ft = 0.52 world units)
    const float sensing_yaw = brain.yaw, sensing_pitch = brain.pitch;

    // Inspect held primary weapon.
    long primary_weapon_index = NONE;
    signed char cur_wslot = my_unit->unit.current_weapon_set.weapon_indices[0];
    if (cur_wslot >= 0 && cur_wslot < 4)
        primary_weapon_index = my_unit->unit.weapon_object_indices[cur_wslot];
    weapon_datum *primary_weapon = (primary_weapon_index != NONE)
        ? (weapon_datum *)object_try_and_get_unsafe_and_verify_type(primary_weapon_index, _object_mask_weapon)
        : 0;
    bool holding_melee_only = (primary_weapon_index != NONE && weapon_is_melee_only(primary_weapon_index));
    short mag_loaded = primary_weapon ? primary_weapon->magazines[0].rounds_loaded : 1;
    short mag_reserve = primary_weapon ? primary_weapon->magazines[0].rounds_inventory : 0;
    float weapon_age = primary_weapon ? primary_weapon->age : 0.0f;
    float weapon_heat = primary_weapon ? primary_weapon->heat : 0.0f;
    bool primary_empty = (primary_weapon && !holding_melee_only && mag_loaded <= 0 && mag_reserve <= 0 && weapon_age >= 0.99f);
    bool needs_reload = (primary_weapon && !holding_melee_only && mag_loaded <= 0 && mag_reserve > 0);
    bool low_mag = (primary_weapon && !holding_melee_only && mag_loaded > 0 && mag_loaded <= 4 && mag_reserve > 0);
    bool can_zoom_wep = unit_can_zoom(me->unit_index);
    long primary_def_index = primary_weapon ? ((const object_datum *)primary_weapon)->definition_index : NONE;
    // Single source of truth for the held weapon and secondary weapon (from their tags via bot_weapon_use).
    bool weapon_sense = !bot_ab_off(player_absolute_index, _bot_ab_weapon_sense);
    bool grenade_sense = !bot_ab_off(player_absolute_index, _bot_ab_grenade_sense);
    bool melee_sense = !bot_ab_off(player_absolute_index, _bot_ab_melee_sense);
    s_bot_weapon_use wep_use, other_use;
    bot_weapon_use(primary_def_index, holding_melee_only, &wep_use);
    // The sword's lunge as the game gives it (biped_is_melee_target_in_range): 1.6 wu between the two players'
    // edges, which is a little under 2 between their middles, and the target close to the crosshair at that
    // distance (within 4 degrees at the far end, 20 at 1 wu). The tag's aim-assist range, 2.5, is not it.
    const bool blade_sense = (holding_melee_only && wep_use.melee_class == _bot_melee_sword &&
        !bot_ab_off(player_absolute_index, _bot_ab_blade));
    if (blade_sense) {
        wep_use.melee_lunge = 1.85f;
        wep_use.full = 1.55f;
        wep_use.reach = 1.85f;
        wep_use.unscoped_reach = 1.85f;
    }
    bool scoped_wep = wep_use.scoped;
    float wep_reach = wep_use.valid ? wep_use.reach : 9.0f;
    float wep_ideal = wep_use.valid ? wep_use.ideal : 3.4f;
    // (Each bot's own: one that likes its distance stands off a fifth further than the weapon's best, a brawler
    // comes that much nearer. Never past what the weapon reaches, and a sword is a sword.)
    if (wep_use.valid && !wep_use.melee_only) {
        wep_ideal *= clampf(1.0f + 0.22f * temper.reach - 0.10f * temper.bold, 0.72f, 1.30f);
        if (wep_ideal > wep_reach * 0.85f)
            wep_ideal = wep_reach * 0.85f;
    }
    short other_wslot = -1;
    long other_def_index = NONE;
    bool other_has_shots = false;
    int carried_count = 0;
    for (short ws = 0; ws < 4; ws++) {
        long wi = my_unit->unit.weapon_object_indices[ws];
        if (wi == NONE)
            continue;
        const weapon_datum *ow = (const weapon_datum *)object_try_and_get_unsafe_and_verify_type(wi, _object_mask_weapon);
        if (!ow)
            continue;
        carried_count++;
        if (ws == cur_wslot || other_wslot >= 0)
            continue;
        other_wslot = ws;
        other_def_index = ((const object_datum *)ow)->definition_index;
        bool other_melee = weapon_is_melee_only(wi);
        other_has_shots = other_melee || bot_weapon_has_shots(ow);
        bot_weapon_use(other_def_index, other_melee, &other_use);
    }
    if (other_wslot < 0)
        bot_weapon_use(NONE, false, &other_use);
    if (bot_tele_on() && primary_def_index != NONE) {
        static long logged[48];
        static int logged_count;
        long def_index = primary_def_index;
        bool seen = false;
        for (int i = 0; i < logged_count && !seen; i++)
            seen = (logged[i] == def_index);
        if (!seen && logged_count < 48) {
            logged[logged_count++] = def_index;
            const weapon_definition *wd = (const weapon_definition *)tag_get(0, def_index);
            if (wd) {
                char line[448];
                csnzprintf(line, sizeof(line), "botsim W def=%ld zooms=%d mag=%d..%d aa_angle=%d aa_range=%d aa_fall=%d mg_range=%d dev=%d melee=%d\n",
                    def_index & 0xFFFF, (int)wd->zoom_level_count, (int)(wd->zoom_magnification_minimum * 100.0f),
                    (int)(wd->zoom_magnification_maximum * 100.0f), (int)(wd->autoaim_angle * 10000.0f),
                    (int)(wd->autoaim_range * 100.0f), (int)(wd->autoaim_falloff_range * 100.0f),
                    (int)(wd->magnetism_range * 100.0f), (int)(wd->deviation_angle * 10000.0f), holding_melee_only ? 1 : 0);
                bot_tele_out(line);
                csnzprintf(line, sizeof(line), "botsim WU def=%ld full=%d reach=%d bare=%d ideal=%d power=%d value=%d dmg=%d rate=%d speed=%d auto=%d hs=%d expl=%d chg=%d mcls=%d scare=%d\n",
                    def_index & 0xFFFF, (int)(wep_use.full * 100.0f), (int)(wep_use.reach * 100.0f),
                    (int)(wep_use.unscoped_reach * 100.0f), (int)(wep_use.ideal * 100.0f), (int)(wep_use.power * 100.0f),
                    (int)(bot_weapon_value(wep_use) * 100.0f), (int)(wep_use.shot_damage * 10.0f),
                    (int)(wep_use.shots_a_second * 100.0f), (int)(wep_use.shot_speed * 10.0f), wep_use.automatic ? 1 : (wep_use.support ? 2 : 0),
                    wep_use.headshot_through_shields ? 2 : (wep_use.headshot_capable ? 1 : 0),
                    wep_use.explosive ? (int)(wep_use.splash_radius * 100.0f) : 0,
                    wep_use.charge_kind, wep_use.melee_class,
                    (int)(wd->scariness * 100.0f));
                bot_tele_out(line);
            }
        }
    }

    // Incoming damage: remember when and from whom, and turn toward them.
    float cur_shield = my_unit->object.shield_vitality;
    // Applied traits can change mid-life. A zero reading alone says nothing about
    // whether waiting in cover can restore it.
    const auto *vitality = me->traits.get_shield_vitality_traits();
    const bool can_recharge = vitality->get_maximum_shield_vitality() > 0.0f &&
        vitality->get_shield_recharge_rate_percentage() > 0.0f;
    float cur_body = my_unit->object.body_vitality;
    bool took_damage = (cur_shield < brain.last_shield - 0.02f || cur_body < brain.last_body - 0.02f);
    if (cur_shield > 1.05f && brain.last_shield <= 1.05f)
        bot_control_note_pickup(g_obj_players[player_absolute_index & 15].side, my_pos, NONE, now_tick);
    float hurt_amount = (cur_shield < brain.last_shield ? brain.last_shield - cur_shield : 0.0f) +
        (cur_body < brain.last_body ? brain.last_body - cur_body : 0.0f);
    brain.last_shield = cur_shield;
    brain.last_body = cur_body;
    if (took_damage) {
        brain.last_damage_tick = now_tick;
        long attacker_abs = NONE;
        if (my_unit->object.damage_owner.player_index != NONE) {
            long owner_abs = my_unit->object.damage_owner.player_index & 0xFFFF;
            player_datum *attacker = (player_datum *)datum_try_and_get_absolute(players, owner_abs);
            // (A teammate's stray shot or grenade is an accident: nothing to turn on, run from or hunt down.)
            if (attacker && attacker != me && (!game_engine_has_teams() ||
                attacker->configuration.host.team_index != me->configuration.host.team_index))
            {
                attacker_abs = owner_abs;
                // Shot here: somewhere its side now knows to be under fire.
                danger_note(bot_know_side(player_absolute_index), my_pos, clampf(hurt_amount * 0.5f, 0.0f, 0.6f));
                object_datum *au = (attacker->unit_index != NONE)
                    ? (object_datum *)object_try_and_get_unsafe_and_verify_type(attacker->unit_index, _object_mask_unit)
                    : 0;
                if (au) {
                    // Fair directional damage indicator (matching Halo 3's HUD red wedge): approximate bearing with
                    // angular jitter + brief human reaction delay; NEVER snaps exact hidden 3D coordinates through
                    // walls or across the map into last_known_enemy_pos / chase_pos!
                    float raw_yaw = atan2f(au->position.y - my_pos.y, au->position.x - my_pos.x);
                    float jitter = bot_rand_signed() * (0.26f + 0.12f * (float)(3 - brain.skill_tier));
                    brain.hurt_yaw = wrap_yaw(raw_yaw + jitter);
                    long react = bot_react_ticks(player_absolute_index, brain.skill_tier, _bot_react_hurt,
                        2 + skill.reaction_ticks / 2, now_tick);
                    brain.hurt_react_tick = now_tick + react;
                    brain.hurt_turn_until_tick = now_tick + react + 28;
                    // Synthetic directional threat probe clamped at nearest wall along hurt_yaw (8..12 wu) for cover geometry.
                    real_vector3d dir_ray = { cosf(brain.hurt_yaw) * 11.0f, sinf(brain.hurt_yaw) * 11.0f, 0.0f };
                    float wt = 1.0f;
                    float probe_d = bot_ray_static(my_eye, dir_ray, &wt) ? clampf(wt * 11.0f, 2.5f, 11.0f) : 11.0f;
                    brain.threat_pos.x = my_pos.x + cosf(brain.hurt_yaw) * probe_d;
                    brain.threat_pos.y = my_pos.y + sinf(brain.hurt_yaw) * probe_d;
                    brain.threat_pos.z = my_pos.z;
                    brain.hurt_pos = brain.threat_pos;
                }
            }
        }
        brain.last_attacker_abs = attacker_abs;
    }
    bool recently_hit = (now_tick - brain.last_damage_tick) <= 45;

    // ---- 1. Target Acquisition & Teammate Awareness ----
    bool team_game = game_engine_has_teams();
    brain.side = team_game ? (int)me->configuration.host.team_index : -1;
    long best_enemy_handle = NONE;
    long best_enemy_unit_index = NONE;
    unit_datum *best_enemy_unit = 0;
    float best_enemy_score = 1e30f;
    float best_enemy_dist = 1e30f;
    // The target the bot already has, if still in view this tick (to hold onto it rather than flit between enemies).
    long cur_target_unit_index = NONE;
    unit_datum *cur_target_unit = 0;
    float cur_target_dist = 1e30f;
    int enemies_visible_count = 0;
    real_point3d vis_enemy_pos[3];
    int vis_enemy_cnt = 0;
    // Fairly perceived enemy activity area (built strictly from sight, memory, legal radar, shared team sightings,
    // or heard gunfire — NEVER omniscient live positions of unseen enemies!).
    bool has_enemy_area = false;
    real_point3d enemy_area_pos = my_pos;
    // The ways an enemy is likeliest to come into view from where the bot stands, by its picture of the match
    // (mp_bots_picture.inl): what its eyes go between while it waits or walks.
    int pic_watch_count = 0;
    real_point3d pic_watch_pos[4];
    float pic_watch_weight[4];
    float enemy_area_dist = 1e30f;
    // The motion tracker. Nobody watches theirs all the time: the bot glances at it a few times a second, less
    // often in the middle of a fight, and goes by what it showed then.
    bool radar_always = false;
    float radar_range = bot_ab_off(player_absolute_index, _bot_ab_radar) ? 0.0f : bot_radar_range(me, &radar_always);
    bool radar_read = (radar_range > 0.0f && now_tick >= brain.radar_next_read_tick);
    if (radar_read && bot_radar_jammed(my_eye)) {
        radar_read = false;
        brain.radar_next_read_tick = now_tick + 15;
    }
    if (!brain.radar_logged) {
        brain.radar_logged = true;
        tele_event(now_tick, player_absolute_index, "rrange", (long)(radar_range * 100.0f), radar_always ? 1 : 0);
    }
    int radar_dots = 0;
    long radar_best_handle = NONE;
    float radar_best_d2 = 1e30f;
    real_point3d radar_best_pos = my_pos;

    const bool threat_sense = !bot_ab_off(player_absolute_index, _bot_ab_threat);
    const bool spread_sense = !bot_ab_off(player_absolute_index, _bot_ab_spread);
    // The map as places, and a picture of where the enemy is, to decide by (mp_bots_places.inl, mp_bots_picture.inl).
    const bool places_sense = !bot_ab_off(player_absolute_index, _bot_ab_places) && places_ready();
    const int my_place = places_sense ? (int)g_pic_player_place[player_absolute_index & 15] : -1;
    // Whoever has just hit the bot, and whether that is someone other than the one it is fighting. (Bots shot from
    // the side while busy with someone else used to carry on as if nothing had happened, and die of it.)
    const bool answer_sense = !bot_ab_off(player_absolute_index, _bot_ab_break);
    const long hitter_abs = (answer_sense && brain.last_attacker_abs != NONE && now_tick - brain.last_damage_tick <= 45)
        ? brain.last_attacker_abs : NONE;
    const bool hit_by_other = (hitter_abs != NONE && brain.target_player_index != NONE &&
        hitter_abs != (brain.target_player_index & 0xFFFF));
    bool hitter_in_view = false;
    s_bot_threat best_threat, cur_target_threat, big;
    memset(&best_threat, 0, sizeof(best_threat));
    memset(&cur_target_threat, 0, sizeof(cur_target_threat));
    memset(&big, 0, sizeof(big));
    big.vehicle = NONE;
    real_point3d big_pos = my_pos;
    float big_dist = 0.0f;

    const bool test_journey = sim_journey_enabled();
    const bool movement_only = test_journey && !g_sim_journey.combat;
    c_data_iterator<player_datum> pit;
    pit.begin(players);
    while (!movement_only && pit.next()) {
        player_datum *other = pit.get_datum();
        long other_handle = pit.get_index();
        if (!other || other == me || (other->flags & 2) != 0 || other->unit_index == NONE)
            continue;
        unit_datum *eu = (unit_datum *)object_try_and_get_unsafe_and_verify_type(other->unit_index, _object_mask_unit);
        if (!eu)
            continue;

        real_point3d epos = eu->object.position;
        if (eu->object.parent_object_index != NONE)
            object_get_origin(other->unit_index, &epos); // (riding in something)
        float dist = vec_dist(my_pos, epos);

        if (!is_enemy_player(me, other, team_game))
            continue; // a teammate's fight is heard like any other (the action spots below)
        // What the motion tracker shows of them, on the ticks the bot glances at it.
        real_point3d dot = epos;
        bool on_tracker = (radar_read && bot_radar_shows(other->unit_index, my_pos, radar_range, radar_always, &dot));

        // Seeing them: near enough, in front of the bot, and nothing in between.
        bool in_view = false;
        do {
            // ~115m max visual acquisition. (Someone in a vehicle is made out from about twice as far, and so is
            // whoever has just shot the bot: it knows where to look.)
            float sight = (threat_sense && !in_vehicle && eu->object.parent_object_index != NONE) ? 75.0f : 38.0f;
            if (threat_sense && (other_handle & 0xFFFF) == brain.last_attacker_abs && now_tick - brain.last_damage_tick <= 90 &&
                sight < 65.0f)
            {
                sight = 65.0f;
            }
            if (dist > sight)
                break;
            // Respect active camouflage beyond close range unless they're firing.
            bool cloaked = (eu->unit.unit_flags & (1UL << _unit_flag_active_camouflage)) != 0;
            if (cloaked && dist > 3.5f && eu->unit.primary_trigger < 0.1f)
                break;
            // About 165 degrees of view. The one exception is whoever the bot is fighting at close quarters: when
            // they jump over it or run round its back it knows where they went and follows them round.
            float to_yaw = wrap_yaw(atan2f(epos.y - my_pos.y, epos.x - my_pos.x));
            float yaw_err = fabsf(angle_diff(brain.yaw, to_yaw));
            bool keeps_track = (dist <= 6.2f && (other_handle == brain.target_player_index ||
                (other_handle == brain.recent_target_player_index && now_tick - brain.target_lost_tick <= 30)));
            // (And whoever has just hit it: the screen shows which way that came from, and a moment later a player
            // has turned his head that way. The turn itself still takes the time it takes.)
            bool knows_where = (hitter_abs != NONE && (other_handle & 0xFFFF) == hitter_abs &&
                now_tick >= brain.hurt_react_tick + 6);
            if (!keeps_track && !knows_where && yaw_err > 1.45f)
                break;
            real_point3d e_chest = epos;
            e_chest.z += 0.44f;
            // (What they are riding in does not hide them.)
            long e_ignore = (eu->object.parent_object_index != NONE)
                ? object_get_ultimate_parent(other->unit_index) : other->unit_index;
            if (!bot_has_los(my_eye, e_chest, me->unit_index, e_ignore))
                break;
            in_view = true;
        } while (0);
        if (!in_view) {
            // Not seen, but a dot on the tracker: the nearest such is the one the bot minds (and it keeps to the
            // dot it is already minding unless another is a good deal nearer).
            bool given_up_on = (now_tick < brain.radar_ignore_until_tick &&
                (other_handle == brain.radar_ignore_player ||
                    (dot.x - brain.radar_ignore_pos.x) * (dot.x - brain.radar_ignore_pos.x) +
                    (dot.y - brain.radar_ignore_pos.y) * (dot.y - brain.radar_ignore_pos.y) < 5.0f * 5.0f));
            if (on_tracker && !given_up_on) {
                radar_dots++;
                float d2 = (dot.x - my_pos.x) * (dot.x - my_pos.x) + (dot.y - my_pos.y) * (dot.y - my_pos.y);
                float rank = (other_handle == brain.radar_player) ? d2 * 0.6f : d2;
                if (rank < radar_best_d2) {
                    radar_best_d2 = rank;
                    radar_best_handle = other_handle;
                    radar_best_pos = dot;
                }
            }
            continue;
        }

        // Who to shoot at, lower score first. The enemy already being fought counts for a good deal more than a
        // new face, more so when their shield is nearly gone, so a bot finishes what it started instead of turning
        // to each one who shows.
        if (hitter_abs != NONE && (other_handle & 0xFFFF) == hitter_abs)
            hitter_in_view = true;
        float score = dist;
        bool is_current = (other_handle == brain.target_player_index);
        bool weak = (eu->object.shield_vitality <= 0.30f);
        // What it sees, its side knows (mp_bots_plan.inl), and it goes into its own picture (mp_bots_picture.inl).
        plan_note_sighting(g_obj_players[player_absolute_index & 15].side, (int)(other_handle & 0xFFFF), epos, now_tick, weak);
        if (!bot_ab_off(player_absolute_index, _bot_ab_places))
            picture_note((int)(player_absolute_index & 15), (int)(other_handle & 0xFFFF), epos, now_tick, _pic_seen);
        s_bot_threat th;
        memset(&th, 0, sizeof(th));
        if (threat_sense) {
            // Sized up (mp_bots_threat.inl): what he can do to the bot, what stopping him is worth, and what the bot
            // can do to him. Riding a vehicle's gun, what the bot can do is the gun's business, not its rifle's.
            bot_assess_threat(now_tick, brain, my_pos, wep_use, primary_empty, other_handle, other->unit_index, eu, epos,
                dist, weak, &th);
            if (!spread_sense)
                th.attention = bot_threat_attention(th.danger, th.value, th.chance, dist, false);
            if (in_vehicle) {
                th.chance = (dist < 45.0f ? 0.9f : 0.4f) * (th.kind == _threat_heavy ? 0.7f : 1.0f);
                th.attention = bot_threat_attention(th.danger, th.value, th.chance, dist, spread_sense);
            } else if (th.vehicle != NONE && th.danger > big.danger &&
                       (th.kind == _threat_light ? th.chance < 0.08f : th.chance < 0.2f)) {
                // (A Warthog or a Ghost has a driver who can be shot: only one the bot can do nothing at all to
                // counts. A tank or an aircraft is another matter.)
                // A vehicle it can do next to nothing to: the worst of those is the one to mind (see below).
                big = th;
                big_pos = epos;
                big_dist = dist;
            }
            // Seen a long way off and nothing to be done about him from here: minded, not shot at.
            if (dist > 38.0f && th.chance < 0.25f)
                continue;
            // What fighting him does for winning (mp_bots_game.inl): in a game won some other way than by killing,
            // the one on the objective or in the way to it comes before an easy kill off to the side.
            bool hurting_me = ((other_handle & 0xFFFF) == brain.last_attacker_abs && now_tick - brain.last_damage_tick <= 90);
            th.relevance = game_enemy_relevance(brain, my_pos, (int)(other_handle & 0xFFFF), epos, dist, hurting_me, th.value);
            th.attention *= 0.3f + 0.7f * th.relevance;
            // Two on one is how a side wins its fights. A third and a fourth on the same man is a crowd, and leaves
            // the rest of his side a free hand: someone two of the side are already shooting at counts for less as
            // a new target, unless he is nearly down, carrying something, or the one hitting this bot. (The target
            // in hand is kept: this is about who to turn to, not about leaving a fight half-way.)
            if (spread_sense && !is_current && !weak && !hurting_me && th.value < 1.5f) {
                int on_him = plan_mates_shooting((int)(player_absolute_index & 15),
                    g_obj_players[player_absolute_index & 15].side, (int)(other_handle & 0xFFFF), now_tick);
                if (on_him >= 2)
                    th.attention *= (on_him >= 3) ? 0.6f : 0.75f;
            }
            // (Holding on to the one in hand is for finishing what was started. When someone else is hitting the bot
            // and the one in hand is neither nearly down nor even looking its way, there is nothing to hold on for:
            // the two are weighed as they stand, and the one doing the hitting usually wins.)
            float hold = !is_current ? 1.0f : weak ? 2.2f : (hit_by_other && th.facing <= 0.85f) ? 1.0f : 1.6f;
            score = 10.0f / (th.attention * hold + 0.01f);
        } else {
            // (The old way: the nearest.)
            if (is_current)
                score *= weak ? 0.28f : 0.45f;
            else if (weak)
                score *= 0.80f;
            if ((other_handle & 0xFFFF) == brain.last_attacker_abs && now_tick - brain.last_damage_tick <= 60)
                score *= 0.75f;
            if (brain.task.kind == _bot_task_hunt && (other_handle & 0xFFFF) == brain.task.player_abs)
                score *= 0.55f;
        }
        enemies_visible_count++;
        if (vis_enemy_cnt < 3)
            vis_enemy_pos[vis_enemy_cnt++] = epos;
        if (is_current) {
            cur_target_unit_index = other->unit_index;
            cur_target_unit = eu;
            cur_target_dist = dist;
            cur_target_threat = th;
        }
        if (score < best_enemy_score) {
            best_enemy_score = score;
            best_enemy_handle = other_handle;
            best_enemy_unit_index = other->unit_index;
            best_enemy_unit = eu;
            best_enemy_dist = dist;
            best_threat = th;
        }
    }
    // An enemy vehicle in view that the bot can do little to: kept in mind for a second after it was last seen.
    if (big.vehicle != NONE) {
        brain.big_tick = now_tick;
        brain.big_vehicle = big.vehicle;
        brain.big_kind = big.kind;
        brain.big_danger = big.danger;
        brain.big_speed = big.vehicle_speed;
        brain.big_dist = big_dist;
        brain.big_pos = big_pos;
    }

    // ---- Motion tracker: what the glance showed, and what to make of it ----
    if (radar_read) {
        brain.radar_next_read_tick = now_tick +
            (best_enemy_unit ? 24 + (long)(bot_rand() % 26u) : 7 + (long)(bot_rand() % 9u));
        if (radar_best_handle != NONE && !bot_ab_off(player_absolute_index, _bot_ab_places))
            picture_note((int)(player_absolute_index & 15), (int)(radar_best_handle & 0xFFFF), radar_best_pos, now_tick, _pic_tracker);
        if (radar_best_handle != NONE) {
            // A different player's dot at the spot the bot is already minding is the same business (several enemies
            // standing together: the nearest of them changes from glance to glance, and starting afresh each time
            // meant the bot never got as far as working out they were on another floor, or giving up).
            bool same_spot = (brain.radar_player != NONE && brain.radar_player != radar_best_handle &&
                (radar_best_pos.x - brain.radar_pos.x) * (radar_best_pos.x - brain.radar_pos.x) +
                (radar_best_pos.y - brain.radar_pos.y) * (radar_best_pos.y - brain.radar_pos.y) < 4.0f * 4.0f);
            if (same_spot)
                brain.radar_player = radar_best_handle;
            if (brain.radar_player != radar_best_handle) {
                brain.radar_player = radar_best_handle;
                brain.radar_first_tick = now_tick;
                brain.radar_level = 0;
                brain.radar_clear_looks = 0;
                brain.radar_node = -1;
                brain.radar_face = false;
                brain.radar_hunting = false;
                float d = sqrtf((radar_best_pos.x - my_pos.x) * (radar_best_pos.x - my_pos.x) +
                    (radar_best_pos.y - my_pos.y) * (radar_best_pos.y - my_pos.y));
                tele_event(now_tick, player_absolute_index, "radar", (long)(d * 100.0f), radar_dots);
            }
            brain.radar_seen_tick = now_tick;
            brain.radar_pos.x = radar_best_pos.x;
            brain.radar_pos.y = radar_best_pos.y;
            brain.radar_pos.z = my_pos.z;
        }
    }
    if (brain.radar_player != NONE && now_tick - brain.radar_seen_tick > k_bot_radar_memory)
        brain.radar_player = NONE; // the dot went out a while ago
    if (radar_read && brain.radar_player != NONE) {
        float rdx = brain.radar_pos.x - my_pos.x, rdy = brain.radar_pos.y - my_pos.y;
        float rd = sqrtf(rdx * rdx + rdy * rdy);
        // Turning to face a dot is worth it when there is some open space that way, not with a wall in the bot's face.
        brain.radar_face = false;
        if (rd > 0.6f) {
            float look = rd < 2.0f ? rd : 2.0f;
            real_vector3d toward = { rdx / rd * look, rdy / rd * look, 0.0f };
            brain.radar_face = !bot_ray_static(my_eye, toward, 0);
        }
        bool was_level = (brain.radar_level == 0);
        if (brain.radar_level == 0) {
            // Looking straight at where the dot is, a clear view of the spot, and nobody on it: they are on another
            // floor. (Two glances running, so that it is not a matter of having only just turned.)
            real_point3d spot = { brain.radar_pos.x, brain.radar_pos.y, my_pos.z + 0.44f };
            bool looking = (rd <= 0.6f || fabsf(angle_diff(brain.yaw, atan2f(rdy, rdx))) < 0.45f);
            if (looking && (rd <= 0.6f || bot_has_los(my_eye, spot, me->unit_index, NONE))) {
                if (++brain.radar_clear_looks >= 2)
                    brain.radar_level = 1;
            } else {
                brain.radar_clear_looks = 0;
            }
        }
        // The waypoint to look from is kept until the dot has moved well away from it (or turned out to be on another
        // floor): picking the nearest one afresh at every glance sends the bot to and fro as the dot crosses a wall.
        bool node_ok = (was_level == (brain.radar_level == 0) && brain.radar_node >= 0 && brain.radar_node < g_nav.count &&
            vec_dist_2d(g_nav.nodes[brain.radar_node].pos, brain.radar_pos) < 3.2f);
        if (!node_ok)
            brain.radar_node = (g_nav.count > 0) ? bot_radar_node(brain.radar_pos, my_pos.z, brain.radar_level) : -1;
        bool at_node = (brain.radar_node >= 0 && vec_dist_2d(my_pos, g_nav.nodes[brain.radar_node].pos) < 1.3f &&
            fabsf(my_pos.z - g_nav.nodes[brain.radar_node].pos.z) < 1.0f);
        bool give_up = (now_tick - brain.radar_first_tick > 300);
        if (brain.radar_level == 0 && at_node && now_tick - brain.radar_first_tick > 20) {
            // Gone to where the dot is and nobody there either.
            brain.radar_level = 1;
            brain.radar_node = (g_nav.count > 0) ? bot_radar_node(brain.radar_pos, my_pos.z, 1) : -1;
            at_node = false;
        }
        if (was_level && brain.radar_level == 1)
            tele_event(now_tick, player_absolute_index, "rfloor", (long)(rd * 100.0f), brain.radar_node);
        if (brain.radar_level == 1 && (brain.radar_node < 0 || at_node))
            give_up = true; // nowhere else to look, or looked there too
        if (give_up) {
            tele_event(now_tick, player_absolute_index, "rgiveup", (long)(rd * 100.0f),
                (long)(now_tick - brain.radar_first_tick));
            // Left alone for five seconds; longer each time in a row it has come to nothing (up to half a minute).
            brain.radar_ignore_player = brain.radar_player;
            brain.radar_ignore_pos = brain.radar_pos;
            brain.radar_ignore_until_tick = now_tick + 150 * (long)(1 + (brain.radar_giveups < 5 ? brain.radar_giveups : 5));
            brain.radar_giveups++;
            brain.radar_player = NONE;
        }
    }
    if (best_enemy_unit)
        brain.radar_giveups = 0;

    // Synthesize 100% fair `has_enemy_area` / `enemy_area_pos` from legal perception only (used for gaze glances,
    // vehicle patrol/gunner look, and patrol bias — zero omniscient unseen-enemy leaks!).
    {
        if (best_enemy_unit) {
            real_point3d bp = best_enemy_unit->object.position;
            if (best_enemy_unit->object.parent_object_index != NONE)
                object_get_origin(best_enemy_unit_index, &bp);
            has_enemy_area = true;
            enemy_area_pos = bp;
            enemy_area_dist = vec_dist(my_pos, bp);
        } else if (brain.has_last_known_enemy && now_tick - brain.target_lost_tick <= 300) {
            has_enemy_area = true;
            enemy_area_pos = brain.last_known_enemy_pos;
            enemy_area_dist = vec_dist(my_pos, enemy_area_pos);
        } else if (brain.radar_player != NONE && now_tick - brain.radar_seen_tick <= 90) {
            has_enemy_area = true;
            enemy_area_pos = brain.radar_pos;
            enemy_area_dist = vec_dist(my_pos, enemy_area_pos);
        } else {
            // Check fair teammate callouts (g_plan_seen <= 300 ticks old) first, then heard gunfire!
            int slot_ea = plan_side_slot(g_obj_players[player_absolute_index & 15].side);
            if (slot_ea >= 0) {
                for (int e = 0; e < 16; e++) {
                    const s_plan_sighting &s = g_plan_seen[slot_ea][e];
                    if (s.tick <= 0 || now_tick < s.tick || now_tick - s.tick > 300 || !plan_player_alive(e))
                        continue;
                    float de = vec_dist(my_pos, s.pos);
                    if (de < enemy_area_dist) {
                        enemy_area_dist = de;
                        enemy_area_pos = s.pos;
                        has_enemy_area = true;
                    }
                }
            }
            if (!has_enemy_area) {
                real_point3d heard_ea;
                if (find_nearest_action_spot(my_pos, player_absolute_index, now_tick, 32.0f, 0, &heard_ea)) {
                    has_enemy_area = true;
                    enemy_area_pos = heard_ea;
                    enemy_area_dist = vec_dist(my_pos, heard_ea);
                }
            }
        }
        // Nothing seen, heard or called out lately: where its picture says the enemy is likeliest to come into
        // view from here. (That is where a player's eyes rest while he waits or walks.)
        if (places_sense) {
            picture_refresh((int)(player_absolute_index & 15), now_tick, my_pos, my_place);
            pic_watch_count = picture_watch_list((int)(player_absolute_index & 15), my_place, my_pos, pic_watch_pos,
                pic_watch_weight, 3);
            if (!has_enemy_area && pic_watch_count > 0) {
                has_enemy_area = true;
                enemy_area_pos = pic_watch_pos[0];
                enemy_area_dist = vec_dist(my_pos, pic_watch_pos[0]);
            }
        }
    }

    // Committed to a target for the first two seconds: only losing sight of them changes it.
    // (Or being hit by someone else, when that is who the weighing came out for.)
    if (cur_target_unit && best_enemy_handle != brain.target_player_index &&
        now_tick - brain.target_commit_tick < 60 &&
        !(hit_by_other && best_enemy_handle != NONE && (best_enemy_handle & 0xFFFF) == hitter_abs))
    {
        best_enemy_handle = brain.target_player_index;
        best_enemy_unit_index = cur_target_unit_index;
        best_enemy_unit = cur_target_unit;
        best_enemy_dist = cur_target_dist;
        best_threat = cur_target_threat;
    }

    // The enemy being fought has just gone out of sight (ducked behind something, jumped down): a player goes
    // after them, more so when they are nearly dead, rather than turning at once to the next face in view. Someone
    // close, or whoever is shooting the bot, still gets its attention straight away.
    // (Simulation log: why a bot turned to someone new. 1 the hunt for the old one was over, 2 no hunt as the old
    // one was not weak or the bot was, 3 hunted a weak one for as long as it does, 4 the new one was shooting the
    // bot, 5 the new one was close, 7 the old one was still in view.)
    int switch_why = cur_target_unit ? 7 : 1;
    bool lost_target_now = false;
    {
        long lost_target = NONE;
        if (brain.target_player_index != NONE && !cur_target_unit)
            lost_target = brain.target_player_index;
        else if (brain.target_player_index == NONE && brain.has_last_known_enemy)
            lost_target = brain.recent_target_player_index;
        if (lost_target != NONE && best_enemy_handle != NONE && best_enemy_handle != lost_target &&
            !bot_ab_off(player_absolute_index, _bot_ab_pursuit))
        {
            // A nearly dead enemy is hunted down for a good few seconds by a bot that is in decent shape itself, or
            // in better shape than they are (both hurt, but they are the one a single shot from dead). Anyone else
            // who slips out of sight is still given a second and a half to show again before the bot turns to the
            // next face: players do not flit from target to target each time one passes behind a pillar.
            bool hunting_weak = (brain.last_known_enemy_weak &&
                (cur_shield > 0.40f - 0.12f * temper.bold || brain.last_known_enemy_shield < cur_shield - 0.10f));
            long grace = hunting_weak ? 120 : 45;
            float too_close = hunting_weak ? 3.5f : 6.0f;
            bool is_attacker = ((best_enemy_handle & 0xFFFF) == brain.last_attacker_abs &&
                now_tick - brain.last_damage_tick <= 30);
            player_datum *quarry = (player_datum *)datum_try_and_get_absolute(players, lost_target & 0xFFFF);
            bool quarry_alive = (quarry && quarry->unit_index != NONE);
            switch_why = is_attacker ? 4 : (best_enemy_dist <= too_close) ? 5 : hunting_weak ? 3 : 2;
            if (quarry_alive && now_tick - brain.target_lost_tick <= grace && !is_attacker && best_enemy_dist > too_close) {
                best_enemy_handle = NONE;
                best_enemy_unit_index = NONE;
                best_enemy_unit = 0;
                best_enemy_dist = 1e30f;
            }
        }
    }

    // Where the enemy is in the world and how they are moving. (Someone riding in a vehicle has a position measured
    // from their seat and no speed of their own: the vehicle's are what count.)
    real_point3d enemy_pos = my_pos;
    real_vector3d enemy_vel = { 0.0f, 0.0f, 0.0f };
    long enemy_vehicle_index = NONE;
    if (best_enemy_unit)
        bot_unit_world(best_enemy_unit_index, best_enemy_unit, &enemy_pos, &enemy_vel, &enemy_vehicle_index);

    if (best_enemy_handle != NONE && best_enemy_unit != 0) {
        if (brain.target_player_index != best_enemy_handle) {
            // A new face takes the full reaction time. Picking the same player back up just after they slipped
            // behind something, or turning onto whoever is shooting the bot, is quicker.
            bool same_as_before = (best_enemy_handle == brain.recent_target_player_index &&
                now_tick - brain.target_lost_tick <= 24);
            bool being_shot = (now_tick < brain.hurt_turn_until_tick);
            // Someone the tracker had already warned of is half expected.
            bool expected = (best_enemy_handle == brain.radar_player);
            if (expected)
                tele_event(now_tick, player_absolute_index, "rsight", (long)(best_enemy_dist * 100.0f),
                    (long)(now_tick - brain.radar_first_tick));
            // (Its own time for this one, drawn afresh: mp_bots_reflex.inl. Ping included.)
            long react = (same_as_before || !bot_reflex_on(player_absolute_index)) ? skill.reaction_ticks
                : bot_react_ticks(player_absolute_index, brain.skill_tier, _bot_react_sight, skill.reaction_ticks,
                    now_tick);
            long head_start = same_as_before ? (skill.reaction_ticks - 2)
                : ((being_shot || expected) ? react / 2 : 0);
            brain.react_ticks = react;
            if (brain.recent_target_player_index != NONE && best_enemy_handle != brain.recent_target_player_index &&
                now_tick - brain.target_lost_tick <= 90)
            {
                // For the simulation log: what state the enemy being dropped was in (shield %, +1000 when still
                // in view; -1 when dead).
                long old_state = -1;
                player_datum *old_pl = (player_datum *)datum_try_and_get_absolute(players,
                    brain.recent_target_player_index & 0xFFFF);
                unit_datum *old_unit = (old_pl && old_pl->unit_index != NONE)
                    ? (unit_datum *)object_try_and_get_unsafe_and_verify_type(old_pl->unit_index, _object_mask_unit) : 0;
                if (old_unit)
                    old_state = (long)(old_unit->object.shield_vitality * 100.0f) + (cur_target_unit ? 1000 : 0);
                tele_event(now_tick, player_absolute_index, "switch", (long)(best_enemy_dist * 100.0f), old_state);
                tele_event(now_tick, player_absolute_index, "swhy", switch_why,
                    (long)(cur_shield * 100.0f) + 1000 * (long)(now_tick - brain.target_lost_tick));
            }
            brain.target_player_index = best_enemy_handle;
            brain.recent_target_player_index = best_enemy_handle;
            brain.target_spotted_tick = now_tick - head_start;
            brain.target_commit_tick = now_tick;
            brain.track_count = 0;
            brain.hand_settle_due = true;
            // (Simulation log: what it made of the one it turned to. a: 1000 x sort + danger x 100, b: 1000 x value x 10
            // + chance x 100; and how many were in view to choose from.)
            if (threat_sense) {
                tele_event(now_tick, player_absolute_index, "threat", (long)best_threat.kind * 1000 + (long)(best_threat.danger * 100.0f),
                    (long)(best_threat.value * 10.0f) * 1000 + (long)(best_threat.chance * 100.0f));
                tele_event(now_tick, player_absolute_index, "tfrom", enemies_visible_count, (long)(best_enemy_dist * 100.0f));
            }
        }
        brain.target_danger = threat_sense ? best_threat.danger : 1.0f;
        brain.target_value = threat_sense ? best_threat.value : 1.0f;
        brain.target_relevance = threat_sense ? best_threat.relevance : 1.0f;
        brain.track_head = (brain.track_head + 1) % BOT_TRACK_HISTORY;
        brain.track_pos[brain.track_head] = enemy_pos;
        brain.track_vel[brain.track_head] = enemy_vel;
        if (brain.track_count < BOT_TRACK_HISTORY)
            brain.track_count++;
        brain.last_known_enemy_pos = enemy_pos;
        brain.last_known_enemy_vel = enemy_vel;
        brain.last_known_enemy_weak = (best_enemy_unit->object.shield_vitality <= 0.35f);
        brain.last_known_enemy_shield = best_enemy_unit->object.shield_vitality;
        brain.has_last_known_enemy = true;
        brain.flushed_last_known = false;
                        brain.flush_decided = false;
        brain.target_lost_tick = now_tick;
        brain.threat_pos = enemy_pos;
        if (brain.radar_player == best_enemy_handle)
            brain.radar_player = NONE; // in plain sight now: no dot to mind
    } else {
        if (brain.target_player_index != NONE) {
            lost_target_now = true;
            // Lost them: a look at the tracker is the first thing a player does.
            if (brain.radar_next_read_tick > now_tick + 5)
                brain.radar_next_read_tick = now_tick + 5;
            // Just lost sight of them: go after them, for longer when they were nearly dead.
            // (Longer for a bold bot, shorter for a careful one.)
            brain.chase_until_tick = now_tick + (long)((brain.last_known_enemy_weak ? 270.0f : 150.0f) *
                (1.0f + 0.35f * temper.bold) *
                (1.0f - 0.5f * bot_char_wary_of((int)player_absolute_index, (int)(brain.target_player_index & 0xFFFF))));
            brain.chase_stage = 0;
            brain.chase_pos = brain.last_known_enemy_pos;
        }
        brain.target_player_index = NONE;
        if (brain.has_last_known_enemy) {
            bool give_up = (now_tick >= brain.chase_until_tick);
            if (!give_up && brain.recent_target_player_index != NONE) {
                // Whoever the bot was after has died (to it or to someone else): nothing left to chase.
                player_datum *quarry = (player_datum *)datum_try_and_get_absolute(players,
                    brain.recent_target_player_index & 0xFFFF);
                if (!quarry || quarry->unit_index == NONE)
                    give_up = true;
            }
            if (give_up)
                brain.has_last_known_enemy = false;
        }
    }
    bool enemy_weak = (best_enemy_unit && best_enemy_unit->object.shield_vitality <= 0.25f);
    s_bot_weapon_use enemy_wep_use;
    memset(&enemy_wep_use, 0, sizeof(enemy_wep_use));
    if (best_enemy_unit) {
        signed char eslot = best_enemy_unit->unit.current_weapon_set.weapon_indices[0];
        long ewi = (eslot >= 0 && eslot < 4) ? best_enemy_unit->unit.weapon_object_indices[eslot] : NONE;
        const object_datum *ew = (ewi != NONE)
            ? (const object_datum *)object_try_and_get_unsafe_and_verify_type(ewi, _object_mask_weapon) : 0;
        if (ew)
            bot_weapon_use(ew->definition_index, weapon_is_melee_only(ewi), &enemy_wep_use);
    }
    if (!best_enemy_unit && now_tick - brain.target_lost_tick > 60)
        brain.fight_spot_node = -1; // the fight is over: so is the plan to shoot from that spot

    // ---- 1b. The objective: what the game type asks of this bot right now ----
    // Thought about again every second or so, and at once when the bot picks up or loses a flag, bomb or ball.
    const s_multiplayer_weapon_tracker *carried = bot_carried_objective(my_player_index);
    const int reasoning = !test_journey && !in_vehicle ? reason_mode() : 0;
    auto &horizon=g_horizon[player_absolute_index & 15];
    if (reasoning==2) {
        const int p=player_absolute_index & 15;
        s_strategy_input context={};
        context.owner=my_player_index; context.unit=me->unit_index; context.now=now_tick;
        context.side=g_obj_players[p].side;
        int score_slot=world_side_slot(context.side);
        context.score=score_slot>=0?(int)g_world.side_score[score_slot]:0;
        context.objective=g_game.objective && !bot_ab_off(p,_bot_ab_objective);
        context.carrying=carried!=nullptr;
        if (!carried && g_game.engine==_game_engine_ctf && now_tick<brain.juggle_regrab_until &&
            game_engine_globals && horizon.goal==lg_deliver) {
            const auto *ge=game_engine_globals;
            for (int i=0;i<ge->multiplayer_weapon_count && i<8;i++) {
                const auto &item=ge->multiplayer_weapons[i];
                real_point3d pos;
                if (item.weapon_index==horizon.carried_object && item.carrier_player_index==NONE &&
                    obj_reported_position(p,now_tick,item,&pos) && vec_dist_sq(my_pos,pos)<100.f)
                    context.regrab=true;
            }
        }
        context.late=g_world.time_left>=0 && g_world.time_left<=450;
        context.urgency=world_urgency(context.side);
        context.team=temper.team; context.bold=temper.bold; context.patient=temper.patient;
        if (team_game && context.side>=0 && context.side<16 && !(bot_sim_ab_mask()&_bot_ab_team)) {
            const auto &group=g_director.strategy[context.side].plan;
            int role=g_director.order[p].role;
            context.phase=group.active?group.phase:0;
            context.home_risk=context.phase!=_team_quiet;
            context.urgent=context.phase==_team_armed || (context.home_risk && context.late);
            context.defending=role==_dir_anchor || role==_dir_cover || role==_dir_return ||
                role==_dir_defuse || role==_dir_intercept || role==_dir_search;
            context.teammate_carrying=group.active && group.last_runner && group.last_runner!=p+1;
        }
        int revision=horizon_strategy(horizon,context);
        if (carried) horizon.carried_object=carried->weapon_index;
        if (revision && revision!=rv_review) brain.task_tick=now_tick;
    }
    // How set it is on an Oddball holder who has settled somewhere (mp_bots_journey.inl): its own reports only.
    auto &settled = g_journey_pursuit[player_absolute_index & 15];
    float pursuit_drive = 0.0f;
    {
    s_bot_task &task = brain.task;
    if (bot_ab_off(player_absolute_index, _bot_ab_objective)) {
        task.kind = _bot_task_none;
        task.shy = false;
    } else if (now_tick >= brain.task_tick || (carried != 0) != brain.task_carrying) {
        s_bot_task chosen;
        if (reasoning==2 && !carried && team_game && !(bot_sim_ab_mask() & _bot_ab_team)) {
            int p=(int)player_absolute_index & 15;
            bot_choose_task(p,my_player_index,my_pos,now_tick,&chosen);
            auto offer=chosen;
            bool offered=director_team_task(p,offer);
            if (!offered) {
                director_task(p,offer);
                offered=offer.kind!=chosen.kind || offer.key!=chosen.key;
            }
            if (offered && reason_take_advice(p,chosen,offer,my_pos,now_tick,temper.team))
                chosen=offer;
        } else if (carried || !director_team_task((int)player_absolute_index, chosen)) {
            bot_choose_task((int)player_absolute_index, my_player_index, my_pos, now_tick, &chosen);
            if (!carried)
                director_task((int)player_absolute_index, chosen);
        }
        if (chosen.kind != task.kind || chosen.key != task.key || chosen.player_abs != task.player_abs) {
            if (reasoning==2) {
                brain.route_tick=brain.hold_until_tick=brain.regroup_until_tick=0;
                brain.focus_until_tick=brain.task_spot_tick=0;
                brain.lane_node=-1;
                brain.hold_on_arrival=false;
            }
            tele_event(now_tick, player_absolute_index, "task", (long)(chosen.kind * 10 + chosen.weight),
                chosen.kind == _bot_task_hunt ? chosen.player_abs : (long)chosen.key);
            tele_event(now_tick, player_absolute_index, "taskat", (long)(chosen.pos.x * 100.0f),
                (long)(chosen.pos.y * 100.0f));
            tele_event(now_tick, player_absolute_index, "taskz", (long)(chosen.pos.z * 100.0f), 0);
        }
        if (brain.task_carrying != (carried != 0)) {
            brain.lane_node = -1;
            brain.motion.response.move_until = brain.motion.response.wait_until = 0;
            brain.motion.response.next_move = 0;
            brain.route_tick = 0;
        }
        if (chosen.kind == _bot_task_escort)
            brain.motion.response.escort_check = now_tick;
        task = chosen;
        brain.task_tick = now_tick + 20 + (long)(bot_rand() % 12u);
        brain.task_carrying = (carried != 0);
    }
    // Something that moves is followed from tick to tick.
    if (task.kind == _bot_task_hunt) {
        // A moving opponent's live origin and velocity are private. Pursue
        // only the last reported point or an intercept on its known route.
        real_point3d at;
        if (!director_reported_player((int)player_absolute_index, (int)task.player_abs, now_tick, &at)) {
            task.kind = _bot_task_none;
            brain.task_tick = now_tick;
            brain.hunt_cutting_off = false;
        } else {
            task.pos = at;
            brain.hunt_cutting_off = task.has_dest && vec_dist_2d(at, task.dest) > 8.0f &&
                vec_dist_2d(my_pos, task.dest) < vec_dist_2d(at, task.dest);
            if (brain.hunt_cutting_off) {
                task.pos.x += (task.dest.x - at.x) * 0.35f;
                task.pos.y += (task.dest.y - at.y) * 0.35f;
                task.pos.z += (task.dest.z - at.z) * 0.35f;
            }
            if (g_game.engine == _game_engine_oddball && !carried && !in_vehicle &&
                !bot_ab_off(player_absolute_index, _bot_ab_pursuit)) {
                const auto report = director_contact((int)player_absolute_index, (int)task.player_abs, now_tick, false);
                journey_observe(settled, task.object_index, at, report.tick,
                    report.source != _pic_heard && report.source != _pic_tracker);
                // (Where it cannot find a way to them there is nothing to gain by insisting.)
                const bool no_way = now_tick < brain.hunt_blocked_until && brain.hunt_blocked_unit == task.object_index &&
                    vec_dist_sq(at, brain.hunt_blocked_at) < 4.0f;
                if (!no_way)
                    pursuit_drive = journey_drive(settled, task.object_index, now_tick, temper.objective, temper.bold);
                if (pursuit_drive > 0.0f) {
                    task.pos = journey_aim(settled, at, vec_dist(my_pos, at));
                    if (!settled.noted) {
                        settled.noted = true;
                        tele_event(now_tick, player_absolute_index, "pursuit", task.player_abs, settled.held);
                    }
                }
            }
        }
    } else if (!task.directed && task.kind == _bot_task_escort) {
        if (task.object_index != NONE && object_try_and_get_unsafe_and_verify_type(task.object_index, _object_mask_unit)) {
            if (task.kind == _bot_task_escort && task.has_dest) {
                // Reproject the screen as the carrier moves. Following the unit
                // origin here used to erase the chosen lead on the very same tick.
                if (now_tick >= brain.motion.response.escort_check) {
                    real_point3d at;
                    object_get_origin(task.object_index, &at);
                    task.pos = travel_escort((int)player_absolute_index, task, at, now_tick);
                    brain.motion.response.escort_check = now_tick + 6;
                }
            } else {
                object_get_origin(task.object_index, &task.pos);
            }
        } else {
            task.kind = _bot_task_none;
            brain.task_tick = now_tick;
        }
    } else if (task.kind == _bot_task_take) {
        // (A flag at home is fixed to its stand, so whether somebody has it is asked of the game, not of the object.)
        const s_multiplayer_weapon_tracker *tr = bot_objective_tracker(task.object_index);
        if (tr && tr->carrier_player_index == NONE &&
            object_try_and_get_unsafe_and_verify_type(task.object_index, _object_mask_all))
        {
            object_get_origin(task.object_index, &task.pos);
        } else {
            task.kind = _bot_task_none; // gone, or someone has it now
            brain.task_tick = now_tick;
        }
    }
    }
    // What a teammate told it to do comes before its own choice (mp_bots_orders.inl).
    bot_order_apply((int)player_absolute_index, now_tick, me->unit_index, my_pos, in_vehicle, carried != 0, brain);
    s_bot_task task = brain.task;
    if (test_journey) {
        obj_task(&task, _bot_task_hunt, 2,
            sim_journey_goal((int)player_absolute_index & 15, me->unit_index, now_tick, my_pos, bot_motor_airborne(my_unit)));
        task.directed = true;
    }

    // ---- 1c. Vehicles: in one, everything from here on is the vehicle's (mp_bots_vehicles.inl). On foot, a
    // vehicle worth getting into becomes what the bot is doing until it is in it. ----
    const bool vehicles_on = !bot_ab_off(player_absolute_index, _bot_ab_vehicles);
    if (in_vehicle && vehicles_on) {
        s_veh_ctx vc;
        memset(&vc, 0, sizeof(vc));
        vc.now_tick = now_tick;
        vc.abs = player_absolute_index;
        vc.me = me;
        vc.my_unit = my_unit;
        vc.brain = &brain;
        vc.skill = &skill;
        vc.dt = dt;
        vc.my_pos = my_pos;
        vc.my_eye = my_eye;
        vc.enemy_unit = best_enemy_unit;
        vc.enemy_pos = enemy_pos;
        vc.enemy_vel = enemy_vel;
        vc.enemy_dist = best_enemy_dist;
        vc.enemy_vehicle_index = enemy_vehicle_index;
        vc.has_enemy_area = has_enemy_area;
        vc.enemy_area_pos = enemy_area_pos;
        vc.task = &task;
        vc.carrying = (carried != 0);
        vc.cur_shield = cur_shield;
        vc.recently_hit = recently_hit;
        vc.action = action;
        return bot_vehicle_act(vc);
    }
    real_point3d board_look = my_pos;
    const int squad_slot = (int)player_absolute_index & 15;
    const bool team_sense = team_game && !test_journey && !in_vehicle &&
        !(bot_sim_ab_mask() & _bot_ab_team) && g_director.units[squad_slot] == me->unit_index;
    const auto &order = g_director.order[squad_slot];
    const int directive = team_sense && task.directed && task.key == team_task_key(order) ? order.role : _dir_free;
    // Permit a long wing move by vehicle. A nearby vehicle cannot replace a
    // returner, escort or other time-sensitive assignment.
    const bool transport = (directive == _dir_advance || directive == _dir_flank) &&
        vec_dist_sq(my_pos, task.pos) > 18.0f*18.0f;
    if (!in_vehicle && vehicles_on && !carried && (!task.directed || transport) &&
        !(task.kind == _bot_task_take && g_director.order[player_absolute_index & 15].role == _dir_recover)) {
        float trip = (task.kind == _bot_task_take || task.kind == _bot_task_carry || task.kind == _bot_task_hunt ||
            task.kind == _bot_task_stand || transport) ? vec_dist(my_pos, task.pos)
            : (has_enemy_area ? enemy_area_dist : 0.0f);
        bool enemy_near = (best_enemy_unit != 0 && best_enemy_dist < 20.0f) || recently_hit;
        bool posted = !transport && (task.kind == _bot_task_guard || task.kind == _bot_task_escort);
        veh_on_foot(now_tick, (int)player_absolute_index, my_pos, carried != 0, enemy_near, trip, posted, &task, &board_look);
    }
    // Only the real target or its scoring area can satisfy the task.
    const float task_dist = vec_dist(my_pos, task.pos);
    const int duty = task.directed ? directive : _dir_free;
    const bool interaction = duty == _dir_defuse || duty == _dir_return;
    const int team_side = g_director.sides[squad_slot];
    const auto *duties = duty && team_side >= 0 && team_side < 16 ? &g_director.strategy[team_side].plan : nullptr;
    const bool close_clock = interaction && duties && duties->deadline >= 0 &&
        duties->deadline - duties->work < duties->jobs[squad_slot].eta + 60;
    const bool task_inside = (task.kind == _bot_task_stand) &&
        (task.area ? obj_in_area(task.area, my_pos) : duty == _dir_return ? task_dist < task.radius
                   : (vec_dist_2d(my_pos, task.pos) < task.radius && fabsf(my_pos.z - task.pos.z) < 1.2f));
    const bool task_goto = (task.kind == _bot_task_take || task.kind == _bot_task_carry || task.kind == _bot_task_hunt ||
        task.kind == _bot_task_board || (task.kind == _bot_task_stand && !task_inside));
    const bool task_roam = (task.kind == _bot_task_guard || task.kind == _bot_task_escort);
    const float fight_odds = !team_sense || !best_enemy_unit ? 0.5f :
        team_fight_odds(g_director.view[squad_slot], g_director.players, squad_slot, my_pos, enemy_pos, now_tick,
            enemies_visible_count, can_recharge ? cur_shield : cur_body, best_enemy_unit->object.shield_vitality,
            threat_sense ? brain.target_danger : 1.0f, wep_reach, best_enemy_dist, primary_empty, temper.bold);
    const bool unsupported = fight_odds < k_team_underdog && !holding_melee_only && best_enemy_dist > 5.0f &&
        !carried && !task_inside && !team_primary(duty);

    // ---- 1c. Focus: the objective or the fight, for the next while (mp_bots_game.inl) ----
    int focus = _focus_free;
    bool pass_contact = false;
    {
        s_focus_input fi;
        memset(&fi, 0, sizeof(fi));
        fi.now = now_tick;
        fi.inside = task_inside;
        fi.going = task_goto;
        fi.carried = (carried != 0);
        fi.enemy = (best_enemy_unit != 0);
        fi.enemy_is_quarry = (best_enemy_unit != 0 && task.kind == _bot_task_hunt &&
            (best_enemy_handle & 0xFFFF) == task.player_abs);
        fi.enemy_dist = best_enemy_unit ? best_enemy_dist : 1e30f;
        fi.relevance = threat_sense ? brain.target_relevance : 1.0f;
        fi.danger = threat_sense ? brain.target_danger : 1.0f;
        fi.hurt_by_him = (best_enemy_unit != 0 && (best_enemy_handle & 0xFFFF) == brain.last_attacker_abs &&
            now_tick - brain.last_damage_tick <= 60);
        fi.last_damage_tick = brain.last_damage_tick;
        if (g_game.engine == _game_engine_oddball && task.kind == _bot_task_hunt &&
            fi.enemy && !fi.enemy_is_quarry && !carried && !in_vehicle)
            pass_contact = journey_pass_contact(my_pos, task.pos, enemy_pos, fi.hurt_by_him,
                best_enemy_dist < 2.5f || (recently_hit && cur_shield < 0.35f));
        if (pursuit_drive > 0.0f && task.kind == _bot_task_hunt && fi.enemy && !fi.enemy_is_quarry) {
            // Being shot at from across the map by somebody else is how a settled holder gets left alone.
            const bool was = settled.pressing;
            const bool press = journey_press(settled, pursuit_drive, now_tick, best_enemy_dist,
                can_recharge ? cur_shield : cur_body, recently_hit,
                !journey_pass_contact(my_pos, task.pos, enemy_pos, false, false),
                (recently_hit && (can_recharge ? cur_shield : cur_body) < 0.35f) || (threat_sense && brain.target_danger >= 2.4f),
                temper.bold);
            if (press != was)
                tele_event(now_tick, player_absolute_index, "press", press ? 1 : 0, (long)(best_enemy_dist * 100.0f));
            pass_contact = pass_contact || press;
        }
        fi.pursuit = pursuit_drive;
        fi.pass_contact = pass_contact;
        focus = game_decide_focus(brain, player_absolute_index, task, fi);
    }
    const bool objective_focus = (focus == _focus_objective);
    if (objective_focus && (task_goto || task_inside)) {
        // No perch to keep and no position to hold for its own sake: the objective is the position.
        brain.hold_until_tick = 0;
        brain.hold_on_arrival = false;
        brain.fight_spot_node = -1;
    }

    // ---- 2. Staying alive: break off a losing fight and get behind cover ----
    bool retreating = (now_tick < brain.retreat_until_tick);
    bool know_threat = (brain.threat_pos.x != 0.0f || brain.threat_pos.y != 0.0f);
    // (Carrying a flag or the bomb, the way out of a fight is the way home. With the ball, or as the VIP, a bot
    // breaks off from anyone who is not right on top of it, whatever state it is in.)
    if (!retreating && (!holding_melee_only || task.shy) && !(carried && !task.shy) && !in_vehicle && know_threat &&
        now_tick >= brain.cover_check_tick &&
        now_tick - brain.retreat_started_tick > (task.shy ? 90 : 240) && !bot_ab_off(player_absolute_index, _bot_ab_retreat) &&
        bot_intent_allow_cover_enter((int)player_absolute_index, me->unit_index, now_tick, can_recharge ? cur_shield : cur_body, task.shy))
    {
        bool threatened = (best_enemy_unit != 0 || recently_hit);
        float enemy_shield = best_enemy_unit ? best_enemy_unit->object.shield_vitality : 1.0f;
        // Both players one shot from dead and close: backing off just hands over the kill, so finish it.
        bool finish_it = (best_enemy_unit && enemy_shield <= 0.20f + 0.06f * temper.bold &&
            best_enemy_dist < 7.0f + 2.0f * temper.bold);
        // Losing: shield mostly gone while theirs is well ahead, or more than one enemy on the bot, or being hit by
        // someone it cannot see.
        // (On the objective, or on the way to it, in a game won there: a player stays on it longer and only gives
        // way when nearly dead.)
        // (Holding the objective with it put first: only when all but dead. A player in the hill stays in the hill.)
        const bool holding_objective = (objective_focus && task_inside);
        const bool objective_push = ((objective_focus || game_objective_first()) && task.kind != _bot_task_hunt &&
            (task_inside || task_goto));
        // Ahead in a one-on-one (their shield is the lower): see it through.
        // (Someone hitting it from where it cannot see is a second enemy all the same.)
        const bool unseen_hitter = (hitter_abs != NONE && !hitter_in_view && best_enemy_unit != 0);
        bool winning = (!unsupported && best_enemy_unit != 0 && enemies_visible_count <= 1 && !unseen_hitter &&
            enemy_shield < cur_shield - 0.05f + 0.08f * temper.bold);
        bool keep_away = (task.shy && best_enemy_unit != 0 && best_enemy_dist > 4.0f);
        // Without regeneration, use short breaks only for actual pressure.
        bool break_contact = !can_recharge && !holding_objective && !finish_it &&
            (recently_hit || enemies_visible_count > 1);
        // Prefer holding a supported angle in comfortable range. Require
        // nearby help on the same mapped floor, not just similar XY.
        float trade_bias = 0.0f;
        if (answer_sense && best_enemy_unit && recently_hit && cur_shield > 0.38f &&
            !objective_push && !finish_it && !winning) {
            if (best_enemy_dist > wep_ideal * 1.6f)
                trade_bias = -0.35f;
            else if (team_game && enemies_visible_count == 1 && !unseen_hitter) {
                int here = bot_surface_place(my_pos);
                for (int ally = 0; here >= 0 && ally < 16; ++ally) {
                    const auto &mate = g_obj_players[ally];
                    if (ally != player_absolute_index && mate.alive && mate.present &&
                        mate.side == g_obj_players[player_absolute_index].side &&
                        vec_dist_sq(my_pos, mate.pos) < 36.0f && bot_surface_place(mate.pos) == here) {
                        trade_bias = 0.30f;
                        break;
                    }
                }
            }
        }
        if (team_sense && answer_sense && !objective_push)
            trade_bias += clampf((fight_odds - 0.5f)*2.0f, -0.5f, 0.4f);
        bool wants_cover = keep_away || break_contact || (can_recharge && threatened && !finish_it && !winning &&
            bot_should_disengage_for_cover(cur_shield, best_enemy_unit != 0, enemy_shield,
                best_enemy_dist, holding_melee_only, holding_objective, objective_push, recently_hit,
                enemies_visible_count + (unseen_hitter ? 1 : 0),
                answer_sense && (best_enemy_unit != 0 || hitter_abs != NONE),
                // (Less bold against someone who has had the better of it all match.)
                temper.bold + trade_bias - 0.6f * bot_char_wary_of((int)player_absolute_index,
                    best_enemy_unit ? (int)(best_enemy_handle & 0xFFFF) : (hitter_abs != NONE ? (int)hitter_abs : -1))));
        // (With shield to spare it is only worth it for cover close by: a long run across the open with its back
        // turned is worse than fighting on.)
        const bool early_break = (wants_cover && !keep_away && cur_shield > 0.38f);
        // (Simulation, with early breaks switched off for this bot: mark where it would have made one, so the two
        // ways can be compared on what happened next.)
        if (!answer_sense && !wants_cover && threatened && !finish_it && !winning && cur_shield > 0.38f &&
            now_tick - brain.would_break_tick > 240 &&
            bot_should_disengage_for_cover(cur_shield, best_enemy_unit != 0, enemy_shield, best_enemy_dist,
                holding_melee_only, holding_objective, objective_push, recently_hit,
                enemies_visible_count + (unseen_hitter ? 1 : 0), best_enemy_unit != 0 || hitter_abs != NONE, 0.0f))
        {
            brain.would_break_tick = now_tick;
            tele_event(now_tick, player_absolute_index, "wouldbreak", (long)(cur_shield * 100.0f),
                best_enemy_unit ? (long)(best_enemy_unit->object.shield_vitality * 100.0f) : -1);
        }
        if (wants_cover) {
            // Try immediate nearby geometry first (1.2..4.2 wu behind the closest wall, pillar, or crate) so bots
            // duck cleanly behind local cover instead of sprinting across open rooms to distant waypoints.
            const real_point3d *keep_near = (objective_focus && (task_goto || task_inside)) ? &task.pos : 0;
            real_point3d cover_pos = my_pos;
            int cover_node = -1;
            bool need_crouch = false;
            real_point3d extra_t[2];
            int extra_n = 0;
            if (unseen_hitter && (brain.hurt_pos.x != 0.0f || brain.hurt_pos.y != 0.0f))
                extra_t[extra_n++] = brain.hurt_pos; // (out of his sight too, as near as the bot can tell where he is)
            for (int vi = 0; vi < vis_enemy_cnt && extra_n < 2; vi++) {
                if (vec_dist_sq(vis_enemy_pos[vi], brain.threat_pos) > 2.25f)
                    extra_t[extra_n++] = vis_enemy_pos[vi];
            }
            bool got_cover = bot_find_local_cover(my_pos, brain.threat_pos, me->unit_index, keep_near, &cover_pos,
                extra_t, extra_n, &need_crouch);
            if (!got_cover) {
                need_crouch = false;
                int from_node = nav_find_nearest_reachable(my_pos, me->unit_index, &brain, now_tick);
                got_cover = find_cover_position(my_pos, brain.threat_pos, from_node, -1, &cover_pos, &cover_node, 0,
                    keep_near, places_sense ? g_pic_threat[player_absolute_index & 15] : 0);
            }
            if (got_cover && early_break &&
                bot_approach_cost(bot_surface_place(my_pos), cover_pos, vec_dist(my_pos, cover_pos)) > 7.0f)
                got_cover = false;
            if (got_cover) {
                if (early_break)
                    tele_event(now_tick, player_absolute_index, "break", (long)(cur_shield * 100.0f),
                        best_enemy_unit ? (long)(best_enemy_unit->object.shield_vitality * 100.0f) : -1);
                brain.retreat_until_tick = now_tick + ((can_recharge || keep_away) ? 300 : 75);
                brain.retreat_started_tick = now_tick;
                brain.retreat_early = early_break;
                // (One burst down and out of sight is not a reason to wait for a full shield: see below.)
                brain.retreat_exit_shield = (early_break && cur_shield > 0.62f) ? 2.0f : 0.75f;
                brain.cover_repicks = 0;
                brain.cover_tried[0] = brain.cover_tried[1] = brain.cover_tried[2] = brain.cover_tried[3] = 0;
                brain.cover_pos = cover_pos;
                brain.cover_node = cover_node;
                brain.has_cover = true;
                brain.cover_crouch = need_crouch;
                brain.cover_check_tick = now_tick + 15;
                brain.route_tick = 0;
                brain.hold_until_tick = 0;
                brain.hold_on_arrival = false;
                brain.cover_nade_pending = true;
                retreating = true;
                bot_intent_on_cover_enter((int)player_absolute_index, me->unit_index, now_tick);
                tele_event(now_tick, player_absolute_index, "retreat", (long)(cur_shield * 100.0f),
                    (long)(vec_dist_2d(my_pos, cover_pos) * 100.0f));
            } else {
                brain.cover_check_tick = now_tick + 20;
            }
        }
    }
    // ---- 2b. An enemy vehicle the bot can do little to, and that can do plenty to it ----
    // Standing off and plinking at it is how a whole team gets cut down. A player gets on it when it is near and
    // slow enough to board, and otherwise gets out of its sight until it has gone or turned away. (A bot carrying
    // something, or with a job that will not wait, gets on with that instead; one with a weapon that can hurt it
    // never comes here: it shoots.)
    bool rush_big = false;
    if (threat_sense && !in_vehicle && !carried && brain.big_vehicle != NONE && now_tick - brain.big_tick <= 30 &&
        brain.big_danger >= 2.4f && !(task_goto && task.weight >= 2) && !(objective_focus && brain.big_dist > 8.0f))
    {
        const bool hiding = (retreating && now_tick < brain.hide_until_tick);
        const bool was_rushing = (now_tick - brain.rush_tick <= 15);
        // (Once in cover it stays there unless the vehicle comes right up to it: no darting out and back as the
        // vehicle speeds up and slows down.)
        const bool can_board = (vehicles_on && brain.big_kind != _threat_air && cur_shield > 0.25f && (!retreating || hiding) &&
            brain.big_dist < (was_rushing ? 28.0f : hiding ? 12.0f : 22.0f) &&
            brain.big_speed < (was_rushing ? 7.0f : hiding ? 3.0f : 4.0f) && fabsf(brain.big_pos.z - my_pos.z) < 5.0f);
        if (can_board) {
            if (!was_rushing)
                tele_event(now_tick, player_absolute_index, "vrush", (long)(brain.big_dist * 100.0f), brain.big_kind);
            brain.rush_tick = now_tick;
            rush_big = true;
            if (retreating) {
                brain.retreat_until_tick = now_tick;
                brain.hide_until_tick = now_tick;
                retreating = false;
                bot_intent_on_cover_exit((int)player_absolute_index, me->unit_index, now_tick, false);
            }
        } else if (hiding) {
            if (brain.big_tick == now_tick)
                brain.threat_pos = brain.big_pos; // (what the cover has to block)
        } else if (!retreating && now_tick >= brain.cover_check_tick && !bot_ab_off(player_absolute_index, _bot_ab_retreat)) {
            int from_node = nav_find_nearest_reachable(my_pos, me->unit_index, &brain, now_tick);
            real_point3d cover_pos = my_pos;
            int cover_node = -1;
            if (find_cover_position(my_pos, brain.big_pos, from_node, -1, &cover_pos, &cover_node)) {
                brain.retreat_until_tick = now_tick + 300;
                brain.hide_until_tick = now_tick + 300;
                brain.retreat_started_tick = now_tick;
                brain.retreat_early = false;
                brain.retreat_exit_shield = 0.75f;
                brain.cover_repicks = 0;
                brain.cover_tried[0] = brain.cover_tried[1] = brain.cover_tried[2] = brain.cover_tried[3] = 0;
                brain.cover_pos = cover_pos;
                brain.cover_node = cover_node;
                brain.has_cover = true;
                brain.cover_check_tick = now_tick + 15;
                brain.route_tick = 0;
                brain.hold_until_tick = 0;
                brain.hold_on_arrival = false;
                brain.cover_nade_pending = false;
                brain.threat_pos = brain.big_pos;
                retreating = true;
                bot_intent_on_cover_enter((int)player_absolute_index, me->unit_index, now_tick);
                tele_event(now_tick, player_absolute_index, "vhide", (long)(brain.big_dist * 100.0f),
                    brain.big_kind * 1000 + (long)(brain.big_danger * 100.0f));
            } else {
                brain.cover_check_tick = now_tick + 30;
            }
        }
    }
    if (retreating) {
        // (Hiding from a vehicle is not over when the shield is back.)
        // In cover from a vehicle for three seconds, shield up: time to move on somewhere it cannot see (the plan
        // to relocate takes it from there) rather than sit there waiting to be found.
        bool hid_long_enough = (now_tick < brain.hide_until_tick && brain.has_cover &&
            vec_dist_2d(my_pos, brain.cover_pos) < 1.5f && now_tick - brain.retreat_started_tick > 90 &&
            !bot_ab_off(player_absolute_index, _bot_ab_plan));
        if (hid_long_enough) {
            brain.hide_until_tick = now_tick;
            brain.plan_think_tick = now_tick;
        }
        // Stepped out of sight after a hit from somewhere it could not see, nothing since, and most of a shield
        // left: that was the point of it. Out again, this time looking the way the shot came from.
        bool stepped_out = (brain.retreat_early && cur_shield > 0.62f && !best_enemy_unit && brain.has_cover &&
            vec_dist_2d(my_pos, brain.cover_pos) < 1.5f && now_tick - brain.last_damage_tick > 45);
        if (stepped_out) {
            brain.hurt_yaw = wrap_yaw(atan2f(brain.hurt_pos.y - my_pos.y, brain.hurt_pos.x - my_pos.x));
            brain.hurt_react_tick = now_tick;
            brain.hurt_turn_until_tick = now_tick + 45;
        }
        float exit_shield = brain.retreat_exit_shield > 0.0f ? brain.retreat_exit_shield : 0.75f;
        bool clear_of_pressure = !can_recharge && !task.shy &&
            ((!best_enemy_unit && now_tick - brain.last_damage_tick > 15) ||
                now_tick - brain.retreat_started_tick >= 75);
        if ((clear_of_pressure || cur_shield >= exit_shield || stepped_out) && now_tick >= brain.hide_until_tick &&
            !(task.shy && now_tick - brain.target_lost_tick < 60))
        {
            brain.retreat_until_tick = now_tick;
            retreating = false;
            bot_intent_on_cover_exit((int)player_absolute_index, me->unit_index, now_tick, false);
            tele_event(now_tick, player_absolute_index, clear_of_pressure ? "clear" : "recovered", now_tick - brain.retreat_started_tick, 0);
        } else if (now_tick >= brain.cover_check_tick) {
            brain.cover_check_tick = now_tick + 15;
            // Standing in the chosen cover and still being looked at: it is not cover.
            bool exposed = (brain.has_cover && vec_dist_2d(my_pos, brain.cover_pos) < 1.3f &&
                (best_enemy_unit != 0 || (now_tick < brain.hide_until_tick && now_tick - brain.big_tick <= 2)));
            if (!brain.has_cover || exposed) {
                bool give_up_cover = false;
                bool allow_repick = bot_intent_allow_cover_repick((int)player_absolute_index, me->unit_index, now_tick,
                    brain.has_cover, exposed, &give_up_cover);
                if (give_up_cover) {
                    brain.retreat_until_tick = now_tick;
                    retreating = false;
                    bot_intent_on_cover_exit((int)player_absolute_index, me->unit_index, now_tick, true);
                    tele_event(now_tick, player_absolute_index, "no_cover", 0, 0);
                } else if (allow_repick) {
                    int from_node = nav_find_nearest_reachable(my_pos, me->unit_index, &brain, now_tick);
                    real_point3d cover_pos = my_pos;
                    int cover_node = -1;
                    // Spots that did not work out are excluded so the bot stops running from one to the next.
                    if (brain.cover_node >= 0)
                        brain.cover_tried[brain.cover_repicks & 3] = (short)(brain.cover_node + 1);
                    const real_point3d *keep_near = (objective_focus && (task_goto || task_inside)) ? &task.pos : 0;
                    bool repicked = false;
                    bool repick_crouch = false;
                    if (++brain.cover_repicks <= 4) {
                        if (!exposed) {
                            real_point3d extra_t[2];
                            int extra_n = 0;
                            for (int vi = 0; vi < vis_enemy_cnt && extra_n < 2; vi++) {
                                if (vec_dist_sq(vis_enemy_pos[vi], brain.threat_pos) > 2.25f)
                                    extra_t[extra_n++] = vis_enemy_pos[vi];
                            }
                            repicked = bot_find_local_cover(my_pos, brain.threat_pos, me->unit_index, keep_near,
                                &cover_pos, extra_t, extra_n, &repick_crouch);
                        }
                        if (!repicked) {
                            repick_crouch = false;
                            repicked = find_cover_position(my_pos, brain.threat_pos, from_node, exposed ? brain.cover_node : -1,
                                &cover_pos, &cover_node, brain.cover_tried, keep_near,
                                places_sense ? g_pic_threat[player_absolute_index & 15] : 0);
                        }
                    }
                    if (repicked) {
                        brain.cover_pos = cover_pos;
                        brain.cover_node = cover_node;
                        brain.has_cover = true;
                        brain.cover_crouch = repick_crouch;
                        brain.route_tick = 0;
                    } else {
                        // Nowhere left to hide: stand and fight.
                        brain.retreat_until_tick = now_tick;
                        retreating = false;
                        bot_intent_on_cover_exit((int)player_absolute_index, me->unit_index, now_tick, true);
                        tele_event(now_tick, player_absolute_index, "no_cover", 0, 0);
                    }
                }
            }
        }
    }
    // Caught in the open at the cover spot by someone who can see the bot: fight (and look for better cover)
    // rather than stand there.
    bool running_to_cover = (retreating && brain.has_cover &&
        !(best_enemy_unit != 0 && vec_dist_2d(my_pos, brain.cover_pos) < 1.0f));
    s_brain_answer reasoning_answer={};
    if (reasoning) {
        s_brain_view view={};
        view.now=now_tick; view.unit=me->unit_index; view.self=squad_slot; view.side=team_side;
        view.position=my_pos; view.destination=task.pos; view.task=task.kind;
        view.contact=best_enemy_unit!=0; view.weak=enemy_weak; view.armed=!primary_empty && !holding_melee_only;
        view.escaping=running_to_cover; view.vitality=can_recharge?cur_shield:cur_body;
        view.odds=fight_odds; view.team=temper.team; view.bold=temper.bold;
        view.urgency=world_urgency(g_obj_players[squad_slot].side);
        // team_bind uses escort movement even for a spare attacker on a wing.
        // Only a real carrier screen needs relief before leaving that lane.
        bool wing=duty==_dir_flank || duty==_dir_advance;
        bool screen=task.kind==_bot_task_escort && (!wing || (duties && duties->last_runner &&
            duties->jobs[squad_slot].subject==duties->last_runner-1 && now_tick-duties->held_at<30));
        bool fixed=carried || interaction || task_inside || team_primary(duty) || task.weight>=3;
        view.protected_job=fixed || screen || duty==_dir_anchor;
        view.local_guard=!fixed && duty==_dir_anchor && !screen;
        view.flexible=!fixed && (duty==_dir_anchor || duty==_dir_cover || screen);
        view.duty_object=task.object_index;
        if (view.flexible && task.directed && duties)
            view.duty_object=screen?duties->jobs[squad_slot].subject:duties->jobs[squad_slot].object;
        view.blocked=now_tick<brain.no_route_until_tick;
        view.busy=best_enemy_unit && (best_enemy_dist<6.f || recently_hit);
        view.need=team_sense && best_enemy_unit && (unsupported || enemies_visible_count>1 ||
            view.vitality<0.35f || carried);
        float speed=g_phys.run_speed>0.5f?g_phys.run_speed:2.25f;
        view.cover_seconds=running_to_cover?reason_distance(squad_slot,my_pos,brain.cover_pos,now_tick)/speed:0.f;
        for (int i=0;i<16;i++) {
            const auto &mate=g_reason_read[i];
            view.distance[i]=team_sense && team_side>=0 && i!=squad_slot && mate.unit &&
                mate.side==team_side && vec_dist_sq(my_pos,mate.position)<24.f*24.f ?
                reason_distance(squad_slot,my_pos,mate.position,now_tick):-1.f;
        }
        reasoning_answer=reason_decide(view,g_reason_read);
        if (running_to_cover && (now_tick%15==squad_slot%15 || !g_reason_read[squad_slot].unit))
            tele_event(now_tick,squad_slot,"exposure",(long)(view.cover_seconds*30),
                (long)(100*reasoning_answer.cover_delta));
    }

    // ---- 3. Where to go ----
    real_point3d pickup_pos = my_pos;
    bool want_pickup = false;
    bool pickup_detour = false; // worth leaving the way for
    float held_value = (wep_use.valid && !primary_empty) ? bot_weapon_value(wep_use) : 0.0f;
    float other_value = (other_wslot >= 0 && other_has_shots) ? bot_weapon_value(other_use) : 0.0f;
    if (!weapon_sense) {
        if (!carried && !best_enemy_unit && !retreating && (primary_empty || bot_rand_float() < skill.pickup_desire * 0.06f)) {
            if (find_nearby_weapon_pickup(my_pos, primary_empty ? 15.0f : 5.5f, &pickup_pos))
                want_pickup = true;
        }
    } else if (carried) {
        brain.pickup_wanted = false; // (taking a weapon would drop what it is carrying)
    } else if (!retreating && !in_vehicle) {
        // Out of a fight (or with nothing left to fire), a look round once a second for a weapon lying about that
        // beats the worse of the two carried: anything at all with a hand free. What it is worth decides how far
        // the bot will go for it.
        bool calm = (!best_enemy_unit && now_tick - brain.last_damage_tick > 60);
        if (!calm && !primary_empty) {
            brain.pickup_wanted = false;
        } else if (now_tick >= brain.pickup_scan_tick) {
            brain.pickup_scan_tick = now_tick + 30;
            float bar = (carried_count < 2) ? 0.0f : (held_value < other_value ? held_value : other_value) * 1.25f + 0.05f;
            const real_point3d *ignore = (now_tick < brain.pickup_ignore_until_tick) ? &brain.pickup_ignore_spot : 0;
            real_point3d spot = my_pos;
            float value = 0.0f;
            // On the way somewhere with a plan: only what is near the way, unless there is nothing left to fire.
            bool on_plan = (!primary_empty && (brain.plan_kind != 0 || duty == _dir_search ||
                (game_objective_first() && task.kind != _bot_task_none && task.kind != _bot_task_guard &&
                 task.kind != _bot_task_escort)));
            float reach = on_plan ? 14.0f : 34.0f;
            if (brain.pickup_wanted) {
                float to_it = vec_dist(my_pos, brain.pickup_spot) + 1.0f; // (the one already set off for)
                if (to_it > reach)
                    reach = to_it;
            }
            int my_side_cur = g_obj_players[player_absolute_index & 15].side;
            bool got_wep = find_weapon_worth_taking((int)player_absolute_index, my_side_cur, my_pos, reach, bar,
                primary_def_index, other_def_index, ignore, &spot, &value);
            real_point3d eq_spot = my_pos;
            float eq_value = 0.0f;
            bool eq_powerup = false;
            bool got_eq = !primary_empty && find_equipment_worth_taking((int)player_absolute_index, my_side_cur, my_pos, reach,
                my_unit->unit.equipment_object_index != NONE, ignore, &eq_spot, &eq_value, &eq_powerup);
            bool pick_eq = false;
            if (got_eq) {
                float eq_score = eq_value / (vec_dist(my_pos, eq_spot) + 2.0f);
                float wep_score = got_wep ? (value / (vec_dist(my_pos, spot) + 2.0f)) : -1.0f;
                if (eq_score > wep_score) {
                    spot = eq_spot;
                    value = eq_value;
                    pick_eq = true;
                }
            }
            if (got_wep || got_eq) {
                // Already on the way to one: another has to be clearly better to turn round for.
                if (brain.pickup_wanted && vec_dist_sq(spot, brain.pickup_spot) > 1.0f && value < brain.pickup_value * 1.3f) {
                    spot = brain.pickup_spot;
                    value = brain.pickup_value;
                    pick_eq = brain.pickup_is_equip;
                    eq_powerup = brain.pickup_is_powerup;
                }
                if (!brain.pickup_wanted || vec_dist_sq(spot, brain.pickup_spot) > 1.0f) {
                    brain.pickup_since_tick = now_tick;
                    tele_event(now_tick, player_absolute_index, pick_eq ? (eq_powerup ? "wantpw" : "wanteq") : "want",
                        (long)(value * 100.0f), (long)(vec_dist(my_pos, spot) * 100.0f));
                }
                brain.pickup_wanted = true;
                brain.pickup_is_equip = pick_eq;
                brain.pickup_is_powerup = pick_eq && eq_powerup;
                brain.pickup_spot = spot;
                brain.pickup_value = value;
            } else {
                brain.pickup_wanted = false;
                brain.pickup_is_equip = false;
                brain.pickup_is_powerup = false;
            }
        }
        if (brain.pickup_wanted) {
            if (now_tick - brain.pickup_since_tick > 360) {
                // Twelve seconds and still not there: it cannot be got to from here. Leave it be for a while.
                brain.pickup_ignore_spot = brain.pickup_spot;
                brain.pickup_ignore_until_tick = now_tick + 900;
                brain.pickup_wanted = false;
            } else {
                want_pickup = true;
                pickup_detour = true;
                pickup_pos = brain.pickup_spot;
            }
        }
    }

    // Hunting an enemy who got out of sight: first to where they were last seen, then on the way they were going.
    bool chasing = false;
    if (!best_enemy_unit && !retreating && brain.has_last_known_enemy) {
        if (vec_dist_2d(my_pos, brain.chase_pos) < 1.3f) {
            float vx = brain.last_known_enemy_vel.i, vy = brain.last_known_enemy_vel.j;
            float vlen = sqrtf(vx * vx + vy * vy);
            if (brain.chase_stage == 0 && vlen > 0.6f && g_nav.count > 0) {
                real_point3d ahead = { brain.last_known_enemy_pos.x + vx / vlen * 5.0f,
                    brain.last_known_enemy_pos.y + vy / vlen * 5.0f, brain.last_known_enemy_pos.z };
                int n = nav_find_nearest(ahead);
                if (n >= 0 && vec_dist_2d(g_nav.nodes[n].pos, ahead) < 4.0f &&
                    vec_dist_2d(g_nav.nodes[n].pos, my_pos) > 1.5f)
                {
                    brain.chase_pos = g_nav.nodes[n].pos;
                    brain.chase_stage = 1;
                    chasing = true;
                } else {
                    brain.has_last_known_enemy = false;
                }
            } else {
                brain.has_last_known_enemy = false;
            }
        } else {
            chasing = true;
        }
    }

    // ---- After a fight: stopping for a moment ----
    // The fight is over (he is dead, or gone) and nobody else is in sight. A bot used to set straight off for the
    // next thing whatever state it was in, and never stood anywhere for long: in a whole match a bot took up a
    // position once or twice. People stop. With the shield low, anyone steps out of sight of where the enemy went
    // until it is back, the bold a little later than the careful. And a patient player, having won a piece of
    // ground, stays on it a while and watches the way the enemy came, where a restless one is already off.
    if (brain.settle_recharge && (!can_recharge || cur_shield >= 0.80f || best_enemy_unit != 0 || retreating)) {
        brain.settle_recharge = false;
        if (!can_recharge || (cur_shield >= 0.80f && !best_enemy_unit && !retreating))
            brain.hold_until_tick = now_tick; // (shield back: on with it)
    }
    if (lost_target_now && !bot_ab_off(player_absolute_index, k_bot_ab_character) && !best_enemy_unit && !retreating &&
        !in_vehicle && !carried && task.kind == _bot_task_none && g_nav.count > 0 && now_tick >= brain.hold_until_tick &&
        // (Not with a nearly dead enemy just gone round the corner: he is finished off first.)
        !(brain.last_known_enemy_weak && brain.recent_target_player_index != NONE &&
            plan_player_alive((int)(brain.recent_target_player_index & 0xFFFF))))
    {
        bool low = can_recharge && (cur_shield < 0.50f - 0.18f * temper.bold);
        bool stay = (!low && temper.patient > 0.05f && bot_rand_float() < 0.08f + 0.45f * temper.patient);
        if (low || stay) {
            int node = bot_pick_settle_node(my_pos, brain.last_known_enemy_pos, !low);
            if (node >= 0) {
                brain.hold_node = node;
                brain.hold_spot = g_nav.nodes[node].pos;
                brain.hold_until_tick = now_tick + (low ? 270
                    : (long)((120.0f + (float)(bot_rand() % 150u)) * (1.0f + 0.3f * temper.patient)));
                brain.hold_shift_tick = now_tick + 75;
                brain.watch_next_tick = 0;
                brain.hold_on_arrival = false;
                brain.settle_recharge = low;
                tele_event(now_tick, player_absolute_index, "settle", low ? 1 : 0, (long)(cur_shield * 100.0f));
            }
        }
    }

    real_point3d action_pos = my_pos;
    // On the way to a position it means to hold, or holding one: gunfire elsewhere does not pull the bot off it.
    bool committed_to_spot =
        (brain.hold_on_arrival && brain.goal_node >= 0 && brain.goal_node < g_nav.count &&
            now_tick - brain.path_recalc_tick < 450) ||
        (now_tick < brain.hold_until_tick && brain.hold_node >= 0 && brain.hold_node < g_nav.count);
    // What the bot's task leaves room for: with a place or a teammate to stay around, a side trip only as far as
    // that; keeping out of the enemy's way, none.
    auto task_allows = [&](const real_point3d &where) -> bool {
        if (task.kind == _bot_task_none)
            return true;
        if (task.shy)
            return false;
        return !task_roam || game_post_allows(task, where);
    };
    if (chasing && !task_allows(brain.chase_pos)) {
        chasing = false;
        brain.has_last_known_enemy = false;
    }
    // Gunfire to go and look at (worked out below as before; a plan weighs it too).
    real_point3d heard_pos = my_pos;
    bool heard = (!best_enemy_unit && now_tick >= brain.no_route_until_tick &&
        find_nearest_action_spot(my_pos, player_absolute_index, now_tick, 28.0f,
            now_tick < brain.answered_until_tick ? &brain.answered_pos : 0, &heard_pos) && task_allows(heard_pos));

    // ---- The plan (mp_bots_plan.inl): what the bot has made up its mind to do between fights ----
    const bool plans_on = !bot_ab_off(player_absolute_index, _bot_ab_plan) && !in_vehicle && g_nav.count > 0;
    real_point3d plan_target = my_pos;
    int plan_mode = _bot_mode_roam;
    bool planned = false;
    if (plans_on) {
        s_plan_ctx pc;
        pc.preferred=reasoning!=2?_plan_none:horizon.goal==lg_enable?_plan_support:
            horizon.goal==lg_pressure?_plan_push:horizon.goal==lg_control?_plan_control:_plan_none;
        pc.now_tick = now_tick;
        pc.abs = (int)player_absolute_index;
        pc.side = g_obj_players[player_absolute_index & 15].side;
        pc.my_pos = my_pos;
        pc.cur_shield = can_recharge ? cur_shield : cur_body;
        pc.task = &task;
        pc.task_roam = task_roam;
        pc.objective_first = (carried != 0) || (task_goto && task.weight >= 2) || task.kind == _bot_task_board ||
            (duty && task_roam && task_dist > task.radius + 1.0f) ||
            task_inside || (task_goto && game_objective_first()) || objective_focus;
        pc.fighting = (best_enemy_unit != 0);
        pc.retreating = retreating;
        pc.holding_spot =
            (brain.hold_on_arrival && brain.goal_node >= 0 && now_tick - brain.path_recalc_tick < 450) ||
            (now_tick < brain.hold_until_tick && brain.hold_node >= 0);
        pc.lost_target_now = lost_target_now;
        pc.action_heard = heard;
        pc.action_pos = heard_pos;
        pc.primary_def = primary_def_index;
        pc.other_def = other_def_index;
        pc.held_value = held_value;
        pc.other_value = other_value;
        pc.has_equipment = (my_unit->unit.equipment_object_index != NONE);
        pc.game_obj_first = game_objective_first();
        planned = bot_plan_tick(brain, pc, &plan_target, &plan_mode);
        if (planned) {
            // The plan decides; the old pulls (the enemy who got away, the tracker, gunfire) wait their turn.
            chasing = false;
            brain.radar_hunting = false;
            // Approaching a power-weapon/equipment pad under `_plan_control`: enable swap/Action pickup seamlessly!
            if (brain.plan_kind == _plan_control && brain.control_pad_idx >= 0 && brain.control_pad_idx < g_pad_count) {
                const s_bot_power_pad &cpad = g_pads[brain.control_pad_idx];
                if (cpad.valid && vec_dist(my_pos, cpad.pos) < 5.0f) {
                    want_pickup = true;
                    pickup_pos = cpad.pos;
                    brain.pickup_is_equip = (cpad.kind != _bot_pad_weapon);
                    brain.pickup_is_powerup = (cpad.kind == _bot_pad_powerup);
                }
            }
        }
    }
    if (reasoning==2) {
        s_method_input method={};
        method.now=now_tick; method.task=task.kind; method.key=task.key;
        method.subject=task.player_abs; method.object=task.object_index;
        method.destination=task.pos; method.distance=task_dist;
        if (task.kind==_bot_task_none) {
            method.plan=brain.plan_kind;
            method.destination=brain.plan_pos; method.distance=vec_dist(my_pos,brain.plan_pos);
            method.key=brain.plan_kind;
            method.subject=brain.plan_kind?brain.plan_player:-1;
        }
        method.fixed=task.kind==_bot_task_stand || task.kind==_bot_task_take;
        method.critical=carried || interaction || close_clock;
        method.attack=task_goto; method.hunt=task.kind==_bot_task_hunt;
        method.guard=task.kind==_bot_task_guard;
        method.escort=task.kind==_bot_task_escort && duty!=_dir_flank && duty!=_dir_advance;
        method.crowded=reasoning_answer.split_with>=0;
        method.wide=duty==_dir_flank || duty==_dir_cutoff || (task.advice&ba_lane);
        method.flank=temper.flank; method.patient=temper.patient;
        method.risk=my_place>=0?g_pic_threat[squad_slot][my_place]:0.f;
        method.arrived=task_inside;
        method.blocked=now_tick<brain.no_route_until_tick;
        method.failed=brain.stuck_last_tick>0 && now_tick-brain.stuck_last_tick<=2;
        if (horizon.supporting!=reasoning_answer.assist && !horizon.revision) horizon.revision=rv_team;
        horizon.supporting=reasoning_answer.assist;
        if (horizon_method(horizon,method) && horizon.revision==rv_blocked) brain.route_tick=0;
    }
    bool has_action_spot = (!planned && !best_enemy_unit && !chasing && !committed_to_spot &&
        now_tick >= brain.no_route_until_tick &&
        find_nearest_action_spot(my_pos, player_absolute_index, now_tick, 28.0f,
            now_tick < brain.answered_until_tick ? &brain.answered_pos : 0, &action_pos));
    // Going to a fight has an end: close enough to see the spot, and nobody in sight to shoot. Whoever was firing
    // is a teammate, or the fight has moved on. The bot gets on with what it was doing and leaves that corner alone
    // for a while. (Without this it hovered at the edge of the shooter's spot, stepping in and out, and so did
    // every other teammate who had heard it: a knot of bots standing about.)
    if (has_action_spot && !task_allows(action_pos))
        has_action_spot = false;
    if (has_action_spot && vec_dist_2d(my_pos, action_pos) < 5.5f && fabsf(my_pos.z - action_pos.z) < 2.0f) {
        real_vector3d to_spot = { action_pos.x - my_eye.x, action_pos.y - my_eye.y, action_pos.z + 0.5f - my_eye.z };
        if (vec_dist_2d(my_pos, action_pos) < 2.8f || !bot_ray_static(my_eye, to_spot, 0)) {
            brain.answered_pos = action_pos;
            brain.answered_until_tick = now_tick + 450 + (long)(bot_rand() % 300u); // 15..25 seconds
            has_action_spot = false;
            tele_event(now_tick, player_absolute_index, "answered", (long)(vec_dist_2d(my_pos, action_pos) * 100.0f), 0);
        }
    }

    // A dot on the tracker and nobody in sight: go and find them, unless the bot is hurt (then it only keeps an
    // eye that way) or is holding a position (then it turns to face them and waits).
    // Not every dot is run down. One at the edge of the tracker is someone to keep in mind; how near it has to come
    // before the bot drops what it was doing depends on the bot (a roamer goes for nearly any, a bot that likes its
    // positions only for one that is close). The enemy it was just fighting it follows whatever the distance. Once
    // set off it sees it through.
    bool radar_hunt = false;
    if (!planned && brain.radar_player != NONE && !best_enemy_unit && !committed_to_spot && !retreating && cur_shield > 0.5f &&
        brain.radar_node >= 0 && brain.radar_node < g_nav.count && now_tick >= brain.no_route_until_tick &&
        task_allows(brain.radar_pos))
    {
        float reach = 3.6f + 4.6f * (1.0f - brain.positional);
        if (!brain.radar_hunting && (vec_dist_2d(my_pos, brain.radar_pos) < reach ||
            (brain.has_last_known_enemy && brain.radar_player == brain.recent_target_player_index)))
        {
            brain.radar_hunting = true;
            tele_event(now_tick, player_absolute_index, "rhunt", (long)(vec_dist_2d(my_pos, brain.radar_pos) * 100.0f),
                brain.radar_level);
        }
        radar_hunt = brain.radar_hunting;
    }

    bool likes_high_ground = !bot_ab_off(player_absolute_index, _bot_ab_high_ground);
    real_point3d nav_target = my_pos;
    bool has_nav_target = false;
    bool holding = false;
    bool to_fight_spot = false;     // heading for higher ground to fight from
    bool approach_by_route = false; // closing in on an enemy by the way round, not straight at them
    bool task_through = false;      // the objective comes before this fight: keep going, shooting on the way
    int mode = _bot_mode_roam;
    int intent_kind = _intent_none;

    // ---- 3b. Unified Scored Intent Arbiter (mp_bots_intent.inl) ----
    // Prepare combat sub-options (high-ground fight spot & route-around approach), stand-in-area spot,
    // and patrol/guard/hold waypoint so every candidate competes cleanly in ONE utility arbiter.
    // How far off it means to fight this one. The weapon says what is best; the kind of player it is says whether
    // to go and get that. Someone holding a piece of ground, or patient by nature, with the enemy already inside
    // the distance the weapon is good at, fights from where he stands and lets the enemy do the walking: closing in
    // is giving up the ground he chose and whatever he chose it for. (Not from so far off that the shots are
    // wasted, not to finish a man nearly down, and not with a hill or a flag to get to.)
    float stand_ideal = wep_ideal;
    bool stands_ground = false;
    if (places_sense && best_enemy_unit && !holding_melee_only && !in_vehicle && !enemy_weak && !objective_focus &&
        task.kind == _bot_task_none)
    {
        bool on_its_ground = (now_tick < brain.hold_until_tick && brain.hold_node >= 0 && brain.hold_node < g_nav.count &&
            vec_dist_2d(my_pos, g_nav.nodes[brain.hold_node].pos) < 6.0f);
        float patient_up = temper.patient > 0.0f ? temper.patient : 0.0f;
        if ((on_its_ground || patient_up > 0.35f) &&
            best_enemy_dist > wep_ideal && best_enemy_dist < wep_ideal * (1.45f + 0.75f * patient_up) &&
            best_enemy_dist < wep_reach * 0.9f)
        {
            stand_ideal = best_enemy_dist;
            stands_ground = true;
        }
    }
    real_point3d engage_target = best_enemy_unit ? enemy_pos : my_pos;
    bool engage_to_fight_spot = false;
    bool engage_approach_route = false;
    if (best_enemy_unit && !running_to_cover && !rush_big) {
        bool want_spot = (!retreating && !objective_focus && !holding_melee_only && !in_vehicle && g_nav.vantage_ready &&
            likes_high_ground && best_enemy_dist > 4.5f && !enemy_weak && now_tick >= brain.hold_until_tick &&
            !(task_inside && task.kind == _bot_task_stand));
        if (!want_spot) {
            brain.fight_spot_node = -1;
        } else if (now_tick >= brain.fight_spot_check_tick) {
            brain.fight_spot_check_tick = now_tick + 30;
            int prev_spot = brain.fight_spot_node;
            bool on_the_way = (prev_spot >= 0 && prev_spot < g_nav.count &&
                g_nav.nodes[prev_spot].pos.z > enemy_pos.z + 0.4f);
            if (on_the_way && now_tick - brain.fight_spot_since_tick >= 210) {
                brain.fight_spot_node = -1;
                brain.fight_spot_check_tick = now_tick + 120;
            } else if (!on_the_way) {
                brain.fight_spot_node = -1;
                if (brain.hold_on_arrival && brain.goal_node >= 0 && brain.goal_node < g_nav.count &&
                    vec_dist_2d(my_pos, g_nav.nodes[brain.goal_node].pos) < 8.0f &&
                    g_nav.nodes[brain.goal_node].pos.z > enemy_pos.z + 0.5f)
                {
                    brain.fight_spot_node = brain.goal_node;
                    brain.route_tick = 0;
                } else if (bot_rand_float() < 0.35f + 0.65f * brain.positional + 0.20f * temper.flank) {
                    brain.fight_spot_node = find_fight_spot(my_pos, enemy_pos,
                        nav_find_nearest_reachable(my_pos, me->unit_index, &brain, now_tick), player_absolute_index, now_tick);
                    brain.route_tick = 0;
                }
                if (brain.fight_spot_node >= 0)
                    brain.fight_spot_since_tick = now_tick;
            }
        }
        if (brain.fight_spot_node >= 0 && brain.fight_spot_node < g_nav.count) {
            const real_point3d &fp = g_nav.nodes[brain.fight_spot_node].pos;
            if (vec_dist_2d(my_pos, fp) < 1.0f && fabsf(my_pos.z - fp.z) < 0.8f) {
                brain.hold_node = brain.fight_spot_node;
                brain.hold_until_tick = now_tick + 300 + (long)(bot_rand() % 240u);
                brain.hold_spot = fp;
                brain.hold_shift_tick = now_tick + 60;
                brain.watch_next_tick = 0;
                tele_event(now_tick, player_absolute_index, "perch", brain.fight_spot_node,
                    (long)((fp.z - enemy_pos.z) * 100.0f));
                brain.fight_spot_node = -1;
            } else {
                engage_target = fp;
                engage_to_fight_spot = true;
            }
        }
        if (!engage_to_fight_spot && !retreating && !in_vehicle && g_nav.count > 0 &&
            !(task_inside && task.kind == _bot_task_stand) && now_tick >= brain.approach_blocked_until_tick)
        {
            float reach = wep_reach;
            float dz = my_pos.z - enemy_pos.z;
            bool keeping_height = (dz > 0.7f && best_enemy_dist < reach);
            bool keeping_spot = (now_tick < brain.hold_until_tick && brain.hold_node >= 0 && best_enemy_dist < reach);
            float ideal = stand_ideal;
            bool wants_closer = holding_melee_only || (!unsupported && (
                (enemy_weak && cur_shield > 0.35f && best_enemy_dist < 14.0f) ||
                (best_enemy_dist > ideal + 1.8f && !keeping_height && !keeping_spot)));
            if (wants_closer && (now_tick - brain.approach_check_tick >= 45 || now_tick < brain.approach_check_tick)) {
                if (now_tick - brain.approach_check_tick < 60 && best_enemy_dist > 5.0f &&
                    best_enemy_dist > brain.approach_check_dist - 0.6f)
                {
                    brain.approach_route_until_tick = now_tick + 150;
                }
                brain.approach_check_tick = now_tick;
                brain.approach_check_dist = best_enemy_dist;
            }
            engage_approach_route = wants_closer && (fabsf(dz) > 1.2f || now_tick < brain.approach_route_until_tick);
        }
    }

    // Update inside-hill / stand-area shifting spot when standing in an objective area.
    if (task.kind == _bot_task_stand && task_inside) {
        bool spot_ok = (now_tick < brain.task_spot_tick &&
            (task.area ? obj_in_area(task.area, brain.task_spot) : vec_dist_2d(brain.task_spot, task.pos) < task.radius));
        if (!spot_ok) {
            brain.task_spot_tick = now_tick + 50 + (long)(bot_rand() % 70u);
            brain.task_spot = task.pos;
            if (task.area) {
                float r = clampf(task.area->get_radius(), 0.5f, 6.0f) * 0.75f;
                for (int tries = 0; tries < 6; tries++) {
                    real_point3d cand = { task.pos.x + bot_rand_signed() * r, task.pos.y + bot_rand_signed() * r, my_pos.z };
                    real_point3d above = { cand.x, cand.y, cand.z + 0.40f };
                    real_vector3d down = { 0.0f, 0.0f, -0.90f };
                    real_point3d from = { my_pos.x, my_pos.y, my_pos.z + 0.45f };
                    real_vector3d across = { cand.x - from.x, cand.y - from.y, 0.0f };
                    if (obj_in_area(task.area, cand) && !bot_ray_static(from, across, 0) && bot_ray_static(above, down, 0)) {
                        brain.task_spot = cand;
                        break;
                    }
                }
            }
        }
    }

    // Update patrol / guard / vantage-hold candidate when on the nav graph (out of direct cover/board/fight).
    bool roam_ready = false;
    bool roam_is_hold = false;
    real_point3d roam_target = my_pos;
    if (!running_to_cover && !rush_big && !best_enemy_unit && g_nav.count > 0) {
        static short roam_pool[768];
        int roam_pool_count = 0;
        real_point3d alert_pos = task.pos;
        bool alert = (task.kind == _bot_task_guard && !task.shy &&
            plan_side_threat_near(g_obj_players[player_absolute_index & 15].side, task.pos, task.radius + 30.0f, now_tick,
                240, &alert_pos));
        if (alert && (!brain.guard_alert || vec_dist_2d(alert_pos, brain.guard_alert_pos) > 7.0f)) {
            brain.guard_alert = true;
            brain.guard_alert_pos = alert_pos;
            brain.hold_until_tick = 0;
            brain.goal_node = -1;
            tele_event(now_tick, player_absolute_index, "galert", (long)(vec_dist_2d(alert_pos, task.pos) * 100.0f), 0);
        } else if (!alert) {
            brain.guard_alert = false;
        }
        const float alert_out = alert ? (team_post(duty) ? 2.0f : 8.0f) : 0.0f;
        if (task_roam) {
            const float post_to_threat = alert ? vec_dist_2d(task.pos, alert_pos) : 0.0f;
            for (int i = 0; i < g_nav.count && roam_pool_count < 768; i++) {
                const s_bot_waypoint &wp = g_nav.nodes[i];
                if (wp.kind == 5 || wp.neighbor_count == 0 || fabsf(wp.pos.z - task.pos.z) >= (duty ? 1.8f : 4.0f))
                    continue;
                float d = vec_dist_2d(wp.pos, task.pos);
                bool in_post = (d <= task.radius);
                bool out_toward = (alert && d <= task.radius + alert_out && vec_dist_2d(wp.pos, alert_pos) < post_to_threat);
                if (!in_post && !out_toward) continue;
                if (duties && d > 0.5f) {
                    // A patrol should not walk back onto a teammate's exact
                    // interaction or take a neighbouring bot's firing angle.
                    bool claimed = false;
                    for (int j = 0; j < 16 && !claimed; ++j) {
                        if (j == squad_slot) continue;
                        const auto &other = duties->jobs[j].order;
                        if (!other.role || other.role == _dir_carry) continue;
                        const float dd = vec_dist_sq(wp.pos, other.target);
                        claimed = dd < (team_primary(other.role) ? 4.0f : 2.25f) && dd < d*d;
                    }
                    if (claimed) continue;
                }
                roam_pool[roam_pool_count++] = (short)i;
            }
            float leash = duty ? task.radius + 1.0f + alert_out : task.radius * 1.5f + 2.0f + alert_out;
            if (brain.hold_node >= 0 && brain.hold_node < g_nav.count && now_tick < brain.hold_until_tick &&
                vec_dist_2d(g_nav.nodes[brain.hold_node].pos, task.pos) > leash)
                brain.hold_until_tick = 0;
            if (brain.goal_node >= 0 && brain.goal_node < g_nav.count &&
                vec_dist_2d(g_nav.nodes[brain.goal_node].pos, task.pos) > leash)
                brain.goal_node = -1;
        }
        // Once a quiet watch ends, move on. An assigned post or a recharge has its own release condition.
        if (task.kind == _bot_task_none && !brain.settle_recharge && !recently_hit &&
            now_tick < brain.hold_until_tick && brain.hold_node >= 0 &&
            (!brain.has_last_known_enemy || now_tick - brain.target_lost_tick > 90)) {
            long quiet_limit = now_tick + 60 + (long)(45.0f * clampf(temper.patient, 0.0f, 1.0f));
            if (brain.hold_until_tick > quiet_limit)
                brain.hold_until_tick = quiet_limit;
        }
        if (now_tick < brain.hold_until_tick && brain.hold_node >= 0 && brain.hold_node < g_nav.count) {
            roam_is_hold = true;
            if (now_tick >= brain.hold_shift_tick) {
                brain.hold_shift_tick = now_tick + 60 + (long)(bot_rand() % 90u);
                const real_point3d &hp = g_nav.nodes[brain.hold_node].pos;
                real_point3d cand = { hp.x + bot_rand_signed() * 0.9f, hp.y + bot_rand_signed() * 0.9f, hp.z };
                real_point3d from = { hp.x, hp.y, hp.z + 0.45f };
                real_vector3d across = { cand.x - hp.x, cand.y - hp.y, 0.0f };
                real_point3d above = { cand.x, cand.y, cand.z + 0.40f };
                real_vector3d down = { 0.0f, 0.0f, -0.90f };
                brain.hold_spot = (!bot_ray_static(from, across, 0) && bot_ray_static(above, down, 0)) ? cand : hp;
            }
            roam_target = brain.hold_spot;
            roam_ready = true;
        } else {
            bool arrived = (brain.goal_node >= 0 && brain.goal_node < g_nav.count &&
                vec_dist_2d(my_pos, g_nav.nodes[brain.goal_node].pos) < 1.8f &&
                fabsf(my_pos.z - g_nav.nodes[brain.goal_node].pos.z) < 1.0f);
            if (arrived && brain.hold_on_arrival) {
                brain.hold_on_arrival = false;
                brain.hold_node = brain.goal_node;
                // 7..15 seconds, half as long again for the most patient and half as long for the least
                brain.hold_until_tick = now_tick + (long)((210.0f + (float)(bot_rand() % 240u)) * (1.0f + 0.25f * temper.patient));
                // (Somewhere chosen to watch from by its picture of the match is worth a patient player's while
                // for longer: up to about twice that. When the time is up it looks again, and may well stay.)
                if (places_sense && temper.patient > 0.0f && task.kind == _bot_task_none)
                    brain.hold_until_tick = now_tick + (long)((210.0f + (float)(bot_rand() % 240u)) * (1.0f + 0.9f * temper.patient));
                else if (places_sense && task.kind == _bot_task_none)
                    brain.hold_until_tick = now_tick + (long)((120.0f + (float)(bot_rand() % 150u)) * (1.0f + 0.5f * temper.patient));
                if (task.kind == _bot_task_escort || task.shy)
                    brain.hold_until_tick = now_tick + 60 + (long)(bot_rand() % 60u);
                else if (task.kind == _bot_task_guard)
                    brain.hold_until_tick = now_tick + (alert ? 150 + (long)(bot_rand() % 120u) : 120 + (long)(bot_rand() % 150u));
                brain.hold_spot = g_nav.nodes[brain.hold_node].pos;
                brain.hold_shift_tick = now_tick + 45;
                brain.watch_next_tick = 0;
                roam_is_hold = true;
                roam_target = brain.hold_spot;
                roam_ready = true;
                tele_event(now_tick, player_absolute_index, "hold", brain.hold_node,
                    (long)(g_nav.nodes[brain.hold_node].vantage * 100.0f));
            } else {
                s_pic_choice pick;
                memset(&pick, 0, sizeof(pick));
                bool repick = (brain.goal_node < 0 || brain.goal_node >= g_nav.count || arrived ||
                    g_nav.nodes[brain.goal_node].kind == 5 || now_tick - brain.path_recalc_tick > 600);
                // With nothing the game asks of it: by its picture of the match and the kind of player it is
                // (mp_bots_picture.inl). Otherwise, and until the map's places are made, as before.
                if (repick && places_sense)
                    picture_pick_over((int)(player_absolute_index & 15), now_tick, arrived);
                const bool at_ledge = (now_tick - brain.edge_stop_tick <= 45 && now_tick >= brain.edge_stop_tick);
                if (repick && places_sense && !task_roam && task.kind == _bot_task_none && !in_vehicle && !at_ledge &&
                    picture_choose((int)(player_absolute_index & 15), now_tick,
                        nav_find_nearest_reachable(my_pos, me->unit_index, &brain, now_tick), temper, brain.positional,
                        wep_ideal, team_game, &pick))
                {
                    brain.goal_node = pick.node;
                    if (pick.play != _pat_none)
                        tele_event(now_tick, player_absolute_index, "opening", pick.play, pick.place);
                    brain.path_recalc_tick = now_tick;
                    brain.route_tick = 0;
                    // (Chose to be where it already is: then it stays a while, and does not choose again next tick.)
                    brain.hold_on_arrival = pick.hold || (vec_dist_2d(my_pos, g_nav.nodes[pick.node].pos) < 1.8f &&
                        fabsf(my_pos.z - g_nav.nodes[pick.node].pos.z) < 1.0f);
                    tele_event(now_tick, player_absolute_index, pick.kept ? "keep" : "goto", (long)pick.place * 10 + (pick.hold ? 1 : 0),
                        (long)(pick.shoot * 100.0f) * 1000 + (long)(clampf(pick.near, 0.0f, 9.0f) * 100.0f));
                } else if (repick) {
                    int best_pick = -1;
                    if (task_roam && roam_pool_count == 0) {
                        int near_post = nav_find_nearest(task.pos);
                        if (near_post >= 0)
                            best_pick = near_post;
                    }
                    float best_patrol_score = -1e9f;
                    for (int tries = 0; tries < 40; tries++) {
                        if (task_roam && roam_pool_count == 0)
                            break;
                        int cand = task_roam ? (int)roam_pool[bot_rand() % (unsigned int)roam_pool_count]
                                             : (int)(bot_rand() % (unsigned int)g_nav.count);
                        if (g_nav.nodes[cand].kind == 5 || !g_nav.nodes[cand].neighbor_count ||
                            bot_node_unreachable(&brain, cand, now_tick))
                            continue;
                        const real_point3d &cpos = g_nav.nodes[cand].pos;
                        float d = vec_dist_2d(my_pos, cpos);
                        int deg = (int)g_nav.nodes[cand].neighbor_count;
                        float pscore = (float)(deg > 6 ? 6 : deg) * 1.5f + (g_nav.nodes[cand].kind == 1 ? 2.5f : 0.0f);
                        if (d < 4.5f && !task_roam) pscore -= 8.0f;
                        if (deg <= 1) pscore -= 10.0f;
                        pscore -= d * 0.08f;
                        if (task.kind == _bot_task_none)
                            pscore -= 4.0f * motion_recent_visit(player_absolute_index, place_of_node(cand), now_tick);
                        if (g_nav.vantage_ready && likes_high_ground)
                            pscore += g_nav.nodes[cand].vantage * (0.6f + 2.0f * brain.positional);
                        if (task.kind == _bot_task_guard && !task.shy && tries < 16) {
                            real_point3d eye = { cpos.x, cpos.y, cpos.z + 0.55f };
                            real_vector3d to_post = { task.pos.x - eye.x, task.pos.y - eye.y, task.pos.z + 0.5f - eye.z };
                            if (!bot_ray_static(eye, to_post, 0))
                                pscore += 4.0f;
                            if (alert) {
                                pscore += clampf((vec_dist_2d(task.pos, alert_pos) - vec_dist_2d(cpos, alert_pos)) * 0.7f, -6.0f, 8.0f);
                                real_vector3d to_threat = { alert_pos.x - eye.x, alert_pos.y - eye.y, alert_pos.z + 0.5f - eye.z };
                                if (!bot_ray_static(eye, to_threat, 0))
                                    pscore += 5.0f;
                            }
                            float c_ang = atan2f(cpos.y - task.pos.y, cpos.x - task.pos.x);
                            int my_side_g = g_obj_players[player_absolute_index & 15].side;
                            for (int mp = 0; mp < 16; mp++) {
                                if (mp == player_absolute_index || !g_obj_players[mp].present || !g_obj_players[mp].alive ||
                                    g_obj_players[mp].side != my_side_g)
                                    continue;
                                if (vec_dist_2d(g_obj_players[mp].pos, task.pos) > task.radius + 8.0f)
                                    continue;
                                float m_ang = atan2f(g_obj_players[mp].pos.y - task.pos.y, g_obj_players[mp].pos.x - task.pos.x);
                                if (fabsf(wrap_yaw(c_ang - m_ang)) < 0.65f)
                                    pscore -= 5.5f;
                            }
                        } else if (task.kind == _bot_task_none && game_engine_has_teams() && brain.positional > 0.55f &&
                                   g_nav.vantage_ready && g_nav.nodes[cand].vantage >= g_nav.vantage_good * 0.75f)
                        {
                            bool clear_anchor = true;
                            int my_side_s = g_obj_players[player_absolute_index & 15].side;
                            for (int mp = 0; mp < 16; mp++) {
                                if (mp == player_absolute_index || !g_obj_players[mp].present || !g_obj_players[mp].alive ||
                                    g_obj_players[mp].side != my_side_s)
                                    continue;
                                if (vec_dist_2d(g_obj_players[mp].pos, cpos) < 9.0f) {
                                    clear_anchor = false;
                                    break;
                                }
                            }
                            if (clear_anchor)
                                pscore += 3.0f;
                        }
                        if (task.shy) {
                            if (has_enemy_area)
                                pscore += clampf((vec_dist_2d(enemy_area_pos, cpos) - enemy_area_dist) * 0.8f, -10.0f, 10.0f);
                        } else if (has_enemy_area) {
                            float de = vec_dist_2d(enemy_area_pos, cpos);
                            // (How near to where the enemy is it wants to be: nearer for the bold and the brawlers,
                            // further off for those who like their distance.)
                            float stand_off = clampf(5.0f + 5.0f * brain.positional + 2.0f * temper.reach - 2.0f * temper.bold,
                                3.0f, 12.0f);
                            if (de < stand_off) de = stand_off;
                            pscore += clampf((enemy_area_dist - de) * 0.8f, -10.0f, 10.0f);
                        } else if (d > 20.0f) {
                            pscore -= 2.0f;
                        }
                        if (g_training.link_count > 0)
                            pscore += 2.0f * (float)(g_training.visits[cand] > 8 ? 8 : g_training.visits[cand]) / 8.0f;
                        if (task.kind == _bot_task_none && team_game && fabsf(temper.team) > 0.15f) {
                            // With its side, or on its own: a team player picks somewhere a teammate is near (a
                            // person on the side before a bot), one who goes alone somewhere they are not.
                            int my_side_t = g_obj_players[player_absolute_index & 15].side;
                            float near_mate = 1e30f;
                            for (int mp = 0; mp < 16; mp++) {
                                if (mp == player_absolute_index || !g_obj_players[mp].present || !g_obj_players[mp].alive ||
                                    g_obj_players[mp].side != my_side_t)
                                    continue;
                                float dm = vec_dist_2d(g_obj_players[mp].pos, cpos) * (g_obj_players[mp].bot ? 1.0f : 0.7f);
                                if (dm < near_mate)
                                    near_mate = dm;
                            }
                            if (near_mate < 1e29f)
                                pscore += temper.team * clampf((14.0f - near_mate) * 0.35f, -3.5f, 3.5f);
                        }
                        pscore -= 9.0f * bot_spot_claimed(cand, player_absolute_index, now_tick, 7.0f);
                        pscore += bot_rand_float() * 3.0f;
                        if (pscore > best_patrol_score) {
                            best_patrol_score = pscore;
                            best_pick = cand;
                        }
                    }
                    if (best_pick < 0)
                        best_pick = nav_find_nearest_reachable(my_pos, me->unit_index, &brain, now_tick);
                    brain.goal_node = best_pick;
                    brain.path_recalc_tick = now_tick;
                    brain.route_tick = 0;
                    brain.hold_on_arrival = task_roam || (best_pick >= 0 && g_nav.vantage_ready && likes_high_ground &&
                        g_nav.nodes[best_pick].vantage >= g_nav.vantage_good * (0.75f - 0.15f * (temper.patient > 0.0f ? temper.patient : 0.0f)) &&
                        bot_rand_float() < 0.30f + 0.60f * brain.positional);
                    // (Only a few steps back from a ledge: in three seconds it looks again, and goes on to where
                    // it meant to go.)
                    if (at_ledge && places_sense && !task_roam && task.kind == _bot_task_none) {
                        brain.path_recalc_tick = now_tick - 510;
                        brain.hold_on_arrival = false;
                    }
                }
                if (brain.goal_node >= 0 && brain.goal_node < g_nav.count) {
                    roam_target = g_nav.nodes[brain.goal_node].pos;
                    roam_ready = true;
                }
            }
        }
    }

    // Gather all active intent candidates and let the ONE unified arbiter pick the winner!
    s_bot_intent_cand cands[13];
    int cand_count = 0;
    auto push_cand = [&](int kind, float score, const real_point3d &tgt, int md, bool hld, bool apr, bool tfs,
        bool thr, bool emg, int sub)
    {
        if (cand_count >= 13)
            return;
        s_bot_intent_cand &c = cands[cand_count++];
        if (reasoning==2) score+=horizon_bid(horizon,kind,sub,emg);
        c.kind = kind;
        if (reasoning==2 && kind==_intent_objective && (task.advice&ba_priority))
            score+=0.55f;
        c.score = score;
        c.target = tgt;
        c.mode = md;
        c.holding = hld;
        c.approach_by_route = apr;
        c.to_fight_spot = tfs;
        c.task_through = thr;
        c.emergency = emg;
        c.sub_id = sub;
    };

    const float deal_with_within = (threat_sense && brain.target_danger >= 1.5f) ? 8.0f : 5.0f;
    bool not_worth_it = (threat_sense && best_enemy_unit != 0 && brain.target_danger < 0.45f &&
        brain.target_value < 1.5f && best_enemy_dist > 12.0f && !recently_hit);
    if (threat_sense && best_enemy_unit != 0 && game_objective_first() && brain.target_relevance < 0.5f &&
        best_enemy_dist > 5.0f)
        not_worth_it = true;
    const bool stay_on_approach=reasoning==2 && !recently_hit && !primary_empty && !retreating &&
        (horizon.method==mt_flank || horizon.method==mt_intercept || horizon.method==mt_advance) &&
        best_enemy_unit && best_enemy_dist>12.f && fight_odds>=0.4f && !horizon.failures &&
        (!threat_sense || brain.target_danger<1.5f);
    const bool through_by_rule = (task.weight >= 2 || not_worth_it || stay_on_approach) &&
        !(task.kind == _bot_task_hunt && (best_enemy_handle & 0xFFFF) == task.player_abs) &&
        (carried != 0 || best_enemy_dist > deal_with_within || task_dist < 4.0f);
    // A distant rival does not get to cancel the last few strides of a
    // deliberate objective jump. Shooting, emergency dodges and cover stay live.
    const auto &entering_tx = *motion_tx_get((int)player_absolute_index);
    const auto &prior_goal = g_bot_intent[player_absolute_index & 15];
    const bool on_runway = !retreating && !running_to_cover && !rush_big && !in_vehicle &&
        !primary_empty && (!recently_hit || (can_recharge ? cur_shield : cur_body) > .45f) &&
        dt > .001f && motion_tx_runup(entering_tx, me->unit_index, now_tick, my_pos,
            (my_pos.x-brain.last_pos.x)/dt, (my_pos.y-brain.last_pos.y)/dt) &&
        (!best_enemy_unit || journey_runup_clear(my_pos, entering_tx.land, enemy_pos, best_enemy_dist,
            threat_sense ? brain.target_danger : 0.f));
    const bool finish_runup = on_runway && task_goto && prior_goal.unit_index == me->unit_index &&
        prior_goal.cur_kind == _intent_objective && prior_goal.cur_sub_id == task.kind &&
        vec_dist_sq(prior_goal.cur_pos, task.pos) < 6.25f;
    if (finish_runup)
        pass_contact = true;
    const bool want_task_through = (best_enemy_unit != 0 && !running_to_cover && !rush_big && task_goto && task_dist > 0.5f &&
        (finish_runup || (focus == _focus_free ? through_by_rule : objective_focus)));

    if (running_to_cover) {
        push_cand(_intent_cover, 10.5f+(reasoning==2?reasoning_answer.cover_delta:0.f),
            brain.cover_pos, _bot_mode_retreat, false, false, false, false, true, 0);
    }
    if (rush_big) {
        brain.fight_spot_node = -1;
        push_cand(_intent_board, 9.2f, brain.big_pos, _bot_mode_engage, false, true, false, false, true, 0);
    }
    if (best_enemy_unit && !(pass_contact && want_task_through)) {
        float escore = 6.2f + g_game.kill_share * 1.4f;
        if (best_enemy_dist < 5.5f) escore += 2.2f;
        else if (best_enemy_dist < 10.0f) escore += 0.9f;
        if (enemy_weak) escore += 0.8f;
        if (threat_sense) escore += clampf(brain.target_danger * 0.6f, 0.0f, 1.4f);
        if (recently_hit) escore += 0.7f;
        if (not_worth_it) escore -= 2.0f;
        if (want_task_through) escore -= 1.8f;
        if (team_sense && !carried && !task_inside && best_enemy_dist > 5.0f) {
            if (unsupported) escore -= 1.1f;
            if (duty == _dir_help && task_dist < 8.0f) escore += 0.8f;
            if (team_post(duty) && !game_post_allows(task, enemy_pos) && !recently_hit)
                escore -= 1.5f;
        }
        bool emg = (best_enemy_dist < 5.5f || (recently_hit && best_enemy_dist < 11.0f));
        if (reasoning==2) escore+=reasoning_answer.fight_delta;
        push_cand(_intent_engage, escore, engage_target, retreating ? _bot_mode_retreat : _bot_mode_engage,
            false, engage_approach_route, engage_to_fight_spot, false, emg, (int)(best_enemy_handle & 0xFFFF));
    }
    // Advice competes with the bot's own plans. Leave a direct path for
    // the primary pursuer and anyone who actually sees the carrier.
    const auto &advice = g_director.advice[player_absolute_index & 15];
    const auto &job = advice.order;
    bool can_coach = job.role && !carried && !in_vehicle && !running_to_cover && !rush_big &&
        places_sense && !bot_ab_off(player_absolute_index, _bot_ab_objective) &&
        g_director.units[player_absolute_index & 15] == me->unit_index &&
        (!best_enemy_unit || best_enemy_dist > 8.0f) && vec_dist_sq(my_pos, job.target) > 2.25f;
    bool split_hunt = !finish_runup && can_coach && advice.shared && job.role == _dir_exit &&
        task.kind == _bot_task_hunt && task.player_abs == advice.subject && task_dist > 6.0f &&
        (!best_enemy_unit || (best_enemy_handle & 0xffff) != advice.subject);
    bool post = !finish_runup && can_coach && advice.shared && job.role == _dir_watch && g_game.engine == _game_engine_oddball &&
        ((task.kind == _bot_task_take && advice.subject < 0 && task_dist > 5.0f) ||
         (task.kind == _bot_task_escort && advice.subject >= 0 && !task.directed));
    if (can_coach && (split_hunt || post || task.kind == _bot_task_none ||
        (task.kind == _bot_task_guard && task.weight == 1 && !task.shy))) {
        float score = job.role == _dir_sweep ? 4.0f : job.role == _dir_watch ? 5.5f :
            g_game.engine == _game_engine_slayer ? 5.2f : 6.6f;
        // Out of touch with a holder who had settled: where they were is worth a proper look.
        if (job.role == _dir_check && g_game.engine == _game_engine_oddball && !advice.shared && !best_enemy_unit &&
            !primary_empty && !retreating && advice.subject >= 0 && advice.subject < 16 &&
            !bot_ab_off(player_absolute_index, _bot_ab_pursuit))
            score += 0.8f * journey_drive(settled, g_obj_players[advice.subject].unit, now_tick, temper.objective, temper.bold);
        push_cand(_intent_coach, score, job.target, _bot_mode_roam, false, false, false,
            false, false, job.slot);
    }
    if (task_goto && (task_dist > 0.4f || interaction) && (reasoning==2 || (!split_hunt && !post))) {
        int my_ws = g_obj_players[player_absolute_index & 15].side;
        float oscore = 4.6f + (float)task.weight * 1.35f + world_urgency(my_ws) * 0.7f;
        if (close_clock) oscore += 1.6f;
        if (carried) oscore += 2.2f;
        if (objective_focus || want_task_through) oscore += 1.6f;
        // A settled ball holder outbids side trips. Cover, boarding, an empty gun and a close fight still come first.
        if (task.kind == _bot_task_hunt && !running_to_cover && !rush_big && !retreating && !primary_empty &&
            (!best_enemy_unit || pass_contact))
            oscore += 1.2f * pursuit_drive;
        if (task.weight >= 3) oscore += 2.5f; // immediate juggle self-regrab!
        // Assault clear-before-arm: when approaching a defended plant site with time on the clock, don't blindly ignore a close defender.
        if (carried && g_game.engine == _game_engine_assault && task.kind == _bot_task_stand &&
            task_dist < 10.0f && best_enemy_unit && best_enemy_dist < 8.0f &&
            (g_world.time_left < 0 || g_world.time_left > 900))
            oscore -= 2.4f;
        bool obj_emg = (carried != 0 || task.weight >= 2);
        int obj_mode = (best_enemy_unit != 0 && want_task_through) ? _bot_mode_engage
            : ((task.kind == _bot_task_hunt) ? _bot_mode_chase : _bot_mode_roam);
        push_cand(_intent_objective, oscore, task.pos, obj_mode,
            false, false, false, want_task_through, obj_emg, task.kind);
    } else if (task.kind == _bot_task_stand && task_inside) {
        float sscore = 6.6f + (carried ? 2.2f : 0.0f) + (objective_focus ? 1.4f : 0.0f);
        if (interaction) sscore += 2.0f;
        push_cand(_intent_objective, sscore, brain.task_spot, _bot_mode_hold, true, false, false, false,
            carried != 0 || interaction, _bot_task_stand);
    }
    if (!post && task.kind == _bot_task_escort && task.has_dest && !in_vehicle && !running_to_cover &&
        task_dist > (task.directed ? 2.0f : 3.0f) && (!best_enemy_unit || best_enemy_dist > 6.0f)) {
        // Close up even if a patrol hold is still active. A close fight or
        // forced retreat takes precedence over maintaining the formation.
        float urgency = task.directed && task_dist > 7.0f ? 1.8f : 0.0f;
        push_cand(_intent_objective, (task.weight >= 2 ? 7.0f : 5.4f) + urgency, task.pos, _bot_mode_roam,
            false, false, false, best_enemy_unit != 0, false, task.kind);
    }
    if (task.kind == _bot_task_guard && (task.key == k_order_task_key || team_post(duty)) && !in_vehicle && !running_to_cover &&
        task_dist > task.radius + 1.0f && (!best_enemy_unit || best_enemy_dist > 6.0f)) {
        // Told to hold a place, and drawn away from it (a chase, a gun to pick up): back to it.
        float return_score = task_dist > 8.0f ? 7.6f : 6.4f;
        if (duty == _dir_help || duty == _dir_cutoff || duty == _dir_cover || duty == _dir_search) return_score += 0.8f;
        push_cand(_intent_objective, return_score, task.pos, _bot_mode_roam,
            false, false, false, best_enemy_unit != 0, false, task.kind);
    }
    if (want_pickup) {
        if (primary_empty) {
            push_cand(_intent_pickup, 8.4f, pickup_pos, _bot_mode_roam, false, false, false, false, true, 1);
        } else if (pickup_detour) {
            float pscore = 3.4f + brain.pickup_value * 1.55f;
            if (brain.pickup_is_powerup) pscore += 0.6f;
            push_cand(_intent_pickup, pscore, pickup_pos, _bot_mode_roam, false, false, false, false, false, 2);
        } else {
            push_cand(_intent_pickup, 2.3f + brain.pickup_value * 1.0f, pickup_pos, _bot_mode_roam, false, false, false, false, false, 3);
        }
    }
    if (planned) {
        float plscore = 3.2f;
        if (brain.plan_kind == _plan_relocate) plscore = 7.2f;
        else if (brain.plan_kind == _plan_hunt) plscore = 4.6f;
        else if (brain.plan_kind == _plan_control) plscore = 4.4f;
        else if (brain.plan_kind == _plan_support) plscore = 4.2f;
        else if (brain.plan_kind == _plan_push) plscore = 3.5f;
        else if (brain.plan_kind == _plan_investigate) plscore = 3.1f;
        push_cand(_intent_plan, plscore, plan_target, plan_mode, false, false, false, false,
            brain.plan_kind == _plan_relocate, brain.plan_kind);
    }
    if (radar_hunt) {
        real_point3d rt = g_nav.nodes[brain.radar_node].pos;
        if (brain.has_last_known_enemy && brain.radar_player == brain.recent_target_player_index) {
            brain.chase_pos = rt;
            brain.chase_stage = 1;
        }
        push_cand(_intent_chase, 3.6f + (brain.last_known_enemy_weak ? 0.8f : 0.0f), rt, _bot_mode_chase,
            false, false, false, false, false, 1);
    } else if (chasing) {
        real_point3d ct = brain.chase_pos;
        if (brain.fight_spot_node >= 0 && brain.fight_spot_node < g_nav.count && !brain.last_known_enemy_weak)
            ct = g_nav.nodes[brain.fight_spot_node].pos;
        push_cand(_intent_chase, 3.5f + (brain.last_known_enemy_weak ? 0.9f : 0.0f), ct, _bot_mode_chase,
            false, false, false, false, false, 2);
    }
    if (has_action_spot) {
        real_point3d act_t = action_pos;
        if (!in_vehicle && g_nav.vantage_ready && likes_high_ground && now_tick >= brain.overlook_check_tick) {
            brain.overlook_check_tick = now_tick + 150;
            if (bot_rand_float() < brain.positional) {
                int spot = find_overlook(my_pos, action_pos, player_absolute_index, now_tick);
                if (spot >= 0) {
                    brain.goal_node = spot;
                    brain.hold_on_arrival = true;
                    brain.path_recalc_tick = now_tick;
                    brain.route_tick = 0;
                    act_t = g_nav.nodes[spot].pos;
                    tele_event(now_tick, player_absolute_index, "overlook", spot,
                        (long)(g_nav.nodes[spot].vantage * 100.0f));
                }
            }
        }
        push_cand(_intent_action, 2.9f, act_t, _bot_mode_roam, false, false, false, false, false, 0);
    }
    if (roam_ready) {
        if (roam_is_hold) {
            float hscore = 2.6f + 0.95f * brain.positional + (task_roam ? 0.7f : 0.0f);
            // (A patient bot is harder to pull off its place, and one getting its shield back harder still.)
            hscore += 0.4f * (temper.patient > 0.0f ? temper.patient : 0.0f) + (brain.settle_recharge ? 1.5f : 0.0f);
            if (g_nav.vantage_ready && brain.hold_node >= 0 && brain.hold_node < g_nav.count &&
                g_nav.nodes[brain.hold_node].vantage >= g_nav.vantage_good * 0.75f)
                hscore += 0.75f; // Slayer & guard high-vantage anchors hold cleanly against low-value noise!
            push_cand(_intent_hold, hscore, roam_target, _bot_mode_hold, true, false, false, false, false, brain.hold_node);
        } else {
            push_cand(_intent_roam, 2.0f + (task_roam ? 1.0f : 0.0f), roam_target, _bot_mode_roam,
                false, false, false, false, false, brain.goal_node);
        }
    }

    s_record_frame *record=nullptr;
    if (bot_play_log_on() && !g_record_stopped) {
        record=&g_record_current[player_absolute_index & 15];
        *record={};
        record->epoch=g_record_epoch;
        record->map=g_map_memory.map_id;
        record->engine=g_map_memory.engine;
        record->layout=(int)g_map_memory.layout;
        record->terrain=(int)g_map_memory.terrain;
        record->tick=now_tick;
        record->slot=player_absolute_index;
        record->unit=me->unit_index;
        record->eye=my_eye;
        record->view_yaw=sensing_yaw;
        record->view_pitch=sensing_pitch;
        for (int i=0;i<16;++i) {
            const auto &k=g_pic_know[player_absolute_index & 15][i];
            if (k.tick<=0 || k.tick>now_tick || now_tick-k.tick>600 || k.how<_pic_seen || k.how>_pic_tracker)
                continue;
            record->contacts[i]={k.pos,(unsigned short)(now_tick-k.tick),k.how,0};
        }
        record->event_from=brain.route_from_node;
        record->event_to=brain.route_step_node;
        if (now_tick==g_record_mark_tick) record->bookmark=g_record_mark;
    }
    const bool offer_assist=reasoning_answer.assist && !finish_runup && !rush_big && !running_to_cover;
    if (reasoning==2 && offer_assist) {
        int peer=reasoning_answer.signal.peer;
        push_cand(_intent_support,reasoning_answer.assist_score,g_reason_read[peer].position,
            _bot_mode_roam,false,false,false,best_enemy_unit!=0,false,peer);
    }
    float evaluated[13]={};
    s_bot_intent_cand win;
    memset(&win, 0, sizeof(win));
    bool just_stuck = (now_tick < brain.no_route_until_tick || now_tick - brain.stuck_last_tick <= 6);
    bool emg_interrupt = (running_to_cover || rush_big || (best_enemy_unit && best_enemy_dist < 5.5f) ||
        (cur_shield <= 0.25f && recently_hit) || (primary_empty && want_pickup) || in_vehicle);
    if (bot_intent_decide((int)player_absolute_index, me->unit_index, now_tick, my_pos,
            my_unit->object.linear_velocity, carried != 0, task.kind, just_stuck, emg_interrupt,
            cands, cand_count, &win, reasoning==1?evaluated:nullptr))
    {
        nav_target = win.target;
        has_nav_target = true;
        mode = win.mode;
        holding = win.holding;
        approach_by_route = win.approach_by_route;
        to_fight_spot = win.to_fight_spot;
        task_through = win.task_through;
        intent_kind = win.kind;
        if (intent_kind == _intent_coach)
            g_director.followed[player_absolute_index & 15] = now_tick;
        if (task_through) {
            to_fight_spot = false;
            approach_by_route = false;
            brain.fight_spot_node = -1;
        }
    }
    if (reasoning) {
        // Shadow compares bids on the same live observations. Never call the
        // stateful arbiter twice or advance the game's random stream.
        int predicted=intent_kind;
        if (reasoning==1 && (offer_assist || reasoning_answer.cover_delta!=0.f)) {
            float best=-1e9f;
            for (int i=0;i<cand_count;i++) {
                int k=cands[i].kind;
                float bid=evaluated[i]+(k==_intent_cover?reasoning_answer.cover_delta:
                    k==_intent_engage?reasoning_answer.fight_delta:0.f);
                if (bid>best) {best=bid; predicted=k;}
            }
            if (offer_assist && reasoning_answer.assist_score>best) predicted=_intent_support;
        }
        reason_publish(squad_slot,reasoning_answer,intent_kind,predicted,now_tick,reasoning==2);
        if (reasoning==2 && running_to_cover && intent_kind==_intent_engage &&
            reasoning_answer.cover_delta<0.f) {
            running_to_cover=false;
            mode=_bot_mode_engage;
        }
    }
    if (reasoning==2 && horizon_finish(horizon,intent_kind,now_tick))
        tele_event(now_tick,squad_slot,"horizon",horizon_bits(horizon)>>16,intent_kind);
    if (movement_only) {
        // Supply the travel intent. The usual planner, crossing controller,
        // safety checks and action generation still run on the actual biped.
        has_nav_target = true;
        nav_target = task.pos;
        intent_kind = _intent_objective;
        mode = _bot_mode_chase;
        to_fight_spot = approach_by_route = holding = false;
        task_through = true;
    }
    if (best_enemy_unit && task_inside && task.kind == _bot_task_stand) {
        to_fight_spot = false;
        approach_by_route = false;
        brain.fight_spot_node = -1;
    }

    // Keep the destination while responding to what is happening on the way.
    auto &response = brain.motion.response;
    const bool advancing = has_nav_target && !holding && !in_vehicle && !running_to_cover && !rush_big &&
        !task_inside && intent_kind != _intent_none && intent_kind != _intent_engage &&
        task.kind != _bot_task_board;
    const bool delivery = advancing && carried && !task.shy && intent_kind == _intent_objective &&
        (task.kind == _bot_task_stand || task.kind == _bot_task_carry);
    const bool hurry = close_clock || (task.weight >= 2 && world_time_left_ticks() >= 0 && world_time_left_ticks() < 360);
    if (!on_runway && advancing && best_enemy_unit && best_enemy_dist < 32.0f) {
        const auto &aim = best_enemy_unit->unit.aiming_vector;
        float facing = (my_pos.x - enemy_pos.x) * aim.i + (my_pos.y - enemy_pos.y) * aim.j;
        float closing = (my_pos.x - enemy_pos.x) * enemy_vel.i + (my_pos.y - enemy_pos.y) * enemy_vel.j;
        if (carried || recently_hit || facing > 0.72f * best_enemy_dist ||
            (best_enemy_dist < 9.0f && closing > 1.4f * best_enemy_dist))
            travel_pressure(brain, (int)player_absolute_index, now_tick, my_pos, nav_target,
                enemy_pos, team_game, recently_hit);
    } else if (!on_runway && advancing && recently_hit && brain.has_last_known_enemy &&
        now_tick - brain.target_lost_tick < 45 && now_tick - brain.last_damage_tick < 12) {
        travel_pressure(brain, (int)player_absolute_index, now_tick, my_pos, nav_target,
            brain.last_known_enemy_pos, team_game, true);
    }
    const bool under_pressure = advancing && now_tick < response.exposed_until;
    if (delivery && !hurry)
    {
        // Bomb / Flag carrier: route around enemy stacks via the clearest wing!
        real_point3d ev_pos = my_pos;
        if (bot_obj_pick_evasive_lane((int)player_absolute_index, g_obj_players[player_absolute_index & 15].side,
                now_tick, brain, my_pos, nav_target, &ev_pos))
        {
            nav_target = ev_pos;
        }
        brain.regroup_until_tick = 0;
    } else if (!best_enemy_unit && !retreating && !holding && !in_vehicle && !carried && has_nav_target && game_engine_has_teams()) {
        int my_side_t = g_obj_players[player_absolute_index & 15].side;
        bool urgent_push = duty != _dir_free || (task.kind == _bot_task_escort && task.has_dest) ||
            (intent_kind == _intent_objective && task.weight >= 2 && task_dist < 16.0f) ||
            (task.kind == _bot_task_board) || (intent_kind == _intent_pickup) ||
            (intent_kind == _intent_plan && brain.plan_kind == _plan_control);
        bool pushing_forward = (intent_kind == _intent_objective && (task.kind == _bot_task_take ||
                task.kind == _bot_task_hunt || task.kind == _bot_task_stand || task.kind == _bot_task_escort)) ||
            (intent_kind == _intent_plan && (brain.plan_kind == _plan_push || brain.plan_kind == _plan_support)) ||
            (intent_kind == _intent_action);
        real_point3d stage_pos = my_pos;
        if (pushing_forward && bot_should_regroup((int)player_absolute_index, my_side_t, now_tick, brain,
                my_pos, nav_target, urgent_push, best_enemy_unit != 0, carried != 0, &stage_pos))
        {
            nav_target = stage_pos;
            holding = (vec_dist_2d(my_pos, stage_pos) < 1.8f);
            mode = holding ? _bot_mode_hold : _bot_mode_roam;
        } else if (pushing_forward && !urgent_push) {
            real_point3d lane_pos = my_pos;
            if (bot_pick_lane_waypoint((int)player_absolute_index, my_side_t, now_tick, brain,
                    my_pos, nav_target, &lane_pos))
            {
                nav_target = lane_pos;
            }
        }
    } else {
        brain.regroup_until_tick = 0;
        brain.lane_node = -1;
    }

    // Carrying, a bot looks where it is running, not at an enemy it can do nothing to from there.
    const bool look_where_going = (carried != 0 && task_through && best_enemy_dist > 3.0f);
    // At a vehicle it means to board, and whoever it is shooting at is somewhere else: the game lets on a player who
    // is looking at it.
    const bool rush_look = (rush_big && brain.big_dist < 6.0f && enemy_vehicle_index != brain.big_vehicle);
    brain.mode = mode;

    // Getting to somewhere that cannot be walked to in a straight line (an objective, a fight, the last place an
    // enemy was seen, cover, a roaming destination): follow the waypoint graph. A route is planned and then
    // followed waypoint by waypoint; it is planned again when the destination moves to another waypoint, every
    // couple of seconds, when the stored part of it runs out, or when something else asks (route_tick = 0).
    // Once travel wins, looking at a contact must not silently replace the trip with a strafe.
    const bool travel_with_contact = best_enemy_unit && has_nav_target && !holding &&
        intent_kind != _intent_none && intent_kind != _intent_engage;
    const bool route_active = ((!best_enemy_unit || running_to_cover || to_fight_spot || approach_by_route || travel_with_contact) &&
        has_nav_target && !holding);
    const real_point3d travel_destination = nav_target; // before the graph replaces it with the next corner
    brain.surf_on = false;
    bool on_ground;
    {
        real_point3d feet = { my_pos.x, my_pos.y, my_pos.z + 0.3f };
        real_vector3d under = { 0.0f, 0.0f, -0.6f };
        on_ground = bot_ray_solid(feet, under, me->unit_index, 0, 0, record ? &record->ground_normal : nullptr);
        if (on_ground && !in_vehicle && bot_motor_airborne(my_unit))
            on_ground = false;
    }
    const int bot_slot = (int)(player_absolute_index & 15);
    float tx_speed = 1.0f, tx_gravity = 1.0f;
    {
        auto *mt = me->traits.get_movement_traits();
        tx_speed = clampf(mt->get_speed(), 0.25f, 3.0f);
        tx_gravity = clampf(mt->get_gravity(), 0.25f, 3.0f);
    }
    s_motion_tx_phys tx_phys = motion_tx_default_phys(tx_speed, tx_gravity);
    if (g_phys.read) {
        float base_tg = g_phys.trait_gravity > 0.05f ? g_phys.trait_gravity : 1.0f;
        float base_ts = g_phys.trait_speed > 0.05f ? g_phys.trait_speed : 1.0f;
        float scale_g = (g_phys.gravity_scale > 0.05f && g_phys.gravity_scale < 5.0f)
            ? g_phys.gravity_scale / base_tg : 1.0f;
        float base_g = g_phys.gravity > 0.25f ? g_phys.gravity * scale_g : 4.17f;
        tx_phys.gravity = base_g * tx_gravity;
        if (g_phys.jump_velocity > 0.5f)
            tx_phys.jump_velocity = g_phys.jump_velocity;
        if (g_phys.run_speed > 0.5f)
            tx_phys.run_speed = (g_phys.run_speed / base_ts) * tx_speed;
        if (g_phys.stand_height > g_phys.crouch_height)
            tx_phys.tuck_height = g_phys.stand_height - g_phys.crouch_height;
    }
    bool tx_aborted = false;
    bool tx_landed = false;
    bool waiting_landing = false;
    s_motion_tx_exec tx_exec = {};
    bool has_tx_exec = false;
    const auto &previous_tx = *motion_tx_get(bot_slot);
    const int observed_lane = previous_tx.lane;
    const bool was_entering = observed_lane && previous_tx.phase == _motion_tx_entry &&
        previous_tx.unit_index == me->unit_index;
    const bool was_airborne = previous_tx.ever_airborne;
    const auto *tracked_lane = nav_lane_get(previous_tx.lane, previous_tx.from_node, previous_tx.to_node);
    const bool valid_lane = tracked_lane && (previous_tx.phase != _motion_tx_entry ||
        nav_lane_usable(*tracked_lane, now_tick, tx_phys.gravity, tx_phys.jump_velocity, tx_phys.run_speed, tx_phys.tuck_height));
    bool tx_valid = motion_tx_validate(bot_slot, me->unit_index, now_tick, in_vehicle, tx_speed, tx_gravity,
        my_pos, on_ground, brain.motion, &tx_aborted, &tx_landed, &tx_phys, valid_lane);
    if (observed_lane && (tx_landed || tx_aborted || (tx_valid && !was_airborne && previous_tx.ever_airborne)))
        nav_lane_observation(bot_slot, now_tick, observed_lane, me->unit_index, my_pos, tx_landed ? "land" : tx_aborted ? "abort" : "air");
    if (tx_aborted) {
        brain.route_tick = 0;
        brain.leap_until_tick = 0;
    }
    if (tx_landed) {
        brain.leap_until_tick = 0;
        brain.leap_go = false;
        brain.leap_kind = 0;
    }
    const bool tx_committed = tx_valid && motion_tx_committed(bot_slot, now_tick);
    bool riding_lift = brain.leap_kind == _nav_special_lift && !in_vehicle &&
        (brain.launched || now_tick < brain.leap_until_tick) && my_pos.z > brain.leap_takeoff.z + 0.4f &&
        my_pos.z < brain.leap_land.z + (brain.launched ? 1.5f : 0.25f) &&
        vec_dist_2d(my_pos, brain.leap_takeoff) < 4.0f;
    // Resolve only the missing connector at the beginning of a life. A
    // verified landing hands the original objective back to normal routing.
    s_spawn_input spawn_input = {};
    real_vector3d spawn_velocity = {(my_pos.x-brain.last_pos.x)/dt,(my_pos.y-brain.last_pos.y)/dt,0.0f};
    bool spawn_exit = spawn_drive_tick(bot_slot,me->unit_index,brain.spawn_tick,now_tick,my_pos,
        spawn_velocity,tx_phys,on_ground,!in_vehicle && !riding_lift && !tx_committed && !brain.launched,
        route_active && !task_inside && !running_to_cover &&
        (vec_dist_sq(my_pos,travel_destination) > 4.0f || fabsf(my_pos.z-travel_destination.z) > 0.85f),
        spawn_input,nav_target);
    const bool direct_entry = !spawn_exit && !riding_lift && !tx_committed && route_active && !in_vehicle && !task_inside &&
        intent_kind == _intent_objective && task.kind == _bot_task_stand &&
        vec_dist_sq(nav_target, task.pos) < 0.25f && now_tick >= brain.no_cut_until_tick &&
        travel_enter_area(my_pos, me->unit_index, task, &nav_target);
    if (direct_entry || spawn_exit) {
        if (spawn_exit) {
            brain.route_tick = 0;
            brain.leap_until_tick = 0;
            brain.stuck_escape_ticks = 0;
        }
        brain.route_step_node = brain.route_from_node = -1;
        brain.leap_kind = 0;
        brain.leap_go = false;
        brain.route_len = 0;
        brain.route_state = 1;
        motion_tx_clear(bot_slot);
        motion_tx_discard_pending(bot_slot);
    } else if (riding_lift) {
        // Preserve the exit while the bot is between floors, even when its
        // destination changes or a normal route refresh comes due mid-ride.
        nav_target = brain.leap_land;
        brain.route_tick = 0;
        if (brain.route_from_node >= 0 && brain.route_step_node >= 0) {
            motion_tx_track(bot_slot, me->unit_index, now_tick, tx_speed, tx_gravity, brain.route_from_node,
                brain.route_step_node, _motion_tx_lift, brain.leap_takeoff, brain.leap_land, true, my_pos, on_ground);
        }
    } else if (route_active && g_nav.count > 0 &&
        (vec_dist_sq(my_pos, nav_target) > 2.25f || fabsf(my_pos.z - nav_target.z) >= 0.85f ||
         (tracked_lane && tx_valid) || (g_nav_lanes.count && vec_dist_sq(my_pos,nav_target) > .25f &&
             !nav_walk_clear(my_pos,nav_target,me->unit_index,.5f)))) {
        auto walkable_to = [&](const real_point3d &q, float max_drop) -> bool {
            return nav_walk_clear(my_pos, q, me->unit_index, max_drop);
        };
        // The furthest of the next few waypoints of the route that can be walked straight to with no step or drop
        // on the way: a person walks the line, not waypoint to waypoint. -1 when there is none beyond `first`.
        auto furthest_walkable = [&](int first, int last) -> int {
            if (now_tick < brain.no_cut_until_tick)
                return -1; // just got stuck taking one: something is in the way that cannot be seen
            // A clear line to a landing does not replace the takeoff or the ramp onto a deck.
            for (int k = first + 1; k <= last; ++k) {
                int a = brain.route_nodes[k - 1], b = brain.route_nodes[k];
                if (brain.route_lanes[k] || nav_special_find(a, b) || nav_node_on_object(a) != nav_node_on_object(b)) {
                    last = k - 1;
                    break;
                }
            }
            for (int k = last; k > first; k--) {
                bool level = true;
                real_point3d prev = my_pos;
                for (int j = first; j <= k && level; j++) {
                    const real_point3d &q = g_nav.nodes[brain.route_nodes[j]].pos;
                    level = (fabsf(q.z - prev.z) < 0.12f + 0.35f * vec_dist_2d(q, prev));
                    prev = q;
                }
                if (level && walkable_to(g_nav.nodes[brain.route_nodes[k]].pos, 0.5f))
                    return k;
            }
            return -1;
        };
        const float reach = clampf(g_nav.step * 0.4f, 0.45f, 1.0f);
        int dst_wp = nav_find_nearest(nav_target, true);
        // (A stored route of one waypoint numbered -1 means "nothing to follow, walk straight at it".)
        bool no_route = (brain.route_len == 1 && brain.route_nodes[0] == -1);
        for (int k = 0; k < brain.route_len && !no_route; k++) {
            if (brain.route_nodes[k] < 0 || brain.route_nodes[k] >= g_nav.count ||
                g_nav.nodes[brain.route_nodes[k]].kind == 5 ||
                (k > 0 && k >= brain.route_idx && brain.route_lanes[k] &&
                    !nav_lane_get(brain.route_lanes[k], brain.route_nodes[k-1], brain.route_nodes[k])) ||
                (k > brain.route_idx && !brain.route_lanes[k] &&
                    !bot_map_has_link(g_nav.nodes[brain.route_nodes[k - 1]], brain.route_nodes[k])))
                brain.route_len = 0;
        }
        int tx_done_to = -1;
        const int tx_consumed = motion_tx_consume_route(bot_slot, me->unit_index, now_tick, brain.route_nodes,
            brain.route_len, &brain.route_idx, &brain.route_from_node, dst_wp, nullptr, &tx_done_to);
        if (tx_consumed == _motion_tx_consume_final_dest && tx_done_to >= 0) {
            const bool can_continue_dest = fabsf(travel_destination.z - my_pos.z) < 1.0f &&
                walkable_to(travel_destination, 1.5f);
            if (can_continue_dest) {
                brain.route_nodes[0] = -1;
                brain.route_len = 1;
                brain.route_idx = 0;
                brain.route_from_node = -1;
                brain.route_goal_node = dst_wp;
                brain.route_tick = now_tick;
                no_route = true;
            } else {
                brain.route_nodes[0] = (short)tx_done_to;
                brain.route_len = 1;
                brain.route_idx = 0;
                brain.route_from_node = -1;
                brain.route_goal_node = dst_wp;
                brain.route_tick = now_tick;
            }
        }
        bool replan = (brain.route_tick == 0 || brain.route_len <= 0 || brain.route_idx >= brain.route_len ||
            dst_wp != brain.route_goal_node || now_tick - brain.route_tick >= (no_route ? 10 : 60));
        if ((tx_committed || (tx_valid && on_runway && dst_wp == brain.route_goal_node)) &&
            brain.route_len > 0 && brain.route_idx < brain.route_len && brain.route_nodes[0] >= 0)
            replan = false;
        if (!replan && !no_route && brain.route_idx == brain.route_len - 1 &&
            brain.route_nodes[brain.route_idx] != dst_wp &&
            vec_dist_2d(my_pos, g_nav.nodes[brain.route_nodes[brain.route_idx]].pos) < reach &&
            fabsf(g_nav.nodes[brain.route_nodes[brain.route_idx]].pos.z - my_pos.z) < 1.0f)
        {
            replan = true; // walked the stored part of it
        }

        if (replan) {
            if (brain.dbg_replan < 250)
                brain.dbg_replan++;
            int prev_target = (brain.route_len > 0 && brain.route_idx < brain.route_len)
                ? brain.route_nodes[brain.route_idx] : -1;
            int prev_from = brain.route_from_node;
            memset(brain.route_lanes, 0, sizeof(brain.route_lanes));
            brain.route_tick = now_tick;
            brain.route_len = 0;
            brain.route_idx = 0;
            brain.route_goal_node = dst_wp;
            brain.route_step_node = -1;
            brain.route_from_node = -1;
            // Only somewhere close, on the same level and in plain view is walked straight at. Anything else goes by
            // the graph: a clear line to a far-off spot says nothing about the railings, drops and steps between.
            float ddx = nav_target.x - my_pos.x, ddy = nav_target.y - my_pos.y;
            bool walk_straight = (now_tick >= brain.no_cut_until_tick &&
                ddx * ddx + ddy * ddy < 3.5f * 3.5f && fabsf(nav_target.z - my_pos.z) < 0.7f &&
                walkable_to(nav_target, 1.7f));
            int my_wp = walk_straight ? -1 : nav_find_nearest_reachable(my_pos, me->unit_index, &brain, now_tick);
            int tx_anchor = -1;
            if (!walk_straight && motion_tx_should_anchor_to(bot_slot, me->unit_index, now_tick, my_pos, my_wp, &tx_anchor))
                my_wp = tx_anchor;
            if (my_wp >= 0 && dst_wp >= 0) {
                // Running for cover or after a weak enemy takes the short way; otherwise the raised way.
                float height_pref = (likes_high_ground && !running_to_cover && mode != _bot_mode_chase)
                    ? 0.15f + 0.30f * brain.positional : 0.0f;
                // Which way round: by what its side has learned, where the team is going and its own mood. A run
                // for cover only minds the danger.
                s_route_prefs prefs = {};
                prefs.adaptive_crossings=reasoning==2;
                prefs.traffic = (places_sense && !running_to_cover && !hurry) ?
                    director_heat((int)player_absolute_index) : 0;
                prefs.response = under_pressure ? &response : 0;
                prefs.cautious = (carried || recently_hit) && !hurry;
                prefs.self = (int)player_absolute_index;
                prefs.side = bot_know_side(player_absolute_index);
                prefs.team_game = team_game;
                prefs.now_tick = now_tick;
                prefs.danger_weight = 0.9f + 0.1f * (float)brain.skill_tier;
                prefs.crowd_weight = running_to_cover ? 0.0f : 0.05f + 0.30f * brain.lone;
                prefs.taste = (running_to_cover || hurry) ? 0.0f : 0.25f;
                prefs.taste_seed = (unsigned long)player_absolute_index * 2654435761ul +
                    g_bot_lives[player_absolute_index & 15] * 40503ul;
                // Where its own last lives ended, more so where more than one did: another way this time. (Not on
                // a run for cover: that takes the nearest.)
                prefs.who = &brain;
                prefs.exploring = intent_kind == _intent_roam && task.kind == _bot_task_none;
                auto *motion_traits = me->traits.get_movement_traits();
                float speed = clampf(motion_traits->get_speed(), 0.25f, 3.0f);
                float gravity = clampf(motion_traits->get_gravity(), 0.25f, 3.0f);
                prefs.gravity = tx_phys.gravity;
                prefs.jump_velocity = tx_phys.jump_velocity;
                prefs.run_speed = tx_phys.run_speed;
                prefs.tuck_height = tx_phys.tuck_height;
                prefs.caution = (prefs.cautious ? 1.35f : 1.f) - .35f * temper.bold;
                prefs.jump_reach = g_phys.read ? bot_player_effective_hop(me) : 0.0f;
                prefs.gap_reach = g_phys.read ? g_phys.gap * speed / g_phys.trait_speed * g_phys.trait_gravity / gravity : 0.0f;
                prefs.avoid_count = (running_to_cover || bot_ab_off(player_absolute_index, _bot_ab_adapt)) ? 0
                    : bot_adapt_marks((int)player_absolute_index, now_tick, prefs.avoid_pos, prefs.avoid_weight);
                // Ground it reckons the enemy can see into counts as longer: hardly at all for the bold, who go
                // straight at them, a good deal for the careful and for those who like to come round the side.
                // Contacts should increase exposure costs during travel.
                float pressure[PLACE_MAX];
                if (places_sense && (!best_enemy_unit || under_pressure || travel_with_contact)) {
                    const bool learn = !bot_ab_off(player_absolute_index, _bot_ab_patterns);
                    int source = place_of_node(my_wp), destination = place_of_node(dst_wp);
                    bool pursuit = learn && destination >= 0 && intent_kind == _intent_objective &&
                        task.kind == _bot_task_hunt && task_dist > 6.0f;
                    for (int room = 0; room < g_places.count; ++room) {
                        float activity = learn ? bot_pattern_cost(prefs.self, room, now_tick) : 0.0f;
                        bool endpoint = room == source || room == destination;
                        float cost = journey_pressure(g_pic_threat[prefs.self][room], activity,
                            endpoint, hurry, carried != 0);
                        pressure[room] = journey_approach(cost, pursuit ? g_places.sees[destination][room] : 0,
                            pursuit, endpoint, hurry);
                    }
                    prefs.place_cost = pressure;
                }
                prefs.place_weight = clampf(0.45f - 0.45f * temper.bold + (temper.flank > 0.0f ? 1.3f : 0.6f) * temper.flank,
                    0.0f, 1.8f);
                if (reasoning==2 && !running_to_cover && !hurry &&
                    (intent_kind==_intent_objective || intent_kind==_intent_plan)) {
                    if (horizon.method==mt_flank || horizon.method==mt_reposition) {
                        prefs.crowd_weight+=.4f;
                        prefs.danger_weight+=.6f;
                        prefs.place_weight+=.45f;
                    } else if (horizon.method==mt_screen || horizon.method==mt_regroup) {
                        prefs.crowd_weight*=.4f;
                    } else if (horizon.method==mt_secure) prefs.danger_weight+=.45f;
                }
                if (intent_kind == _intent_objective && !running_to_cover && !hurry) {
                    if (duty == _dir_flank || duty == _dir_cutoff || (duty == _dir_search && order.slot != 0) ||
                        (reasoning==2 && (task.advice&ba_lane))) {
                        prefs.crowd_weight += 0.28f;
                        prefs.place_weight += 0.38f + 0.12f*temper.flank;
                    } else if (duty == _dir_support || duty == _dir_help ||
                        (reasoning==2 && (task.advice&ba_converge))) {
                        prefs.crowd_weight *= 0.35f;
                        prefs.taste *= 0.5f;
                    }
                }
                if (reasoning==2 && reasoning_answer.split_with>=0 && intent_kind==_intent_objective &&
                    !running_to_cover && !hurry && task_dist>6.f) {
                    prefs.crowd_weight+=0.45f+0.2f*temper.flank;
                    tele_event(now_tick,squad_slot,"splitlane",reasoning_answer.split_with,task.kind);
                }
                if (under_pressure || delivery) {
                    prefs.place_weight += prefs.cautious ? 1.35f : 0.6f;
                    prefs.danger_weight += prefs.cautious ? 0.8f : 0.25f;
                    prefs.crowd_weight *= 0.25f;
                    height_pref *= 0.45f;
                }
                // The routing A/B switch affects tactical choices only.
                if (bot_ab_off(player_absolute_index, _bot_ab_routes)) {
                    const auto movement = prefs;
                    prefs = {};
                    prefs.self = movement.self;
                    prefs.side = movement.side;
                    prefs.adaptive_crossings=movement.adaptive_crossings;
                    prefs.now_tick = now_tick;
                    prefs.gravity = tx_phys.gravity;
                    prefs.jump_velocity = tx_phys.jump_velocity;
                    prefs.run_speed = tx_phys.run_speed;
                    prefs.tuck_height = tx_phys.tuck_height;
                    prefs.jump_reach = movement.jump_reach;
                    prefs.gap_reach = movement.gap_reach;
                }
                // A waypoint just outside the target is not an arrival, even when nearest its centre.
                const c_area *area = (intent_kind == _intent_objective && task.kind == _bot_task_stand &&
                    !task_inside && vec_dist_sq(nav_target, task.pos) < 0.25f) ? task.area : 0;
                bool outside = area && !obj_in_area(area, g_nav.nodes[dst_wp].pos);
                bool close_direct = false;
                int first = outside ? -1 : (my_wp == dst_wp ? my_wp :
                    nav_next_step(my_wp, dst_wp, height_pref, &prefs));
                int reselect_anchor = -1;
                if (first >= 0 && first != my_wp &&
                    motion_tx_route_reselects_recent(bot_slot, me->unit_index, now_tick, my_pos, my_wp,
                        g_route_ahead, g_route_ahead_count, &reselect_anchor) &&
                    reselect_anchor != my_wp) {
                    tele_event(now_tick, bot_slot, "crossblock", my_wp, reselect_anchor);
                    my_wp = reselect_anchor;
                    first = outside ? -1 : (my_wp == dst_wp ? my_wp :
                        nav_next_step(my_wp, dst_wp, height_pref, &prefs));
                }
                brain.route_state = (first >= 0) ? 1 : 3;
                if (first < 0) {
                    float gap = 0.0f;
                    int alt = nav_closest_reachable(my_wp, nav_target, area, &gap, &prefs);
                    bool alt_in_area = alt >= 0 && area && obj_in_area(area, g_nav.nodes[alt].pos);
                    // Already on the last patch: close the remaining distance, even when the
                    // waypoint itself lies just outside a small volume.
                    close_direct = alt == my_wp && area && vec_dist_sq(my_pos, nav_target) < 6.0f * 6.0f &&
                        fabsf(my_pos.z - nav_target.z) < 0.85f && walkable_to(nav_target, 1.7f);
                    if (alt >= 0 && alt != my_wp) {
                        first = nav_next_step(my_wp, alt, height_pref, &prefs);
                        if (first >= 0)
                            brain.route_state = 2;
                    }
                    if (close_direct)
                        brain.route_state = 1;
                    else if (alt_in_area && first >= 0)
                        brain.route_state = 4;
                    if (!close_direct && gap > 1.5f && !alt_in_area && vec_dist(nav_target, task.pos) < 0.5f &&
                        task.kind != _bot_task_none) {
                        if (now_tick - brain.unreach_last_tick > 90) {
                            if (g_bt.active && g_bt.authority && port_config_bot_telemetry() >= 1)
                                ++g_bt.movement.no_route;
                            tele_event(now_tick, player_absolute_index, "noroute", task.kind * 10 + task.weight,
                                (long)(gap * 100.0f));
                            nav_noroute_log(now_tick, player_absolute_index, my_wp, dst_wp, alt, gap);
                        }
                        brain.unreach_last_tick = now_tick;
                        brain.unreach_gap = gap;
                        if (task.kind == _bot_task_hunt && task.object_index != NONE) {
                            brain.hunt_blocked_unit = task.object_index;
                            brain.hunt_blocked_at = task.pos;
                            brain.hunt_blocked_until = now_tick + 120;
                        }
                    }
                }
                if (first >= 0) {
                    if (bot_tele_on() && prefs.place_cost && first != prev_target && first != my_wp) {
                        int room = place_of_node(first);
                        if (room >= 0) {
                            tele_event(now_tick, player_absolute_index, "approach", first, dst_wp);
                            tele_event(now_tick, player_absolute_index, "pressure", room,
                                (long)(100.0f * pressure[room] * prefs.place_weight));
                        }
                    }
                    brain.route_nodes[brain.route_len++] = (short)my_wp;
                    if (first != my_wp) {
                        for (int k = 0; k < g_route_ahead_count && brain.route_len < 12; k++) {
                            brain.route_lanes[brain.route_len] = g_route_lanes[k];
                            brain.route_nodes[brain.route_len++] = (short)g_route_ahead[k];
                        }
                    }
                    // Where to pick the route up: the waypoint the bot was already heading for if it is still on
                    // it, otherwise the furthest of the first few that can be walked straight to, otherwise the
                    // start of it.
                    int start = -1;
                    for (int k = 0; k < brain.route_len && k <= 4 && start < 0; k++) {
                        if (k > 0 && (brain.route_lanes[k] || motion_tx_is_required_link(brain.route_nodes[k - 1], brain.route_nodes[k])))
                            break;
                        if (brain.route_nodes[k] == prev_target)
                            start = k;
                    }
                    if (start < 0)
                        start = furthest_walkable(0, brain.route_len - 1 < 3 ? brain.route_len - 1 : 3);
                    // Part of the way along the first link already (on the steps, on the ramp): carry on along it
                    // rather than going back to where it starts.
                    bool on_first_link = false;
                    if (start < 0 && brain.route_len >= 2 &&
                        !brain.route_lanes[1] && !motion_tx_is_required_link(brain.route_nodes[0], brain.route_nodes[1])) {
                        const real_point3d &la = g_nav.nodes[brain.route_nodes[0]].pos;
                        const real_point3d &lb = g_nav.nodes[brain.route_nodes[1]].pos;
                        float abx = lb.x - la.x, aby = lb.y - la.y;
                        float ab2 = abx * abx + aby * aby;
                        if (ab2 > 0.01f) {
                            float lt = ((my_pos.x - la.x) * abx + (my_pos.y - la.y) * aby) / ab2;
                            float px = la.x + abx * lt - my_pos.x, py = la.y + aby * lt - my_pos.y;
                            float pz = la.z + (lb.z - la.z) * lt;
                            if (lt > 0.15f && lt < 1.0f && px * px + py * py < 0.6f * 0.6f && fabsf(pz - my_pos.z) < 0.7f) {
                                start = 1;
                                on_first_link = true;
                            }
                        }
                    }
                    if (start < 0)
                        start = 0;
                    const int landed_anchor = motion_tx_anchor_node(bot_slot, me->unit_index, now_tick, my_pos);
                    if (start == 0 && landed_anchor >= 0 && brain.route_nodes[0] == landed_anchor &&
                        brain.route_len >= 2 &&
                        (brain.route_lanes[1] || motion_tx_is_required_link(brain.route_nodes[0], brain.route_nodes[1]) ||
                         (g_surf.ready && surf_find_support(my_pos, 0.35f, 0.45f, 0.85f) >= 0) ||
                         walkable_to(g_nav.nodes[brain.route_nodes[1]].pos, 0.5f))) {
                        start = 1;
                        on_first_link = true;
                    }
                    brain.route_idx = start;
                    if (on_first_link)
                        brain.route_from_node = brain.route_nodes[0];
                    // Still on the same leg as before: remember where it started (a leg a bot keeps getting
                    // stuck on is taken out of the graph).
                    if (start > 0 && brain.route_nodes[start] == prev_target && brain.route_nodes[start - 1] == prev_from &&
                        !motion_tx_recently_completed(bot_slot, me->unit_index, now_tick, prev_from, prev_target, my_pos))
                        brain.route_from_node = prev_from;
                    if (landed_anchor >= 0 && brain.route_len == 1 && brain.route_nodes[0] == landed_anchor &&
                        landed_anchor == dst_wp && fabsf(travel_destination.z - my_pos.z) < 1.0f &&
                        (walkable_to(travel_destination, 1.5f) ||
                         (g_surf.ready && surf_find_support(my_pos, 0.35f, 0.45f, 0.85f) >= 0 &&
                          vec_dist_2d(my_pos, travel_destination) < 8.0f))) {
                        brain.route_nodes[0] = -1;
                        brain.route_idx = 0;
                        brain.route_from_node = -1;
                    }
                } else if (!close_direct) {
                    // No way there along the graph from this waypoint: the bot is somewhere the graph does not
                    // lead out of (it jumped or fell onto something). Make for the nearest waypoint that does
                    // have a way there, as a player would hop down; failing that a roaming bot picks somewhere
                    // else to go, a hunting bot gives up the hunt, one running for cover looks for other cover.
                    int exit_node = -1;
                    int near_node[8];
                    float near_d2[8];
                    int near_count = 0;
                    for (int i = 0; i < g_nav.count; i++) {
                        float d2 = vec_dist_sq(my_pos, g_nav.nodes[i].pos);
                        if (i == my_wp || d2 >= 8.0f * 8.0f || g_nav.nodes[i].pos.z > my_pos.z + 0.6f ||
                            g_nav.nodes[i].kind == 5)
                        {
                            continue;
                        }
                        int k = near_count < 8 ? near_count : 7;
                        if (near_count == 8 && d2 >= near_d2[7])
                            continue;
                        while (k > 0 && near_d2[k - 1] > d2) {
                            near_d2[k] = near_d2[k - 1];
                            near_node[k] = near_node[k - 1];
                            k--;
                        }
                        near_d2[k] = d2;
                        near_node[k] = i;
                        if (near_count < 8)
                            near_count++;
                    }
                    for (int k = 0; k < near_count && exit_node < 0; k++) {
                        if (walkable_to(g_nav.nodes[near_node[k]].pos, 1.7f) &&
                            (near_node[k] == dst_wp || nav_next_step(near_node[k], dst_wp, 0.f, &prefs) >= 0))
                            exit_node = near_node[k];
                    }
                    if (exit_node >= 0) {
                        brain.route_nodes[0] = (short)exit_node;
                        brain.route_len = 1;
                    } else if (intent_kind == _intent_roam) {
                        brain.goal_node = -1;
                        picture_goal_no_way((int)(player_absolute_index & 15));
                    } else if (mode == _bot_mode_chase && radar_hunt) {
                        // No way to where the dot is.
                        brain.radar_ignore_player = brain.radar_player;
                        brain.radar_ignore_pos = brain.radar_pos;
                        brain.radar_ignore_until_tick = now_tick + 150 * (long)(1 + (brain.radar_giveups < 5 ? brain.radar_giveups : 5));
                        brain.radar_giveups++;
                        brain.radar_player = NONE;
                    } else if (mode == _bot_mode_chase) {
                        brain.has_last_known_enemy = false;
                    } else if (running_to_cover) {
                        brain.has_cover = false;
                    } else if (approach_by_route) {
                        brain.approach_blocked_until_tick = now_tick + 90;
                    } else if (to_fight_spot) {
                        brain.fight_spot_node = -1;
                    }
                    // Drawn there by the sound of a fight: leave it be for a few seconds.
                    if (exit_node < 0 && !best_enemy_unit && has_action_spot)
                        brain.no_route_until_tick = now_tick + 240;
                }
            }
            if (brain.route_len == 0) {
                // Nothing to follow: remembered as such, so the search is not run again every tick.
                brain.route_nodes[0] = -1;
                brain.route_len = 1;
            }
        }

        if (brain.route_len > 0 && brain.route_nodes[0] >= 0) {
            // Reached the waypoint being walked to: on to the next. Required transitions
            // confirm arrival on the intended surface before advancing.
            while (brain.route_idx < brain.route_len - 1) {
                int cur_node = brain.route_nodes[brain.route_idx];
                const real_point3d &cp = g_nav.nodes[cur_node].pos;
                if (brain.route_lanes[brain.route_idx] || motion_tx_is_required_link(brain.route_from_node, cur_node)) {
                    const s_motion_tx *atx = motion_tx_get(bot_slot);
                    // A graph node can be closer than the jump is long. Only
                    // a confirmed landing can consume a measured crossing.
                    if (brain.route_lanes[brain.route_idx])
                        break;
                    bool confirmed = (atx->phase != _motion_tx_none && atx->from_node == brain.route_from_node &&
                        atx->to_node == cur_node)
                        ? motion_tx_surface_confirmed(*atx, my_pos, on_ground)
                        : (on_ground && vec_dist_2d(my_pos, cp) < reach && fabsf(cp.z - my_pos.z) < 0.75f);
                    if (!confirmed)
                        break;
                    if (atx->phase != _motion_tx_none && atx->from_node == brain.route_from_node &&
                        atx->to_node == cur_node) {
                        motion_tx_note_completed(bot_slot, me->unit_index, now_tick, atx->from_node, atx->to_node,
                            atx->kind, atx->takeoff, atx->land, my_pos, false);
                    }
                    motion_tx_clear(bot_slot);
                    brain.leap_until_tick = 0;
                } else if (vec_dist_2d(my_pos, cp) >= reach || fabsf(cp.z - my_pos.z) >= 1.0f) {
                    break;
                }
                brain.route_from_node = cur_node;
                brain.route_idx++;
            }
            // On the floor of a waypoint further along (mp_bots_surface.inl): got that far, whichever way it came.
            // (The floor's line to the next of them takes it from there: no waypoint has to be stood on.)
            const int surf_here = g_surf.ready ? surf_find_support(my_pos, 0.22f, 0.45f, 0.55f) : -1;
            const bool cur_leg_required = brain.route_lanes[brain.route_idx] || motion_tx_is_required_link(brain.route_from_node, brain.route_nodes[brain.route_idx]);
            bool surf_on_owner_last = false;
            const s_motion_tx &crossing = *motion_tx_get(bot_slot);
            bool awaiting_landing = cur_leg_required && crossing.phase != _motion_tx_none &&
                crossing.from_node == brain.route_from_node && crossing.to_node == brain.route_nodes[brain.route_idx] &&
                !motion_tx_surface_confirmed(crossing, my_pos, on_ground);
            if (surf_here >= 0 && !brain.route_lanes[brain.route_idx] && !awaiting_landing && (!cur_leg_required || on_ground)) {
                int owner = g_surf.rects[surf_here].owner;
                if (owner < 0 || owner >= g_nav.count || fabsf(g_nav.nodes[owner].pos.z - my_pos.z) > 0.85f)
                    owner = -1;
                int last = brain.route_idx + 4 < brain.route_len - 1 ? brain.route_idx + 4 : brain.route_len - 1;
                for (int k = brain.route_idx + 1; k <= last; ++k) {
                    int a = brain.route_nodes[k - 1], b = brain.route_nodes[k];
                    if (brain.route_lanes[k] || nav_special_find(a, b) || nav_node_on_object(a) != nav_node_on_object(b)) {
                        last = k - 1;
                        break;
                    }
                }
                for (int k = last; k >= brain.route_idx; k--) {
                    if (brain.route_nodes[k] != owner)
                        continue;
                    if (k == brain.route_idx && cur_leg_required) {
                        if (crossing.phase != _motion_tx_none && crossing.from_node == brain.route_from_node &&
                            crossing.to_node == brain.route_nodes[k]) {
                            motion_tx_note_completed(bot_slot, me->unit_index, now_tick, crossing.from_node,
                                crossing.to_node, crossing.kind, crossing.takeoff, crossing.land, my_pos, false);
                        }
                        motion_tx_clear(bot_slot);
                        brain.leap_until_tick = 0;
                    }
                    if (k < brain.route_len - 1) {
                        brain.route_from_node = brain.route_nodes[k];
                        brain.route_idx = k + 1;
                    } else {
                        surf_on_owner_last = true;
                        if (brain.route_nodes[k] != dst_wp) {
                            brain.route_tick = 0;
                            if (cur_leg_required)
                                brain.route_from_node = -1;
                        }
                    }
                    break;
                }
            }
            // A few times a second, look further along it for a waypoint that can be walked straight to. (Not on the
            // floor: there the line along it does that. Never smooth across a committed/required transition.)
            if (surf_here < 0 && !cur_leg_required && !tx_committed &&
                ((now_tick + player_absolute_index) & 3) == 0 && brain.route_idx < brain.route_len - 1) {
                int last = brain.route_idx + 4 < brain.route_len - 1 ? brain.route_idx + 4 : brain.route_len - 1;
                int further = furthest_walkable(brain.route_idx, last);
                if (further > brain.route_idx) {
                    brain.route_idx = further;
                    brain.route_from_node = -1;
                }
            }
            int target_node = brain.route_nodes[brain.route_idx];
            // Standing on the last waypoint, the one nearest the destination: nothing left to follow, so walk at
            // the destination itself.
            bool end_of_route = (!brain.route_lanes[brain.route_idx] && brain.route_idx == brain.route_len - 1 && target_node == dst_wp &&
                ((vec_dist_2d(my_pos, g_nav.nodes[target_node].pos) < 1.2f &&
                  fabsf(g_nav.nodes[target_node].pos.z - my_pos.z) < 1.0f) || surf_on_owner_last));
            brain.route_step_node = end_of_route ? -1 : target_node;
            // Well below the leg being walked (knocked off it, or fell): the way is planned again from where the
            // bot is now, rather than walked at from underneath.
            if (brain.route_step_node >= 0 && now_tick - brain.route_tick > 8) {
                float leg_z = g_nav.nodes[brain.route_step_node].pos.z;
                float margin = 1.6f;
                if (brain.route_from_node >= 0 && brain.route_from_node < g_nav.count) {
                    margin = 1.3f;
                    if (g_nav.nodes[brain.route_from_node].pos.z < leg_z)
                        leg_z = g_nav.nodes[brain.route_from_node].pos.z;
                }
                if (my_pos.z < leg_z - margin)
                    brain.route_tick = 0;
            }
        } else {
            brain.route_step_node = -1;
        }
        if (brain.route_step_node >= 0)
            nav_target = g_nav.nodes[brain.route_step_node].pos;
        if (brain.route_step_node >= 0 && brain.route_from_node >= 0 &&
            motion_tx_recently_completed(bot_slot, me->unit_index, now_tick,
                brain.route_from_node, brain.route_step_node, my_pos)) {
            tele_event(now_tick, bot_slot, "crossblock", brain.route_from_node, brain.route_step_node);
            if (brain.route_idx < brain.route_len - 1 && brain.route_nodes[brain.route_idx] == brain.route_step_node) {
                brain.route_from_node = brain.route_step_node;
                brain.route_idx++;
                brain.route_step_node = brain.route_nodes[brain.route_idx];
                nav_target = g_nav.nodes[brain.route_step_node].pos;
            } else {
                brain.route_from_node = -1;
                if (brain.route_step_node != dst_wp) {
                    brain.route_tick = 0;
                } else if (fabsf(travel_destination.z - my_pos.z) < 1.0f &&
                    (walkable_to(travel_destination, 1.5f) ||
                     (g_surf.ready && surf_find_support(my_pos, 0.35f, 0.45f, 0.85f) >= 0 &&
                      vec_dist_2d(my_pos, travel_destination) < 8.0f))) {
                    brain.route_step_node = -1;
                    nav_target = travel_destination;
                }
            }
        }
        // A link that takes a jump or a drop: to the take-off point first, then over to where it comes down.
        brain.leap_kind = 0;
        brain.leap_go = false;
        if (brain.route_step_node >= 0 && brain.route_from_node >= 0) {
            const int lane_id = brain.route_idx >= 0 && brain.route_idx < brain.route_len
                ? brain.route_lanes[brain.route_idx] : 0;
            const auto *lane = nav_lane_get(lane_id, brain.route_from_node, brain.route_step_node);
            const s_nav_special *sp = lane ? &lane->edge : nav_special_find(brain.route_from_node, brain.route_step_node);
            s_motion_lane corridor = {};
            if (lane) {
                nav_lane_log_once(lane_id, now_tick);
                corridor = {lane_id, lane->runway, lane->width,
                    nav_lane_speed(*lane, tx_phys.gravity, tx_phys.jump_velocity, tx_phys.tuck_height), lane->crouch != 0};
            }
            if (lane && !tx_committed) {
                const bool inspect = !tx_valid || previous_tx.lane != lane_id ||
                    ((now_tick + bot_slot) % 8 == 0 && vec_dist_2d(my_pos, lane->edge.takeoff) < 2.3f);
                if (!nav_lane_ready(bot_slot, lane_id, me->unit_index, now_tick, tx_phys, inspect)) {
                    motion_tx_clear(bot_slot);
                    brain.route_tick = 0;
                    brain.route_len = 0;
                    brain.route_step_node = -1;
                    brain.leap_until_tick = 0;
                    nav_target = my_pos;
                    sp = nullptr;
                }
            }
            if (sp) {
                brain.leap_kind = sp->kind;
                brain.leap_takeoff = sp->takeoff;
                brain.leap_land = sp->land;
                float to_take = vec_dist_2d(my_pos, sp->takeoff);
                // Into a lift or onto a cannon: through the middle of it, the way it carries, not up to it and stop
                // (a bot stopping a stride short of the pad never set it off).
                auto walk_in = [&]() -> real_point3d {
                    real_point3d t = sp->takeoff;
                    float wx = sp->land.x - sp->takeoff.x, wy = sp->land.y - sp->takeoff.y;
                    float wl = sqrtf(wx * wx + wy * wy);
                    if (wl > 0.5f) {
                        t.x += wx / wl * 0.8f;
                        t.y += wy / wl * 0.8f;
                    }
                    return t;
                };
                if (sp->kind == _nav_special_teleporter) {
                    // Walk straight into the teleporter pad; complete once carried near the exit.
                    nav_target = (vec_dist_2d(my_pos, sp->land) < 3.5f && fabsf(my_pos.z - sp->land.z) < 2.0f)
                        ? sp->land : sp->takeoff;
                    if (to_take < 1.8f)
                        brain.leap_until_tick = now_tick + 25;
                } else if (sp->kind == _nav_special_lift) {
                    // Grav lift: walk into the base; once lifted by the phantom volume, steer smoothly onto the upper rim.
                    bool in_lift = (now_tick >= my_unit->unit.last_in_phantom_volume_time &&
                        now_tick - my_unit->unit.last_in_phantom_volume_time <= 8) || (my_pos.z > sp->takeoff.z + 0.7f);
                    if (in_lift) {
                        nav_target = sp->land;
                        brain.leap_until_tick = now_tick + 20;
                    } else {
                        nav_target = sp->pad[0] ? sp->takeoff : walk_in();
                        if (to_take < 1.5f)
                            brain.leap_until_tick = now_tick + 15;
                    }
                } else if (sp->kind == _nav_special_cannon) {
                    // Man cannon: walk into the launch pad; once launched, let the cannon arc carry the bot cleanly.
                    bool in_cannon = brain.launched || (now_tick >= my_unit->unit.last_in_phantom_volume_time &&
                        now_tick - my_unit->unit.last_in_phantom_volume_time <= 8);
                    if (in_cannon) {
                        nav_target = sp->land;
                        brain.leap_until_tick = now_tick + 40;
                    } else {
                        nav_target = walk_in();
                        if (to_take < 1.6f)
                            brain.leap_until_tick = now_tick + 20;
                    }
                } else {
                    float step_dx = my_pos.x - brain.last_pos.x;
                    float step_dy = my_pos.y - brain.last_pos.y;
                    float vel_x = 0.0f, vel_y = 0.0f;
                    if (dt > 0.001f && step_dx * step_dx + step_dy * step_dy < 1.5f * 1.5f) {
                        vel_x = step_dx / dt;
                        vel_y = step_dy / dt;
                    }
                    if (record) {
                        record->gravity=tx_phys.gravity;
                        record->jump_velocity=tx_phys.jump_velocity;
                        record->run_speed=tx_phys.run_speed;
                        record->tuck_height=tx_phys.tuck_height;
                        record->approach_x=vel_x;
                        record->approach_y=vel_y;
                    }
                    motion_tx_plan_exec(bot_slot, now_tick, (unsigned char)sp->kind, sp->takeoff, sp->land,
                        my_pos, vel_x, vel_y, on_ground, brain.leap_tick, brain.leap_until_tick, tx_phys, &tx_exec,
                        lane ? &corridor : nullptr);
                    has_tx_exec = true;
                    nav_target = tx_exec.aim_target;
                    brain.leap_go = tx_exec.want_jump;
                    if (brain.leap_go && sp->kind == _nav_special_drop) {
                        // A safe walk-off can become lethal with a jump's extra height.
                        float rise = tx_phys.jump_velocity * tx_phys.jump_velocity /
                            (2.0f * clampf(tx_phys.gravity, 0.5f, 30.0f));
                        if (my_pos.z + rise - sp->land.z > g_phys.safe_fall)
                            brain.leap_go = false;
                    }
                    if (sp->kind == _nav_special_drop && on_ground && to_take < 1.2f && !tx_exec.backing_up)
                        brain.leap_until_tick = now_tick + 20;
                }
                bool in_phantom_sp = (now_tick >= my_unit->unit.last_in_phantom_volume_time &&
                    now_tick - my_unit->unit.last_in_phantom_volume_time <= 8);
                bool sp_committed = false;
                if (sp->kind == _nav_special_lift)
                    sp_committed = in_phantom_sp || brain.launched || (my_pos.z > sp->takeoff.z + 0.45f);
                else if (sp->kind == _nav_special_cannon)
                    sp_committed = in_phantom_sp || brain.launched;
                else if (sp->kind == _nav_special_teleporter)
                    sp_committed = to_take < 1.0f || (vec_dist_2d(my_pos, sp->land) < 3.5f && fabsf(my_pos.z - sp->land.z) < 2.0f);
                else
                    sp_committed = has_tx_exec ? tx_exec.committed : (!on_ground || now_tick < brain.leap_until_tick);
                motion_tx_track(bot_slot, me->unit_index, now_tick, tx_speed, tx_gravity, brain.route_from_node,
                    brain.route_step_node, (unsigned char)sp->kind, sp->takeoff, sp->land, sp_committed, my_pos, on_ground,
                    &tx_phys, lane ? &corridor : nullptr);
                // Lining up for a crossing: briefly yield if a teammate occupies the landing; if it stays
                // blocked, delay this directional leg and choose another way.
                if (!in_vehicle && on_ground && !sp_committed && to_take < 1.9f &&
                    (sp->kind <= _nav_special_gap || sp->kind == _nav_special_lift)) {
                    bool ally_on_land = false;
                    if (team_game) {
                        int my_side = bot_know_side(player_absolute_index);
                        for (int p = 0; p < 16; ++p) {
                            const s_obj_player &o = g_obj_players[p];
                            if (p == bot_slot || !o.present || !o.alive || o.side != my_side)
                                continue;
                            if (vec_dist_2d(o.pos, sp->land) < 0.85f && fabsf(o.pos.z - sp->land.z) < 1.0f) {
                                ally_on_land = true;
                                break;
                            }
                        }
                    }
                    int yact = motion_tx_landing_yield(bot_slot, now_tick, ally_on_land,
                        !under_pressure && !best_enemy_unit);
                    if (yact == 1) {
                        brain.leap_go = false;
                        brain.leap_until_tick = 0;
                        waiting_landing = true;
                        nav_target = my_pos;
                    } else if (yact == 2) {
                        brain.leap_go = false;
                        brain.leap_until_tick = 0;
                        if (lane)
                            nav_lane_veto(bot_slot, lane_id, now_tick);
                        else
                            motion_delay_leg(brain.motion, brain.route_from_node, brain.route_step_node, now_tick);
                        motion_tx_clear(bot_slot);
                        brain.route_tick = 0;
                    }
                }
            } else if (brain.route_step_node >= 0 && nav_node_on_object(brain.route_from_node) != nav_node_on_object(brain.route_step_node)) {
                const real_point3d &from_p = g_nav.nodes[brain.route_from_node].pos;
                const real_point3d &to_p = g_nav.nodes[brain.route_step_node].pos;
                bool plat_commit = (vec_dist_2d(my_pos, to_p) < 1.8f);
                motion_tx_track(bot_slot, me->unit_index, now_tick, tx_speed, tx_gravity, brain.route_from_node,
                    brain.route_step_node, _motion_tx_platform, from_p, to_p, plat_commit, my_pos, on_ground);
            } else if (!tx_committed) {
                motion_tx_clear(bot_slot);
            }
        } else if (!tx_committed) {
            motion_tx_clear(bot_slot);
        }
        // ---- Along the floor itself (mp_bots_surface.inl) ----
        // From where the bot stands to where the route leads next - the take-off of a jump or a drop, the furthest of
        // the next few waypoints reached by walking, or at the end of it the destination - along the floor and round
        // its corners, the shortest way. Worked out again a few times a second; corners passed in between are dropped.
        // Off the floor (in the air, on a vehicle, somewhere it does not reach) the bot goes waypoint to waypoint as
        // before.
        if (g_surf.ready && !in_vehicle && now_tick >= brain.leap_until_tick && !brain.leap_go && !tx_committed &&
            !(has_tx_exec && (tx_exec.in_takeoff_zone || tx_exec.backing_up)) &&
            !nav_node_on_object(brain.route_from_node) && !nav_node_on_object(brain.route_step_node)) {
            // Keep the local surface planner in sync with active temporary graph cuts and auto-reopen cleared blocks.
            static long s_surf_cut_sync_tick = -1;
            if (s_surf_cut_sync_tick != now_tick) {
                s_surf_cut_sync_tick = now_tick;
                surf_blocks_tick(now_tick);
                surf_cut_blocks_begin();
                for (int ci = 0; ci < NAV_TMP_CUTS; ++ci) {
                    const s_nav_tmp_cut &c = g_nav_tmp_cuts[ci];
                    if (c.a == 0 || c.until <= now_tick)
                        continue;
                    surf_cut_blocks_push((short)(c.a - 1), (short)(c.b - 1), c.pos,
                        c.object != NONE ? 1.15f : 0.85f, c.until, c.object != NONE ? 300 : 180);
                }
            }
            real_point3d goal = nav_target;
            int goal_idx = -1;
            float max_len = 0.0f;
            bool wanted = true;
            if (brain.leap_kind != 0) {
                goal = has_tx_exec && brain.leap_kind == _nav_special_gap && !tx_exec.in_takeoff_zone
                    ? tx_exec.aim_target : brain.leap_takeoff;
                wanted = vec_dist_2d(my_pos, goal) > 1.3f; // (from there the jump is taken as before)
                max_len = vec_dist(my_pos, goal) * 2.0f + 4.0f;
            } else if (brain.route_step_node >= 0) {
                goal_idx = brain.route_idx;
                goal = g_nav.nodes[brain.route_step_node].pos;
                float graph_len = vec_dist(my_pos, goal);
                max_len = graph_len * 1.4f + 2.0f;
                if (now_tick >= brain.surf_short_until && !under_pressure) {
                    int last = brain.route_idx + 3 < brain.route_len - 1 ? brain.route_idx + 3 : brain.route_len - 1;
                    for (int k = brain.route_idx + 1; k <= last; k++) {
                        int a = brain.route_nodes[k - 1], b = brain.route_nodes[k];
                        if (a < 0 || b < 0 || brain.route_lanes[k] || nav_node_on_object(b) || nav_special_find(a, b) ||
                            g_nav.nodes[b].pos.z < g_nav.nodes[a].pos.z - 0.75f)
                            break;
                        graph_len += vec_dist(g_nav.nodes[a].pos, g_nav.nodes[b].pos);
                        goal_idx = k;
                        goal = g_nav.nodes[b].pos;
                    }
                    max_len = graph_len * 1.4f + 2.0f;
                }
            } else {
                max_len = vec_dist(my_pos, goal) * 2.0f + 4.0f;
            }
            // Detect a parked vehicle or moved crate obstructing the immediate floor segment and route around it.
            if (wanted && brain.surf_pt_count > 0 && ((now_tick + player_absolute_index) & 7) == 0) {
                float dx = brain.surf_pts[0].x - my_pos.x, dy = brain.surf_pts[0].y - my_pos.y;
                float d2d = sqrtf(dx * dx + dy * dy);
                if (d2d > 0.45f) {
                    float probe_len = d2d < 2.2f ? d2d : 2.2f;
                    real_point3d pf = { my_pos.x, my_pos.y, my_pos.z + 0.55f };
                    real_vector3d pd = { dx / d2d * probe_len, dy / d2d * probe_len,
                        (brain.surf_pts[0].z - my_pos.z) * (probe_len / d2d) };
                    collision_result hit;
                    memset(&hit, 0, sizeof(hit));
                    if (collision_test_vector(k_bot_world_solid_flags, false, &pf, &pd, me->unit_index, NONE, NONE, &hit) &&
                        hit.type == _collision_result_object && hit.object_index != NONE &&
                        hit.object_index != my_unit->object.parent_object_index && !bot_ray_static(pf, pd, 0)) {
                        real_point3d opos;
                        object_get_origin(hit.object_index, &opos);
                        if (vec_dist_sq(opos, travel_destination) > 2.5f * 2.5f &&
                            (!best_enemy_unit || hit.object_index != best_enemy_unit->object.parent_object_index)) {
                            bool is_player = false;
                            bool is_enemy_unit = false;
                            for (int p = 0; p < 16; ++p) {
                                const s_obj_player &o = g_obj_players[p];
                                if (o.present && o.alive && o.unit == hit.object_index) {
                                    is_player = true;
                                    if (!team_game || o.side != bot_know_side(player_absolute_index))
                                        is_enemy_unit = true;
                                    break;
                                }
                            }
                            if (!is_enemy_unit) {
                                short r0 = -1, r1 = -1;
                                int cur_r = surf_find_support(my_pos, 0.30f, 0.45f, 0.65f);
                                for (int k = 0; cur_r >= 0 && k + 1 < brain.surf_rect_count; ++k) {
                                    if (brain.surf_rects[k] == cur_r) {
                                        r0 = brain.surf_rects[k];
                                        r1 = brain.surf_rects[k + 1];
                                        break;
                                    }
                                }
                                surf_block_add(now_tick, r0, r1, (short)brain.route_from_node, (short)brain.route_step_node,
                                    opos, is_player ? 0.75f : 1.15f, hit.object_index, is_player ? 60 : 300);
                                brain.surf_pt_count = 0;
                            }
                        }
                    }
                }
            }
            // (A line is kept for half a second unless where it leads moves or the bot is off it: worked out again
            // every few ticks, small changes of position swapped one corner for another and the bot wavered.)
            bool same_goal = vec_dist(goal, brain.surf_goal) <= 1.0f;
            int here = surf_find_support(my_pos, 0.35f, 0.45f, 0.85f);
            if (here < 0)
                here = surf_find(my_pos, 2);
            bool on_line = false;
            for (int k = 0; k < brain.surf_rect_count && !on_line; k++)
                on_line = (brain.surf_rects[k] == here);
            bool redo = wanted && (brain.surf_pt_count <= 0 || now_tick - brain.surf_tick >= 15 || !same_goal || !on_line);
            if (redo && now_tick - brain.surf_tick < 3 && brain.surf_pt_count > 0 && same_goal)
                redo = false; // (not every tick, whatever happens)
            if (redo) {
                static real_point3d s_pts[8];
                static short s_rects[64];
                int pc = 0, rc = 0;
                float len = 0.0f;
                const auto *avoid = brain.motion.crossing.any(now_tick) ? &brain.motion.crossing : nullptr;
                bool ok = surf_line(my_pos, goal, max_len, s_pts, &pc, 8, s_rects, &rc, 64, &len, avoid,
                    &brain.motion, now_tick);
                if (!ok && goal_idx > brain.route_idx && brain.route_step_node >= 0) {
                    // Not that far along the floor: the next waypoint only, for a while.
                    brain.surf_short_until = now_tick + 45;
                    goal_idx = brain.route_idx;
                    goal = g_nav.nodes[brain.route_step_node].pos;
                    max_len = vec_dist(my_pos, goal) * 1.4f + 2.0f;
                    ok = surf_line(my_pos, goal, max_len, s_pts, &pc, 8, s_rects, &rc, 64, &len, avoid,
                        &brain.motion, now_tick);
                }
                brain.surf_tick = now_tick;
                if (ok) {
                    brain.surf_goal = goal;
                    brain.surf_goal_idx = goal_idx;
                    memcpy(brain.surf_pts, s_pts, sizeof(real_point3d) * (size_t)pc);
                    brain.surf_pt_count = pc;
                    brain.surf_rect_count = rc < 64 ? rc : 64;
                    memcpy(brain.surf_rects, s_rects, sizeof(short) * (size_t)brain.surf_rect_count);
                } else if (!(same_goal && on_line)) {
                    // (No line from here: off the floor, or no way along it. While still on the old one to the same
                    // place, that one is kept.)
                    brain.surf_pt_count = 0;
                    brain.surf_rect_count = 0;
                }
            }
            if (wanted && brain.surf_pt_count > 0) {
                // Corners got to, or walked past, are behind it. Never pop an exposed corner early if the
                // shortcut chord to the next corner leaves walkable surface.
                float sm = g_phys.radius > 0.05f ? clampf(g_phys.radius, 0.18f, 0.28f) : 0.22f;
                while (brain.surf_pt_count > 1) {
                    const real_point3d &c0 = brain.surf_pts[0], &c1 = brain.surf_pts[1];
                    float past = (my_pos.x - c0.x) * (c1.x - c0.x) + (my_pos.y - c0.y) * (c1.y - c0.y);
                    float d0 = vec_dist_2d(my_pos, c0);
                    if (d0 >= 0.55f && (past <= 0.0f || d0 >= 1.2f))
                        break;
                    if (d0 >= 0.28f && !surf_segment_supported(my_pos, c1, sm, 0.45f, 0.55f, 1.8f))
                        break;
                    for (int k = 1; k < brain.surf_pt_count; k++)
                        brain.surf_pts[k - 1] = brain.surf_pts[k];
                    brain.surf_pt_count--;
                }
                nav_target = brain.surf_pts[0];
                brain.surf_on = true;
            }
        }
        // Right over the waypoint it is going to, which is well below (the way there is a drop off this ledge): walking
        // at it would be standing still on top of it. It carries on the way it was going, off the edge, as a player
        // steps off.
        if (!brain.surf_on && brain.route_step_node >= 0 && !brain.leap_go && nav_target.z < my_pos.z - 0.45f &&
            vec_dist_2d(my_pos, nav_target) < 0.7f)
        {
            int prev = brain.route_from_node;
            if (prev < 0 && brain.route_idx > 0 && brain.route_idx < brain.route_len)
                prev = brain.route_nodes[brain.route_idx - 1];
            float ddx = 0.0f, ddy = 0.0f;
            if (prev >= 0 && prev < g_nav.count && prev != brain.route_step_node) {
                ddx = g_nav.nodes[brain.route_step_node].pos.x - g_nav.nodes[prev].pos.x;
                ddy = g_nav.nodes[brain.route_step_node].pos.y - g_nav.nodes[prev].pos.y;
            }
            float dl = sqrtf(ddx * ddx + ddy * ddy);
            if (dl < 0.1f) {
                ddx = cosf(brain.yaw);
                ddy = sinf(brain.yaw);
                dl = 1.0f;
            }
            float drop = my_pos.z - nav_target.z;
            nav_target.x += ddx / dl * 1.2f;
            nav_target.y += ddy / dl * 1.2f;
            // (The map says the waypoint is reached this way, so the edge is not one to stop at - if the fall is safe.)
            float safe = (g_phys.safe_fall > 0.5f) ? g_phys.safe_fall : 4.0f;
            if (drop <= safe + 0.3f)
                brain.leap_until_tick = now_tick + 12;
        }
        if (brain.route_step_node != brain.dbg_last_step && brain.dbg_retarget < 250)
            brain.dbg_retarget++;
        brain.dbg_last_step = brain.route_step_node;
    } else {
        brain.leap_kind = 0;
        brain.leap_go = false;
        brain.route_step_node = -1;
        brain.route_tick = 0;
        brain.route_len = 0;
        if (!tx_committed)
            motion_tx_clear(bot_slot);
        motion_tx_discard_pending(bot_slot);
    }
    if (approach_by_route && brain.route_step_node < 0 && now_tick < brain.approach_blocked_until_tick)
        approach_by_route = false;

    // ---- 4. Aiming ----
    // The bot does nothing about an enemy until its reaction time has passed since first seeing them.
    bool reaction_ready = (best_enemy_unit != 0 && (now_tick - brain.target_spotted_tick) >=
        (brain.react_ticks > 0 ? brain.react_ticks : skill.reaction_ticks));
    if (now_tick >= brain.aim_drift_next_tick) {
        // Pick a tiny new steady offset every 0.55..1.0s — smooth, natural, never shakes side to side!
        brain.aim_drift_goal_yaw = bot_rand_signed() * skill.aim_jitter;
        brain.aim_drift_goal_pitch = bot_rand_signed() * skill.aim_jitter * 0.55f;
        brain.aim_drift_next_tick = now_tick + 16 + (long)(bot_rand() % 16u);
    }
    float drift_lerp = clampf(dt * 3.2f, 0.0f, 1.0f);
    brain.aim_drift_yaw += (brain.aim_drift_goal_yaw - brain.aim_drift_yaw) * drift_lerp;
    brain.aim_drift_pitch += (brain.aim_drift_goal_pitch - brain.aim_drift_pitch) * drift_lerp;

    // The hand (k_bot_hand): how far off the point it means to aim at the crosshair is just now. The same slow,
    // smooth wander as above, never a shake, but as wide as the shot is hard, and wider or narrower by what the
    // bot's own count of shots and hits says it must be to land no more than people do.
    const bool hand_on = !bot_ab_off(player_absolute_index, _bot_ab_hand);
    const s_bot_hand &hand = k_bot_hand[brain.skill_tier];
    const int hand_class = bot_hand_class(wep_use, holding_melee_only);
    const float hand_loose = bot_hand_count(brain.skill_tier, player_absolute_index, hand_class, hand);
    float hand_yaw = brain.aim_drift_yaw, hand_pitch = brain.aim_drift_pitch;
    if (hand_on) {
        float amp = hand.steady;
        if (best_enemy_unit && best_enemy_dist > 0.3f) {
            // How fast the target crosses the view: its movement against the bot's own, across the line between.
            const real_vector3d &mv = my_unit->object.translational_velocity;
            const real_vector3d &ev = brain.track_vel[brain.track_head];
            real_vector3d line = { enemy_pos.x - my_pos.x, enemy_pos.y - my_pos.y, enemy_pos.z - my_pos.z };
            float line_len = sqrtf(line.i * line.i + line.j * line.j + line.k * line.k);
            if (line_len > 0.3f) {
                real_vector3d rel = { ev.i - mv.i, ev.j - mv.j, ev.k - mv.k };
                float along = (rel.i * line.i + rel.j * line.j + rel.k * line.k) / line_len;
                float across2 = rel.i * rel.i + rel.j * rel.j + rel.k * rel.k - along * along;
                // (No more for someone crossing at arm's length than for someone at a few paces: up close the
                // target fills the view, and people land most of their shots there.)
                amp += hand.track * clampf(sqrtf(across2 > 0.0f ? across2 : 0.0f) / line_len, 0.0f, 0.5f);
            }
        }
        if (!on_ground)
            amp += hand.air;
        long hurt_age = now_tick - brain.last_damage_tick;
        if (hurt_age >= 0 && hurt_age < 15)
            amp += hand.hurt * (1.0f - (float)hurt_age / 15.0f);
        if (my_unit->unit.zoom_level >= 0) {
            // Through a scope the same hand covers less of the world.
            float mag = (my_unit->unit.zoom_level >= 1) ? wep_use.zoom_max : wep_use.zoom_min;
            if (mag > 1.0f)
                amp /= sqrtf(mag);
        }
        amp *= hand_loose;
        brain.hand_amp += (amp - brain.hand_amp) * clampf(dt * 5.0f, 0.0f, 1.0f);
        if (now_tick >= brain.hand_next_tick) {
            brain.hand_goal_yaw = bot_hand_bell();
            brain.hand_goal_pitch = bot_hand_bell();
            brain.hand_lead_goal = 1.0f + bot_rand_signed() * hand.lead_slack;
            brain.hand_next_tick = now_tick + 14 + (long)(bot_rand() % 18u);
        }
        brain.hand_u_yaw += (brain.hand_goal_yaw - brain.hand_u_yaw) * drift_lerp;
        brain.hand_u_pitch += (brain.hand_goal_pitch - brain.hand_u_pitch) * drift_lerp;
        if (brain.hand_lead <= 0.0f)
            brain.hand_lead = 1.0f;
        brain.hand_lead += (brain.hand_lead_goal - brain.hand_lead) * drift_lerp;
        float settle_keep = 1.0f - clampf(dt * 3.5f, 0.0f, 1.0f);
        brain.hand_settle_yaw *= settle_keep;
        brain.hand_settle_pitch *= settle_keep;
        hand_yaw = brain.hand_u_yaw * brain.hand_amp + brain.hand_settle_yaw;
        hand_pitch = brain.hand_u_pitch * brain.hand_amp * 0.6f + brain.hand_settle_pitch;
    }

    float desired_yaw = brain.yaw;
    float desired_pitch = 0.0f;

    // Check if we want to look at last_known_enemy_pos to throw a flush grenade, and pick the best grenade type.
    bool wants_cover_flush = false;
    bool has_grenade = false;
    s_unit_weapon_set desired_weapons = my_unit->unit.desired_weapon_set;
    short desired_grenade = my_unit->unit.desired_grenade_index;
    short desired_zoom = -1;
    s_bot_grenade_info nade_info;
    memset(&nade_info, 0, sizeof(nade_info));
    {
        int nade_sit = 0; // 0: direct stick/duel, 1: cover flush, 2: anti-vehicle, 3: cluster/retreat
        if (!best_enemy_unit && brain.has_last_known_enemy && !brain.flushed_last_known)
            nade_sit = 1;
        else if (best_enemy_unit && best_threat.vehicle != NONE)
            nade_sit = 2;
        else if (retreating || enemies_visible_count >= 2)
            nade_sit = 3;
        short picked_g = bot_pick_grenade_slot(my_unit, nade_sit, &nade_info);
        if (picked_g >= 0) {
            desired_grenade = picked_g;
            has_grenade = true;
        } else if (desired_grenade < 0 || desired_grenade >= 4 || my_unit->unit.grenade_counts[desired_grenade] <= 0) {
            short next_g = unit_inventory_next_grenade(me->unit_index, desired_grenade, 1);
            if (next_g >= 0) {
                desired_grenade = next_g;
                nade_info = bot_grenade_info(desired_grenade);
                has_grenade = (desired_grenade >= 0 && desired_grenade < 4 && my_unit->unit.grenade_counts[desired_grenade] > 0);
            }
        } else {
            nade_info = bot_grenade_info(desired_grenade);
            has_grenade = true;
        }
    }

    float last_known_dist = brain.has_last_known_enemy ? vec_dist(my_pos, brain.last_known_enemy_pos) : 999.0f;
    long lost_age = now_tick - brain.target_lost_tick;
    if (!best_enemy_unit && brain.has_last_known_enemy && !brain.flushed_last_known &&
        has_grenade && now_tick >= brain.grenade_cooldown_tick &&
        lost_age >= 5 && lost_age <= 75 &&
        last_known_dist >= 2.2f && last_known_dist <= 12.0f)
    {
        // A grenade after someone who ducked out of sight is for finishing them, or now and then for keeping them
        // from coming straight back round the corner. Made up once for each time someone gets away.
        if (grenade_sense && !brain.flush_decided) {
            brain.flush_decided = true;
            if (bot_rand_float() > (brain.last_known_enemy_weak ? 0.7f : 0.15f))
                brain.flushed_last_known = true;
        }
        if (!brain.flushed_last_known)
            wants_cover_flush = true;
    }

    real_point3d flush_target_pt = brain.last_known_enemy_pos;
    bool flush_arc_ok = false;

    bool at_cover = (running_to_cover && vec_dist_2d(my_pos, brain.cover_pos) < 2.0f);

    // Facing a dot on the tracker while on the way somewhere: fine when it is roughly ahead or to the side, or
    // close. Nobody runs any distance backwards to keep facing a dot well behind them: they look where they are going.
    bool radar_look_ok = true;
    if (brain.radar_player != NONE && has_nav_target && !holding) {
        real_point3d toward = (brain.route_step_node >= 0 && brain.route_step_node < g_nav.count)
            ? g_nav.nodes[brain.route_step_node].pos : nav_target;
        float dot_dist = vec_dist_2d(my_pos, brain.radar_pos);
        if (vec_dist_2d(my_pos, toward) > 0.8f && dot_dist > 3.5f) {
            float travel_yaw = atan2f(toward.y - my_pos.y, toward.x - my_pos.x);
            float dot_yaw = atan2f(brain.radar_pos.y - my_pos.y, brain.radar_pos.x - my_pos.x);
            radar_look_ok = (fabsf(angle_diff(travel_yaw, dot_yaw)) < 1.9f);
        }
    }

    if (rush_look) {
        float dx = brain.big_pos.x - my_eye.x, dy = brain.big_pos.y - my_eye.y, dz = brain.big_pos.z + 0.3f - my_eye.z;
        float hdist = sqrtf(dx * dx + dy * dy);
        desired_yaw = wrap_yaw(atan2f(dy, dx));
        desired_pitch = clampf(atan2f(dz, hdist > 0.1f ? hdist : 0.1f), -1.2f, 1.2f);
    } else if (best_enemy_unit && reaction_ready && !look_where_going) {
        // Aim from a slightly old sighting of the target, carried forward along the way it was moving then. On a
        // target moving steadily that lands exactly on them. When they reverse a strafe or jump, the bot keeps
        // aiming where they would have been until its read catches up, and misses for that moment.
        int delay = (hand_on ? hand.track_delay : skill.track_delay_ticks) + bot_reflex_lag_ticks(player_absolute_index);
        if (delay > brain.track_count - 1)
            delay = brain.track_count - 1;
        if (delay < 0)
            delay = 0;
        int sample = (brain.track_head - delay + BOT_TRACK_HISTORY) % BOT_TRACK_HISTORY;
        real_point3d aim_pt = brain.track_pos[sample];
        const real_vector3d &seen_vel = brain.track_vel[sample];

        // Weapon- and posture-aware aim height:
        //   - Respect enemy crouch posture (crouch_amount 0..1 lowers chest & head cleanly).
        //   - Explosives (Rocket/Brute Shot/Fuel Rod) aim at feet/ground for reliable splash when enemy is on foot.
        //   - Headshot power weapons (Sniper/Beam Rifle) aim head EVEN ON FULL SHIELDS.
        //   - Precision weapons (BR/Carbine/Magnum) aim high-chest while shielded, shifting cleanly to head on pop.
        //   - Non-headshot weapons (AR/SMG/PR/Shotgun/Laser) stay center-mass for maximum hit rate.
        bool enemy_in_veh = (best_enemy_unit->object.parent_object_index != NONE);
        float enemy_crouch = enemy_in_veh ? 0.0f : clampf(best_enemy_unit->unit.crouch_amount, 0.0f, 1.0f);
        float chest_z = 0.42f - 0.14f * enemy_crouch;
        float head_z = 0.60f - 0.17f * enemy_crouch;
        bool shields_down = (best_enemy_unit->object.shield_vitality <= 0.10f);
        float target_z = chest_z;
        if (wep_use.explosive && !enemy_in_veh) {
            // Check if enemy is near solid ground so splash catches their feet; if high mid-air, aim center-mass.
            real_point3d e_probe = { aim_pt.x, aim_pt.y, aim_pt.z + 0.35f };
            real_vector3d e_down = { 0.0f, 0.0f, -1.6f };
            float ft = 1.0f;
            if (bot_ray_solid(e_probe, e_down, best_enemy_unit_index, &ft))
                target_z = (0.35f - ft * 1.6f) + 0.05f;
            else
                target_z = chest_z;
        } else if (wep_use.headshot_through_shields) {
            // A sniper's head shot is for someone standing still, or coming straight on, or walking steadily. On
            // someone strafing a player puts it in the body, which is three times the size, and does it twice; and
            // with the shield already gone the body is all it takes. (Bots used to go for the head every time and
            // landed anything at all in one sniper fight in three, where the people they met landed in most.)
            float head_share = 1.0f;
            if (hand_on) {
                float lx = aim_pt.x - my_eye.x, ly = aim_pt.y - my_eye.y;
                float ll = sqrtf(lx * lx + ly * ly);
                float across = (ll > 0.1f) ? fabsf(seen_vel.j * lx - seen_vel.i * ly) / ll : 0.0f;
                head_share = shields_down ? 0.0f : clampf(1.0f - (across - 0.5f) / 1.1f, 0.0f, 1.0f);
            }
            target_z = chest_z + 0.03f + (head_z - chest_z - 0.03f) * skill.headshot_skill * head_share;
        } else if (wep_use.headshot_capable) {
            target_z = shields_down ? (chest_z + (head_z - chest_z) * skill.headshot_skill) : (chest_z + 0.04f);
        }
        aim_pt.z += target_z;

        // How far ahead to carry the sighting: its age, the time the crosshair takes to settle, and the time this
        // weapon's shot takes to get there (next to nothing for a Battle Rifle, a lot for a Needler or rocket).
        float flight = 0.0f;
        if (primary_weapon && !holding_melee_only) {
            flight = weapon_estimate_time_to_target(primary_weapon_index, 0, best_enemy_dist);
            if (!(flight >= 0.0f) || flight > 2.0f)
                flight = 0.0f; // nonsense from an odd weapon: do not lead
            if (flight > 0.55f)
                flight = 0.55f;
        }
        float ahead = (float)delay * dt + 0.9f / skill.aim_gain + flight * skill.lead_accuracy;
        if (hand_on)
            ahead *= brain.hand_lead; // a person's lead on a moving target is a little long or short
        aim_pt.x += seen_vel.i * ahead;
        aim_pt.y += seen_vel.j * ahead;
        aim_pt.z += seen_vel.k * ahead * (wep_use.explosive ? 0.15f : 0.5f);

        float dx = aim_pt.x - my_eye.x;
        float dy = aim_pt.y - my_eye.y;
        float dz = aim_pt.z - my_eye.z;
        float hdist = sqrtf(dx * dx + dy * dy);
        float true_yaw = atan2f(dy, dx);
        float true_pitch = atan2f(dz, hdist > 0.05f ? hdist : 0.05f);
        if (hand_on && brain.hand_settle_due) {
            // The swing onto someone new ends a little off, by the size of the swing, and is then corrected.
            brain.hand_settle_due = false;
            float swing = fabsf(angle_diff(brain.yaw, true_yaw)) + fabsf(true_pitch - brain.pitch);
            float off = clampf(swing * hand.settle, 0.0f, 0.10f);
            brain.hand_settle_yaw = bot_hand_bell() * off;
            brain.hand_settle_pitch = bot_hand_bell() * off * 0.5f;
            hand_yaw += brain.hand_settle_yaw;
            hand_pitch += brain.hand_settle_pitch;
        }
        desired_yaw = wrap_yaw(true_yaw + hand_yaw);
        desired_pitch = clampf(true_pitch + hand_pitch, -1.35f, 1.35f);
    } else if (wants_cover_flush) {
        // Flush enemy hiding behind cover with a ballistic throw (or corner-bank for Frags)!
        flush_target_pt = brain.last_known_enemy_pos;
        flush_target_pt.z += 0.12f;
        if (nade_info.kind == _bot_nade_frag) {
            real_point3d bank_pt;
            if (bot_find_frag_bank_point(my_eye, brain.last_known_enemy_pos, me->unit_index, &bank_pt))
                flush_target_pt = bank_pt;
        }
        float gy = desired_yaw, gp = desired_pitch;
        if (bot_solve_grenade_arc(nade_info, my_eye, flush_target_pt, &gy, &gp, 0)) {
            desired_yaw = gy;
            desired_pitch = gp;
            flush_arc_ok = true;
        } else {
            float dx = flush_target_pt.x - my_eye.x;
            float dy = flush_target_pt.y - my_eye.y;
            float dz = flush_target_pt.z - my_eye.z;
            float hdist = sqrtf(dx * dx + dy * dy);
            desired_yaw = wrap_yaw(atan2f(dy, dx));
            desired_pitch = clampf(atan2f(dz, hdist > 0.1f ? hdist : 0.1f) + last_known_dist * 0.032f, -1.1f, 1.1f);
        }
    } else if (now_tick >= brain.hurt_react_tick && now_tick < brain.hurt_turn_until_tick && !running_to_cover) {
        desired_yaw = brain.hurt_yaw;
        desired_pitch = 0.0f;
    } else if (route_active && brain.stuck_escape_ticks > 0 && now_tick - brain.stuck_last_tick <= 45) {
        desired_yaw = brain.stuck_escape_yaw;
        desired_pitch = 0.0f;
    } else if (task.kind == _bot_task_board && !best_enemy_unit && task_dist < 2.5f) {
        // At the vehicle: look at the seat (the game lets in a player who is looking at it).
        float dx = board_look.x - my_eye.x, dy = board_look.y - my_eye.y, dz = board_look.z - my_eye.z;
        float hdist = sqrtf(dx * dx + dy * dy);
        desired_yaw = wrap_yaw(atan2f(dy, dx));
        desired_pitch = clampf(atan2f(dz, hdist > 0.1f ? hdist : 0.1f), -1.2f, 1.2f);
    } else if (brain.radar_player != NONE && brain.radar_level == 0 && brain.radar_face && !best_enemy_unit &&
               !running_to_cover && radar_look_ok)
    {
        // A dot on the tracker, taken to be on this floor: turn to face it. (The tracker gives no height, so level.)
        desired_yaw = wrap_yaw(atan2f(brain.radar_pos.y - my_pos.y, brain.radar_pos.x - my_pos.x));
        desired_pitch = 0.0f;
    } else if ((at_cover || holding || has_nav_target) && (!best_enemy_unit || look_where_going)) {
        // Decoupled human gaze (mp_bots_gaze.inl): look down the corridor at head height, pre-aim corners before
        // rounding them, sweep genuine open sightlines when holding/in cover, and glance at active threat lanes.
        s_gaze_ctx gc;
        memset(&gc, 0, sizeof(gc));
        gc.now_tick = now_tick;
        gc.abs = (int)player_absolute_index;
        gc.unit_index = me->unit_index;
        gc.my_pos = my_pos;
        gc.my_eye = my_eye;
        gc.cur_yaw = brain.yaw;
        gc.cur_pitch = brain.pitch;
        gc.holding = (holding && !best_enemy_unit);
        gc.at_cover = (at_cover && !best_enemy_unit);
        gc.look_where_going = look_where_going;
        gc.on_ground = on_ground;
        gc.launched = brain.launched;
        gc.leap_active = (brain.leap_go || (brain.leap_kind >= _nav_special_hop && brain.leap_kind <= _nav_special_gap &&
            vec_dist_2d(my_pos, brain.leap_takeoff) < 1.4f));
        gc.leap_land = brain.leap_land;
        gc.has_lookahead = nav_route_lookahead(brain, my_pos, &gc.look_near, &gc.look_far, &gc.has_corner);
        gc.nav_target = nav_target;
        gc.has_nav_target = has_nav_target;
        if (at_cover && know_threat) {
            gc.has_threat = true;
            gc.threat_pos = brain.threat_pos;
        } else if (brain.guard_alert) {
            gc.has_threat = true;
            gc.threat_pos = brain.guard_alert_pos;
        } else if (brain.has_last_known_enemy && now_tick - brain.target_lost_tick <= (pic_watch_count > 0 ? 120 : 240)) {
            gc.has_threat = true;
            gc.threat_pos = brain.last_known_enemy_pos;
        }
        gc.has_enemy_area = has_enemy_area;
        gc.enemy_area_pos = enemy_area_pos;
        gc.watch_count = pic_watch_count;
        for (int i = 0; i < pic_watch_count && i < 3; i++) {
            gc.watch_pos[i] = pic_watch_pos[i];
            gc.watch_weight[i] = pic_watch_weight[i];
        }
        gc.positional = brain.positional;
        bot_gaze_compute(gc, &desired_yaw, &desired_pitch);
    }

    // Turn toward the aim point quickly when far off and ever more gently as the crosshair arrives, instead of
    // sweeping at full speed and stopping dead on it.
    float max_step = skill.aim_turn_rate * dt;
    float close_frac = clampf(skill.aim_gain * dt, 0.0f, 0.9f);
    float d_yaw = clampf(angle_diff(brain.yaw, desired_yaw) * close_frac, -max_step, max_step);
    float d_pitch = clampf((desired_pitch - brain.pitch) * close_frac, -max_step * 0.85f, max_step * 0.85f);
    brain.yaw = wrap_yaw(brain.yaw + d_yaw);
    brain.pitch = clampf(brain.pitch + d_pitch, -1.40f, 1.40f);

    // ---- 5. Movement ----
    float move_fwd = 0.0f;
    float move_left = 0.0f;
    unsigned long flags = 0;
    unsigned short button_flags = 0;
    bool trying_to_travel = false; // walking somewhere this tick (for noticing being stuck)

    // Is there ground `dist` away in a world direction, no more than `max_drop` below the bot's feet?
    // (Looked for from chest height: rising ground or a wall in the way counts as ground, since there is no
    // walking off that. Probing down from near foot level misses the surface of a ramp or step going up.)
    // Is the bot on its feet (not in the air from a jump, a fall or a blast), and which way did it actually move
    // since the last tick (pushing at an angle against a railing, a player slides along it)?
    const real_vector3d moved_vec = { my_pos.x - brain.last_pos.x, my_pos.y - brain.last_pos.y, 0.0f };
    const float moved_up = my_pos.z - brain.last_pos.z;
    // The bottom of the map for this bot: never above the floor it stands on. (A map out of date with where the game
    // is - a Forge court built far under the level's own floor - put every bot "over a bottomless drop" on solid
    // ground, in every direction, and none of them moved.)
    const float floor_bottom_here = (nav_floor_bottom() < my_pos.z - 1.5f) ? nav_floor_bottom() : my_pos.z - 1.5f;
    // How far below the bot's feet the ground is at a point that way: 0 when something solid is in the way before
    // it, 99 when there is none within max_drop.
    auto drop_toward = [&](float world_yaw, float dist, float max_drop) -> float {
        real_point3d chest = { my_pos.x, my_pos.y, my_pos.z + 0.62f };
        real_vector3d out = { cosf(world_yaw) * dist, sinf(world_yaw) * dist, 0.0f };
        if (bot_ray_solid(chest, out, me->unit_index, 0))
            return 0.0f;
        real_point3d ahead = { chest.x + out.i, chest.y + out.j, chest.z };
        real_vector3d down = { 0.0f, 0.0f, -(max_drop + 0.62f) };
        float t = 1.0f, level = 1.0f;
        if (!bot_ray_solid(ahead, down, me->unit_index, &t, &level)) {
            // Nothing under that point. Look again a hand's breadth further on and to one side before calling it
            // a drop: a ray can slip through the hairline seam between two pieces of floor.
            real_point3d again = { ahead.x + cosf(world_yaw) * 0.09f - sinf(world_yaw) * 0.06f,
                ahead.y + sinf(world_yaw) * 0.09f + cosf(world_yaw) * 0.06f, ahead.z };
            if (!bot_ray_solid(again, down, me->unit_index, &t, &level))
                return 99.0f;
        }
        if (chest.z - t * (max_drop + 0.62f) < floor_bottom_here)
            return 99.0f; // something solid, but under the bottom of the map
        // Downhill and too steep to stand on: a slide, not a floor. What counts is where it ends: on level ground a
        // little further on and further down (the banked foot of a wall, the side of a ramp), or nowhere (the rim
        // round the outside of a map).
        if (level < k_bot_steep && t * (max_drop + 0.62f) - 0.62f > 0.25f) {
            static const float k_slide[4] = { 0.25f, 0.6f, 1.0f, 1.5f };
            real_vector3d deep = { 0.0f, 0.0f, -(max_drop + 0.62f + 1.5f) };
            for (int k = 0; k < 4; k++) {
                real_point3d further = { ahead.x + cosf(world_yaw) * k_slide[k], ahead.y + sinf(world_yaw) * k_slide[k],
                    ahead.z };
                float t2 = 1.0f, level2 = 1.0f;
                if (!bot_ray_solid(further, deep, me->unit_index, &t2, &level2))
                    return 99.0f;
                float fall = t2 * (max_drop + 0.62f + 1.5f);
                if (chest.z - fall < floor_bottom_here)
                    return 99.0f;
                if (level2 >= k_bot_steep)
                    return fall - 0.62f;
            }
            return 99.0f;
        }
        return t * (max_drop + 0.62f) - 0.62f;
    };
    auto ground_toward = [&](float world_yaw, float dist, float max_drop) -> bool {
        return drop_toward(world_yaw, dist, max_drop) < 90.0f;
    };
    // Every jump goes through here so it is logged with its reason. Except when jumping up onto something, a bot
    // does not jump unless there is ground where the jump will carry it: no leaping off the edge of the map.
    // Is there ground to come down on, a running jump's length that way? (A jump at a run carries three strides and
    // more.) Ground all the way along, and where it lands somewhere players walk.
    auto jump_lands = [&](float going, int *dbg) -> bool {
        if (!ground_toward(going, 1.0f, 1.2f) || !ground_toward(going, 1.5f, 1.2f))
            return false;
        float far_drop = drop_toward(going, 2.0f, 1.2f);
        if (far_drop > 90.0f)
            return false;
        float past_drop = drop_toward(going, 2.6f, 2.0f);
        if (past_drop > 90.0f || !ground_toward(going, 3.2f, 2.0f))
            return false;
        if (dbg) {
            dbg[2] = (int)(-far_drop * 100.0f);
            dbg[3] = (int)(-past_drop * 100.0f);
        }
        real_point3d land = { my_pos.x + cosf(going) * 2.0f, my_pos.y + sinf(going) * 2.0f, my_pos.z - far_drop };
        return nav_floor_known(land);
    };
    auto do_jump = [&](int reason, long cooldown, bool forced = false) {
        if (!forced && !on_ground && !in_vehicle)
            return; // already in the air
        // Leave a planned running start intact. Emergency evasion still wins.
        if (!forced && has_tx_exec && brain.leap_kind == _nav_special_gap && tx_exec.in_takeoff_zone &&
            (reason == _bot_jump_idle || reason == _bot_jump_close_fight || reason == _bot_jump_evade))
            return;
        int dbg_land[6] = { 9999, 9999, 9999, 9999, 9999, 9999 }; // sim only: what it found where it will come down
        bool plain_jump = (reason != _bot_jump_vault && reason != _bot_jump_ledge && reason != _bot_jump_bump);
        // A jump carries the bot the way it is already running, whichever way it has just decided to go: that way
        // has to have somewhere to land too.
        if (!forced && plain_jump) {
            float run = sqrtf(moved_vec.i * moved_vec.i + moved_vec.j * moved_vec.j);
            if (run > 0.03f && run < 0.5f && !jump_lands(atan2f(moved_vec.j, moved_vec.i), 0))
                return;
        }
        if (!forced && (fabsf(move_fwd) > 0.1f || fabsf(move_left) > 0.1f)) {
            float going = brain.yaw + atan2f(move_left, move_fwd);
            if (plain_jump) {
                if (!jump_lands(going, dbg_land))
                    return;
            } else {
                // Jumping up onto or over something: there has to be a top to land on or ground beyond it (a
                // railing at the edge of the map has neither).
                // Checked at four points along the jump, so that the top of the railing itself, or a beam beyond
                // it, is not taken for somewhere to land.
                // (The far two may be a drop the bot can survive, so a ledge with lower ground behind it can
                // still be jumped onto.)
                // (And all four when the leg of the route being walked goes down: over a railing and off a ledge.)
                bool leg_down = (brain.route_step_node >= 0 && brain.route_step_node < g_nav.count &&
                    g_nav.nodes[brain.route_step_node].pos.z < my_pos.z - 1.0f);
                // (A jump that comes down on lower ground carries further: two more points for that.)
                static const float k_landing[6] = { 1.0f, 1.5f, 2.0f, 2.6f, 3.2f, 3.8f };
                bool lands_low = false;
                for (int k = 0; k < 6; k++) {
                    if (k >= 4 && !lands_low)
                        break;
                    float dist = k_landing[k];
                    real_point3d over = { my_pos.x + cosf(going) * dist, my_pos.y + sinf(going) * dist, my_pos.z + 1.25f };
                    real_vector3d down = { 0.0f, 0.0f, (k < 2 && !leg_down) ? -2.85f : -4.85f };
                    // Something solid at the top of the jump before that point (the next step up, a wall): the
                    // bot is not going to sail past it, so what is beyond does not matter.
                    real_point3d apex = { my_pos.x, my_pos.y, my_pos.z + 1.25f };
                    real_vector3d reach_ray = { over.x - apex.x, over.y - apex.y, 0.0f };
                    if (bot_ray_solid(apex, reach_ray, me->unit_index, 0)) {
                        // (Hopping over something low, that has to be past the far side of it: a beam overhead
                        // this side of where the bot comes down tells it nothing about what is there.)
                        if (reason != _bot_jump_ledge && k < 2)
                            return;
                        dbg_land[k] = 8888;
                        break;
                    }
                    float tl = 1.0f, land_level = 1.0f;
                    if (!bot_ray_solid(over, down, me->unit_index, &tl, &land_level))
                        return;
                    if (k >= 1 && land_level < k_bot_steep)
                        return; // it would slide off
                    // Where it comes down: only where players walk. (The top of the railing round a map, and the
                    // rim outside it, are solid too.)
                    real_point3d land = { over.x, over.y, over.z + down.k * tl };
                    if (land.z < floor_bottom_here)
                        return;
                    dbg_land[k] = (int)((land.z - my_pos.z) * 100.0f);
                    // (At the height they walk at, when it is not a drop down: the top of a railing and the rim
                    // beside the floor are a foot or two above it.)
                    if (k == 1 && land.z >= my_pos.z - 0.9f && !nav_floor_known(land, 0.5f))
                        return;
                    // Over a railing and down onto a lower level is a jump for a route that goes that way (the graph
                    // only has the ones a player lands). Otherwise a bot hops things on the level it is on: from a
                    // high platform a running jump carries a long way past whatever is just below.
                    if (land.z < my_pos.z - 0.9f && !leg_down && reason != _bot_jump_ledge)
                        return;
                    if (k >= 1 && land.z < my_pos.z - 0.9f) {
                        if (!nav_floor_known(land))
                            return;
                        if (k >= 2)
                            lands_low = true;
                    }
                }
            }
        }
        flags |= (1UL << 1);
        brain.jump_cooldown_tick = now_tick + cooldown;
        brain.last_jump_reason = reason;
        brain.last_jump_tick = now_tick;
        brain.jump_air = true;
        brain.jump_dir_valid = (fabsf(move_fwd) > 0.1f || fabsf(move_left) > 0.1f);
        brain.jump_dir_yaw = brain.yaw + atan2f(move_left, move_fwd);
        tele_event(now_tick, player_absolute_index, "jump", reason, brain.mode);
        if (bot_tele_on()) {
            char line[200];
            csnzprintf(line, sizeof(line), "botsim J t=%ld p=%ld r=%d f=%d x=%d y=%d z=%d dir=%d mv=%d land=%d,%d,%d,%d,%d,%d\n",
                now_tick, player_absolute_index, reason, forced ? 1 : 0, (int)(my_pos.x * 100.0f), (int)(my_pos.y * 100.0f),
                (int)(my_pos.z * 100.0f), (int)(brain.jump_dir_yaw * 57.3f), brain.jump_dir_valid ? 1 : 0,
                dbg_land[0], dbg_land[1], dbg_land[2], dbg_land[3], dbg_land[4], dbg_land[5]);
            bot_tele_out(line);
        }
    };
    // Walk straight at a point, whichever way the bot is looking.
    auto walk_toward = [&](const real_point3d &target, float stop_within) -> float {
        float dx = target.x - my_pos.x;
        float dy = target.y - my_pos.y;
        float hdist = sqrtf(dx * dx + dy * dy);
        if (hdist > stop_within) {
            float rel = angle_diff(brain.yaw, atan2f(dy, dx));
            move_fwd = cosf(rel);
            move_left = sinf(rel);
        }
        return hdist;
    };

    if (now_tick >= brain.strafe_switch_tick) {
        brain.strafe_dir = -brain.strafe_dir;
        brain.strafe_active = (bot_rand_float() < skill.strafe_chance);
        // Strafe like a person: hold a direction for 0.45..1.2s, with the odd quick double-back (about one in
        // five). Reversing faster than that never gets the Spartan moving, it just shakes on the spot.
        long hold = 14 + (long)(bot_rand() % 23u);
        if ((bot_rand() % 5u) == 0)
            hold = 7 + (long)(bot_rand() % 5u);
        brain.strafe_switch_tick = now_tick + hold;
        if ((bot_rand() & 3) == 0)
            brain.strafe_style = (int)(bot_rand() % 3u);
        // Crouch-strafers dip for a moment at the start of some strafes (decided once here, then held, so the
        // crouch does not flicker on and off).
        if (best_enemy_unit && brain.strafe_style == 2 && bot_rand_float() < skill.crouch_strafe_chance * 0.5f)
            brain.gandhi_crouch_until_tick = now_tick + 6 + (long)(bot_rand() % 6u);
    }

    // A grenade landing next to the bot comes before everything else: once the bot has had a moment to notice it,
    // it runs (and jumps) clear, whatever else it was doing. It can keep aiming and shooting while it does.
    const s_bot_hazard *hazard = (in_vehicle || bot_ab_off(player_absolute_index, _bot_ab_dodge))
        ? 0 : find_threatening_hazard(my_pos, my_eye, brain.yaw);
    bool dodging = false;
    if (hazard) {
        if (brain.hazard_object != hazard->object_index) {
            brain.hazard_object = hazard->object_index;
            brain.hazard_seen_tick = now_tick;
            brain.hazard_notice_ticks = bot_react_ticks(player_absolute_index, brain.skill_tier, _bot_react_hazard,
                3 + skill.reaction_ticks / 2, now_tick);
        }
        long notice = brain.hazard_notice_ticks;
        if (now_tick - brain.hazard_seen_tick == notice)
            tele_event(now_tick, player_absolute_index, "dodge", (long)(vec_dist_2d(my_pos, hazard->pos) * 100.0f), brain.mode);
        dodging = (now_tick - brain.hazard_seen_tick >= notice);
    } else {
        brain.hazard_object = NONE;
    }

    // An imminent crossing interrupts any ordinary task, including a hold.
    // Grenade escapes and airborne traversal already have their own steering.
    const bool sidestepping = !dodging && on_ground && !in_vehicle && !brain.launched && !riding_lift &&
        !bot_ab_off(player_absolute_index, _bot_ab_dodge) &&
        travel_avoid_vehicle(brain, (int)player_absolute_index, now_tick, me->unit_index,
            my_pos, my_unit->object.linear_velocity);
    float diversion_yaw = 0.0f;
    bool optional_step = !sidestepping && !dodging && under_pressure && route_active && on_ground &&
        !direct_entry && !brain.launched && !brain.leap_kind && !brain.leap_go &&
        now_tick >= brain.leap_until_tick && brain.stuck_escape_ticks <= 0 &&
        !nav_node_on_object(brain.route_step_node) && !nav_node_on_object(brain.route_from_node) &&
        vec_dist_sq(my_pos, travel_destination) > 2.5f * 2.5f &&
        (!task_goto || task_dist > 3.0f) && best_enemy_dist > 1.4f &&
        !bot_ab_off(player_absolute_index, _bot_ab_dodge);
    bool vulnerable = recently_hit || enemies_visible_count > 1 || (delivery && !response.ahead);
    // A short pause behind actual cover lets a trailing teammate catch up.
    // Leaving shelter, an urgent clock, a fresh hit or a hazard cancels it.
    bool waiting_screen = optional_step && delivery && !hurry && team_game &&
        now_tick - brain.last_damage_tick > 5 && !best_enemy_unit &&
        travel_wait_for_screen(brain, (int)player_absolute_index, now_tick, my_pos);
    if (!waiting_screen)
        response.wait_until = 0;
    // A deliberate pause at takeoff is not a stall. Dodges still win.
    waiting_screen |= waiting_landing && !dodging && !sidestepping && !running_to_cover;
    const bool diverting = optional_step && !waiting_screen && travel_manoeuvre(brain, (int)player_absolute_index,
        now_tick, me->unit_index, my_pos, nav_target, vulnerable, hurry, &diversion_yaw);
    if (!optional_step)
        response.move_until = 0;
    // What is moving the bot this tick: 1 grenade dodge, 2 cover run, 3 fight spot, 4 fight, 5 unsticking, 6 travel,
    // 7 closing in by the route, 8 travel with contact, 9 vehicle escape,
    // 10 tactical step, 11 briefly waiting for a screen behind cover.
    if (now_tick - brain.stuck_last_tick > 45)
        brain.stuck_escape_ticks = 0;
    const bool escaping = route_active && brain.stuck_escape_ticks > 0;
    const int move_branch = sidestepping ? 9 : waiting_screen ? 11 : diverting ? 10 : dodging ? 1 :
        running_to_cover ? 2 : escaping ? 5 : to_fight_spot ? 3
        : approach_by_route ? 7 : travel_with_contact ? 8 : best_enemy_unit ? 4 : has_nav_target ? 6 : 0;
    if (move_branch != brain.dbg_branch_last && brain.dbg_branch_switch < 250)
        brain.dbg_branch_switch++;
    brain.dbg_branch_last = (unsigned char)move_branch;
    g_strike_tick = now_tick;
    brain.last_pos = my_pos;
    if (on_ground) {
        brain.ground_pos = my_pos;
        brain.ground_tick = now_tick;
        brain.ground_branch = move_branch;
    }

    // Keep this ID even if the recovery below clears the route first.
    const int path_lane = route_active && brain.route_idx >= 0 && brain.route_idx < brain.route_len
        ? brain.route_lanes[brain.route_idx] : 0;
    const int moving_lane = nav_lane_get(path_lane, brain.route_from_node, brain.route_step_node) ? path_lane : 0;
    auto defer_lane = [&]() {
        if (!moving_lane || nav_lane_vetoed(bot_slot, g_nav_lanes.lanes[moving_lane], now_tick))
            return;
        nav_lane_veto(bot_slot, moving_lane, now_tick);
        tele_event(now_tick, bot_slot, "lanestall", moving_lane, brain.route_step_node);
        if (!tx_committed)
            motion_tx_clear(bot_slot);
    };
    const bool active_phys_cross = (has_tx_exec && (tx_exec.in_takeoff_zone || tx_exec.backing_up || tx_exec.committed)) ||
        (tx_committed && motion_tx_get(bot_slot)->kind >= _motion_tx_hop &&
         motion_tx_get(bot_slot)->kind <= _motion_tx_gap);
    // Dodge a live grenade before committing to an exit. Once airborne,
    // finish steering to the tested landing rather than changing direction.
    if (spawn_exit && dodging && on_ground && !g_spawn_audit.lives[bot_slot].drive.airborne) {
        g_spawn_audit.lives[bot_slot].drive = {};
        spawn_exit = false;
    }
    if (spawn_exit) {
        move_fwd = spawn_input.x*cosf(brain.yaw) + spawn_input.y*sinf(brain.yaw);
        move_left = spawn_input.y*cosf(brain.yaw) - spawn_input.x*sinf(brain.yaw);
        if (spawn_input.jump) do_jump(_bot_jump_ledge,16,true);
    } else if (waiting_screen) {
        move_fwd = move_left = 0.0f;
    } else if (sidestepping || diverting) {
        float rel = angle_diff(brain.yaw, sidestepping ? response.sidestep_yaw : diversion_yaw);
        move_fwd = cosf(rel);
        move_left = sinf(rel);
        if (sidestepping) {
            dodging = true;
            brain.leap_go = false;
        }
    } else if (dodging) {
        float ax = my_pos.x - hazard->pos.x;
        float ay = my_pos.y - hazard->pos.y;
        float alen = sqrtf(ax * ax + ay * ay);
        float away_yaw = (alen > 0.05f) ? atan2f(ay, ax) : wrap_yaw(brain.yaw + k_pi);
        // Straight away from it, or off to either side if a wall or a drop is in the way. Better to take the
        // grenade than to run off the edge of the map.
        static const float k_offsets[5] = { 0.0f, 0.87f, -0.87f, 1.57f, -1.57f };
        real_point3d chest = { my_pos.x, my_pos.y, my_pos.z + 0.55f };
        float best_clear = -1.0f;
        float best_yaw = away_yaw;
        for (int o = 0; o < 5; o++) {
            float a = away_yaw + k_offsets[o];
            if (!ground_toward(a, 1.1f, 2.0f) || !ground_toward(a, 2.2f, 2.0f))
                continue;
            real_vector3d probe = { cosf(a) * 2.2f, sinf(a) * 2.2f, 0.0f };
            float t = 1.0f;
            bool hit = bot_ray_solid(chest, probe, me->unit_index, &t);
            float clear = hit ? t : (1.3f - fabsf(k_offsets[o]) * 0.12f);
            if (clear > best_clear) {
                best_clear = clear;
                best_yaw = a;
            }
        }
        if (best_clear > 0.0f) {
            float rel = angle_diff(brain.yaw, best_yaw);
            move_fwd = cosf(rel);
            move_left = sinf(rel);
            if (now_tick >= brain.jump_cooldown_tick && alen < hazard->radius - 0.3f && best_clear > 0.45f)
                do_jump(_bot_jump_grenade, 40);
        }
    } else if (running_to_cover) {
        // Run for cover (the aim stays on the enemy if one is in view, so the bot shoots back as it goes).
        float hdist = walk_toward(nav_target, active_phys_cross ? 0.08f : 0.45f);
        trying_to_travel = (hdist > 0.8f);
        // Leaving a fight under fire: one jump on the way out makes the last shots harder to land.
        if (now_tick - brain.retreat_started_tick < 20 && now_tick - brain.last_damage_tick <= 10 &&
            hdist > 2.0f && now_tick >= brain.jump_cooldown_tick && bot_rand_float() < 0.12f * skill.jump_combat_chance)
        {
            do_jump(_bot_jump_evade, 70);
        }
    } else if (escaping) {
        brain.stuck_escape_ticks--;
        // Walk straight toward the verified open escape direction!
        float rel = angle_diff(brain.yaw, brain.stuck_escape_yaw);
        move_fwd = cosf(rel);
        move_left = sinf(rel);
        if (!ground_toward(brain.stuck_escape_yaw, 0.8f, motion_escape_drop(brain.stuck_streak)))
        {
            move_fwd = 0.0f;
            move_left = 0.0f;
            brain.stuck_escape_ticks = 0;
        } else if (brain.stuck_streak >= 2 && brain.stuck_escape_ticks == 17 && now_tick >= brain.jump_cooldown_tick &&
            jump_lands(brain.stuck_escape_yaw, 0))
        {
            do_jump(_bot_jump_unstick, 22, true); // wedged: jump clear
        }
        // Only jump forward if there's a low step in front of our escape direction, never blindly backwards.
        if (brain.stuck_escape_ticks == 12 && move_fwd > 0.5f && now_tick >= brain.jump_cooldown_tick)
            do_jump(_bot_jump_unstick, 22);
    } else if (to_fight_spot || approach_by_route) {
        float hdist = walk_toward(nav_target, active_phys_cross ? 0.08f : 0.3f);
        trying_to_travel = (hdist > 0.8f);
        if (hdist > 1.5f && !carried && !brain.surf_on && !active_phys_cross && now_tick >= brain.no_cut_until_tick)
            move_left = clampf(move_left + (float)brain.strafe_dir * 0.30f, -1.0f, 1.0f);
    } else if (best_enemy_unit && !travel_with_contact) {
        bool i_am_weak = (retreating || (cur_shield <= 0.12f && best_enemy_unit->object.shield_vitality > 0.35f));
        // Press a nearly-dead enemy rather than letting them get away, unless the bot is in worse shape.
        bool press = (enemy_weak && !i_am_weak &&
            (cur_shield > 0.35f - 0.12f * temper.bold || best_enemy_unit->object.shield_vitality < cur_shield) &&
            best_enemy_dist < 14.0f + 4.0f * temper.bold);
        float ideal_dist = stand_ideal;
        float strafe_scale = brain.strafe_active ? 1.0f : 0.25f;
        bool back_smack_chance = (!in_vehicle && best_threat.vehicle == NONE && best_threat.facing < -0.50f &&
            best_enemy_dist < 3.6f && !i_am_weak && (!wep_use.headshot_through_shields || best_enemy_dist < 2.2f));
        bool melee_want_jump = false;

        if (holding_melee_only) {
            bool under_fire_m = (now_tick - brain.last_damage_tick) <= 12;
            bot_melee_footsies_move(now_tick, brain, skill, wep_use, enemy_wep_use, best_enemy_dist,
                best_threat.facing, cur_shield, under_fire_m, blade_sense, &move_fwd, &move_left, &melee_want_jump);
        } else if (back_smack_chance) {
            // Enemy's back is turned nearby: close straight in for an instant Halo 3 back-smack!
            move_fwd = 1.0f;
            move_left = 0.0f;
        } else if (press) {
            move_fwd = 1.0f;
            move_left = (float)brain.strafe_dir * 0.50f * strafe_scale;
        } else if (i_am_weak) {
            // Shields popped and no cover to run to -> angle diagonally backward/sideways!
            move_fwd = -0.80f;
            move_left = (float)brain.strafe_dir * 0.85f;
        } else if (best_enemy_dist > ideal_dist + 1.8f) {
            move_fwd = 0.90f;
            move_left = (float)brain.strafe_dir * (brain.strafe_style == 1 ? 0.65f : 0.85f) * strafe_scale;
        } else if (best_enemy_dist < ideal_dist - 1.4f && best_enemy_dist > 1.6f) {
            move_fwd = -0.55f;
            move_left = (float)brain.strafe_dir * 0.95f * strafe_scale;
        } else {
            // Mid-range duel: diagonal push/pull mixed with crisp full-speed strafe!
            move_fwd = (brain.strafe_style == 1) ? 0.45f : ((brain.strafe_style == 2) ? -0.25f : 0.20f);
            move_fwd = clampf(move_fwd + 0.25f * temper.bold, -0.6f, 0.8f);
            move_left = (float)brain.strafe_dir * 1.0f * strafe_scale;
        }

        // Corner peek-shooting: with a precision/explosive weapon at mid-long range next to a solid corner
        // (wall on one side, open on the other), rhythmically peek out to shoot and dip back behind the corner!
        if (!holding_melee_only && !in_vehicle && !press && !back_smack_chance &&
            best_enemy_dist > 5.0f && (!wep_use.automatic || wep_use.explosive))
        {
            float cy_p = cosf(brain.yaw), sy_p = sinf(brain.yaw);
            real_point3d chest_p = { my_pos.x, my_pos.y, my_pos.z + 0.55f };
            real_vector3d l_ray = { -sy_p * 1.45f, cy_p * 1.45f, 0.0f };
            real_vector3d r_ray = { sy_p * 1.45f, -cy_p * 1.45f, 0.0f };
            bool wall_l = bot_ray_solid(chest_p, l_ray, me->unit_index, 0);
            bool wall_r = bot_ray_solid(chest_p, r_ray, me->unit_index, 0);
            if (wall_l != wall_r) {
                int cover_side = wall_l ? 1 : -1; // +1 = wall is to our left, -1 = wall is to our right
                if (now_tick >= brain.peek_until_tick) {
                    // Alternate peeking out (~0.45s) and dipping behind cover (~0.35s) — tuck longer if hurt or reloading.
                    bool tuck = (brain.peek_dir != cover_side) || needs_reload || (can_recharge && cur_shield < 0.45f);
                    brain.peek_dir = tuck ? cover_side : -cover_side;
                    brain.peek_until_tick = now_tick + (tuck ? 11 + (long)(bot_rand() % 6u) : 13 + (long)(bot_rand() % 8u));
                }
                move_left = (float)brain.peek_dir * 0.90f;
                if (move_fwd > 0.2f)
                    move_fwd = 0.0f;
            } else {
                brain.peek_dir = 0;
            }
        }

        if (!holding_melee_only && !press && !i_am_weak) {
            // High ground is worth keeping: shooting down at someone within the weapon's reach, do not walk down
            // to them. The same goes for a position the bot chose to hold.
            float reach = wep_reach;
            bool above = (my_pos.z > enemy_pos.z + 0.7f && best_enemy_dist < reach);
            bool holding_here = (now_tick < brain.hold_until_tick && brain.hold_node >= 0 &&
                brain.hold_node < g_nav.count && best_enemy_dist < reach);
            if ((above || holding_here) && move_fwd > 0.0f)
                move_fwd = 0.0f;
            if (task_inside && (task.area || duty == _dir_return)) {
                // In the hill (the territory, the goal): the fight stays in it. A step that would take the bot out
                // is turned back toward the middle.
                float cy = cosf(brain.yaw), sy = sinf(brain.yaw);
                float wx = move_fwd * cy - move_left * sy, wy = move_fwd * sy + move_left * cy;
                real_point3d next = { my_pos.x + wx * 0.8f, my_pos.y + wy * 0.8f, my_pos.z };
                if (task.area ? !obj_in_area(task.area, next) : vec_dist_sq(next, task.pos) >= task.radius*task.radius) {
                    float rel = angle_diff(brain.yaw, atan2f(task.pos.y - my_pos.y, task.pos.x - my_pos.x));
                    float speed = duty == _dir_return ? clampf(task_dist,0.0f,0.7f) : 0.8f;
                    move_fwd = cosf(rel) * speed;
                    move_left = clampf(sinf(rel) * speed + (duty == _dir_return ? 0.0f : (float)brain.strafe_dir*0.3f), -1.0f, 1.0f);
                }
            }
            if (holding_here) {
                // Drifted off the held spot while strafing: work back toward it.
                const real_point3d &hp = g_nav.nodes[brain.hold_node].pos;
                float hx = hp.x - my_pos.x, hy = hp.y - my_pos.y;
                if (hx * hx + hy * hy > 1.6f * 1.6f) {
                    float rel = angle_diff(brain.yaw, atan2f(hy, hx));
                    move_fwd = cosf(rel) * 0.8f;
                    move_left = clampf(sinf(rel) * 0.8f + (float)brain.strafe_dir * 0.3f, -1.0f, 1.0f);
                }
            }
        }

        // Check side/rear wall clearance during combat so we never strafe or backpedal into a Forge crate!
        if (!in_vehicle) {
            float cy = cosf(brain.yaw), sy = sinf(brain.yaw);
            real_point3d chest = { my_pos.x, my_pos.y, my_pos.z + 0.55f };
            // About to strafe into a wall or crate: go the other way. With a wall close on both sides (a corridor,
            // a doorway, inside a container) there is no room to strafe at all, so dance forward and back
            // instead. Flipping every tick between two walls is what made bots shake side to side.
            if (fabsf(move_left) > 0.2f) {
                float side = (move_left > 0.0f) ? 1.0f : -1.0f;
                real_vector3d side_ray = { -side * sy * 0.60f, side * cy * 0.60f, 0.0f };
                if (bot_ray_solid(chest, side_ray, me->unit_index, 0)) {
                    real_vector3d other_ray = { side * sy * 0.60f, -side * cy * 0.60f, 0.0f };
                    if (bot_ray_solid(chest, other_ray, me->unit_index, 0)) {
                        move_left = 0.0f;
                        if (!holding_melee_only && !i_am_weak)
                            move_fwd = (brain.strafe_dir > 0) ? 0.85f : -0.70f;
                    } else {
                        brain.strafe_dir = -brain.strafe_dir;
                        brain.strafe_switch_tick = now_tick + 14 + (long)(bot_rand() % 14u);
                        move_left = -move_left;
                    }
                }
            }
            // Check rear clearance if backpedaling; stop backing into walls!
            if (move_fwd < -0.2f) {
                real_vector3d back_ray = { -cy * 0.85f, -sy * 0.85f, 0.0f };
                if (bot_ray_solid(chest, back_ray, me->unit_index, 0))
                    move_fwd = 0.25f;
            }
            // Do not strafe or back off a ledge mid-fight: keep to ground that is there.
            float wx = move_fwd * cy - move_left * sy;
            float wy = move_fwd * sy + move_left * cy;
            float wlen = sqrtf(wx * wx + wy * wy);
            if (wlen > 0.2f) {
                // Chasing down a nearly dead enemy the bot will follow them off a drop it can survive, but not
                // off the map.
                float allowed_drop = press ? 3.0f : 1.25f;
                if (!ground_toward(atan2f(wy, wx), 0.9f, allowed_drop)) {
                    // Wanted to get closer and the straight way is off a ledge: go round (section 3, next tick).
                    if (move_fwd > 0.3f)
                        brain.approach_route_until_tick = now_tick + 60;
                    brain.strafe_dir = -brain.strafe_dir;
                    brain.strafe_switch_tick = now_tick + 14 + (long)(bot_rand() % 14u);
                    move_left = -move_left;
                    if (move_fwd < 0.0f || press)
                        move_fwd = 0.0f;
                    // The other way is no better: sidestep along the edge, whichever way there is ground, and only
                    // failing that stand still.
                    float back_yaw = brain.yaw + atan2f(move_left, move_fwd);
                    if ((fabsf(move_left) > 0.1f || fabsf(move_fwd) > 0.1f) && !ground_toward(back_yaw, 0.9f, allowed_drop)) {
                        move_fwd = 0.0f;
                        if (fabsf(move_left) < 0.1f)
                            move_left = (float)brain.strafe_dir;
                        float side = (move_left > 0.0f) ? 1.5708f : -1.5708f;
                        if (!ground_toward(brain.yaw + side, 0.9f, allowed_drop)) {
                            move_left = -move_left;
                            if (!ground_toward(brain.yaw - side, 0.9f, allowed_drop))
                                move_left = 0.0f;
                        }
                    }
                }
            }
        }

        // Jumping in a fight is a decision, not a twitch. A bot jumps to throw off someone who is landing shots
        // on it at short to medium range, in a point-blank scrap where a jump wins the melee, or to hop-evade
        // a Gravity Hammer / closing fire in melee footsies, and then not again for a couple of seconds.
        if (holding_melee_only && melee_want_jump && !in_vehicle && now_tick >= brain.jump_cooldown_tick) {
            do_jump(_bot_jump_close_fight, 45 + (long)(bot_rand() % 25u));
        } else if (!holding_melee_only && !in_vehicle && best_enemy_dist > 1.2f && move_fwd >= -0.15f &&
            now_tick >= brain.jump_cooldown_tick &&
            !(wep_use.charge_kind == _bot_charge_auto_fire && primary_weapon && primary_weapon->triggers[0].state == 1))
        {
            bool under_fire = (now_tick - brain.last_damage_tick) <= 10 &&
                !bot_ab_off(player_absolute_index, _bot_ab_evade_jump);
            float chance = 0.0f;
            int reason = 0;
            if (under_fire && best_enemy_dist < 9.0f) {
                chance = 0.045f * skill.jump_combat_chance;
                reason = _bot_jump_evade;
            }
            if (best_enemy_dist < 2.6f && reaction_ready) {
                chance += 0.05f * skill.jump_combat_chance;
                if (!reason)
                    reason = _bot_jump_close_fight;
            }
            if (reason && bot_rand_float() < chance) {
                do_jump(reason, 60 + (long)(bot_rand() % 30u));
                if (bot_rand_float() < skill.crouch_strafe_chance)
                    brain.gandhi_crouch_until_tick = now_tick + 11; // Classic Halo 3 Gandhi-hop!
            }
        }
        if (now_tick < brain.gandhi_crouch_until_tick && !in_vehicle)
            flags |= (1UL << 0); // Held crouch: mid-air (Gandhi-hop) or a dip at the start of a strafe
    } else if (has_nav_target) {
        float hdist = walk_toward(nav_target, direct_entry ? 0.06f : (active_phys_cross ? 0.08f : (holding ? 0.30f : 0.35f)));
        trying_to_travel = (!holding && hdist > 0.8f);
        // Standing over or under the waypoint it is walking to, on another floor, is not having got there: it is
        // not getting there, and is dealt with as being stuck is (the leg is given up and another way found).
        if (!holding && brain.route_step_node >= 0 && fabsf(nav_target.z - my_pos.z) >= 1.0f)
            trying_to_travel = true;
        // Over the spot but still well above or below it (on a lip over a drop, on a box beside the waypoint): not
        // there yet, so standing still here counts as stuck and the bot works its way off.
        if (!holding && brain.route_step_node >= 0 && fabsf(nav_target.z - my_pos.z) >= 0.45f)
            trying_to_travel = true;
        // Right over or under it, for a third of a second: there is no walking to it from here (whatever the graph
        // says: a floor in between). That link goes, every waypoint stacked over or under the bot here is left out
        // of its routes for a while, and the way is planned again at once, rather than pacing about over the spot
        // until it counts as stuck.
        bool over_under = (!holding && !moving_lane && !brain.surf_on && brain.leap_kind == 0 &&
            brain.route_step_node >= 0 && brain.route_step_node < g_nav.count &&
            vec_dist_2d(my_pos, g_nav.nodes[brain.route_step_node].pos) < 2.0f &&
            fabsf(g_nav.nodes[brain.route_step_node].pos.z - my_pos.z) >= 1.2f &&
            !bot_ab_off(player_absolute_index, _bot_ab_plan));
        if (!over_under) {
            brain.overunder_tick = 0;
        } else if (brain.overunder_tick == 0) {
            brain.overunder_tick = now_tick;
        } else if (now_tick - brain.overunder_tick >= 10) {
            int step = brain.route_step_node;
            int prev = brain.route_from_node;
            if (prev < 0 && brain.route_idx > 0 && brain.route_idx < brain.route_len)
                prev = brain.route_nodes[brain.route_idx - 1];
            bool removed = false;
            if (prev >= 0 && prev < g_nav.count && fabsf(g_nav.nodes[prev].pos.z - my_pos.z) < 1.0f) {
                nav_strike_edge(prev, step);
                removed = nav_strike_edge(prev, step);
            }
            int blocked = 0;
            for (int i = 0; i < g_nav.count && blocked < 6; i++) {
                const real_point3d &np = g_nav.nodes[i].pos;
                if (g_nav.nodes[i].kind != 5 && vec_dist_2d(np, my_pos) < 3.0f && fabsf(np.z - my_pos.z) >= 1.2f &&
                    !bot_node_unreachable(&brain, i, now_tick))
                {
                    bot_unreach_note(brain, i, now_tick);
                    blocked++;
                }
            }
            tele_event(now_tick, player_absolute_index, "unreach", step, 10 + (removed ? 1 : 0) + blocked * 100);
            brain.overunder_tick = 0;
            brain.route_tick = 0;
            brain.route_len = 0;
            brain.stuck_check_pos = my_pos;
            brain.stuck_check_tick = now_tick;
            brain.stuck_travel_ticks = 0;
        }
        // Now and then a player on the move hops for no reason at all. Rarely: about twice a minute.
        if (!in_vehicle && !holding && move_fwd > 0.7f && hdist > 3.0f && now_tick >= brain.jump_cooldown_tick &&
            bot_rand_float() < 0.0012f)
        {
            do_jump(_bot_jump_idle, 90);
        }
    }

    // A planned jump (a ledge, a railing, a gap: g_nav_special), from the take-off point once aligned with the landing.
    // Mid-air crouch-tuck is driven by the committed crossing timer so takeoff keeps full standing run speed.
    if (brain.leap_go && !in_vehicle && on_ground && !waiting_screen && !dodging && !sidestepping && !escaping &&
        now_tick - brain.leap_tick > 16) {
        const real_point3d &jump_aim = has_tx_exec ? tx_exec.aim_target : brain.leap_land;
        float jdx = jump_aim.x - my_pos.x, jdy = jump_aim.y - my_pos.y;
        if (jdx * jdx + jdy * jdy < 0.04f * 0.04f) {
            jdx = brain.leap_land.x - brain.leap_takeoff.x;
            jdy = brain.leap_land.y - brain.leap_takeoff.y;
        }
        float to_land = atan2f(jdy, jdx);
        float align_tol = has_tx_exec ? tx_exec.align_tol : 0.5f;
        // Going that way is what counts, not looking that way (the eyes may be on a corner or an enemy).
        bool going_there = (fabsf(move_fwd) > 0.3f || fabsf(move_left) > 0.3f) &&
            fabsf(angle_diff(brain.yaw + atan2f(move_left, move_fwd), to_land)) < align_tol;
        const bool aligned = going_there || fabsf(angle_diff(brain.yaw, to_land)) < align_tol;
        // The last periodic check may predate a vehicle rolling into the
        // arc. Stop before the lip instead of spending a jump on it.
        if (aligned && moving_lane && !tx_committed &&
            !nav_lane_ready(bot_slot, moving_lane, me->unit_index, now_tick, tx_phys, true)) {
            motion_tx_clear(bot_slot);
            brain.route_tick = 0;
            brain.route_len = 0;
            brain.route_step_node = -1;
            brain.leap_until_tick = 0;
            brain.leap_go = false;
            brain.leap_kind = 0;
            move_fwd = move_left = 0.f;
        } else if (aligned) {
            if (fabsf(move_fwd) <= 0.3f && fabsf(move_left) <= 0.3f) {
                float rel = angle_diff(brain.yaw, to_land);
                move_fwd = cosf(rel);
                move_left = sinf(rel);
            }
            do_jump(_bot_jump_ledge, 16, true);
            motion_tx_note_jump(bot_slot, me->unit_index, now_tick, my_pos, &tx_phys);
            if (moving_lane)
                tele_event(now_tick, bot_slot, "lanejump", moving_lane, (long)(vec_dist_2d(my_pos, brain.leap_takeoff) * 100.f));
            brain.leap_tick = now_tick;
            brain.leap_until_tick = now_tick + (has_tx_exec ? tx_exec.leap_window_ticks : 30);
            brain.gandhi_crouch_until_tick = 0;
            tele_event(now_tick, player_absolute_index, "leap", brain.leap_kind,
                (long)(vec_dist_2d(my_pos, brain.leap_land) * 100.0f));
        }
    }

    // Walking the floor's line, and not yet where it leads: trying to get somewhere, whatever the corner in front says.
    if (brain.surf_on && !holding && vec_dist_2d(my_pos, brain.surf_goal) > 0.6f)
        trying_to_travel = true;
    if (route_active && !in_vehicle) {
        if (brain.surf_on)
            g_surf_ticks_on++;
        else
            g_surf_ticks_off++;
    }

    // Smart 8-Way Stuck Detection & Recovery (every ~0.85s).
    // Riding a vertical grav lift or man cannon moves vertically/ballistically: never flag that as horizontally stuck.
    bool on_portal_ride = (brain.launched || (my_unit && now_tick >= my_unit->unit.last_in_phantom_volume_time &&
        now_tick - my_unit->unit.last_in_phantom_volume_time <= 8));
    if (in_vehicle || on_portal_ride) {
        brain.motion.have_foothold = false;
        brain.motion.have_previous = false;
    } else if (on_ground && brain.stuck_escape_ticks <= 0) {
        motion_footing(brain.motion, my_pos);
    }
    // A run-up can fill the 26-tick walking window just as we leave the lip.
    // Let the bounded crossing deadline handle a wedge during flight. Do not
    // spend a pre-jump recovery window steering sideways in mid-air.
    const auto &active_move = *motion_tx_get(bot_slot);
    const bool crossing_flight = motion_tx_committed(bot_slot, now_tick) &&
        active_move.kind >= _motion_tx_hop && active_move.kind <= _motion_tx_gap &&
        (!on_ground || (active_move.jump_tick > 0 && active_move.jump_tick == now_tick));
    if (crossing_flight)
        brain.stuck_travel_ticks = 0;
    bool walking_route = route_active && !spawn_exit && !crossing_flight && !holding && !waiting_screen && on_ground && !in_vehicle && !on_portal_ride &&
        !dodging && brain.stuck_escape_ticks <= 0 && brain.leap_kind == 0 && now_tick >= brain.leap_until_tick;
    const bool entering = intent_kind == _intent_objective && task.kind == _bot_task_stand && !task_inside;
    bool pacing = motion_loop(brain.motion.foot, now_tick, walking_route &&
        (entering || vec_dist_sq(my_pos, travel_destination) > 2.25f), my_pos, travel_destination, false);
    // Independent detection for repeated false success / lack of displacement during active travel,
    // without depending on the ordinary stuck gate and without penalizing intentional holds or combat.
    {
        const bool nav_travel_expected = route_active && !spawn_exit && !crossing_flight && !holding && !waiting_screen && !sidestepping &&
            !dodging && !diverting && !in_vehicle && !on_portal_ride && !riding_lift &&
            !best_enemy_unit && !retreating && brain.mode != _bot_mode_hold &&
            now_tick - brain.last_damage_tick > 20 && brain.stuck_escape_ticks <= 0 &&
            (entering || vec_dist_sq(my_pos, travel_destination) > 2.25f ||
             fabsf(my_pos.z - travel_destination.z) >= 0.85f);
        if (record && nav_travel_expected) record->state|=64;
        int stall_from = brain.route_from_node;
        int stall_to = brain.route_step_node;
        if (stall_from < 0 && brain.route_idx > 0 && brain.route_idx < brain.route_len)
            stall_from = brain.route_nodes[brain.route_idx - 1];
        if (stall_to < 0 && brain.route_idx >= 0 && brain.route_idx < brain.route_len && brain.route_nodes[0] >= 0)
            stall_to = brain.route_nodes[brain.route_idx];
        int delay_from = -1, delay_to = -1;
        int nav_stall = motion_stall_check(bot_slot, me->unit_index, now_tick, nav_travel_expected,
            my_pos, travel_destination, stall_from, stall_to, &delay_from, &delay_to);
        if (nav_stall != _motion_stall_none) {
            if (moving_lane)
                defer_lane();
            else if (delay_from >= 0 && delay_to >= 0)
                motion_delay_leg(brain.motion, delay_from, delay_to, now_tick);
            if (brain.surf_on)
                motion_delay_crossing(brain, my_pos, now_tick);
            tele_event(now_tick, bot_slot,
                nav_stall == _motion_stall_false_success ? "crossfalse" : "navstall",
                delay_from, delay_to);
            motion_tx_clear(bot_slot);
            motion_tx_discard_pending(bot_slot);
            brain.leap_kind = 0;
            brain.leap_go = false;
            brain.leap_until_tick = 0;
            brain.surf_on = false;
            brain.surf_pt_count = 0;
            brain.route_tick = 0;
            brain.route_len = 0;
            brain.route_step_node = -1;
            brain.route_from_node = -1;
            brain.no_cut_until_tick = now_tick + 120;
        }
    }
    // Getting nowhere: four seconds and not a world unit from where it was, with somewhere still to go, and not
    // holding a spot, fighting, falling back or riding. Whatever kept it still (a waypoint just over its head,
    // a stop short of a pad, a step it reads as "there"), that is being stuck, and is dealt with as such.
    {
        // (Off the ground counts too: a bot wedged on a lip the game takes for mid-air hangs there motionless. One
        // really in the air has moved well over a unit in four seconds.)
        bool idle_ok = holding || (best_enemy_unit && !route_active) || retreating || in_vehicle || on_portal_ride || !has_nav_target;
        // A corner can be under our feet even with most of the trip still ahead.
        bool far_to_go = (walking_route && brain.route_state == 1 && vec_dist_sq(my_pos, travel_destination) > 2.25f) ||
            (task.kind != _bot_task_none && vec_dist(my_pos, task.pos) > 3.0f) ||
            (brain.route_step_node >= 0 && vec_dist(my_pos, nav_target) > 0.6f);
        if (idle_ok || !far_to_go || brain.idle_watch_tick == 0 || now_tick < brain.idle_watch_tick ||
            vec_dist(my_pos, brain.idle_watch_pos) > 1.0f)
        {
            brain.idle_watch_pos = my_pos;
            brain.idle_watch_tick = now_tick > 0 ? now_tick : 1;
        } else if (now_tick - brain.idle_watch_tick > 120) {
            trying_to_travel = true;
            if (now_tick - brain.idle_watch_tick == 121) {
                if (g_bt.active && g_bt.authority && port_config_bot_telemetry() >= 1)
                    ++g_bt.movement.idle;
                brain.route_tick = 0; // (and the way is worked out again)
                tele_event(now_tick, player_absolute_index, "idlewake", brain.route_step_node,
                    (long)(vec_dist(my_pos, nav_target) * 100.0f));
            }
        }
    }
    if (trying_to_travel && !spawn_exit && !crossing_flight && !dodging && !waiting_screen && !on_portal_ride)
        brain.stuck_travel_ticks++;
    if (bot_tele_on() || (g_bt.active && g_bt.authority))
        travel_observe(brain, now_tick, player_absolute_index, my_pos, intent_kind, on_ground, in_vehicle);
    if (pacing || now_tick - brain.stuck_check_tick >= 26) {
        float moved = vec_dist(my_pos, brain.stuck_check_pos);
        // Stuck means having tried to walk somewhere for the whole of the last second and got nowhere. (A bot
        // that stood its ground in a fight for part of it is not stuck.)
        bool tried_throughout = (brain.stuck_travel_ticks >= 23);
        brain.stuck_check_pos = my_pos;
        brain.stuck_check_tick = now_tick;
        brain.stuck_travel_ticks = 0;
        const int dbg[7] = { brain.dbg_cliff, brain.dbg_whisker, brain.dbg_vault, brain.dbg_edge, brain.dbg_replan,
            brain.dbg_retarget, brain.dbg_scrape };
        brain.dbg_cliff = brain.dbg_whisker = brain.dbg_vault = brain.dbg_edge = 0;
        brain.dbg_replan = brain.dbg_retarget = brain.dbg_scrape = 0;
        const int dbg_extra = (int)brain.dbg_branch_switch * 10 + (int)brain.dbg_stop_why;
        brain.dbg_branch_switch = 0;
        brain.dbg_stop_why = 0;
        if (pacing || (tried_throughout && moved < 0.42f && !on_portal_ride && !in_vehicle && !holding && !dodging)) {
            brain.motion.foot.last_tick = 0;
            bot_telemetry_note_stuck(my_pos);
            if (bot_tele_on() || (g_bt.active && g_bt.authority))
                travel_stall(brain, now_tick, player_absolute_index, my_pos, nav_target, intent_kind, pacing);
            if (pacing)
                tele_event(now_tick, player_absolute_index, "pacing", brain.route_from_node, brain.route_step_node);
            bool on_leg = route_active && bot_on_leg(my_pos, brain.route_from_node, brain.route_step_node, 1.0f);
            if (walking_route)
                motion_delay_crossing(brain, my_pos, now_tick);
            // Stuck in the same place as last time: each time running the bot tries harder to get out (a bigger
            // drop, then a jump, then anywhere that is not off the map), and gives up on the waypoint it cannot
            // get to.
            if (now_tick - brain.stuck_last_tick < 150 && vec_dist_2d(my_pos, brain.stuck_last_pos) < 2.0f)
                brain.stuck_streak++;
            else
                brain.stuck_streak = 1;
            brain.stuck_last_tick = now_tick;
            brain.stuck_last_pos = my_pos;
            // A repeated stall on foot is evidence against this approach,
            // even when the obstacle probes never classify it as a wall.
            if (reasoning==2 && walking_route && !moving_lane && brain.stuck_streak>=2 &&
                brain.route_step_node>=0 && brain.route_step_node==brain.stuck_last_step) {
                motion_delay_leg(brain.motion,brain.route_from_node,brain.route_step_node,now_tick);
                brain.route_tick=0;
                brain.surf_short_until=now_tick+150;
                brain.surf_on=false;
                brain.surf_pt_count=0;
            }
            float escape_drop = motion_escape_drop(brain.stuck_streak);
            // Immediately back off tight g_surf funnel cuts when corner-whiskers, scrapes, or edge-stops caused the stall,
            // and mark repeatedly edge-blocked steps unreachable on the first stall so bots never loop 3-10x!
            if (pacing || dbg[1] >= 6 || dbg[3] >= 6 || dbg[6] >= 8) {
                brain.surf_short_until = now_tick + 150;
                brain.surf_on = false;
                brain.surf_pt_count = 0;
                brain.route_tick = 0;
            }
            {
                int step = brain.route_step_node;
                if (step >= 0 && step < g_nav.count) {
                    const real_point3d &sp = g_nav.nodes[step].pos;
                    bool other_floor = (vec_dist_2d(my_pos, sp) < 2.5f && fabsf(sp.z - my_pos.z) >= 1.0f);
                    bool edge_blocked = (dbg[3] >= 12);
                    bool again = (step == brain.stuck_last_step && now_tick - brain.stuck_last_step_tick < 450);
                    // Keep the destination available from another side when only this approach failed.
                    if (!moving_lane && (other_floor || (!on_leg && !pacing && (edge_blocked || again))) &&
                        !bot_ab_off(player_absolute_index, _bot_ab_plan)) {
                        bot_unreach_note(brain, step, now_tick);
                        brain.route_tick = 0;
                        tele_event(now_tick, player_absolute_index, "unreach", step, other_floor ? 1 : (edge_blocked ? 3 : 2));
                    }
                }
                brain.stuck_last_step = step;
                brain.stuck_last_step_tick = now_tick;
            }
            // (A waypoint it is beside and level with, that is. One on the floor above is not at fault.)
            // (Not on a surveyed map: the waypoint is reached by the level's own rules; this bot leaves it out of its
            // routes for a while, above.)
            if (!pacing && brain.stuck_streak == 3 && brain.route_step_node >= 0 && !bot_nav_bake_enabled() && !g_nav.surveyed &&
                fabsf(g_nav.nodes[brain.route_step_node].pos.z - my_pos.z) < 1.3f &&
                vec_dist_2d(my_pos, g_nav.nodes[brain.route_step_node].pos) < 4.0f)
            {
                nav_kill_node(brain.route_step_node);
            }
            // Look for a way back onto connected floor, avoiding a direction that just failed.
            real_point3d chest = { my_pos.x, my_pos.y, my_pos.z + 0.55f };
            float best_open_t = -1.0f;
            float best_open_yaw = wrap_yaw(brain.yaw + k_pi * 0.5f);
            for (int dir = 0; dir < 8; dir++) {
                float ang = wrap_yaw(brain.yaw + (float)dir * (k_two_pi / 8.0f) + 0.39f);
                // Not off an edge: the most open way out of a corner is often the one with nothing under it.
                if (!ground_toward(ang, 0.9f, escape_drop) ||
                    (brain.stuck_streak < 4 && !ground_toward(ang, 1.8f, escape_drop)))
                {
                    continue;
                }
                real_vector3d probe = { cosf(ang) * 2.8f, sinf(ang) * 2.8f, 0.0f };
                float t = 1.0f;
                bool hit = bot_ray_solid(chest, probe, me->unit_index, &t);
                if (hit && t < 0.15f)
                    continue;
                float score = (hit ? t : 1.5f) + motion_escape_score(brain, my_pos, ang);
                if (score > best_open_t) {
                    best_open_t = score;
                    best_open_yaw = ang;
                }
            }
            brain.stuck_escape_yaw = best_open_yaw;
            brain.stuck_escape_ticks = (best_open_t >= 0.0f) ? 20 : 0;
            brain.goal_node = -1; // Pick a fresh route
            brain.hold_on_arrival = false;
            brain.route_tick = 0;
            brain.route_len = 0; // and plan the way afresh, not carrying on to the same waypoint
            brain.no_cut_until_tick = now_tick + 240;
            if (running_to_cover)
                brain.has_cover = false; // that cover cannot be reached: look for another
            brain.fight_spot_node = -1;
            // Distinguish a temporary obstruction from a failure on the route itself.
            bool dropped = false;
            if (moving_lane) {
                defer_lane();
            } else if (on_leg) {
                // A thing in the way (a vehicle, a crate, a player) is not the map's fault: the link closes while it
                // is there, and the map keeps it (mp_bots_terrain.inl). Only the level itself gets the link struck.
                long thing = NONE;
                bool by_player = false;
                if (nav_link_blocked_by_thing(brain.route_from_node, brain.route_step_node, me->unit_index,
                        player_absolute_index, &thing, &by_player))
                {
                    nav_tmp_cut(brain.route_from_node, brain.route_step_node, thing, now_tick, by_player ? 90 : 900);
                    tele_event(now_tick, player_absolute_index, "blocked", by_player ? 2 : 1, brain.route_step_node);
                    dropped = true;
                } else {
                    motion_delay_leg(brain.motion, brain.route_from_node, brain.route_step_node, now_tick);
                    if (!pacing) // A loop alone is no evidence against the shared graph.
                        dropped = nav_strike_edge(brain.route_from_node, brain.route_step_node);
                }
            }
            tele_event(now_tick, player_absolute_index, "stuck", brain.mode, dropped ? 1 : 0);
            if (bot_tele_on()) {
                // What is in the way, toward where the bot was going: at knee, chest and jump height (how far
                // along a 1.15 wu probe, -1 nothing), whether there is ground that way, how near the nearest other
                // player is, and how hard the bot was pushing the stick.
                float tyaw = atan2f(nav_target.y - my_pos.y, nav_target.x - my_pos.x);
                real_vector3d probe = { cosf(tyaw) * 1.15f, sinf(tyaw) * 1.15f, 0.0f };
                int hits[3];
                static const float k_heights[3] = { 0.28f, 0.68f, 0.90f };
                for (int h = 0; h < 3; h++) {
                    real_point3d o = { my_pos.x, my_pos.y, my_pos.z + k_heights[h] };
                    float t = 1.0f;
                    hits[h] = bot_ray_solid(o, probe, me->unit_index, &t) ? (int)(t * 115.0f) : -1;
                }
                float nearest_other = 99.0f;
                c_data_iterator<player_datum> oit;
                oit.begin(players);
                while (oit.next()) {
                    player_datum *other = oit.get_datum();
                    if (!other || other == me || other->unit_index == NONE)
                        continue;
                    object_datum *ou = (object_datum *)object_try_and_get_unsafe_and_verify_type(other->unit_index, _object_mask_unit);
                    if (ou && vec_dist(ou->position, my_pos) < nearest_other)
                        nearest_other = vec_dist(ou->position, my_pos);
                }
                // A finer look: rays every tenth of a world unit of height from the shins to above the head (which of
                // them hit, as bits, lowest first), and the same with the line-of-sight test the bots see with.
                int band = 0, band_los = 0;
                for (int h = 0; h < 12; h++) {
                    real_point3d o = { my_pos.x, my_pos.y, my_pos.z + 0.10f + 0.10f * (float)h };
                    if (bot_ray_solid(o, probe, me->unit_index, 0))
                        band |= 1 << h;
                    real_point3d to = { o.x + probe.i, o.y + probe.j, o.z };
                    if (!bot_has_los(o, to, me->unit_index, NONE))
                        band_los |= 1 << h;
                }
                int speed = (int)(sqrtf(moved_vec.i * moved_vec.i + moved_vec.j * moved_vec.j) * 3000.0f);
                char line[448];
                csnzprintf(line, sizeof(line), "botsim X t=%ld p=%ld x=%d y=%d z=%d tx=%d ty=%d tz=%d from=%d step=%d br=%d kn=%d ch=%d ov=%d gr=%d pl=%d mv=%d streak=%d cliff=%d whisk=%d obst=%d edge=%d replan=%d retarget=%d scrape=%d band=%d los=%d sp=%d sf=%d pc=%d bsw=%d\n",
                    now_tick, player_absolute_index, (int)(my_pos.x * 100.0f), (int)(my_pos.y * 100.0f),
                    (int)(my_pos.z * 100.0f), (int)(nav_target.x * 100.0f), (int)(nav_target.y * 100.0f),
                    (int)(nav_target.z * 100.0f), brain.route_from_node, brain.route_step_node, move_branch,
                    hits[0], hits[1], hits[2], ground_toward(tyaw, 0.75f, 3.6f) ? 1 : 0, (int)(nearest_other * 100.0f),
                    (int)(sqrtf(move_fwd * move_fwd + move_left * move_left) * 100.0f), brain.stuck_streak,
                    dbg[0], dbg[1], dbg[2], dbg[3], dbg[4], dbg[5], dbg[6], band, band_los, speed,
                    brain.surf_on ? 1 : 0, brain.surf_pt_count, dbg_extra);
                bot_tele_out(line);
                // The floor toward where it was going, every fifth of a world unit out to 1.6: how far below the
                // bot's feet (hundredths; 999 none within 4), by the test the bots walk by and by the one the graph
                // was built with.
                {
                    char pf[320];
                    csnzprintf(pf, sizeof(pf), "botsim P t=%ld p=%ld", now_tick, player_absolute_index);
                    int pn = (int)strlen(pf);
                    for (int k = 1; k <= 8 && pn < (int)sizeof(pf) - 40; k++) {
                        float dist = 0.2f * (float)k;
                        real_point3d o = { my_pos.x + cosf(tyaw) * dist, my_pos.y + sinf(tyaw) * dist, my_pos.z + 0.62f };
                        real_vector3d down = { 0.0f, 0.0f, -4.62f };
                        float t1 = 1.0f, t2 = 1.0f;
                        int a = bot_ray_solid(o, down, me->unit_index, &t1) ? (int)((t1 * 4.62f - 0.62f) * 100.0f) : 999;
                        real_point3d o2 = { o.x, o.y, my_pos.z + 0.80f };
                        real_vector3d down2 = { 0.0f, 0.0f, -4.80f };
                        int b = bot_ray_static(o2, down2, &t2) ? (int)((t2 * 4.80f - 0.80f) * 100.0f) : 999;
                        csnzprintf(pf + pn, sizeof(pf) - pn, " %d/%d", a, b);
                        pn += (int)strlen(pf + pn);
                    }
                    if (pn < (int)sizeof(pf) - 2) {
                        pf[pn] = '\n';
                        pf[pn + 1] = 0;
                    }
                    bot_tele_out(pf);
                }
                // Nothing in the way and yet nowhere: the last second tick by tick (position and target relative
                // to where the bot is now, in hundredths; the way it pushed; the waypoint it was walking to).
                static int traces_left = 60;
                if (band == 0 && traces_left > 0) {
                    traces_left--;
                    char tr[1400];
                    csnzprintf(tr, sizeof(tr), "botsim T t=%ld p=%ld", now_tick, player_absolute_index);
                    int n = (int)strlen(tr);
                    for (int k = 1; k <= 26 && n < (int)sizeof(tr) - 48; k += 2) {
                        int slot = (int)((now_tick + k) % 26);
                        csnzprintf(tr + n, sizeof(tr) - n, " |%d,%d>%d,%d m%d,%d s%d b%d",
                            brain.dbg_tr_x[slot] - (int)(my_pos.x * 100.0f), brain.dbg_tr_y[slot] - (int)(my_pos.y * 100.0f),
                            brain.dbg_tr_tx[slot] - (int)(my_pos.x * 100.0f), brain.dbg_tr_ty[slot] - (int)(my_pos.y * 100.0f),
                            (int)brain.dbg_tr_mx[slot], (int)brain.dbg_tr_my[slot], (int)brain.dbg_tr_step[slot],
                            (int)brain.dbg_tr_br[slot]);
                        n += (int)strlen(tr + n);
                    }
                    if (n < (int)sizeof(tr) - 2) {
                        tr[n] = '\n';
                        tr[n + 1] = 0;
                    }
                    bot_tele_out(tr);
                }
            }
        }
    }

    // Obstacle steering while travelling (sees BSP + ALL Forge crates, containers, ramps & scenery!).
    // Suppress obstacle whiskers/crate repulsion while lining up for or executing a surveyed physical crossing,
    // so a climbable ledge or crate face never steers the bot sideways off takeoff.
    const bool crossing_exec = spawn_exit || (!in_vehicle && !dodging &&
        ((has_tx_exec && (tx_exec.in_takeoff_zone || tx_exec.want_jump || tx_exec.committed || tx_exec.backing_up)) ||
         brain.leap_tick == now_tick ||
         (tx_committed && motion_tx_get(bot_slot)->kind >= _motion_tx_hop &&
          motion_tx_get(bot_slot)->kind <= _motion_tx_gap)));
    bool steering = (!in_vehicle && !dodging && !crossing_exec &&
        (!best_enemy_unit || route_active) &&
        (fabsf(move_fwd) > 0.1f || fabsf(move_left) > 0.1f));
    if (steering) {
        float cos_y = cosf(brain.yaw), sin_y = sinf(brain.yaw);
        float world_mx = move_fwd * cos_y - move_left * sin_y;
        float world_my = move_fwd * sin_y + move_left * cos_y;
        float mlen = sqrtf(world_mx * world_mx + world_my * world_my);
        if (mlen > 0.05f) {
            float move_yaw = atan2f(world_my, world_mx);
            float dir_x = world_mx / mlen;
            float dir_y = world_my / mlen;

            real_point3d knee = { my_pos.x, my_pos.y, my_pos.z + 0.28f };
            real_point3d chest = { my_pos.x, my_pos.y, my_pos.z + 0.68f };
            real_vector3d fwd_ray = { dir_x * 1.15f, dir_y * 1.15f, 0.0f };
            float t_knee = 1.0f, t_chest = 1.0f;
            bool hit_knee = bot_ray_solid(knee, fwd_ray, me->unit_index, &t_knee);
            bool hit_chest = bot_ray_solid(chest, fwd_ray, me->unit_index, &t_chest, 0,
                record ? &record->obstacle_normal : nullptr);
            if (record && hit_chest) {
                record->state|=32;
                record->obstacle={chest.x+t_chest*fwd_ray.i,chest.y+t_chest*fwd_ray.j,chest.z+t_chest*fwd_ray.k};
            }
            bool can_jump_now = (now_tick >= brain.jump_cooldown_tick);
            // Something chest-high right ahead that is clear above head height is a ledge to jump onto rather
            // than a wall to walk around, when the way on is higher up (crouching in the air to clear it).
            // The same goes for something up to jump height across a leg of a route (a railing, a platform lip):
            // the graph only has that leg because it can be jumped.
            bool ledge = false;
            float my_hop = bot_player_effective_hop(me);
            if (hit_chest && t_chest < 0.70f && can_jump_now) {
                float t_top = 1.0f;
                if (nav_target.z > my_pos.z + 0.45f && now_tick >= brain.ledge_retry_tick) {
                    real_point3d head = { my_pos.x, my_pos.y, my_pos.z + clampf(my_hop + 0.19f, 0.90f, 2.4f) };
                    ledge = !bot_ray_solid(head, fwd_ray, me->unit_index, &t_top) || t_top > t_chest + 0.30f;
                    if (ledge) {
                        if (now_tick - brain.ledge_try_tick < 90 && my_pos.z < brain.ledge_try_z + 0.3f)
                            brain.ledge_retry_tick = now_tick + 240;
                        brain.ledge_try_tick = now_tick;
                        brain.ledge_try_z = my_pos.z;
                        ledge = (now_tick >= brain.ledge_retry_tick);
                    }
                } else if (brain.route_step_node >= 0) {
                    real_point3d over = { my_pos.x, my_pos.y, my_pos.z + clampf(my_hop + 0.04f, 0.80f, 2.2f) };
                    ledge = !bot_ray_solid(over, fwd_ray, me->unit_index, 0);
                }
            }

            if ((hit_knee || hit_chest) && brain.dbg_vault < 250)
                brain.dbg_vault++;
            // Walking and getting nowhere (counted over ticks in a row)?
            float moved_len = sqrtf(moved_vec.i * moved_vec.i + moved_vec.j * moved_vec.j);
            brain.slow_ticks = (moved_len < 0.035f && now_tick - brain.slow_tick == 1 &&
                now_tick - brain.still_tick > 12) ? brain.slow_ticks + 1 : 0;
            brain.slow_tick = now_tick;
            bool vaulted = false;
            if (hit_knee && !hit_chest && t_knee < 0.75f && can_jump_now) {
                // Something low ahead. A player jumps what has to be jumped: an upright face more than a step
                // high (a crate, a barrier, a kerb). A ramp, a flight of steps or a low lip is walked up, and
                // only jumped if it turns out to stop the bot. (Hopping up every slope looked like a nervous tic.)
                real_point3d shin = { my_pos.x, my_pos.y, my_pos.z + 0.42f };
                float t_shin = 1.0f;
                bool hit_shin = bot_ray_solid(shin, fwd_ray, me->unit_index, &t_shin);
                bool upright = (hit_shin && (t_shin - t_knee) * 1.15f < 0.12f);
                if (upright || brain.slow_ticks >= 3) {
                    do_jump(upright ? _bot_jump_vault : _bot_jump_bump, 20);
                    vaulted = (flags & (1UL << 1)) != 0;
                }
            } else if (ledge) {
                do_jump(_bot_jump_ledge, 30);
                vaulted = (flags & (1UL << 1)) != 0;
                if (vaulted)
                    brain.gandhi_crouch_until_tick = now_tick + 12;
            }
            // Something low right in front that is not going to be jumped (nowhere to land beyond it): go round it
            // like a wall instead of pushing against it.
            bool low_block = (hit_knee && !hit_chest && t_knee < 0.45f && !vaulted && can_jump_now &&
                brain.slow_ticks >= 3);
            if (vaulted) {
                // in the air
            } else if (hit_chest || low_block) {
                // Solid wall or Forge crate ahead -> fan 4 whiskers (±28°, ±62°) and steer smoothly around the
                // corner. Having picked a side to go round, the bot keeps to it for a moment (unless the other is
                // much the clearer): choosing afresh every tick had it dithering left and right in front of things.
                static const float k_angles[4] = { 0.49f, -0.49f, 1.08f, -1.08f };
                const real_point3d &feeler = hit_chest ? chest : knee;
                float best_clear = -1.0f;
                float best_steer_yaw = move_yaw + 1.08f;
                int best_side = 1;
                for (int w = 0; w < 4; w++) {
                    float a = move_yaw + k_angles[w];
                    real_vector3d r = { cosf(a) * 1.65f, sinf(a) * 1.65f, 0.0f };
                    float tw = 1.0f;
                    bool hw = bot_ray_solid(feeler, r, me->unit_index, &tw);
                    float clear_score = hw ? tw : (1.5f - fabsf(k_angles[w]) * 0.25f);
                    int side = (k_angles[w] > 0.0f) ? 1 : -1;
                    if (now_tick < brain.steer_side_until_tick && side == brain.steer_side)
                        clear_score += 0.35f;
                    if (clear_score > best_clear) {
                        best_clear = clear_score;
                        best_steer_yaw = a;
                        best_side = side;
                    }
                }
                brain.steer_side = best_side;
                brain.steer_side_until_tick = now_tick + 20;
                float rel = angle_diff(brain.yaw, best_steer_yaw);
                move_fwd = cosf(rel);
                move_left = sinf(rel);
                if (brain.dbg_whisker < 250)
                    brain.dbg_whisker++;
                // If a tight g_surf funnel line is repeatedly snagging a corner/pillar lip, immediately yield back
                // to the safe waypoint centerline instead of grinding against the corner for a full second!
                if (brain.surf_on && brain.dbg_whisker >= 5) {
                    brain.surf_short_until = now_tick + 90;
                    brain.surf_on = false;
                }
                // Turn look gently toward the clear path too so the bot rounds corners naturally (not while its
                // eyes are on an enemy).
                if (!best_enemy_unit) {
                    float turn_step = clampf(angle_diff(brain.yaw, best_steer_yaw), -max_step * 0.6f, max_step * 0.6f);
                    brain.yaw = wrap_yaw(brain.yaw + turn_step);
                    move_fwd = cosf(rel - turn_step);
                    move_left = sinf(rel - turn_step);
                }
            } else {
                // Proactive side-shoulder scrape prevention (avoid rubbing along walls/crates at shallow angles).
                real_vector3d l25 = { cosf(move_yaw + 0.44f) * 0.78f, sinf(move_yaw + 0.44f) * 0.78f, 0.0f };
                real_vector3d r25 = { cosf(move_yaw - 0.44f) * 0.78f, sinf(move_yaw - 0.44f) * 0.78f, 0.0f };
                bool hl = bot_ray_solid(chest, l25, me->unit_index, 0);
                bool hr = bot_ray_solid(chest, r25, me->unit_index, 0);
                if (hl && !hr)
                    move_left = clampf(move_left - 0.55f, -1.0f, 1.0f);
                else if (hr && !hl)
                    move_left = clampf(move_left + 0.55f, -1.0f, 1.0f);
                if (hl != hr && brain.dbg_scrape < 250)
                    brain.dbg_scrape++;

                // ---- Local Teammate Separation, Doorway Yielding & Dynamic Vehicle/Crate Avoidance ----
                // Eliminates tight doorway/bridge/lift body-blocking (especially around human teammates) and steers
                // cleanly around parked vehicles & Forge crates even while following a static g_surf funnel line.
                {
                    float sep_x = 0.0f, sep_y = 0.0f;
                    int my_side_sep = g_obj_players[player_absolute_index & 15].side;
                    for (int p = 0; p < 16; p++) {
                        if (p == player_absolute_index)
                            continue;
                        const s_obj_player &o = g_obj_players[p];
                        if (!o.present || !o.alive || (team_game && o.side != my_side_sep))
                            continue;
                        if (fabsf(o.pos.z - my_pos.z) > 1.15f)
                            continue;
                        float dx = my_pos.x - o.pos.x, dy = my_pos.y - o.pos.y;
                        float d2 = dx * dx + dy * dy;
                        float rad = o.bot ? 1.45f : 1.75f; // extra generous doorway clearance for human teammates!
                        if (d2 >= rad * rad || d2 < 0.0004f)
                            continue;
                        float d = sqrtf(d2);
                        float nx = dx / d, ny = dy / d;
                        float strength = (rad - d) / rad;
                        // Head-on in a doorway/corridor: add consistent right-hand yielding pass so two bots slide
                        // cleanly past each other instead of deadlocking head-to-head!
                        float ahead_dot = (-nx * dir_x - ny * dir_y);
                        if (ahead_dot > 0.30f) {
                            // Right-hand pass vector relative to our travel direction (+dir_y, -dir_x)
                            float pass_sign = (o.bot && player_absolute_index > p) ? 1.0f : 1.0f;
                            float rx = dir_y * pass_sign, ry = -dir_x * pass_sign;
                            sep_x += (nx * 0.65f + rx * 0.95f) * strength * (o.bot ? 0.95f : 1.25f);
                            sep_y += (ny * 0.65f + ry * 0.95f) * strength * (o.bot ? 0.95f : 1.25f);
                        } else {
                            sep_x += nx * strength * 0.55f;
                            sep_y += ny * strength * 0.55f;
                        }
                    }
                    // Dynamic parked vehicles & solid crates on our floor (g_surf is static geometry only!).
                    s_data_array *objs_av = tls_object_header_data();
                    if (objs_av && objs_av->data) {
                        long olimit = objs_av->first_unallocated;
                        if (olimit > 1024) olimit = 1024;
                        for (long oi = 0; oi < olimit; oi++) {
                            const s_object_header *oh = (const s_object_header *)((const unsigned char *)objs_av->data + oi * objs_av->size);
                            if (!oh || oh->identifier == 0 || !oh->datum)
                                continue;
                            if (oh->object_type != _object_type_vehicle && oh->object_type != _object_type_crate)
                                continue;
                            const object_datum *od = (const object_datum *)oh->datum;
                            if (od->parent_object_index != NONE || fabsf(od->position.z - my_pos.z) > 1.4f)
                                continue;
                            float orad = clampf(od->bounding_radius, 0.45f, 3.2f) + 0.85f;
                            float dx = my_pos.x - od->position.x, dy = my_pos.y - od->position.y;
                            float d2 = dx * dx + dy * dy;
                            if (d2 >= orad * orad || d2 < 0.01f)
                                continue;
                            // Don't repel away from a vehicle we are intentionally trying to board!
                            long oh_idx = ((long)(unsigned short)oh->identifier << 16) | (oi & 0xFFFF);
                            if (task.kind == _bot_task_board && task.object_index == oh_idx)
                                continue;
                            float d = sqrtf(d2);
                            float nx = dx / d, ny = dy / d;
                            float ahead_dot = (-nx * dir_x - ny * dir_y);
                            if (ahead_dot > 0.15f) {
                                float str = (orad - d) / orad;
                                float cross = dir_x * ny - dir_y * nx;
                                float tside = (cross >= 0.0f) ? 1.0f : -1.0f;
                                sep_x += (nx * 0.5f - dir_y * tside * 0.9f) * str * 1.1f;
                                sep_y += (ny * 0.5f + dir_x * tside * 0.9f) * str * 1.1f;
                            }
                        }
                    }
                    float sep_len = sqrtf(sep_x * sep_x + sep_y * sep_y);
                    if (sep_len > 0.08f) {
                        float blend_x = dir_x + clampf(sep_x, -1.1f, 1.1f);
                        float blend_y = dir_y + clampf(sep_y, -1.1f, 1.1f);
                        float blen = sqrtf(blend_x * blend_x + blend_y * blend_y);
                        if (blen > 0.05f) {
                            float sep_yaw = atan2f(blend_y, blend_x);
                            // Never let separation steer a bot off a Construct ledge, Blackout catwalk or Narrows bridge!
                            bool sep_safe = ground_toward(sep_yaw, 0.95f, 2.2f);
                            if (sep_safe && g_surf.ready) {
                                float sm = g_phys.radius > 0.05f ? clampf(g_phys.radius, 0.18f, 0.28f) : 0.22f;
                                real_point3d sp = { my_pos.x + cosf(sep_yaw) * 0.85f, my_pos.y + sinf(sep_yaw) * 0.85f, my_pos.z };
                                if (surf_find_support(sp, sm, 0.45f, 0.55f) < 0 && drop_toward(sep_yaw, 0.95f, 1.0f) > 0.75f)
                                    sep_safe = false;
                            }
                            if (sep_safe) {
                                float rel = angle_diff(brain.yaw, sep_yaw);
                                move_fwd = cosf(rel);
                                move_left = sinf(rel);
                                move_yaw = sep_yaw;
                            }
                        }
                    }
                }

                // Cliff/pit guard: verify solid floor (structure OR Forge platform) exists ahead!
                // (A leg of the route that goes down a drop is meant: the graph only has drops a player lands
                // from. Otherwise a bot would shuffle along the top of a ledge its way led off.)
                float guard_drop = (brain.route_step_node >= 0 && brain.route_step_node < g_nav.count &&
                    g_nav.nodes[brain.route_step_node].pos.z < my_pos.z - 1.0f) ? 3.7f : 2.45f;
                // A bigger drop than that with the way on down below it (a high place with no walk down: a sniper
                // perch, somewhere a player spawns or was thrown onto): a player looks over the edge for a moment
                // and hops down, so long as it is onto ground players walk on. Not off the map.
                if (now_tick - brain.cliff_held_tick > 45)
                    brain.cliff_held_ticks = 0;
                // (Not along the floor's line: it only crosses floor (mp_bots_surface.inl). Turned off it, round
                // something in the way, or drifting toward a narrow edge, the edge is looked for as before.)
                bool along_line = false;
                if (brain.surf_on && fabsf(angle_diff(move_yaw,
                    atan2f(nav_target.y - my_pos.y, nav_target.x - my_pos.x))) < 0.35f) {
                    float sm = g_phys.radius > 0.05f ? clampf(g_phys.radius, 0.18f, 0.28f) : 0.22f;
                    real_point3d step_ahead = { my_pos.x + cosf(move_yaw) * 0.85f, my_pos.y + sinf(move_yaw) * 0.85f, my_pos.z };
                    along_line = surf_find_support(step_ahead, sm, 0.45f, 0.55f) >= 0;
                }
                bool at_drop = (!along_line && brain.stuck_escape_ticks <= 0 && now_tick >= brain.leap_until_tick &&
                    !ground_toward(move_yaw, 1.10f, guard_drop));
                if (at_drop && nav_target.z < my_pos.z - 1.0f) {
                    float deep = drop_toward(move_yaw, 1.10f, 6.5f);
                    real_point3d land = { my_pos.x + cosf(move_yaw) * 1.10f, my_pos.y + sinf(move_yaw) * 1.10f,
                        my_pos.z - deep };
                    if (deep < 90.0f && nav_floor_known(land)) {
                        brain.cliff_held_ticks++;
                        brain.cliff_held_tick = now_tick;
                        if (brain.cliff_held_ticks >= 12) {
                            at_drop = false; // over it goes
                        } else {
                            at_drop = false;
                            move_fwd = 0.0f; // the pause at the edge
                            move_left = 0.0f;
                        }
                    }
                }
                if (at_drop) {
                    if (brain.dbg_cliff < 250)
                        brain.dbg_cliff++;
                    if (bot_tele_on() && (now_tick % 30) == 0) {
                        float deep = drop_toward(move_yaw, 1.10f, 6.5f);
                        real_point3d land = { my_pos.x + cosf(move_yaw) * 1.10f, my_pos.y + sinf(move_yaw) * 1.10f,
                            my_pos.z - deep };
                        char line[200];
                        csnzprintf(line, sizeof(line), "botsim C t=%ld p=%ld x=%d y=%d z=%d yaw=%d tx=%d ty=%d tz=%d step=%d deep=%d known=%d br=%d\n",
                            now_tick, player_absolute_index, (int)(my_pos.x * 100.0f), (int)(my_pos.y * 100.0f),
                            (int)(my_pos.z * 100.0f), (int)(move_yaw * 57.3f), (int)(nav_target.x * 100.0f),
                            (int)(nav_target.y * 100.0f), (int)(nav_target.z * 100.0f), (int)brain.route_step_node,
                            (int)(deep * 100.0f), nav_floor_known(land) ? 1 : 0, move_branch);
                        bot_tele_out(line);
                    }
                    float side = (brain.strafe_dir > 0) ? 1.57f : -1.57f;
                    float safe_yaw = wrap_yaw(move_yaw + side);
                    bool safe = ground_toward(safe_yaw, 1.0f, 2.4f);
                    if (!safe) {
                        safe_yaw = wrap_yaw(move_yaw - side);
                        safe = ground_toward(safe_yaw, 1.0f, 2.4f);
                    }
                    if (!safe) {
                        safe_yaw = wrap_yaw(move_yaw + k_pi);
                        safe = ground_toward(safe_yaw, 1.0f, 2.4f);
                    }
                    if (safe) {
                        float rel = angle_diff(brain.yaw, safe_yaw);
                        move_fwd = cosf(rel) * 0.6f;
                        move_left = sinf(rel);
                    } else {
                        move_fwd = 0.0f;
                        move_left = 0.0f;
                    }
                    brain.goal_node = -1;
                    brain.hold_on_arrival = false;
                    brain.route_tick = 0;
                }
            }
        }
    }
    // In the air. A jump goes where it was aimed: that is where the bot looked for somewhere to come down, and
    // players do not change their minds half way over a gap. And nobody, jumping or knocked off their feet, steers
    // out over a drop: with floor under it and none ahead the bot pulls back, and with none under it either it
    // makes for the nearest place there is some.
    if (brain.jump_air && on_ground && now_tick - brain.last_jump_tick > 4)
        brain.jump_air = false;
    // (None of it when something has thrown the bot: faster than anyone runs, or higher than anyone jumps. A man
    // cannon knows where it is sending people, and steering against it drops them short.)
    bool in_phantom_now = (!in_vehicle && my_unit && now_tick >= my_unit->unit.last_in_phantom_volume_time &&
        now_tick - my_unit->unit.last_in_phantom_volume_time <= 6);
    if (on_ground && !in_phantom_now || in_vehicle) {
        brain.launched = false;
    } else if (!brain.launched) {
        float thrown = sqrtf(moved_vec.i * moved_vec.i + moved_vec.j * moved_vec.j);
        if (in_phantom_now || (thrown > 0.105f && thrown < 2.0f) || my_pos.z > brain.ground_pos.z + 1.3f) {
            brain.launched = true;
            tele_event(now_tick, player_absolute_index, "launch", (long)(thrown * 1000.0f), in_phantom_now ? 1 : 0);
        }
    }
    // Riding a man cannon: hands off the stick while airborne so we never counter-steer short of the landing pad.
    // Riding a grav lift: stay gently centered until near top height, then step squarely onto the exit ledge.
    if (!in_vehicle && brain.launched && !on_ground) {
        if (brain.leap_kind == _nav_special_cannon) {
            move_fwd = 0.0f;
            move_left = 0.0f;
        } else if (brain.leap_kind == _nav_special_lift) {
            bool exit_now = my_pos.z >= brain.leap_land.z - 0.55f;
            const auto &aim = exit_now ? brain.leap_land : brain.leap_takeoff;
            float dx = aim.x - my_pos.x, dy = aim.y - my_pos.y;
            move_fwd = move_left = 0.0f;
            if (dx * dx + dy * dy > 0.15f) {
                float rel = angle_diff(brain.yaw, atan2f(dy, dx));
                float push = exit_now ? 1.0f : 0.35f;
                move_fwd = cosf(rel) * push;
                move_left = sinf(rel) * push;
            }
        }
    }
    // Safety net: if a phantom volume holds a bot off the ground without carrying it closer to the landing for
    // ~1.1 s, ban that portal link from A* routes and force an immediate replan.
    if (!in_vehicle && (brain.leap_kind == _nav_special_lift || brain.leap_kind == _nav_special_cannon) &&
        brain.route_from_node >= 0 && brain.route_step_node >= 0)
    {
        const s_nav_special *psp = nav_special_find(brain.route_from_node, brain.route_step_node);
        if (psp && bot_portal_watch_ride((int)player_absolute_index, now_tick, my_pos, psp, in_phantom_now, on_ground)) {
            brain.route_tick = 0;
            brain.leap_until_tick = 0;
            brain.launched = false;
            tele_event(now_tick, player_absolute_index, "pban", brain.route_from_node, brain.route_step_node);
        }
    }
    const s_motion_tx *air_tx = motion_tx_get(bot_slot);
    const bool air_phys_cross = !in_vehicle && !on_ground && !brain.launched &&
        (air_tx->phase == _motion_tx_commit || air_tx->phase == _motion_tx_exit) &&
        air_tx->kind >= _motion_tx_hop && air_tx->kind <= _motion_tx_gap;
    bool in_air = (!on_ground && fabsf(moved_up) > 0.004f);
    if (air_phys_cross) {
        float vel_x = 0.0f, vel_y = 0.0f;
        if (dt > 0.001f && moved_vec.i * moved_vec.i + moved_vec.j * moved_vec.j < 1.5f * 1.5f) {
            vel_x = moved_vec.i / dt;
            vel_y = moved_vec.j / dt;
        }
        float wx = 0.0f, wy = 0.0f;
        // A swept lane has a precise landing centre. Correct for predicted
        // drift and overshoot without moving that centre past the clear patch.
        if (motion_tx_air_steer(*air_tx, my_pos, vel_x, vel_y, tx_phys.run_speed, &wx, &wy)) {
            if (air_tx->lane) {
                real_point3d aim = air_tx->land;
                bot_profile_velocity(*air_tx, my_pos, vel_x, vel_y, now_tick, tx_phys, wx, wy, aim);
            }
            float cy = cosf(brain.yaw), sy = sinf(brain.yaw);
            move_fwd = wx * cy + wy * sy;
            move_left = -wx * sy + wy * cy;
        }
    } else if (!in_vehicle && in_air && !brain.launched) {
        if (brain.jump_air && now_tick - brain.last_jump_tick < 60) {
            if (brain.jump_dir_valid) {
                float rel = angle_diff(brain.yaw, brain.jump_dir_yaw);
                move_fwd = cosf(rel);
                move_left = sinf(rel);
            } else {
                move_fwd = 0.0f;
                move_left = 0.0f;
            }
        }
        real_point3d feet = { my_pos.x, my_pos.y, my_pos.z + 0.3f };
        real_vector3d under = { 0.0f, 0.0f, -6.9f };
        float tu = 1.0f;
        bool floor_under = bot_ray_solid(feet, under, me->unit_index, &tu) &&
            feet.z - tu * 6.9f >= nav_floor_bottom();
        float vel = sqrtf(moved_vec.i * moved_vec.i + moved_vec.j * moved_vec.j);
        if (floor_under) {
            bool pushing = (fabsf(move_fwd) > 0.1f || fabsf(move_left) > 0.1f);
            float going = pushing ? brain.yaw + atan2f(move_left, move_fwd) : atan2f(moved_vec.j, moved_vec.i);
            if ((pushing || vel > 0.02f) && drop_toward(going, 0.7f, 6.6f) > 90.0f) {
                move_fwd = 0.0f;
                move_left = 0.0f;
                if (vel > 0.02f && vel < 0.5f) {
                    float rel = angle_diff(brain.yaw, atan2f(-moved_vec.j, -moved_vec.i));
                    move_fwd = cosf(rel);
                    move_left = sinf(rel);
                }
            }
        } else if (g_nav.count >= 8 && g_nav.flood_cursor >= g_nav.count) {
            int back = nav_find_nearest(my_pos);
            if (back >= 0) {
                const real_point3d &bp = g_nav.nodes[back].pos;
                float rel = angle_diff(brain.yaw, atan2f(bp.y - my_pos.y, bp.x - my_pos.x));
                move_fwd = cosf(rel);
                move_left = sinf(rel);
            }
        }
    }
    // Apply the turn speed after local avoidance, which can replace the stick direction.
    const bool measured_run = moving_lane && on_ground && has_tx_exec && tx_exec.run_fraction > 0.f &&
        !diverting && !sidestepping && !dodging && !escaping && !waiting_screen && !waiting_landing &&
        brain.route_step_node >= 0 && brain.stuck_escape_ticks <= 0;
    if (measured_run) {
        move_fwd *= tx_exec.run_fraction;
        move_left *= tx_exec.run_fraction;
    } else if (walking_route && !active_phys_cross && !diverting && brain.stuck_escape_ticks <= 0 && !(flags & (1UL << 1))) {
        float speed = motion_corner_speed(brain, my_pos, moved_vec, dt);
        move_fwd *= speed;
        move_left *= speed;
    }
    // An audited spawn path has its own end-to-end clearance, velocity
    // and drop checks. The nearest waypoint can be directly underneath it.
    if (spawn_exit) {
        move_fwd = spawn_input.x*cosf(brain.yaw) + spawn_input.y*sinf(brain.yaw);
        move_left = spawn_input.y*cosf(brain.yaw) - spawn_input.x*sinf(brain.yaw);
    } else if (!in_vehicle && (fabsf(move_fwd) > 0.1f || fabsf(move_left) > 0.1f)) {
        float going = brain.yaw + atan2f(move_left, move_fwd);
        float lethal = brain.stuck_escape_ticks > 0 ? motion_escape_drop(brain.stuck_streak)
            : (brain.cliff_held_ticks >= 12 && now_tick - brain.cliff_held_tick <= 45) ? 6.6f : 3.6f;
        float drop = on_ground ? drop_toward(going, 0.75f, lethal) : 0.0f;
        bool off_map = (drop > 90.0f);
        // On the way into a jump or a drop the survey worked out with the game's own physics (g_nav_special), near
        // its take-off and going toward where it lands: the edge ahead is the way, not the end of the map. Over a
        // gap only up to a step short of the edge, or as the jump is made (no jump, and the bot stops there).
        bool trust_leap = false;
        const bool recent_leap = (brain.leap_tick > 0 && now_tick >= brain.leap_tick && now_tick - brain.leap_tick <= 4);
        if (on_ground && brain.leap_kind >= _nav_special_hop && brain.leap_kind <= _nav_special_gap &&
            brain.route_step_node >= 0)
        {
            float to_take = vec_dist_2d(my_pos, brain.leap_takeoff);
            const real_point3d &leap_aim = (has_tx_exec && !tx_exec.backing_up) ? tx_exec.aim_target : brain.leap_land;
            float ldx = leap_aim.x - my_pos.x, ldy = leap_aim.y - my_pos.y;
            if (ldx * ldx + ldy * ldy < 0.04f * 0.04f) {
                ldx = brain.leap_land.x - brain.leap_takeoff.x;
                ldy = brain.leap_land.y - brain.leap_takeoff.y;
            }
            float to_land = atan2f(ldy, ldx);
            trust_leap = to_take < 1.6f && fabsf(angle_diff(going, to_land)) < 0.6f &&
                (brain.leap_kind != _nav_special_gap || recent_leap ||
                 (moving_lane ? measured_run && tx_exec.supported_step : to_take > 0.3f));
        }
        if (!trust_leap && on_ground && motion_tx_committed(bot_slot, now_tick)) {
            const s_motion_tx *atx = motion_tx_get(bot_slot);
            if (atx->kind >= _motion_tx_hop && atx->kind <= _motion_tx_gap) {
                const real_point3d &leap_aim = (has_tx_exec && !tx_exec.backing_up) ? tx_exec.aim_target : atx->land;
                float ldx = leap_aim.x - my_pos.x, ldy = leap_aim.y - my_pos.y;
                if (ldx * ldx + ldy * ldy < 0.04f * 0.04f) {
                    ldx = atx->land.x - atx->takeoff.x;
                    ldy = atx->land.y - atx->takeoff.y;
                }
                float to_land = atan2f(ldy, ldx);
                if (fabsf(angle_diff(going, to_land)) < 0.7f &&
                    (atx->kind != _motion_tx_gap || vec_dist_2d(my_pos, atx->takeoff) > 0.3f || recent_leap))
                    trust_leap = true;
            }
        }
        // Standing somewhere players do not walk (up on a railing, out on the rim of the map): the only way to go
        // is back toward where they do (preferring the nearest walkable surface on this storey).
        if (on_ground && !off_map && !trust_leap && brain.stuck_escape_ticks <= 0 && !nav_floor_known(my_pos)) {
            real_point3d bp = my_pos;
            bool have_back = false;
            if (g_surf.ready) {
                int near_r = surf_find(my_pos, 3, 1.0f);
                if (near_r >= 0) {
                    bp = surf_closest_point(near_r, my_pos);
                    have_back = true;
                }
            }
            if (!have_back) {
                int back = nav_find_nearest(my_pos);
                if (back >= 0) {
                    bp = g_nav.nodes[back].pos;
                    have_back = true;
                }
            }
            if (have_back) {
                float bx = bp.x - my_pos.x, by = bp.y - my_pos.y;
                if (bx * cosf(going) + by * sinf(going) < 0.0f) {
                    float rel = angle_diff(brain.yaw, atan2f(by, bx));
                    move_fwd = cosf(rel);
                    move_left = sinf(rel);
                    going = brain.yaw + atan2f(move_left, move_fwd);
                    drop = drop_toward(going, 0.75f, lethal);
                    off_map = (drop > 90.0f);
                }
            }
        }
        // (And just in front of its feet: a gap narrower than that still swallows a player.)
        bool far_miss = off_map;
        bool near_miss = (on_ground && drop_toward(going, 0.4f, lethal) > 90.0f);
        if (near_miss)
            off_map = true;
        unsigned char stop_why = far_miss ? 1 : near_miss ? 2 : 0;
        // A crack in the floor is not the edge of it. With level floor carrying on a step beyond (nothing in the
        // way, the same height as here), a gap the rays fall through at only one of the two points is narrower
        // than a foot and is walked over, as players do without noticing it; a wider one is hopped at a run.
        if (on_ground && off_map && !trust_leap) {
            auto floor_at = [&](float dist) -> bool {
                real_point3d chest = { my_pos.x, my_pos.y, my_pos.z + 0.62f };
                real_vector3d out = { cosf(going) * dist, sinf(going) * dist, 0.0f };
                if (bot_ray_solid(chest, out, me->unit_index, 0))
                    return false;
                real_point3d ahead = { chest.x + out.i, chest.y + out.j, chest.z };
                real_vector3d down = { 0.0f, 0.0f, -1.07f };
                float t = 1.0f;
                if (!bot_ray_solid(ahead, down, me->unit_index, &t))
                    return false;
                return t * 1.07f > 0.22f; // the floor is within a step of where the bot stands
            };
            if (floor_at(1.15f) && floor_at(1.55f)) {
                float run = sqrtf(moved_vec.i * moved_vec.i + moved_vec.j * moved_vec.j);
                if (!(near_miss && far_miss)) {
                    off_map = false;
                    drop = 0.0f;
                } else if (run > 0.05f && run < 0.5f && now_tick >= brain.jump_cooldown_tick) {
                    do_jump(_bot_jump_bump, 20, true);
                    off_map = false;
                    drop = 0.0f;
                }
            }
        }
        // Somewhere a bot has already fallen from this match, going the same way.
        // Unless the map of the floor itself has floor at this height a stride and two strides on: then that bot
        // was knocked or slid off somewhere beside the way, and the way itself is sound.
        bool floor_ahead = false;
        if (on_ground && !off_map && g_surf.ready) {
            float sm = g_phys.radius > 0.05f ? clampf(g_phys.radius, 0.18f, 0.28f) : 0.22f;
            real_point3d a1 = { my_pos.x + cosf(going) * 0.75f, my_pos.y + sinf(going) * 0.75f, my_pos.z };
            real_point3d a2 = { my_pos.x + cosf(going) * 1.5f, my_pos.y + sinf(going) * 1.5f, my_pos.z };
            floor_ahead = surf_find_support(a1, sm, 0.45f, 0.55f) >= 0 &&
                surf_find_support(a2, sm, 0.45f, 0.55f) >= 0;
        }
        if (on_ground && !off_map && brain.stuck_escape_ticks <= 0 && !floor_ahead) {
            int falls = g_nav.fall_count < 16 ? g_nav.fall_count : 16;
            float gx = cosf(going), gy = sinf(going);
            for (int k = 0; k < falls && !off_map; k++) {
                const real_point3d &fp = g_nav.fall_pos[k];
                float dx = fp.x - my_pos.x, dy = fp.y - my_pos.y;
                // Standing at it, or walking up to it, and heading the way that bot went.
                if (fabsf(fp.z - my_pos.z) < 1.0f && dx * dx + dy * dy < 1.3f * 1.3f &&
                    gx * g_nav.fall_dx[k] + gy * g_nav.fall_dy[k] > 0.5f &&
                    (dx * dx + dy * dy < 0.5f * 0.5f || dx * gx + dy * gy > 0.0f))
                {
                    off_map = true;
                    stop_why = 3;
                }
            }
        }
        // Sliding along something at an angle to where it is pushing: the way it is really going counts too.
        float moved_len = sqrtf(moved_vec.i * moved_vec.i + moved_vec.j * moved_vec.j);
        if (on_ground && !off_map && moved_len > 0.03f && moved_len < 0.5f) {
            float moved_yaw = atan2f(moved_vec.j, moved_vec.i);
            if (fabsf(angle_diff(going, moved_yaw)) > 0.35f && drop_toward(moved_yaw, 0.75f, lethal) > 90.0f) {
                off_map = true;
                stop_why = 4;
            }
        }
        // A real step down: only onto somewhere players walk, unless the bot is getting itself unstuck.
        bool known = true;
        bool hopping_down = (brain.cliff_held_ticks >= 12 && now_tick - brain.cliff_held_tick <= 45);
        if (on_ground && !off_map && drop > 0.9f && brain.stuck_escape_ticks <= 0 && !hopping_down) {
            real_point3d land = { my_pos.x + cosf(going) * 0.75f, my_pos.y + sinf(going) * 0.75f, my_pos.z - drop };
            known = nav_floor_known(land);
            // And room to land: ground a stride further on as well, not a beam or the lip of something. (A drop
            // that is a leg of the route being walked is taken on trust: the graph only has ones a player lands.)
            bool leg_drop = (brain.route_step_node >= 0 && brain.route_from_node >= 0 &&
                brain.route_step_node < g_nav.count &&
                g_nav.nodes[brain.route_step_node].pos.z < my_pos.z - 0.9f);
            if (known && !leg_drop) {
                float beyond = drop_toward(going, 1.5f, lethal);
                known = (beyond < 90.0f && beyond < drop + 1.2f);
            }
            off_map = !known;
            if (off_map)
                stop_why = 5;
        }
        if (on_ground) {
            brain.dbg_ground_drop = (short)(drop * 100.0f);
            brain.dbg_ground_known = known ? 1 : 0;
        }
        if (trust_leap)
            off_map = false;
        // Project the body's motion, including sideways drift and dodges, beyond the fixed foot probes.
        // Slow or counter-brake on approach to an exposed edge. Missing survey data alone never stops a bot:
        // the live floor test also has to fail. Leave deliberate drops, jumps and launches alone.
        const bool intend_drop = (brain.route_step_node >= 0 && brain.route_step_node < g_nav.count &&
            g_nav.nodes[brain.route_step_node].pos.z < my_pos.z - 0.9f && !off_map && drop > 0.75f);
        const float foot_radius = g_phys.radius > 0.05f ? clampf(g_phys.radius, 0.18f, 0.28f) : 0.22f;
        const float speed_now = (dt > 0.001f) ? (moved_len / dt) : 0.0f;
        bool check_momentum = on_ground && !on_portal_ride && !trust_leap && !tx_committed && !hopping_down &&
            !intend_drop && !(flags & (1UL << 1)) && now_tick >= brain.leap_until_tick &&
            moved_len > 0.015f && moved_len < 0.5f;
        auto projected_exposed = [&](float yaw, float dist) -> bool {
            real_point3d proj = { my_pos.x + cosf(yaw) * dist, my_pos.y + sinf(yaw) * dist, my_pos.z };
            if (g_surf.ready && surf_find_support(proj, foot_radius, 0.45f, 0.55f) >= 0)
                return false;
            float pd = drop_toward(yaw, dist, lethal);
            if (pd > 90.0f)
                return true;
            if (pd > 0.9f && !hopping_down && brain.stuck_escape_ticks <= 0) {
                real_point3d pland = { proj.x, proj.y, my_pos.z - pd };
                if (!nav_floor_known(pland))
                    return true;
            }
            return false;
        };
        if (check_momentum && !off_map && drop < 0.45f && !brain.leap_kind) {
            float moved_yaw = atan2f(moved_vec.j, moved_vec.i);
            float d_near = clampf(speed_now * 0.16f + foot_radius, 0.35f, 0.90f);
            float d_stop = clampf(speed_now * 0.34f + foot_radius, 0.65f, 1.50f);
            float align = (moved_vec.i * cosf(going) + moved_vec.j * sinf(going)) / moved_len;
            if (projected_exposed(moved_yaw, d_near)) {
                if (record) record->state|=2048;
                float back = atan2f(-moved_vec.j, -moved_vec.i);
                bool back_safe = ground_toward(back, 0.4f, 0.7f) && ground_toward(back, 0.75f, 0.7f);
                if (align > 0.15f) {
                    move_fwd = 0.0f;
                    move_left = 0.0f;
                    if (back_safe) {
                        float brake = clampf(speed_now * 0.30f, 0.0f, 0.85f);
                        move_fwd = brake * cosf(angle_diff(brain.yaw, back));
                        move_left = brake * sinf(angle_diff(brain.yaw, back));
                    }
                } else if (back_safe) {
                    // Turning along an exposed corner: damp outward carry while keeping safe inward steering.
                    float brake = clampf(speed_now * 0.20f, 0.0f, 0.55f);
                    move_fwd = clampf(move_fwd * 0.65f + brake * cosf(angle_diff(brain.yaw, back)), -1.0f, 1.0f);
                    move_left = clampf(move_left * 0.65f + brake * sinf(angle_diff(brain.yaw, back)), -1.0f, 1.0f);
                } else {
                    move_fwd *= 0.50f;
                    move_left *= 0.50f;
                }
            } else if (d_stop > 0.80f && align > 0.10f && projected_exposed(moved_yaw, d_stop)) {
                if (record) record->state|=4096;
                float scale = dodging ? 0.55f : 0.42f;
                move_fwd *= scale;
                move_left *= scale;
            }
        }
        if (on_ground && off_map) {
            brain.dbg_stop_why = stop_why;
            move_fwd = 0.0f;
            move_left = 0.0f;
            // A neutral stick still lets momentum carry the body over the lip. Brake
            // against actual travel for this tick only if there is footing behind.
            if (check_momentum && (moved_vec.i * cosf(going) + moved_vec.j * sinf(going) > 0.0f ||
                projected_exposed(atan2f(moved_vec.j, moved_vec.i), clampf(speed_now * 0.18f + foot_radius, 0.35f, 0.90f)))) {
                float back = atan2f(-moved_vec.j, -moved_vec.i);
                if (ground_toward(back, 0.4f, 0.7f) && ground_toward(back, 0.75f, 0.7f)) {
                    float brake = clampf(moved_len * 0.30f / dt, 0.0f, 0.85f);
                    move_fwd = brake * cosf(angle_diff(brain.yaw, back));
                    move_left = brake * sinf(angle_diff(brain.yaw, back));
                }
            }
            brain.still_tick = now_tick;
            brain.goal_node = -1;
            brain.hold_on_arrival = false;
            brain.route_tick = 0;
            brain.stuck_escape_ticks = 0;
            brain.fight_spot_node = -1;
            if (running_to_cover)
                brain.has_cover = false;
            if (move_branch == 4)
                brain.approach_route_until_tick = now_tick + 60;
            // On the way up to a spot to fight from: forget about spots for a few seconds, or the same one is picked
            // again and the bot stands at the edge.
            if (move_branch == 3)
                brain.fight_spot_check_tick = now_tick + 150;
            if (brain.dbg_edge < 250)
                brain.dbg_edge++;
            if (now_tick - brain.edge_stop_tick > 30) {
                if (walking_route)
                    motion_delay_crossing(brain, my_pos, now_tick);
                // A leg of a route that leads off the map: the link is suspect. (When the bot is on that leg and going
                // along it. Stopped at an edge on its way across to the leg, it is the short cut that was wrong.)
                if (moving_lane) {
                    defer_lane();
                } else if (brain.route_step_node >= 0 && brain.route_from_node >= 0 &&
                    bot_on_leg(my_pos, brain.route_from_node, brain.route_step_node, 0.8f))
                {
                    const real_point3d &la = g_nav.nodes[brain.route_from_node].pos;
                    const real_point3d &lb = g_nav.nodes[brain.route_step_node].pos;
                    float lx = lb.x - la.x, ly = lb.y - la.y;
                    float ll = sqrtf(lx * lx + ly * ly);
                    if (ll > 0.01f && (lx * cosf(going) + ly * sinf(going)) / ll > 0.5f) {
                        if (route_active)
                            motion_delay_leg(brain.motion, brain.route_from_node, brain.route_step_node, now_tick);
                        nav_strike_edge(brain.route_from_node, brain.route_step_node);
                    }
                }
                tele_event(now_tick, player_absolute_index, "edge", move_branch, brain.mode);
                if (bot_tele_on()) {
                    char line[192];
                    csnzprintf(line, sizeof(line), "botsim G t=%ld p=%ld x=%d y=%d z=%d tx=%d ty=%d tz=%d from=%d step=%d br=%d\n",
                        now_tick, player_absolute_index, (int)(my_pos.x * 100.0f), (int)(my_pos.y * 100.0f),
                        (int)(my_pos.z * 100.0f), (int)(nav_target.x * 100.0f), (int)(nav_target.y * 100.0f),
                        (int)(nav_target.z * 100.0f), brain.route_from_node, brain.route_step_node, move_branch);
                    bot_tele_out(line);
                }
            }
            brain.edge_stop_tick = now_tick;
        }
    } else if (!in_vehicle && on_ground && !on_portal_ride && !brain.leap_kind && !tx_committed &&
        now_tick >= brain.leap_until_tick && !(flags & (1UL << 1))) {
        // Neutral stick still lets inertia carry a bot over a lip (e.g., pausing behind cover or stopping after a dodge).
        float moved_len = sqrtf(moved_vec.i * moved_vec.i + moved_vec.j * moved_vec.j);
        if (moved_len > 0.025f && moved_len < 0.5f && dt > 0.001f) {
            float foot_radius = g_phys.radius > 0.05f ? clampf(g_phys.radius, 0.18f, 0.28f) : 0.22f;
            float d_near = clampf((moved_len / dt) * 0.18f + foot_radius, 0.35f, 0.90f);
            float moved_yaw = atan2f(moved_vec.j, moved_vec.i);
            real_point3d proj = { my_pos.x + cosf(moved_yaw) * d_near, my_pos.y + sinf(moved_yaw) * d_near, my_pos.z };
            bool surf_ok = g_surf.ready && surf_find_support(proj, foot_radius, 0.45f, 0.55f) >= 0;
            if (!surf_ok && drop_toward(moved_yaw, d_near, 3.6f) > 90.0f) {
                float back = atan2f(-moved_vec.j, -moved_vec.i);
                if (ground_toward(back, 0.4f, 0.7f) && ground_toward(back, 0.75f, 0.7f)) {
                    float brake = clampf(moved_len * 0.32f / dt, 0.0f, 0.85f);
                    move_fwd = brake * cosf(angle_diff(brain.yaw, back));
                    move_left = brake * sinf(angle_diff(brain.yaw, back));
                }
            }
        }
    }
    if (now_tick < brain.gandhi_crouch_until_tick && !best_enemy_unit && !in_vehicle)
        flags |= (1UL << 0); // crouch held in the air to clear a ledge
    if (!in_vehicle && motion_tx_want_crouch(bot_slot, now_tick, on_ground))
        flags |= (1UL << 0); // mid-air crouch-tuck for committed hop/climb/gap
    if (retreating && brain.has_cover && brain.cover_crouch && !in_vehicle &&
        vec_dist_2d(my_pos, brain.cover_pos) < 1.35f)
        flags |= (1UL << 0); // crouch behind low-wall / crate cover while recharging shields!
    if (bot_tele_on()) {
        int slot = (int)(now_tick % 26);
        float cy = cosf(brain.yaw), sy = sinf(brain.yaw);
        brain.dbg_tr_x[slot] = (short)(my_pos.x * 100.0f);
        brain.dbg_tr_y[slot] = (short)(my_pos.y * 100.0f);
        brain.dbg_tr_tx[slot] = (short)(nav_target.x * 100.0f);
        brain.dbg_tr_ty[slot] = (short)(nav_target.y * 100.0f);
        brain.dbg_tr_step[slot] = (short)brain.route_step_node;
        brain.dbg_tr_mx[slot] = (signed char)((move_fwd * cy - move_left * sy) * 100.0f);
        brain.dbg_tr_my[slot] = (signed char)((move_fwd * sy + move_left * cy) * 100.0f);
        brain.dbg_tr_br[slot] = (unsigned char)move_branch;
    }

    const float move_yaw_basis = brain.yaw;

    // ---- 6. Firing, Shot-Melee Combos, Cover-Flush Grenades, Equipment, Reload & Pickups ----
    float primary_trigger = 0.0f;

    // Helper check: make sure no teammate is right next to a grenade target before tossing.
    auto grenade_safe_from_allies = [&](const real_point3d &target_pt) -> bool {
        if (!team_game)
            return true;
        c_data_iterator<player_datum> ait;
        ait.begin(players);
        while (ait.next()) {
            player_datum *al = ait.get_datum();
            if (!al || al == me || (al->flags & 2) != 0 || al->unit_index == NONE)
                continue;
            if (is_enemy_player(me, al, team_game))
                continue;
            object_datum *au = (object_datum *)object_try_and_get_unsafe_and_verify_type(al->unit_index, _object_mask_unit);
            if (au && vec_dist(au->position, target_pt) < 3.2f)
                return false;
        }
        return true;
    };
    // How many enemies are standing within a grenade's blast of a spot.
    auto enemies_near = [&](const real_point3d &spot, float radius) -> int {
        int count = 0;
        c_data_iterator<player_datum> eit;
        eit.begin(players);
        while (eit.next()) {
            player_datum *en = eit.get_datum();
            if (!en || en == me || (en->flags & 2) != 0 || en->unit_index == NONE || !is_enemy_player(me, en, team_game))
                continue;
            object_datum *eu = (object_datum *)object_try_and_get_unsafe_and_verify_type(en->unit_index, _object_mask_unit);
            if (eu && vec_dist(eu->position, spot) < radius)
                count++;
        }
        return count;
    };
    // A teammate standing in the line of fire, in front of the enemy or right beside them: nobody shoots through
    // their own side. Checked only on the ticks the bot would otherwise pull the trigger.
    auto ally_in_line_of_fire = [&](float target_dist) -> bool {
        if (!team_game)
            return false;
        float cp = cosf(brain.pitch);
        real_vector3d dir = { cosf(brain.yaw) * cp, sinf(brain.yaw) * cp, sinf(brain.pitch) };
        c_data_iterator<player_datum> ait;
        ait.begin(players);
        while (ait.next()) {
            player_datum *al = ait.get_datum();
            if (!al || al == me || (al->flags & 2) != 0 || al->unit_index == NONE)
                continue;
            if (is_enemy_player(me, al, team_game))
                continue;
            object_datum *au = (object_datum *)object_try_and_get_unsafe_and_verify_type(al->unit_index, _object_mask_unit);
            if (!au)
                continue;
            real_vector3d v = { au->position.x - my_eye.x, au->position.y - my_eye.y, au->position.z + 0.40f - my_eye.z };
            float along = v.i * dir.i + v.j * dir.j + v.k * dir.k;
            if (along < 0.2f || along > target_dist + 0.8f)
                continue;
            float ox = v.i - dir.i * along, oy = v.j - dir.j * along, oz = v.k - dir.k * along;
            if (ox * ox + oy * oy < 0.42f * 0.42f && fabsf(oz) < 0.60f)
                return true;
        }
        return false;
    };

    // What the game says is in reach for this player (a weapon to take, a seat, someone to lunge at): the same
    // reading a person's button presses get.
    player_find_action_context(my_player_index, &action->action_context);

    if (best_enemy_unit) {
        // How far the crosshair is from where the bot is trying to put it. Until the bot has reacted to this
        // enemy it is not aiming at them at all.
        float aim_err = reaction_ready
            ? fabsf(angle_diff(brain.yaw, desired_yaw)) + fabsf(brain.pitch - desired_pitch)
            : 9.0f;

        // Melee / Sword lunge / Hammer swing / Back-smack / Classic Halo 3 Shot-Melee Beatdown!
        bool back_smack_ready = (!in_vehicle && best_threat.vehicle == NONE && best_threat.facing < -0.50f &&
            best_enemy_dist < 1.35f && aim_err < 0.45f);
        if (melee_sense) {
            // By a player's rules. The lunge is the game's to give: it carries a player onto someone within about
            // a world unit and roughly in front (further for Sword/Hammer), and the bot gets it on those terms or
            // swings at the air. What the bot decides is when to press, the way a person does: on its own reading
            // of the distance, a little long or short each time someone comes close, and a moment after seeing
            // them inside it, not on the tick they cross the line.
            if (brain.melee_judge <= 0.0f)
                brain.melee_judge = 1.0f;
            float base_strike = holding_melee_only
                ? (wep_use.melee_lunge > 1.0f ? wep_use.melee_lunge : 1.75f)
                : (back_smack_ready ? 1.35f : 1.08f);
            float strike = base_strike * brain.melee_judge;
            // Sword lunge-range discipline: wait for genuine lunge range (or game's own melee target lock).
            if (blade_sense) {
                // The crosshair goes red when the lunge is on, and that is what a player swings on: a swing from
                // further off is a swing at the air, and whoever it was meant for walks in and answers it. Without
                // the red, only at arm's length, where the blade reaches anyway.
                strike = (action->action_context.melee_target_unit == best_enemy_unit_index)
                    ? best_enemy_dist + 0.1f : 1.05f * brain.melee_judge;
            } else if (holding_melee_only && wep_use.melee_class == _bot_melee_sword &&
                action->action_context.melee_target_unit == best_enemy_unit_index && best_enemy_dist < 2.6f)
            {
                strike = best_enemy_dist + 0.1f;
            }
            bool gun_out = (primary_empty || needs_reload);
            // A hit that kills (back-smack, or their shield mostly gone), a gun with nothing in it, or arm's length.
            // (With the flag, the bomb or the ball in its hands, a swing is all it has.)
            bool want = holding_melee_only || back_smack_ready || gun_out || carried != 0 ||
                best_enemy_unit->object.shield_vitality <= 0.40f || best_enemy_dist < 0.75f;
            if (want && best_enemy_dist < strike && aim_err < 0.42f) {
                if (brain.melee_since_tick == 0) {
                    brain.melee_since_tick = now_tick;
                    // (Closing on someone with a sword, a player is already pulling the trigger again and again:
                    // the swing comes on the next pull after the game allows it, not a full reaction time later, and
                    // not on the very tick either.)
                    brain.melee_press_tick = now_tick + (back_smack_ready ? 1
                        : blade_sense ? 2 + (long)(bot_rand() % 5u)
                        : bot_react_ticks(player_absolute_index, brain.skill_tier, _bot_react_melee,
                            skill.reaction_ticks / 2 + (long)(bot_rand() % 5u), now_tick));
                }
                brain.melee_seen_tick = now_tick;
                if (blade_sense && now_tick >= brain.melee_press_tick && now_tick < brain.melee_cooldown_tick) {
                    // Still pulling it while the last swing recovers, as people do, so the next one starts the moment
                    // the sword is ready.
                    flags |= (1UL << 6);
                    primary_trigger = 1.0f;
                    brain.melee_press_tick = now_tick + 3 + (long)(bot_rand() % 3u);
                } else if (now_tick >= brain.melee_press_tick && now_tick >= brain.melee_cooldown_tick) {
                    if (holding_melee_only) {
                        flags |= (1UL << 6);
                        primary_trigger = 1.0f;
                        long cd = (wep_use.melee_class == _bot_melee_hammer) ? 24 : 15;
                        brain.melee_cooldown_tick = now_tick + cd + (long)(bot_rand() % 6u);
                    } else {
                        flags |= (1UL << 5);
                        brain.melee_cooldown_tick = now_tick + 22 + (long)(bot_rand() % 8u);
                    }
                    brain.melee_press_tick = blade_sense ? now_tick + 3 + (long)(bot_rand() % 3u)
                        : brain.melee_cooldown_tick + (long)(bot_rand() % 4u);
                    tele_event(now_tick, player_absolute_index, "melee", (long)(best_enemy_dist * 100.0f),
                        back_smack_ready ? 3 : (action->action_context.melee_target_unit == best_enemy_unit_index ? 1 : 2));
                }
            } else if (brain.melee_since_tick != 0 && now_tick - brain.melee_seen_tick > 15) {
                // They got away, or it is over: the next time is judged afresh. The better the player, the
                // nearer the mark.
                brain.melee_since_tick = 0;
                brain.melee_judge = 1.0f + bot_rand_signed() * (0.20f - 0.03f * (float)brain.skill_tier);
            }
        } else if (holding_melee_only && best_enemy_dist < (wep_use.melee_lunge > 1.0f ? wep_use.melee_lunge : 1.65f) && aim_err < 0.45f) {
            if (now_tick >= brain.melee_cooldown_tick) {
                flags |= (1UL << 6); // Right-trigger melee / sword lunge
                primary_trigger = 1.0f;
                brain.melee_cooldown_tick = now_tick + 13;
            }
        } else if ((best_enemy_dist < skill.melee_range || back_smack_ready) && aim_err < 0.42f &&
                   (back_smack_ready || best_enemy_unit->object.shield_vitality <= 0.55f || best_enemy_dist < 0.80f))
        {
            if (now_tick >= brain.melee_cooldown_tick) {
                flags |= (1UL << 5); // Crisp Halo 3 beatdown / back-smack finish!
                brain.melee_cooldown_tick = now_tick + 20;
                tele_event(now_tick, player_absolute_index, "melee", (long)(best_enemy_dist * 100.0f), back_smack_ready ? 3 : 0);
            }
        }

        // Pull the trigger once the crosshair is about on the target as the bot sees it: a cone the size of a
        // player at that distance (wide up close, narrow far away), a little looser for the weaker tiers. The
        // misses come from the bot's read of the target being behind, not from firing wildly.
        float fire_cone = clampf(0.30f / (best_enemy_dist > 0.5f ? best_enemy_dist : 0.5f), 0.022f, 0.30f) *
            (1.25f - 0.08f * (float)brain.skill_tier);
        // Is a shot from here worth taking? Inside the weapon's full range, always. Toward the edge of an
        // automatic's range, in bursts, shorter and further apart the further off. Past its range, no: the bot
        // closes in, changes weapon or throws something instead. The exception is someone a shot or two from
        // dead and not much further off than that: worth a try.
        bool shot_worth = true;
        if (weapon_sense && !holding_melee_only && wep_use.valid) {
            bool finishing = (best_enemy_unit->object.shield_vitality <= 0.25f);
            if (best_enemy_dist > wep_use.reach) {
                shot_worth = finishing && best_enemy_dist < wep_use.reach * 1.5f;
            } else if (best_enemy_dist > wep_use.full && wep_use.automatic && !finishing) {
                if (now_tick >= brain.fire_pause_until_tick) {
                    float duty = bot_weapon_effect(wep_use, best_enemy_dist);
                    long burst = 10 + (long)(bot_rand() % 10u);
                    long pause = (long)((float)burst * (1.0f - duty) / duty * (0.7f + 0.6f * bot_rand_float()));
                    brain.fire_burst_until_tick = now_tick + burst;
                    brain.fire_pause_until_tick = now_tick + burst + pause;
                }
                shot_worth = (now_tick < brain.fire_burst_until_tick);
            } else if (best_enemy_dist > wep_use.full * 1.2f && !wep_use.automatic && !wep_use.explosive && !finishing &&
                       !wep_use.headshot_through_shields && wep_use.reach < 8.0f && wep_use.shots_a_second < 2.5f)
            {
                // A shotgun or a mauler in the far half of its range: a shell a second that takes a sliver off,
                // and tells them it is coming. A player keeps it until it is close enough to count.
                shot_worth = false;
            }
        }
        // Self-damage, doorframe, and friendly-splash guard for explosive weapons (Rocket Launcher, Brute Shot, Fuel Rod).
        bool explosive_unsafe = false;
        if (wep_use.explosive && !holding_melee_only) {
            float safe_d = clampf(wep_use.splash_radius * 1.15f + 0.7f, 2.6f, 5.2f);
            bool desperate = (cur_shield <= 0.05f && cur_body <= 0.35f && (other_wslot < 0 || !other_has_shots || other_use.explosive));
            if (best_enemy_dist < safe_d && !desperate)
                explosive_unsafe = true;
            if (!explosive_unsafe) {
                float cp_r = cosf(brain.pitch);
                float wall_d = clampf(wep_use.splash_radius * 0.95f, 1.8f, 3.6f);
                if (wall_d > best_enemy_dist - 0.35f)
                    wall_d = best_enemy_dist - 0.35f;
                if (wall_d > 0.4f) {
                    real_vector3d exp_ray = { cosf(brain.yaw) * cp_r * wall_d, sinf(brain.yaw) * cp_r * wall_d, sinf(brain.pitch) * wall_d };
                    if (bot_ray_solid(my_eye, exp_ray, me->unit_index, 0))
                        explosive_unsafe = true;
                }
            }
            if (!explosive_unsafe && !grenade_safe_from_allies(enemy_pos))
                explosive_unsafe = true;
        }
        // Closing quietly behind an unaware enemy for an instant back-smack: hold fire for the final step!
        bool stealth_backsmack = (!in_vehicle && best_threat.vehicle == NONE && best_threat.facing < -0.50f &&
            best_enemy_dist < 2.1f && (now_tick - brain.last_damage_tick) > 30 && !wep_use.headshot_through_shields);
        // (How far off fights are on this map: what to have in hand between them.)
        {
            float d = clampf(best_enemy_dist, 1.0f, 40.0f);
            brain.usual_fight_dist = (brain.usual_fight_dist <= 0.0f) ? d
                : brain.usual_fight_dist + (d - brain.usual_fight_dist) * 0.004f;
        }
        // Trigger control (weapon-aware: continuous hold for Spartan Laser & autos, charge-and-release for
        // Plasma Pistol EMP noob-combo, crisp latch cycling for BR/Sniper/Carbine/Magnum/Shotgun/Rocket).
        // (Not with the flag, the bomb or the ball in its hands: the trigger lets go of it.)
        if (reaction_ready && !holding_melee_only && !carried && !primary_empty && !needs_reload && !explosive_unsafe &&
            !stealth_backsmack && shot_worth)
        {
            char trig_state = primary_weapon ? primary_weapon->triggers[0].state : 0;
            bool ally_blocked = ally_in_line_of_fire(best_enemy_dist);

            if (wep_use.charge_kind == _bot_charge_auto_fire) {
                // Spartan Laser: hold continuously from charge start through full beam release!
                if (trig_state == 1) {
                    float cfrac = weapon_trigger_get_charged_fraction(primary_weapon_index, 0);
                    float max_err = (cfrac > 0.78f) ? (fire_cone * 2.0f + 0.06f) : 0.48f;
                    if (aim_err < max_err && !(cfrac > 0.72f && ally_blocked) && weapon_heat < 0.96f) {
                        primary_trigger = 1.0f;
                        flags |= (1UL << 18);
                    }
                } else if (trig_state == 0 && aim_err < fire_cone * 2.5f + 0.10f && !ally_blocked && weapon_heat < 0.88f) {
                    primary_trigger = 1.0f;
                    flags |= (1UL << 18);
                    brain.charge_start_tick = now_tick;
                }
            } else if (wep_use.charge_kind == _bot_charge_release) {
                // Plasma Pistol: hold to overcharge vs shielded foes / vehicles, release once charged & aimed!
                bool want_overcharge = ((best_enemy_unit->object.shield_vitality > 0.25f || best_threat.vehicle != NONE) &&
                    best_enemy_dist >= 1.8f && best_enemy_dist <= 15.0f && weapon_age < 0.85f && weapon_heat < 0.82f);
                if (trig_state == 2) {
                    // Fully charged! Release trigger cleanly to fire tracking EMP bolt once crosshair is on target.
                    bool on_target = (aim_err < fire_cone * 2.4f + 0.09f && !ally_blocked);
                    bool held_too_long = (now_tick - brain.charge_start_tick > 90);
                    if (on_target || held_too_long) {
                        primary_trigger = 0.0f;
                        brain.pp_overcharge_fired_tick = now_tick;
                    } else {
                        primary_trigger = 1.0f;
                        flags |= (1UL << 18);
                    }
                } else if (trig_state == 1) {
                    // Currently charging: keep holding continuously until state 2!
                    if (weapon_heat < 0.92f) {
                        primary_trigger = 1.0f;
                        flags |= (1UL << 18);
                    }
                } else if (want_overcharge && aim_err < fire_cone * 3.0f + 0.16f) {
                    primary_trigger = 1.0f;
                    flags |= (1UL << 18);
                    brain.charge_start_tick = now_tick;
                } else if (aim_err < fire_cone && !ally_blocked && weapon_heat < 0.85f) {
                    // Tap-fire primary bolt on unshielded targets (brief 1-on/2-off pulse avoids starting charge).
                    brain.burst_tick++;
                    if ((brain.burst_tick % 3) == 0) {
                        primary_trigger = 1.0f;
                        flags |= (1UL << 18);
                    }
                }
            } else if (weapon_heat < 0.88f && aim_err < fire_cone && !ally_blocked) {
                if (wep_use.automatic) {
                    // True automatic weapon (AR, SMG, PR, Spiker, Sentinel Beam): hold trigger smoothly!
                    primary_trigger = 1.0f;
                    flags |= (1UL << 18);
                } else {
                    // Semi-auto / burst latch weapon (BR, Carbine, Sniper, Magnum, Shotgun, Rocket):
                    // pull cleanly whenever trigger latch bit 0 is ready, release for 1 tick to reset latch!
                    bool trig_ready = (!primary_weapon || (primary_weapon->triggers[0].flags & 1) != 0);
                    if (trig_ready) {
                        primary_trigger = 1.0f;
                        flags |= (1UL << 18);
                    }
                }
            }
        }

        // Scope in at long range with zoomable weapons (including 2nd zoom level on Sniper / Beam Rifle!)
        // when not taking heavy fire.
        if (best_enemy_dist > (weapon_sense ? wep_use.unscoped_reach : 8.0f) && !took_damage && can_zoom_wep && scoped_wep) {
            short z1 = unit_rotate_zoom_level(me->unit_index, -1);
            if (z1 >= 0) {
                desired_zoom = z1;
                if (wep_use.zoom_levels >= 2) {
                    float z2_thresh = clampf(wep_use.unscoped_reach * wep_use.zoom_min * 0.72f, 20.0f, 34.0f);
                    if (best_enemy_dist > z2_thresh) {
                        short z2 = unit_rotate_zoom_level(me->unit_index, z1);
                        if (z2 >= 0)
                            desired_zoom = z2;
                    }
                }
            }
        }

        // Purposeful, tag-classified combat grenades with ballistic throw arcs!
        // Frag: bounce at feet / clusters / retreat. Plasma & Spike: stick enemies & vehicles. Firebomb: instant AoE.
        if (has_grenade && now_tick >= brain.grenade_cooldown_tick &&
            best_enemy_dist > 2.4f && best_enemy_dist < 13.5f && aim_err < 0.30f &&
            grenade_safe_from_allies(enemy_pos))
        {
            float chance = skill.grenade_chance * (enemies_visible_count >= 2 ? 0.14f : 0.055f);
            bool covering = (brain.cover_nade_pending && retreating && now_tick - brain.retreat_started_tick <= 45 &&
                best_enemy_dist < 8.5f);
            int why = 0;
            real_point3d land = enemy_pos;
            float throw_dist = best_enemy_dist;
            bool anti_veh_stick = (best_threat.vehicle != NONE && nade_info.sticky && best_enemy_dist < 10.5f);
            if (covering) {
                chance = skill.grenade_chance * (grenade_sense ? 0.25f : 0.5f);
                why = 3;
                if (grenade_sense) {
                    const real_vector3d &ev = enemy_vel;
                    float ahead = clampf(best_enemy_dist / nade_info.speed, 0.35f, 1.0f);
                    land.x += ev.i * ahead;
                    land.y += ev.j * ahead;
                    throw_dist = vec_dist(my_pos, land);
                    if (throw_dist < 2.6f)
                        chance = 0.0f;
                }
            } else if (anti_veh_stick) {
                // Iconic Halo 3 anti-vehicle Plasma/Spike stick!
                chance = skill.grenade_chance * 0.18f;
                why = 6;
                float ahead = clampf(best_enemy_dist / nade_info.speed, 0.15f, 0.85f);
                land.x += enemy_vel.i * ahead;
                land.y += enemy_vel.j * ahead;
                land.z += 0.45f;
                throw_dist = vec_dist(my_pos, land);
            } else if (grenade_sense) {
                const real_vector3d &ev = enemy_vel;
                const real_point3d &ep = enemy_pos;
                float inv = 1.0f / (best_enemy_dist > 0.5f ? best_enemy_dist : 0.5f);
                float closing = (ev.i * (my_pos.x - ep.x) + ev.j * (my_pos.y - ep.y)) * inv;
                bool gun_empty = (primary_empty || needs_reload);
                bool gun_good = (!gun_empty && wep_use.valid && best_enemy_dist <= wep_use.full);
                chance = 0.0f;
                if (enemies_visible_count >= 2 && enemies_near(ep, nade_info.radius) >= 2) {
                    chance = skill.grenade_chance * (nade_info.impact_detonate ? 0.20f : 0.14f);
                    why = 2;
                } else if (gun_empty) {
                    chance = skill.grenade_chance * 0.20f;
                    why = 4;
                } else if (nade_info.sticky && best_enemy_dist >= 2.8f && best_enemy_dist <= 7.5f &&
                           best_enemy_unit->object.shield_vitality > 0.50f && closing < 1.5f)
                {
                    // Mid-close direct Plasma/Spike stick opportunity!
                    chance = skill.grenade_chance * 0.055f;
                    why = 7;
                } else if (!gun_good && best_enemy_dist > 4.0f) {
                    chance = skill.grenade_chance * 0.045f;
                    why = 5;
                }
                if (!nade_info.sticky && !nade_info.impact_detonate && closing > 1.2f && best_enemy_dist < 8.5f)
                    chance = 0.0f;
                float ahead = clampf(best_enemy_dist / nade_info.speed, 0.20f, 0.95f) * (nade_info.sticky ? 0.85f : 1.0f);
                land.x += ev.i * ahead;
                land.y += ev.j * ahead;
                if (nade_info.sticky) {
                    land.z += 0.42f; // aim chest for a clean stick
                } else if (nade_info.kind == _bot_nade_frag) {
                    // Bounce Frag slightly in front of enemy feet so it pops right on them!
                    float ldx = land.x - my_pos.x, ldy = land.y - my_pos.y;
                    float ld = sqrtf(ldx * ldx + ldy * ldy);
                    if (ld > 2.5f) {
                        float pull = clampf(ld * 0.16f, 0.7f, 1.4f);
                        land.x -= ldx / ld * pull;
                        land.y -= ldy / ld * pull;
                    }
                    land.z += 0.05f;
                } else {
                    land.z += 0.06f; // Firebomb directly at feet for instant splash
                }
                throw_dist = vec_dist(my_pos, land);
                if (throw_dist < 2.6f || throw_dist > 13.5f)
                    chance = 0.0f;
            }
            if (chance > 0.0f && bot_rand_float() < chance) {
                // If we just switched grenade slot, give the unit 2 ticks to finish switching before throwing.
                if (my_unit->unit.current_grenade_index != desired_grenade && now_tick < brain.nade_switch_wait_tick) {
                    // wait for slot switch
                } else if (my_unit->unit.current_grenade_index != desired_grenade) {
                    brain.nade_switch_wait_tick = now_tick + 3;
                } else {
                    float gy = brain.yaw, gp = brain.pitch;
                    if (bot_solve_grenade_arc(nade_info, my_eye, land, &gy, &gp, 0)) {
                        real_vector3d throw_check = { cosf(gy) * 1.3f, sinf(gy) * 1.3f, sinf(gp) * 0.6f };
                        if (!bot_ray_solid(my_eye, throw_check, me->unit_index, 0)) {
                            brain.cover_nade_pending = false;
                            brain.yaw = gy;
                            brain.pitch = gp;
                            flags |= (1UL << 28); // Throw grenade (event 56)
                            brain.grenade_cooldown_tick = now_tick + (grenade_sense ? 105 : 65);
                            tele_event(now_tick, player_absolute_index, "nade", why * 10 + nade_info.kind, (long)(best_enemy_dist * 100.0f));
                        }
                    }
                }
            }
        }
    } else if (wants_cover_flush) {
        // Flush enemy hiding behind cover or around a corner with a ballistic grenade throw!
        float aim_err = fabsf(angle_diff(brain.yaw, desired_yaw)) + fabsf(brain.pitch - desired_pitch);
        if (aim_err < 0.24f && grenade_safe_from_allies(brain.last_known_enemy_pos)) {
            if (my_unit->unit.current_grenade_index != desired_grenade && now_tick < brain.nade_switch_wait_tick) {
                // wait for slot switch
            } else if (my_unit->unit.current_grenade_index != desired_grenade) {
                brain.nade_switch_wait_tick = now_tick + 3;
            } else {
                real_vector3d throw_check = { cosf(brain.yaw) * 1.3f, sinf(brain.yaw) * 1.3f, sinf(brain.pitch) * 0.5f + 0.1f };
                if (!bot_ray_solid(my_eye, throw_check, me->unit_index, 0)) {
                    flags |= (1UL << 28); // Flush grenade!
                    brain.grenade_cooldown_tick = now_tick + 70;
                    brain.flushed_last_known = true;
                    tele_event(now_tick, player_absolute_index, "nade", (flush_arc_ok ? 10 : 0) + nade_info.kind, (long)(last_known_dist * 100.0f));
                }
            }
        }
    }

    // Systematized, tag-classified equipment deployment (Bubble Shield, Regenerator, Power Drain, Trip Mine,
    // Radar Jammer, Flare, Grav Lift, Deployable Cover) — evaluated both in and out of direct LOS!
    if (my_unit->unit.equipment_object_index != NONE && !in_vehicle && now_tick >= brain.equip_cooldown_tick) {
        const object_datum *eq_obj = (const object_datum *)object_try_and_get_unsafe_and_verify_type(
            my_unit->unit.equipment_object_index, _object_mask_equipment);
        if (eq_obj) {
            s_bot_equip_info eq_info = bot_classify_equipment(eq_obj->definition_index);
            if (bot_tele_on()) {
                static long eq_logged[32];
                static int eq_logged_count;
                bool eq_seen = false;
                for (int i = 0; i < eq_logged_count && !eq_seen; i++)
                    eq_seen = (eq_logged[i] == eq_obj->definition_index);
                if (!eq_seen && eq_logged_count < 32) {
                    eq_logged[eq_logged_count++] = eq_obj->definition_index;
                    const s_equipment_definition *ed_log = (const s_equipment_definition *)tag_get(0, eq_obj->definition_index);
                    unsigned int tmask = 0;
                    if (ed_log) {
                        for (int ti = 0; ti < k_equipment_type_count; ti++)
                            if (ed_log->equipment_types[ti].count > 0) tmask |= (1u << ti);
                    }
                    char line[256];
                    csnzprintf(line, sizeof(line), "botsim EQ def=%ld kind=%d pwr=%d off=%d r=%d td=%d aif=%d tm=%x\n",
                        eq_obj->definition_index & 0xFFFF, eq_info.kind, eq_info.is_powerup ? 1 : 0,
                        eq_info.offensive_throw ? 1 : 0, (int)(eq_info.radius * 100.0f),
                        (int)(eq_info.throw_dist * 100.0f), ed_log ? (int)ed_log->ai_flags : -1, tmask);
                    bot_tele_out(line);
                }
            }
            s_bot_equip_ctx ec;
            memset(&ec, 0, sizeof(ec));
            ec.now_tick = now_tick;
            ec.my_pos = my_pos;
            ec.my_eye = my_eye;
            ec.cur_shield = cur_shield;
            ec.cur_body = cur_body;
            ec.has_enemy = (best_enemy_unit != 0);
            ec.enemy_pos = enemy_pos;
            ec.enemy_dist = best_enemy_dist;
            ec.enemy_shield = best_enemy_unit ? best_enemy_unit->object.shield_vitality : 1.0f;
            ec.enemy_in_vehicle = (best_enemy_unit != 0 && best_threat.vehicle != NONE);
            ec.enemy_melee_only = (enemy_wep_use.valid && enemy_wep_use.melee_only);
            ec.enemy_explosive = (enemy_wep_use.valid && enemy_wep_use.explosive);
            ec.enemies_visible = enemies_visible_count;
            ec.enemies_clustered = best_enemy_unit ? enemies_near(enemy_pos, eq_info.radius) : 0;
            ec.dodging_hazard = dodging;
            ec.retreating = retreating;
            ec.recently_hit = (now_tick - brain.last_damage_tick <= 25);
            ec.in_objective_area = task_inside;
            ec.carrying_objective = (carried != 0);
            ec.has_radar_contact = (brain.radar_player != NONE);
            ec.radar_dist = (brain.radar_player != NONE) ? vec_dist_2d(my_pos, brain.radar_pos) : 999.0f;
            ec.has_nav_target = has_nav_target;
            ec.nav_target = nav_target;
            ec.ignore_unit = me->unit_index;

            float eq_yaw = brain.yaw, eq_pitch = brain.pitch;
            bool adjust_aim = false;
            if (bot_eval_equipment_use(eq_info, ec, &eq_yaw, &eq_pitch, &adjust_aim)) {
                if (adjust_aim) {
                    brain.yaw = eq_yaw;
                    brain.pitch = eq_pitch;
                }
                flags |= (1UL << 4);
                brain.equip_cooldown_tick = now_tick + 35;
                tele_event(now_tick, player_absolute_index, "equip", eq_info.kind, (long)(cur_shield * 100.0f));
            }
        }
    }

    // A gun gone dry is answered a reaction time later, not on the tick (mp_bots_reflex.inl).
    bool dry = (needs_reload || primary_empty);
    if (!dry) {
        brain.empty_since_tick = 0;
    } else if (brain.empty_since_tick == 0) {
        brain.empty_since_tick = now_tick;
        brain.empty_ready_tick = now_tick + bot_react_ticks(player_absolute_index, brain.skill_tier, _bot_react_empty,
            0, now_tick);
    }
    const bool dry_seen = (!dry || now_tick >= brain.empty_ready_tick);

    // Reload when mag is empty (or low while out of combat).
    if ((needs_reload || (low_mag && !best_enemy_unit)) && dry_seen && now_tick >= brain.reload_cooldown_tick) {
        button_flags |= (1 << 2); // Tap reload
        flags |= (1UL << 29);
        brain.reload_cooldown_tick = now_tick + 55;
    }

    // Swap to secondary weapon if primary is completely empty (or needs reload mid-close-fight),
    // OR for Halo 3 noob-combo (Plasma Pistol overcharge -> headshot weapon), explosive point-blank safety,
    // or anti-vehicle EMP Plasma Pistol swap!
    bool swap_now = (primary_empty || (needs_reload && best_enemy_unit && best_enemy_dist < 4.5f));
    if (carried)
        swap_now = false; // (changing weapon would drop what it is carrying)
    long swap_rest = 45;
    if (weapon_sense && !swap_now && !carried && other_wslot >= 0 && other_has_shots && !in_vehicle && wep_use.valid && !wep_use.support) {
        bool noob_combo_finish = (wep_use.charge_kind == _bot_charge_release && other_use.headshot_capable && best_enemy_unit &&
            ((now_tick - brain.pp_overcharge_fired_tick >= 2 && now_tick - brain.pp_overcharge_fired_tick <= 25) ||
             best_enemy_unit->object.shield_vitality <= 0.15f));
        bool explosive_too_close = (wep_use.explosive && !other_use.explosive && best_enemy_unit &&
            best_enemy_dist < clampf(wep_use.splash_radius * 1.15f + 0.7f, 2.6f, 5.2f));
        bool anti_veh_emp = (other_use.charge_kind == _bot_charge_release && !wep_use.explosive &&
            wep_use.charge_kind != _bot_charge_auto_fire && best_enemy_unit && best_threat.vehicle != NONE &&
            best_enemy_dist < 14.0f);
        if (noob_combo_finish) {
            swap_now = true;
            swap_rest = 35;
        } else if (explosive_too_close) {
            swap_now = true;
            swap_rest = 45;
        } else if (anti_veh_emp) {
            swap_now = true;
            swap_rest = 60;
        } else if (want_pickup && !brain.pickup_is_equip && carried_count >= 2 && !best_enemy_unit) {
            // About to trade one in for something better: the worse of the two is the one that goes.
            swap_now = (other_value < held_value && vec_dist_2d(my_pos, pickup_pos) < 4.0f);
            swap_rest = 90;
        } else {
            // Whichever of the two does more at this distance: in a fight, how far off the enemy is; between
            // fights, how far off they have been on this map. Changing takes a second of not firing, so in a
            // fight only for a clear gain and not in someone's face.
            float d = best_enemy_unit ? best_enemy_dist : (brain.usual_fight_dist > 0.0f ? brain.usual_fight_dist : 7.0f);
            float mine = bot_weapon_effect(wep_use, d) * wep_use.power;
            float theirs = bot_weapon_effect(other_use, d) * other_use.power;
            swap_now = (theirs > mine * (best_enemy_unit ? 1.6f : 1.25f) &&
                (!best_enemy_unit || best_enemy_dist > 3.0f || mine < 0.1f));
            swap_rest = 90;
        }
    }
    if (swap_now && dry_seen && now_tick >= brain.swap_cooldown_tick) {
        short next_w = (weapon_sense && other_wslot >= 0) ? other_wslot
            : unit_weapon_next_index(me->unit_index, -1, cur_wslot, 1);
        if (next_w >= 0 && next_w != cur_wslot) {
            desired_weapons.weapon_indices[0] = (signed char)next_w;
            desired_weapons.weapon_indices[1] = -1;
            brain.swap_cooldown_tick = now_tick + swap_rest;
            if (swap_rest == 90)
                tele_event(now_tick, player_absolute_index, "swap",
                    (long)((best_enemy_unit ? best_enemy_dist : brain.usual_fight_dist) * 100.0f), other_def_index & 0xFFFF);
        }
    }

    // In a vehicle: get out. Bots do not know how to drive or crew one, and a bot left sitting in a seat does
    // nothing for the rest of the match. (The press is repeated until it is out.)
    if (in_vehicle && (now_tick % 15) == 0)
        button_flags |= (1 << 1);

    // (Without melee sense: a lunge at whoever the bot is fighting, whatever the game made of the distance.)
    if (!melee_sense && (flags & ((1UL << 5) | (1UL << 6))) != 0 && best_enemy_unit_index != NONE &&
        action->action_context.melee_target_unit == NONE)
    {
        action->action_context.melee_target_unit = best_enemy_unit_index;
    }
    // The action prompt in reach. A person reads it before pressing: nothing is pressed for it until the bot has
    // had a reaction time to take it in (mp_bots_reflex.inl).
    const long prompt_key = (action->action_context.interaction.object_index == NONE) ? NONE
        : (long)((unsigned long)action->action_context.interaction.object_index * 31u +
            (unsigned long)action->action_context.interaction.type * 8u +
            (unsigned long)(action->action_context.interaction.seat_index & 7));
    const bool prompt_seen = bot_prompt_ready(player_absolute_index, brain.skill_tier, brain.prompt, prompt_key,
        action->action_context.interaction.type == 8 ? _bot_react_board : _bot_react_prompt, now_tick);

    // (Only when what the action button would do is take a weapon or deployable equipment: next to a vehicle it would climb in.)
    // (And, trading a weapon in, only once the worse of the two is the one in hand.)
    if (want_pickup && !in_vehicle && action->action_context.interaction.object_index != NONE && prompt_seen &&
        now_tick >= brain.pickup_cooldown_tick)
    {
        int my_side_p = g_obj_players[player_absolute_index & 15].side;
        if (brain.pickup_is_equip) {
            const object_datum *eqo = (const object_datum *)object_try_and_get_unsafe_and_verify_type(
                action->action_context.interaction.object_index, _object_mask_equipment);
            if (!brain.pickup_is_powerup && my_unit->unit.equipment_object_index == NONE && eqo)
            {
                button_flags |= (1 << 1); // Hold Action to pick up deployable equipment
                brain.pickup_cooldown_tick = now_tick + 60;
                bot_control_note_pickup(my_side_p, eqo->position, eqo->definition_index, now_tick);
            }
        } else {
            const object_datum *wpo = (const object_datum *)object_try_and_get_unsafe_and_verify_type(
                action->action_context.interaction.object_index, _object_mask_weapon);
            if ((!weapon_sense || carried_count < 2 || primary_empty || held_value <= other_value) && wpo)
            {
                button_flags |= (1 << 1); // Hold Action to swap/pick up nearby weapon
                brain.pickup_cooldown_tick = now_tick + 60;
                bot_control_note_pickup(my_side_p, wpo->position, wpo->definition_index, now_tick);
            }
        }
    }

    if (bot_tele_on() && task.kind == _bot_task_take && task_dist < 2.5f && (now_tick % 15) == 0)
        tele_event(now_tick, player_absolute_index, "near", (long)action->action_context.interaction.type,
            (long)(task_dist * 100.0f));
    // The flag, the bomb or the ball, within reach: take it (immediate 1-tick re-grab for our own juggled flag!).
    bool juggle_regrab = (now_tick < brain.juggle_regrab_until && task.weight >= 3);
    if (task.kind == _bot_task_take && !in_vehicle && action->action_context.interaction.type == 9 &&
        action->action_context.interaction.object_index == task.object_index &&
        (juggle_regrab || (prompt_seen && now_tick >= brain.pickup_cooldown_tick)))
    {
        button_flags |= (1 << 1);
        brain.pickup_cooldown_tick = now_tick + (juggle_regrab ? 4 : 20);
        if (juggle_regrab)
            brain.juggle_regrab_until = 0;
        tele_event(now_tick, player_absolute_index, "take", task.weight, 0);
    }

    // The seat it came for, within reach: get in. (Types 4 and 5 are seats to get into, 8 one to board.)
    if (task.kind == _bot_task_board && !in_vehicle &&
        (action->action_context.interaction.type == 4 || action->action_context.interaction.type == 5) &&
        action->action_context.interaction.object_index == task.object_index &&
        (int)action->action_context.interaction.seat_index == task.key && prompt_seen &&
        now_tick >= brain.pickup_cooldown_tick)
    {
        button_flags |= (1 << 1);
        brain.pickup_cooldown_tick = now_tick + 10;
    }
    // A vehicle on its roof, within reach: turn it over (a press of the action button, not a hold).
    if (vehicles_on && !in_vehicle && action->action_context.interaction.type == 10 && !best_enemy_unit && prompt_seen &&
        ((now_tick >> 1) & 1) != 0)
    {
        button_flags |= (1 << 0) | (1 << 2);
    }
    // An enemy's vehicle slow enough and close enough to board: board it.
    if (vehicles_on && !in_vehicle && !carried && action->action_context.interaction.type == 8 && prompt_seen &&
        now_tick >= brain.pickup_cooldown_tick)
    {
        button_flags |= (1 << 1);
        brain.pickup_cooldown_tick = now_tick + 10;
        tele_event(now_tick, player_absolute_index, "vboard", 0, 0);
    }

    // Carrying the flag, the bomb or the ball: normally block trigger/grenade drops, EXCEPT when Halo 3
    // Objective Craft intentionally triggers a CTF Flag Juggle or an Oddball Drop-to-Fight!
    if (carried) {
        bool want_drop_carried = false;
        if (!spawn_exit && !in_vehicle && g_game.engine == _game_engine_ctf && task.kind == _bot_task_carry) {
            bool juggle_jump = false, juggle_drop = false;
            bool enemy_close_j = (best_enemy_unit != 0 && best_enemy_dist < 14.0f);
            bot_ctf_juggle_tick(brain, player_absolute_index, now_tick, me->unit_index, my_pos, task.pos,
                on_ground, in_vehicle, enemy_close_j, recently_hit, &juggle_jump, &juggle_drop);
            if (juggle_jump) {
                do_jump(_bot_jump_evade, 15);
                if ((flags & (1UL << 1)) == 0)
                    brain.juggle_drop_tick = 0; // jump was rejected by cliff safety: cancel drop!
            }
            if (juggle_drop)
                want_drop_carried = true;
        } else if (!in_vehicle && g_game.engine == _game_engine_oddball && best_enemy_unit != 0) {
            int my_side_ob = g_obj_players[player_absolute_index & 15].side;
            bool mate_closer = false;
            for (int mp = 0; mp < 16; mp++) {
                if (mp == player_absolute_index || !g_obj_players[mp].present || !g_obj_players[mp].alive ||
                    g_obj_players[mp].side != my_side_ob)
                    continue;
                if (vec_dist(g_obj_players[mp].pos, enemy_pos) + 1.5f < best_enemy_dist) {
                    mate_closer = true;
                    break;
                }
            }
            if (bot_oddball_should_drop(brain, player_absolute_index, now_tick, my_side_ob, true, best_enemy_dist,
                    (other_wslot >= 0 && other_has_shots), cur_shield, recently_hit, mate_closer))
            {
                want_drop_carried = true;
            }
        }
        if (want_drop_carried) {
            flags &= ~(1UL << 28);
            flags |= (1UL << 18); // triggers player_try_to_drop_weapon cleanly
            primary_trigger = 1.0f;
        } else {
            flags &= ~((1UL << 18) | (1UL << 28));
            if ((flags & (1UL << 6)) == 0)
                primary_trigger = 0.0f;
        }
    }

    // Clamp bit-packed fields to player_action_encode ranges so bitstream encoding & Theater films stay valid.
    if (desired_weapons.set_identifier < -1) desired_weapons.set_identifier = -1;
    if (desired_weapons.set_identifier > 30) desired_weapons.set_identifier = 30;
    for (int wi = 0; wi < 2; wi++) {
        if (desired_weapons.weapon_indices[wi] < -1) desired_weapons.weapon_indices[wi] = -1;
        if (desired_weapons.weapon_indices[wi] > 6) desired_weapons.weapon_indices[wi] = 6;
    }
    if (desired_grenade < -1) desired_grenade = -1;
    if (desired_grenade > 6) desired_grenade = 6;
    if (desired_zoom < -1) desired_zoom = -1;
    if (desired_zoom > 2) desired_zoom = 2;

    // The game's aim assist on whoever the bot is fighting, as a player aiming there would have it.
    if (best_enemy_unit && reaction_ready && !in_vehicle && !bot_ab_off(player_absolute_index, _bot_ab_aim_assist)) {
        real_euler_angles2d facing;
        facing.yaw = brain.yaw;
        facing.pitch = brain.pitch;
        bot_aim_assist(my_player_index, me, &facing, (short)my_unit->unit.zoom_level, best_enemy_unit_index,
            &action->aim_assist);
    }

    // ---- 7. Simulation log (and the playtest log): where this bot is and what it is doing, once a second ----
    if (bot_tele_on()) {
        brain.tele_distance += vec_dist_2d(my_pos, brain.tele_last_pos);
        brain.tele_last_pos = my_pos;
        if (now_tick >= brain.tele_next_tick) {
            brain.tele_next_tick = now_tick + 30;
            int near_node = nav_find_nearest(my_pos);
            long vantage = (near_node >= 0 && vec_dist(my_pos, g_nav.nodes[near_node].pos) < 3.0f)
                ? (long)(g_nav.nodes[near_node].vantage * 100.0f) : -999;
            char line[320];
            csnzprintf(line, sizeof(line),
                "botsim S t=%ld p=%ld x=%ld y=%ld z=%ld sh=%ld m=%s tg=%ld vis=%d v=%ld d=%ld f=%d br=%d w=%d ed=%ld rz=%d wd=%ld pi=%ld aa=%ld tk=%d td=%ld fo=%d\n",
                now_tick, player_absolute_index, (long)(my_pos.x * 100.0f), (long)(my_pos.y * 100.0f),
                (long)(my_pos.z * 100.0f), (long)(cur_shield * 100.0f), k_bot_mode_names[brain.mode],
                best_enemy_handle != NONE ? (best_enemy_handle & 0xFFFF) : -1L, enemies_visible_count, vantage,
                (long)(brain.tele_distance * 100.0f), primary_trigger > 0.0f ? 1 : 0, move_branch,
                holding_melee_only ? 2 : (scoped_wep ? 1 : 0),
                best_enemy_unit ? (long)(best_enemy_dist * 100.0f) : -1L,
                !best_enemy_unit ? 0 : (best_enemy_dist <= wep_use.full ? 1 : (best_enemy_dist <= wep_use.reach ? 2 : 3)),
                primary_def_index != NONE ? (primary_def_index & 0xFFFF) : -1L, (long)(brain.pitch * 100.0f),
                action->aim_assist.target_object_index != NONE ? (long)(action->aim_assist.primary_autoaim_level * 100.0f) : -1L,
                task.kind * 10 + task.weight, task.kind != _bot_task_none ? (long)(task_dist * 100.0f) : -1L, focus);
            bot_tele_out(line);
            // ... and what it was making for and why: the objective's place, where it was going this second (nav),
            // whether the map had a way there (rs 1 yes, 2 only as near as it goes, 3 none), how short of it that
            // fell, why it put the objective or the fight first, retreating, holding a spot, its side's urgency.
            char line2[320];
            csnzprintf(line2, sizeof(line2),
                "botsim S2 t=%ld p=%ld tx=%ld ty=%ld tz=%ld nx=%ld ny=%ld nz=%ld nav=%d rs=%d ug=%ld fw=%d ret=%d hold=%d urg=%d cut=%d plan=%d veh=%ld pl=%d thr=%d sg=%d\n",
                now_tick, player_absolute_index, (long)(task.pos.x * 100.0f), (long)(task.pos.y * 100.0f),
                (long)(task.pos.z * 100.0f), (long)(nav_target.x * 100.0f), (long)(nav_target.y * 100.0f),
                (long)(nav_target.z * 100.0f), has_nav_target ? 1 : 0, brain.route_state,
                (now_tick - brain.unreach_last_tick < 60) ? (long)(brain.unreach_gap * 100.0f) : -1L, brain.focus_why,
                running_to_cover ? 2 : (retreating ? 1 : 0), holding ? 1 : 0,
                (int)(world_urgency(g_obj_players[player_absolute_index & 15].side) * 100.0f), brain.hunt_cutting_off ? 1 : 0,
                brain.plan_kind, brain.veh_want != NONE ? (long)(brain.veh_want & 0xFFFF) : -1L,
                // (The place it is in, and how much enemy it reckons can see into it: mp_bots_picture.inl.)
                my_place, (my_place >= 0) ? (int)(g_pic_threat[player_absolute_index & 15][my_place] * 100.0f) : -1,
                stands_ground ? 1 : 0);
            bot_tele_out(line2);
            brain.tele_distance = 0.0f;
            if (bot_sim_enabled())
                sim_log_strangers(now_tick);
        }
    }

    // Late look changes must preserve the world direction that cleared the obstacle checks.
    if ((route_active || sidestepping) && brain.yaw != move_yaw_basis) {
        float delta = move_yaw_basis - brain.yaw;
        float fwd = move_fwd;
        move_fwd = fwd * cosf(delta) - move_left * sinf(delta);
        move_left = fwd * sinf(delta) + move_left * cosf(delta);
    }

    // ---- 8. Fill final player_action ----
    action->unit_valid = 1;
    action->unit_flags = (unsigned long)(my_unit->unit.unit_input_flags & 0xFu);
    action->facing.yaw = brain.yaw;
    action->facing.pitch = brain.pitch;
    action->move.x = clampf(move_fwd, -1.0f, 1.0f);
    action->move.y = clampf(move_left, -1.0f, 1.0f);
    if (port_diag_enabled()) {
        PD_ADD(PM_BOT_ACTIONS, 1);
        // Rotate the sampled slot and keep related decisions on the very same tick.
        if (now_tick % 150 == bot_slot * 9) {
            PD_EVENT(PD_BOT, bot_slot, brain.skill_tier, brain.mode, intent_kind);
            PD_EVENT(PD_ROUTE, bot_slot, brain.route_from_node, brain.route_step_node, brain.route_goal_node);
            if (brain.route_idx >= 0 && brain.route_idx < brain.route_len)
                PD_EVENT(PD_PATH, bot_slot, brain.route_idx, brain.route_len, brain.route_nodes[brain.route_idx]);
            const auto role = carried && g_director.order[bot_slot].role == _dir_carry ? _dir_carry : duty;
            PD_EVENT(PD_TEAM, bot_slot, role ? role : job.role, role != _dir_free || advice.shared, can_coach);
            PD_EVENT(PD_TEMPER, bot_slot, temper.bold * 100, temper.flank * 100, temper.team * 100);
            PD_EVENT(PD_COMBAT, bot_slot, brain.focus_why, best_enemy_unit != 0, primary_trigger > 0.0f);
            PD_EVENT(PD_OBJECTIVE, 3, bot_slot, task.kind, task.weight);
        }
    }
    if (bot_tele_on()) {
        auto &trace = brain.travel_trace;
        int layers = (g_surf.ready ? 1 : 0) | (places_ready() ? 2 : 0);
        if (!trace.sampled || layers != trace.layers) {
            trace.layers = layers;
            tele_event(now_tick, player_absolute_index, "layers", layers, g_nav.count);
        }
        if (!trace.sampled || trace.branch != move_branch || trace.intent != intent_kind) {
            trace.branch = move_branch;
            trace.intent = intent_kind;
            tele_event(now_tick, player_absolute_index, "steer", intent_kind, move_branch);
            tele_event(now_tick, player_absolute_index, "stick", (long)(action->move.x * 100), (long)(action->move.y * 100));
        }
        trace.sampled = true;
    }
    action->primary = primary_trigger;
    action->secondary = 0.0f;
    action->flags = flags;
    if (moving_lane && (flags & (1UL << 1)) && brain.leap_tick == now_tick)
        nav_lane_observation(bot_slot, now_tick, moving_lane, me->unit_index, my_pos, "input");
    // Log an interrupted approach separately from a physically missed
    // jump. These are the flags at cancellation, not inferred impacts.
    if (was_entering && !tx_aborted && !tx_landed && motion_tx_get(bot_slot)->lane != observed_lane &&
        bot_tele_on()) {
        const bool blocked = tracked_lane && (nav_lane_vetoed(bot_slot,*tracked_lane,now_tick) ||
            tracked_lane->blocked_until > now_tick);
        const char *why = !valid_lane ? "invalid" : blocked ? "deferred" : in_vehicle ? "vehicle" :
            escaping ? "escape" : dodging ? "dodge" : running_to_cover ? "cover" : holding ? "hold" :
            !route_active && best_enemy_unit ? "fight" : !route_active ? "no_goal" : "replan";
        nav_lane_observation(bot_slot,now_tick,observed_lane,me->unit_index,my_pos,"cancel",why);
    }
    if (test_journey) {
        int id = brain.route_idx >= 0 && brain.route_idx < brain.route_len ? brain.route_lanes[brain.route_idx] : 0;
        sim_journey_control(bot_slot,now_tick,my_pos,nav_target,brain.route_from_node,brain.route_step_node,id,
            action->move.x,action->move.y,(action->flags & (1UL << 1)) != 0,on_ground);
    }
    action->action_flags = (unsigned short)(button_flags & 0x3FFFu);
    action->weapons = desired_weapons;
    action->grenade = desired_grenade;
    action->zoom = desired_zoom;
    action->velocity_exceeds_motion_tracker_threshold =
        ((flags & (1UL << 0)) == 0 && (move_fwd * move_fwd + move_left * move_left) > 0.25f);

    if (record) {
        auto &f=*record;
        f.pos=my_pos;
        const auto &v=my_unit->object.translational_velocity;
        f.velocity={v.i,v.j,v.k};
        f.goal=travel_destination;
        f.target=nav_target;
        f.intent=intent_kind;
        f.task=task.kind;
        f.plan=brain.plan_kind;
        if (reasoning==2) f.state|=horizon_bits(horizon);
        f.focus=brain.focus_why;
        f.branch=move_branch;
        f.mode=brain.mode;
        f.state|=(on_ground?1:0)|(holding?2:0)|(in_vehicle?4:0)|(has_nav_target?8:0)|
            (route_active?16:0)|(tx_landed?256:0)|(dodging?512:0)|(retreating?1024:0);
        f.buttons=(int)flags;
        f.from=brain.route_from_node;
        f.step=brain.route_step_node;
        f.cursor=brain.route_idx;
        f.length=brain.route_len;
        f.route_state=brain.route_state;
        for (int i=0;i<f.length && i<12;++i) f.route[i]=brain.route_nodes[i];
        const auto &cross=*motion_tx_get(bot_slot);
        f.phase=cross.phase;
        f.speed_trait=tx_speed;
        f.gravity_trait=tx_gravity;
        f.kind=cross.kind;
        f.src=cross.src_rect;
        f.dst=cross.dst_rect;
        f.takeoff=cross.takeoff;
        f.landing=cross.land;
        f.forward=action->move.x;
        f.left=action->move.y;
        f.yaw=brain.yaw;
        f.pitch=brain.pitch;
        f.shield=cur_shield;
        f.place=my_place;
        f.threat=my_place>=0 ? g_pic_threat[bot_slot][my_place] : -1;
        f.human=-1;
        for (int i=0;i<16;++i) {
            const auto &p=g_obj_players[i];
            if (p.present && p.alive && !p.bot && (f.human<0 ||
                vec_dist_sq(p.pos,my_pos)<vec_dist_sq(f.human_pos,my_pos))) {
                f.human=i;
                f.human_pos=p.pos;
            }
        }
        record_push(g_record_history[bot_slot],f,record_write);
        static long last_record_flush=-1;
        if (g_record_file && (f.bookmark || now_tick%30==0) && !g_record_stopped && last_record_flush!=now_tick) {
            if (fflush(g_record_file)!=0)
                record_stop("botsim FRAMES stopped=flush\n");
            last_record_flush=now_tick;
        }
    }

    return true;
}
