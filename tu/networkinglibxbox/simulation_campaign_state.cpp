// PC only (no retail counterpart): the host's scripts in a predicted campaign game. See
// include/networking/simulation_campaign_state.h.
#if !defined(_XBOX) || defined(__clang__)
#include <string.h>
#include "cseries/cseries.h"
#include "networking/simulation_campaign_state.h"
#include "networking/campaign_gameplay.h"
#include "simulation/simulation_distributed_view.h"
#include "tag_files/string_ids.h"
#include "networking/simulation_campaign_protocol.h"
#include "networking/messages/network_message_type_collection.h"
#include "networking/messages/network_messages_test.h"
#include "networking/network_time_access.h"
#include "networking/network_trace.h"
#include "simulation/simulation.h"
#include "simulation/simulation_globals.h"
#include "simulation/simulation_world_types.h"
#include "simulation/simulation_view.h"
#include "simulation/simulation_gamestate_entities.h"
#include "simulation/simulation_watcher_types.h"
#include "simulation/simulation_distributed_world_types.h"
#include "simulation/game_interface/simulation_game_entities.h"
#include "networking/simulation/simulation_entity_database.h"
#include "game/game_globals_storage.h"
#include "game/game_runtime_globals.h"
#include "game/game_time_access.h"
#include "game/game_time.h"
#include "game/game_time_inline.h"
#include "hs/hs_function.h"
#include "hs/hs_function_definition.h"
#include "hs/hs_types.h"
#include "cutscene/cinematics.h"
#include "cutscene/cinematic_globals_types.h"
#include "game/game_allegiance_types.h"
#include "game/player_types.h"
#include "ai/activities.h"
#include "ai/behavior_stimulus_types.h"
#include "interface/chud/chud_messaging.h"
#include "main/main.h"
#include "math/real_math.h"
#include "math/real_math_functions.h"
#include "motor/action_system.h"
#include "memory/data_typed_access.h"
#include "memory/tls_globals.h"
#include "objects/objects.h"
#include "objects/object_datum.h"
#include "objects/object_iterator.h"
#include "objects/object_name_list.h"
#include "scenario/scenario.h"
#include "scenario/scenario_tag.h"
#include "sound/game_sound_definitions.h"
#include "sound/game_sound.h"
#include "sound/scripted_sound_constants.h"
#include "tag_files/tag_groups.h"
#include "units/action_request.h"
#include "units/motor_enums.h"
#include "units/unit_dialogue.h"
#include "units/unit_speech_item.h"
#include "units/unit_types.h"

namespace {

using campaign_protocol::command;

// Commands that are not script functions.
enum
{
    k_command_first = 0xff00,
    _command_set_global = k_command_first, // an engine global, its value
    _command_global_event,                 // the event that ends the game (simulation_queue_global_events.cpp)
    _command_switch_zone_set,
    _command_begin_zone_set,
    _command_checkpoint,
    _command_line,                         // a unit, the sound it says, its playback label, its volume
    _command_cutscene_skip,                // the screen fades; the checkpoint after the cutscene follows
    _command_allegiance,                   // who is whose ally (relation_bits) or enemy (enemy_bits): which, 8 words
};

enum
{
    k_batch_identifier = 0xca31,   // host to client: part of the log
    k_request_identifier = 0xca32, // client to host: send it, from the start
    k_speech_identifier = 0xca33,  // host to client: an actor speaks now
    k_skip_identifier = 0xca34,    // client to host: its player wants to skip the cutscene
    k_action_identifier = 0xca35,  // host to client: an actor's unit starts an animation
    k_log_words = 1 << 17,         // half a megabyte: some twenty thousand commands
    k_function_count_max = 2048,
    k_pose_identifier = 0xca36,    // optional, ignored by earlier clients
    k_batches_per_update = 1,      // a client keeping up: script traffic stays small beside the moves
    k_batches_catching_up = 4,     // a client far behind (joined late, or the host's log restarted)
    k_commands_per_tick = 512,
    k_object_wait_msec = 1500,     // an object the host named can still be on its way
    k_missing_count = 16,
    k_speech_count = 16,
    k_action_count_max = 32,
    k_allegiance_words = 8,
};

struct s_request_message
{
    s_network_message_test header;
    unsigned __int64 game_instance;
};

struct s_batch_message
{
    s_network_message_test header;
    unsigned __int64 game_instance;
    unsigned long generation; // a new one each time the host's log starts again
    long start;               // the word of the log this batch begins at
    long time;                // the host's game time
    long words;
    campaign_protocol::word data[(k_simulation_campaign_state_message_size_max - 32) / 4];
};
static_assert(sizeof(s_batch_message) == k_simulation_campaign_state_message_size_max, "a full batch fills the message");

struct s_speech_message
{
    s_network_message_test header;
    unsigned __int64 game_instance;
    long entity_index;
    long sound_index;
    short type; // e_dialogue_priority
    short delay;
    long unused;
};

struct s_action_message
{
    s_network_message_test header;
    unsigned __int64 game_instance;
    long entity_index;
    long target_entity_index; // of the object the animation is lined up with, or -1
    action_request request;
    unsigned long arrived;    // the client's own clock
};

// Only animation inputs. Position, damage, weapon state and gameplay actions
// continue through the ordinary entity and event streams.
struct s_pose {
    long entity;
    short mode;
    signed char x, y, z;
    signed char padding[3];
};
struct s_pose_message {
    s_network_message_test header;
    unsigned __int64 game_instance;
    unsigned long generation;
    long tick;
    s_pose poses[8];
};
struct s_pose_age { long entity; long tick; };
struct s_remote_pose { s_pose pose; unsigned long received; bool valid; };
// The host's side of one client. A view's slot can be used again by another machine.
struct s_recipient
{
    long datum;
    unsigned long connection;
    bool requested;
    long cursor;
    campaign_gameplay::recent_queue<s_action_message, 12> pending;
    long last_pose_tick;
    s_pose_age sent[256];
};

struct s_campaign_state
{
    campaign_protocol::command_log<k_log_words> log;
    unsigned long generation;
    bool full;

    s_recipient recipients[15]; // host
    bool skip_requested;        // host
    unsigned long skip_sent;    // client
    bool allegiance_sent;       // host: what is in the log
    unsigned long allegiances[2][k_allegiance_words];

    // client
    long cursor;                // the next command to make
    bool waiting_for_map_reset; // the host's log began again: this map has commands from the old one in it
    bool requested;
    unsigned long requested_connection;
    long host_time;
    unsigned long wait_start;
    long missing[k_missing_count]; // objects that never came: not waited for again
    long missing_count;
    s_speech_message speech[k_speech_count]; // received since the last script update
    long speech_count;
    s_action_message actions[k_action_count_max]; // likewise, and those whose unit is still on its way
    s_remote_pose remote[256];
    long action_count;
};

s_campaign_state g_campaign_state;
long *g_applying_arguments;
bool g_applying;

// By function index: 0 not relayed, else its flags + 1. Filled on first use.
unsigned char g_relay_flags[k_function_count_max];
bool g_relay_flags_ready;

unsigned long relay_flags(short function_index)
{
    if (!g_relay_flags_ready) {
        for (long i = 0; i < k_campaign_relay_function_table_count && i < k_function_count_max; ++i)
            for (const s_campaign_relay_function *f = k_campaign_relay_functions; f->evaluate; ++f)
                if (hs_function_table[i]->evaluate == f->evaluate) {
                    g_relay_flags[i] = (unsigned char)(f->flags + 1);
                    break;
                }
        g_relay_flags_ready = true;
    }
    return (unsigned short)function_index < k_function_count_max ? g_relay_flags[(unsigned short)function_index] : 0;
}

bool campaign_state_simulation_is(long simulation_type)
{
    const game_globals_storage *globals = tls_game_globals();
    return globals && globals->options.game_mode == 1 && globals->options.game_playback == 0 &&
        globals->options.simulation_type == simulation_type;
}
bool campaign_state_is_host() { return campaign_state_simulation_is(5); }
bool campaign_state_is_client() { return campaign_state_simulation_is(4); }

c_simulation_world *campaign_state_world()
{
    c_simulation_world *world = (c_simulation_world *)g_simulation_globals.world;
    return world && world->is_distributed() ? world : 0;
}

bool type_is_object(short type) { return type >= _hs_type_object && type <= _hs_type_effect_scenery; }

// ---- what the host's arguments are called on another machine

long cinematic_object_hash(long object_index)
{
    const s_cinematic_new_globals_definition *cinematic = game_cinematic_objects();
    for (long i = 0; cinematic && i < cinematic->count; ++i)
        if (cinematic->entries[i].object_index == object_index)
            return campaign_protocol::name_hash(cinematic->entries[i].name);
    return 0;
}

long cinematic_object_from_hash(long hash)
{
    const s_cinematic_new_globals_definition *cinematic = game_cinematic_objects();
    for (long i = 0; cinematic && i < cinematic->count; ++i)
        if (campaign_protocol::name_hash(cinematic->entries[i].name) == hash)
            return cinematic->entries[i].object_index;
    return -1;
}

bool encode_object(command &entry, long index, long object_index)
{
    if (object_index == -1) {
        entry.set(index, campaign_protocol::_argument_plain, -1);
        return true;
    }
    const object_datum *object = (const object_datum *)object_try_and_get_and_verify_type(object_index, ~0ul);
    if (!object)
        return false;
    if (object->gamestate_index != -1) {
        const s_simulation_gamestate_entity_datum *entity = (const s_simulation_gamestate_entity_datum *)
            datum_try_and_get(tls_simulation_gamestate_entity_data(), object->gamestate_index);
        if (entity && entity->entity_index != -1) {
            // Its replicated entity is another one after a checkpoint load (rebuild_entities): looked up when sent.
            entry.set(index, campaign_protocol::_argument_entity, object->gamestate_index);
            return true;
        }
    }
    if (const long hash = cinematic_object_hash(object_index)) {
        entry.set(index, campaign_protocol::_argument_cinematic, hash);
        return true;
    }
    if (object->object_name_index != -1) {
        entry.set(index, campaign_protocol::_argument_name, object->object_name_index);
        return true;
    }
    return false;
}

long entity_from_gamestate(long gamestate_index)
{
    const s_simulation_gamestate_entity_datum *entity = (const s_simulation_gamestate_entity_datum *)
        datum_try_and_get(tls_simulation_gamestate_entity_data(), gamestate_index);
    return entity ? entity->entity_index : -1;
}

bool encode_string(command &entry, long index, long address)
{
    const s_tag_data &strings = global_scenario->script_string_data;
    const long offset = address - (long)(size_t)(const char *)strings.address;
    if (offset < 0 || offset >= strings.size)
        return false;
    entry.set(index, campaign_protocol::_argument_string, offset);
    return true;
}

// ---- and what they are here: the host is another player's machine, so nothing it says is used unchecked

bool block_index_valid(const s_tag_block &block, long value)
{
    return (short)value >= -1 && (short)value < block.count;
}

bool tag_index_valid(tag group, long value)
{
    return value == -1 || tag_try_and_get_unsafe(group, value) != 0;
}

bool argument_valid(short type, long value)
{
    const scenario *map = global_scenario;
    switch (type) {
    case _hs_type_trigger_volume: return block_index_valid(map->trigger_volumes, value);
    case _hs_type_cutscene_flag: return block_index_valid(map->cutscene_flags, value);
    case _hs_type_cutscene_camera_point: return block_index_valid(map->cutscene_camera_points, value);
    case _hs_type_cutscene_title: return block_index_valid(map->cutscene_titles, value);
    case _hs_type_device_group: return block_index_valid(map->device_groups, value);
    case _hs_type_zone_set: return block_index_valid(map->zone_sets, value);
    case _hs_type_designer_zone: return block_index_valid(map->designer_zones, value);
    case _hs_type_folder: return block_index_valid(map->editor_folders, value);
    case _hs_type_object_name: case _hs_type_unit_name: case _hs_type_vehicle_name: case _hs_type_weapon_name:
    case _hs_type_device_name: case _hs_type_scenery_name: case _hs_type_effect_scenery_name:
        return block_index_valid(map->object_names, value);
    case _hs_type_sound: return tag_index_valid('snd!', value);
    case _hs_type_looping_sound: return tag_index_valid('lsnd', value);
    case _hs_type_effect: return tag_index_valid('effe', value);
    case _hs_type_animation_graph: return tag_index_valid('jmad', value);
    case _hs_type_object_definition: return tag_index_valid('obje', value);
    case _hs_type_cinematic_definition: return tag_index_valid('cine', value);
    case _hs_type_cinematic_scene_definition: return tag_index_valid('cisc', value);
    case _hs_type_bink_definition: return tag_index_valid('bink', value);
    }
    return true;
}

// An object type's bit for each script type that names one kind of it; any kind otherwise.
unsigned long object_type_mask(short type)
{
    switch (type) {
    case _hs_type_unit: return (1ul << _object_type_biped) | (1ul << _object_type_vehicle) | (1ul << _object_type_giant);
    case _hs_type_vehicle: return 1ul << _object_type_vehicle;
    case _hs_type_weapon: return 1ul << _object_type_weapon;
    case _hs_type_device: return (1ul << _object_type_machine) | (1ul << _object_type_terminal) | (1ul << _object_type_control);
    case _hs_type_scenery: return 1ul << _object_type_scenery;
    case _hs_type_effect_scenery: return 1ul << _object_type_effect_scenery;
    }
    return ~0ul;
}

long decode_object(const command &entry, long index)
{
    const long value = entry.arguments[index];
    switch (entry.kind(index)) {
    case campaign_protocol::_argument_entity: {
        const long gamestate_index = simulation_entity_get_gamestate_index(value);
        return gamestate_index == -1 ? -1 : simulation_gamestate_entity_get_object_index(gamestate_index);
    }
    case campaign_protocol::_argument_name:
        return value >= 0 && value < global_scenario->object_names.count && value < 2048 ? ((long *)g_object_name_list)[value] : -1;
    case campaign_protocol::_argument_cinematic:
        return cinematic_object_from_hash(value);
    default:
        return -1;
    }
}

enum e_result { _made, _refused, _object_missing };

bool object_known_missing(long value)
{
    for (long i = 0; i < k_missing_count; ++i)
        if (g_campaign_state.missing[i] == value)
            return true;
    return false;
}

e_result make_call(const command &entry, bool history, long *missing)
{
    const long flags = (long)relay_flags((short)entry.function) - 1;
    if (flags < 0)
        return _refused;
    const hs_function_definition *definition = hs_function_table[entry.function];
    if (definition->formal_parameter_count != entry.count)
        return _refused;
    if (history && (flags & _campaign_relay_transient))
        return _made;

    long arguments[campaign_protocol::k_argument_count_max] = {};
    for (long i = 0; i < entry.count; ++i) {
        const short type = definition->formal_parameters[i];
        const long value = entry.arguments[i];
        if (type == _hs_type_string) {
            const s_tag_data &strings = global_scenario->script_string_data;
            const char *text = (const char *)strings.address;
            if (entry.kind(i) != campaign_protocol::_argument_string || value < 0 || value >= strings.size ||
                !memchr(text + value, 0, strings.size - value))
                return _refused;
            arguments[i] = (long)(size_t)(text + value);
        } else if (type_is_object(type)) {
            if (entry.kind(i) == campaign_protocol::_argument_plain) {
                if (value != -1)
                    return _refused;
                arguments[i] = -1;
                continue;
            }
            const long object_index = decode_object(entry, i);
            const object_datum *object = object_index == -1 ? 0 :
                (const object_datum *)object_try_and_get_and_verify_type(object_index, object_type_mask(type));
            if (!object) {
                if (flags & _campaign_relay_local)
                    return _made; // nothing here to do it to: what the host has of it comes by replication
                *missing = value;
                return _object_missing;
            }
            if ((flags & _campaign_relay_local) && object->gamestate_index != -1)
                return _made; // the host's own change reaches it by replication
            arguments[i] = object_index;
        } else {
            if (entry.kind(i) != campaign_protocol::_argument_plain || !argument_valid(type, value))
                return _refused;
            arguments[i] = value;
        }
    }

    g_applying_arguments = arguments;
    g_applying = true;
    definition->evaluate((short)entry.function, -1, true);
    g_applying = false;
    g_applying_arguments = 0;
    return _made;
}

e_result make_line(const command &entry, bool history, long *missing)
{
    if (entry.count != 4 || !tag_index_valid('snd!', entry.arguments[1]) || entry.arguments[1] == -1)
        return _refused;
    if (history)
        return _made;
    const long unit_index = decode_object(entry, 0);
    if (unit_index == -1 || !object_try_and_get_and_verify_type(unit_index, object_type_mask(_hs_type_unit))) {
        *missing = entry.arguments[0];
        return _object_missing;
    }
    float scale;
    memcpy(&scale, &entry.arguments[3], sizeof(scale));
    scripted_sound_new_internal(entry.arguments[1], unit_index, scale >= 0.0f && scale <= 1.0f ? scale : 1.0f,
        k_scripted_sound_default_gain, k_scripted_sound_default_gain, entry.arguments[2], 0);
    return _made;
}

void speak(const s_speech_message &message)
{
    const long gamestate_index = simulation_entity_get_gamestate_index(message.entity_index);
    const long unit_index = gamestate_index == -1 ? -1 : simulation_gamestate_entity_get_object_index(gamestate_index);
    if (unit_index == -1 || !object_try_and_get_and_verify_type(unit_index, object_type_mask(_hs_type_unit)) ||
        message.sound_index == -1 || !tag_index_valid('snd!', message.sound_index) ||
        message.type <= _dialogue_priority_none || message.type > _dialogue_priority_scripted ||
        !unit_test_speech(unit_index, message.type, -1, 0, 0))
        return;
    // As unit_scream has it: this machine picks which take of the line it hears.
    unit_speech_item item = {};
    item.type = (signed char)message.type;
    item.vocalization = -1;
    item.sound_index = message.sound_index;
    item.dialogue_index = -1;
    item.delay = message.delay;
    item.information.type = -1;
    item.information.subject = -1;
    item.information.target = -1;
    unit_speak(unit_index, &item);
}

// The animations an actor's unit is sent for, with what only the host may do left out: no weapon stowed, nobody hit, no
// place in the level reserved.
bool action_prepare(action_request *request)
{
    switch (request->action) {
    case _action_custom_animation:
        return request->custom_animation.animation != -1 &&
            (!request->custom_animation.has_facing ||
                (valid_real_point3d(&request->custom_animation.position) && valid_real_vector3d(&request->custom_animation.facing)));
    case _action_posture:
        return activities_try_and_get_posture(request->posture.posture) != 0 && (!request->posture.has_position ||
            (valid_real_point3d(&request->posture.position) && valid_real_vector3d(&request->posture.forward)));
    case _action_ai_impulse:
        return !request->animation.has_vector || valid_real_point3d(&request->animation.vector);
    case _action_melee_ai:
        return !request->melee_ai.has_vector || (request->melee_ai.vector.i == request->melee_ai.vector.i &&
            request->melee_ai.vector.j == request->melee_ai.vector.j);
    case _action_smash:
        request->melee.target = -1;
        return true;
    case _action_berserk:
        request->bytes.a = false;
        return true;
    case _action_vault:
    case _action_hoist:
        request->hoist.reference.a = -1;
        request->hoist.reference.b = -1;
        return valid_real_point3d(&request->position) && valid_real_vector3d(&request->alignment);
    case _action_stop_custom_animation:
    case _action_posture_exit:
    case _action_flurry:
        return true;
    }
    return false;
}

long object_from_entity(long entity_index)
{
    const long gamestate_index = simulation_entity_get_gamestate_index(entity_index);
    return gamestate_index == -1 ? -1 : simulation_gamestate_entity_get_object_index(gamestate_index);
}

// False: its unit is not here yet.
bool act(s_action_message message)
{
    const long unit_index = object_from_entity(message.entity_index);
    const unit_datum *unit = unit_index == -1 ? 0 :
        (const unit_datum *)object_try_and_get_and_verify_type(unit_index, object_type_mask(_hs_type_unit));
    if (!unit)
        return false;
    action_request &request = message.request;
    if (unit->unit.player_index != -1 || unit->object.object_type == _object_type_vehicle || !action_prepare(&request))
        return true;
    if (request.action == _action_custom_animation) {
        if (!tag_index_valid('jmad', request.custom_animation.animation))
            return true;
        const long target = message.target_entity_index == -1 ? -1 : object_from_entity(message.target_entity_index);
        request.custom_animation.target = target != -1 && object_try_and_get_and_verify_type(target, ~0ul) ? target : -1;
    }
    const bool started = action_submit(unit_index, &request);
    NETWORK_TRACE("S acted entity=%08lx action=%ld started=%d", message.entity_index, request.action, (int)started);
    return true;
}

// A machine catching up goes to the zone set the mission is in, not through each one it was in.
bool later_zone_switch(long cursor)
{
    const auto &log = g_campaign_state.log;
    command entry;
    while (const int size = campaign_protocol::decode_command(log.words + cursor, log.count - cursor, entry)) {
        if (entry.function == _command_switch_zone_set)
            return true;
        cursor += size;
    }
    return false;
}

bool game_is_ending(long cursor)
{
    const auto &log = g_campaign_state.log;
    command entry;
    while (const int size = campaign_protocol::decode_command(log.words + cursor, log.count - cursor, entry)) {
        if (entry.function == _command_global_event)
            return true;
        cursor += size;
    }
    return false;
}

void record(const command &entry)
{
    if (g_campaign_state.full)
        return;
    if (!g_campaign_state.log.append(entry)) {
        // Every machine goes on with what it has: a mission this long is past anything the retail maps do.
        g_campaign_state.full = true;
        port_net_note("campaign netcode: script log is full, later cutscenes and objectives are not sent");
        return;
    }
    NETWORK_TRACE("S record tick=%d function=%04x count=%d log=%d", entry.time, entry.function, entry.count,
        g_campaign_state.log.count);
}

void record_simple(unsigned short function, long count, long first, long second)
{
    if (!campaign_state_is_host())
        return;
    command entry = {};
    entry.function = function;
    entry.count = (unsigned short)count;
    entry.time = game_time_get();
    entry.arguments[0] = first;
    entry.arguments[1] = second;
    record(entry);
}

// The host: its scripts' alliances, and those its players broke.
void record_allegiances()
{
    const s_game_allegiance_globals *globals = campaign_state_is_host() ? tls_game_allegiance_globals() : 0;
    if (!globals)
        return;
    const unsigned long *now[2] = { globals->relation_bits, globals->enemy_bits };
    for (long table = 0; table < 2; ++table) {
        if (g_campaign_state.allegiance_sent &&
            !memcmp(g_campaign_state.allegiances[table], now[table], sizeof(g_campaign_state.allegiances[table])))
            continue;
        memcpy(g_campaign_state.allegiances[table], now[table], sizeof(g_campaign_state.allegiances[table]));
        command entry = {};
        entry.function = _command_allegiance;
        entry.count = 1 + k_allegiance_words;
        entry.time = game_time_get();
        entry.arguments[0] = table;
        memcpy(&entry.arguments[1], now[table], k_allegiance_words * sizeof(long));
        record(entry);
    }
    g_campaign_state.allegiance_sent = true;
}

s_recipient *recipient_for(const c_simulation_view *view)
{
    const long index = view->get_world_view_index();
    if ((unsigned long)index >= NUMBEROF(g_campaign_state.recipients))
        return 0;
    s_recipient *recipient = &g_campaign_state.recipients[index];
    if (recipient->datum != view->m_view_datum_index || recipient->connection != view->get_connection_identifier()) {
        memset(recipient, 0, sizeof(*recipient));
        recipient->datum = view->m_view_datum_index;
        recipient->connection = view->get_connection_identifier();
    }
    return recipient;
}

void send_poses(c_simulation_view *view, s_recipient &peer)
{
    const long now = game_time_get();
    // The game clock goes back on a revert: never wait for it to catch up with the last send.
    if (now < 3 || (unsigned long)(now - peer.last_pose_tick) < 3 || !view->m_distributed_view)
        return;
    peer.last_pose_tick = now;
    const auto &telemetry = view->m_distributed_view->telemetry_provider.m_telemetry_data;
    if (telemetry.number_of_players < 1 || telemetry.number_of_players > 4)
        return;
    s_pose_message message = {};
    message.header.id = k_pose_identifier;
    message.header.in_sequence = true;
    message.game_instance = tls_game_globals()->options.game_instance;
    message.generation = g_campaign_state.generation;
    message.tick = now;
    long scores[8] = {};
    long count = 0;
    c_object_iterator<unit_datum> units;
    units.begin(1, 0);
    while (units.next()) {
        const unit_datum *u = units.get_datum();
        if (u->unit.actor_index == -1 || u->unit.player_index != -1 || u->object.parent_object_index != -1 ||
            (u->object.damage_flags & 4) || u->object.gamestate_index == -1)
            continue;
        const long entity = entity_from_gamestate(u->object.gamestate_index);
        if (entity == -1) continue;
        unsigned period = 30;
        for (long i = 0; i < telemetry.number_of_players; ++i) {
            const auto &viewer = telemetry.players[i];
            const auto &p = u->object.bounding_center;
            float x = p.x - viewer.position.x, y = p.y - viewer.position.y, z = p.z - viewer.position.z;
            float dot = x * viewer.forward.i + y * viewer.forward.j + z * viewer.forward.k;
            unsigned interval = campaign_gameplay::pose_period(x*x+y*y+z*z, dot > 0,
                u->unit.primary_trigger > 0, u->unit.simulation_actor_datum_index == -1);
            if (interval < period) period = interval;
        }
        const auto &last = peer.sent[entity & 255];
        long age = last.entity == entity && last.tick ? now - last.tick : (long)period;
        if (age < 0) age = (long)period;
        if (age < (long)period) continue;
        long score = age * 30 / (long)period + 30 - (long)period;
        long at = count;
        while (at && scores[at - 1] < score) --at;
        if (at == 8) continue;
        if (count < 8) ++count;
        for (long i = count - 1; i > at; --i) {
            message.poses[i] = message.poses[i-1];
            scores[i] = scores[i-1];
        }
        scores[at] = score;
        auto &pose = message.poses[at];
        pose.entity = entity;
        pose.mode = (short)u->unit.animation_state;
        pose.x = campaign_gameplay::axis(u->unit.throttle.i);
        pose.y = campaign_gameplay::axis(u->unit.throttle.j);
        pose.z = campaign_gameplay::axis(u->unit.throttle.k);
    }
    if (!count) return;
    for (long i = 0; i < count; ++i) {
        const long entity = message.poses[i].entity;
        peer.sent[entity & 255] = {entity, now};
    }
    view->send_message(_network_message_type_test, (long)offsetof(s_pose_message, poses) +
        count * (long)sizeof(s_pose), &message, false);
}

void send_log(bool urgent)
{
    c_simulation_world *world = campaign_state_world();
    if (!world || !world->is_authority() || !campaign_state_is_host())
        return;
    s_simulation_world_view_iterator iterator;
    world->iterator_begin(&iterator, 20);
    c_simulation_view *view;
    while (world->iterator_next(&iterator, &view)) {
        if (!view->established())
            continue;
        s_recipient *recipient = recipient_for(view);
        if (!recipient || !recipient->requested)
            continue;
        if (!urgent) {
            unsigned sent = 0;
            while (recipient->pending.count && sent < 4) {
                auto &action = recipient->pending.front();
                if (network_time_get() - action.arrived <= 250) {
                    if (view->observer_channel_backlogged(_network_message_type_test)) break;
                    view->send_message(_network_message_type_test, sizeof(action), &action, false);
                    ++sent;
                }
                recipient->pending.pop();
            }
        }
        const long behind = g_campaign_state.log.count - recipient->cursor;
        const long batches = behind > 2 * (long)(sizeof(s_batch_message::data) / sizeof(campaign_protocol::word)) ? k_batches_catching_up : k_batches_per_update;
        for (long batch = 0; (urgent || batch < batches) && recipient->cursor < g_campaign_state.log.count; ++batch) {
            if (!urgent && view->observer_channel_backlogged(_network_message_type_test)) {
                view->observer_channel_set_waiting_on_backlog(_network_message_type_test);
                break;
            }
            s_batch_message message;
            message.header.in_sequence = true;
            message.header.id = k_batch_identifier;
            message.game_instance = tls_game_globals()->options.game_instance;
            message.generation = g_campaign_state.generation;
            message.start = recipient->cursor;
            message.time = game_time_get();
            message.words = g_campaign_state.log.take(recipient->cursor, NUMBEROF(message.data), message.data);
            if (!message.words)
                break;
            campaign_protocol::translate_entities(message.data, message.words, entity_from_gamestate);
            const long size = (long)offsetof(s_batch_message, data) + message.words * 4;
            view->send_message(_network_message_type_test, size, &message, false);
            NETWORK_TRACE("S send view=%ld start=%ld words=%ld", view->get_world_view_index(), message.start, message.words);
            recipient->cursor += message.words;
        }
        if (!urgent && recipient->cursor == g_campaign_state.log.count &&
            !view->observer_channel_backlogged(_network_message_type_test)) {
            send_poses(view, *recipient);
        }
    }
}

// What happens once and is of no use later, to each client that is in the game and keeping up.
void send_moment(c_simulation_world *world, const void *message, long size)
{
    s_simulation_world_view_iterator iterator;
    world->iterator_begin(&iterator, 20);
    c_simulation_view *view;
    while (world->iterator_next(&iterator, &view)) {
        if (!view->established()) continue;
        s_recipient *recipient = recipient_for(view);
        if (!recipient || !recipient->requested) continue;
        const bool action = ((const s_network_message_test *)message)->id == k_action_identifier;
        if (view->observer_channel_backlogged(_network_message_type_test) || (action && recipient->pending.count)) {
            if (action) {
                s_action_message pending = *(const s_action_message *)message;
                pending.arrived = network_time_get();
                recipient->pending.push(pending);
            }
            continue;
        }
        view->send_message(_network_message_type_test, size, message, false);
    }
}

void restart_host_log()
{
    g_campaign_state.full = false;
    g_campaign_state.allegiance_sent = false;
    g_campaign_state.skip_requested = false;
    ++g_campaign_state.generation;
    for (s_recipient &recipient : g_campaign_state.recipients) {
        recipient.cursor = 0;
        recipient.pending.count = 0;
        recipient.last_pose_tick = 0;
        memset(recipient.sent, 0, sizeof(recipient.sent));
    }
}

void restart_client_commands()
{
    g_campaign_state.cursor = 0;
    g_campaign_state.waiting_for_map_reset = false;
    memset(g_campaign_state.remote, 0, sizeof(g_campaign_state.remote));
    g_campaign_state.action_count = g_campaign_state.speech_count = 0;
    g_campaign_state.wait_start = 0;
    g_campaign_state.missing_count = 0;
    memset(g_campaign_state.missing, 0xff, sizeof(g_campaign_state.missing));
}

} // namespace

void simulation_campaign_state_initialize_for_new_map(bool map_reset)
{
    if (!map_reset) {
        memset(&g_campaign_state, 0, sizeof(g_campaign_state));
        g_campaign_state.generation = 1;
    } else if (campaign_state_is_host()) {
        g_campaign_state.log.clear();
        restart_host_log();
    }
    restart_client_commands();
}

void simulation_campaign_state_dispose_from_old_map()
{
    memset(&g_campaign_state, 0, sizeof(g_campaign_state));
    restart_client_commands();
}

void simulation_campaign_state_update()
{
    record_allegiances();
    send_log(false);
}

void simulation_campaign_state_receive(c_network_channel *channel, long size, const void *storage)
{
    const long header_size = (long)offsetof(s_batch_message, data);
    if (size < (long)sizeof(s_request_message) || size > (long)sizeof(s_batch_message))
        return;
    c_simulation_view *view = simulation_get_remote_view_by_channel(channel);
    c_simulation_world *world = campaign_state_world();
    if (!world || !view || !view->is_distributed() || view->get_world() != world)
        return;
    const s_request_message &request = *(const s_request_message *)storage;
    if (!request.header.in_sequence || request.game_instance != tls_game_globals()->options.game_instance)
        return;

    if (world->is_authority()) {
        if (!campaign_state_is_host() || !view->is_client_view() || size != (long)sizeof(s_request_message))
            return;
        if (request.header.id == k_skip_identifier)
            g_campaign_state.skip_requested = true;
        if (request.header.id != k_request_identifier)
            return;
        if (s_recipient *recipient = recipient_for(view)) {
            recipient->requested = true;
            recipient->cursor = 0;
        }
        return;
    }

    if (request.header.id == k_pose_identifier) {
        const long prefix = (long)offsetof(s_pose_message, poses);
        if (!campaign_state_is_client() || view != world->get_authority_view() ||
            size <= prefix || size > (long)sizeof(s_pose_message) || (size - prefix) % sizeof(s_pose) ||
            g_campaign_state.waiting_for_map_reset)
            return;
        const auto &message = *(const s_pose_message *)storage;
        if (message.generation != g_campaign_state.generation) return;
        const long count = (size - prefix) / (long)sizeof(s_pose);
        for (long i = 0; i < count; ++i) {
            const auto &pose = message.poses[i];
            if (pose.entity == -1 || pose.x == -128 || pose.y == -128 || pose.z == -128) continue;
            g_campaign_state.remote[pose.entity & 255] = {pose, network_time_get(), true};
        }
        return;
    }
    if (campaign_state_is_client() && view == world->get_authority_view() && request.header.id == k_speech_identifier) {
        if (size == (long)sizeof(s_speech_message) && g_campaign_state.speech_count < k_speech_count)
            g_campaign_state.speech[g_campaign_state.speech_count++] = *(const s_speech_message *)storage;
        return;
    }
    if (campaign_state_is_client() && view == world->get_authority_view() && request.header.id == k_action_identifier) {
        if (size == (long)sizeof(s_action_message) && g_campaign_state.action_count < k_action_count_max) {
            s_action_message &action = g_campaign_state.actions[g_campaign_state.action_count++];
            action = *(const s_action_message *)storage;
            action.arrived = network_time_get();
        }
        return;
    }
    if (!campaign_state_is_client() || view != world->get_authority_view() || request.header.id != k_batch_identifier ||
        size < header_size)
        return;
    const s_batch_message &batch = *(const s_batch_message *)storage;
    if (batch.words <= 0 || batch.words > (long)NUMBEROF(batch.data) || size != header_size + batch.words * 4)
        return;
    if (batch.start == 0) {
        // The log from its start: this machine asked for it, or the host's began again.
        // The same log again (a new connection): what has been made stays made.
        if (batch.generation != g_campaign_state.generation && g_campaign_state.cursor != 0)
            g_campaign_state.waiting_for_map_reset = true;
        g_campaign_state.log.clear();
        g_campaign_state.generation = batch.generation;
    } else if (batch.generation != g_campaign_state.generation) {
        g_campaign_state.requested = false; // ask for the new one
        return;
    }
    if (!g_campaign_state.log.receive(batch.start, batch.data, batch.words)) {
        g_campaign_state.requested = false;
        return;
    }
    g_campaign_state.host_time = batch.time;
}

void simulation_campaign_state_record_call(short function_index, long argument_count, const long *arguments)
{
    if (!campaign_state_is_host() || !relay_flags(function_index))
        return;
    const hs_function_definition *definition = hs_function_table[function_index];
    if (argument_count != definition->formal_parameter_count || argument_count > campaign_protocol::k_argument_count_max)
        return;
    command entry = {};
    entry.function = (unsigned short)function_index;
    entry.count = (unsigned short)argument_count;
    entry.time = game_time_get();
    for (long i = 0; i < argument_count; ++i) {
        const short type = definition->formal_parameters[i];
        bool encoded = true;
        if (type == _hs_type_string)
            encoded = encode_string(entry, i, arguments[i]);
        else if (type_is_object(type))
            encoded = encode_object(entry, i, arguments[i]);
        else
            entry.set(i, campaign_protocol::_argument_plain, arguments[i]);
        if (!encoded) {
            NETWORK_TRACE("S not relayed function=%04x argument=%ld type=%d", function_index, i, type);
            return;
        }
    }
    record(entry);
}

void simulation_campaign_state_record_global(short global_index, long value)
{
    if (campaign_state_is_host() && hs_global_is_relayed(global_index))
        record_simple(_command_set_global, 2, (unsigned short)global_index, value);
}

void simulation_campaign_state_record_global_event(long event_type)
{
    if (event_type != 2 && event_type != 5)
        return;
    record_simple(_command_global_event, 1, event_type, 0);
    send_log(true); // the game can be over before the next simulation update
}

void simulation_campaign_state_record_zone_set(long zone_set_index, bool begin)
{
    record_simple(begin ? _command_begin_zone_set : _command_switch_zone_set, 1, zone_set_index, 0);
}

void simulation_campaign_state_record_checkpoint()
{
    record_simple(_command_checkpoint, 0, 0, 0);
}

void simulation_campaign_state_record_line(long unit_index, long sound_index, long playback_label, float scale)
{
    if (!campaign_state_is_host() || sound_index == -1 || unit_index == -1)
        return;
    command entry = {};
    entry.function = _command_line;
    entry.count = 4;
    entry.time = game_time_get();
    if (!encode_object(entry, 0, unit_index))
        return;
    long scale_bits;
    memcpy(&scale_bits, &scale, sizeof(scale_bits));
    entry.set(1, campaign_protocol::_argument_plain, sound_index);
    entry.set(2, campaign_protocol::_argument_plain, playback_label);
    entry.set(3, campaign_protocol::_argument_plain, scale_bits);
    record(entry);
}

void simulation_campaign_state_send_speech(long unit_index, const unit_speech_item *speech)
{
    c_simulation_world *world = campaign_state_world();
    if (!world || !world->is_authority() || !campaign_state_is_host() || speech->sound_index == -1)
        return;
    command unit = {};
    if (!encode_object(unit, 0, unit_index) || unit.kind(0) != campaign_protocol::_argument_entity)
        return;
    s_speech_message message = {};
    message.header.in_sequence = true;
    message.header.id = k_speech_identifier;
    message.game_instance = tls_game_globals()->options.game_instance;
    message.entity_index = entity_from_gamestate(unit.arguments[0]);
    message.sound_index = speech->sound_index;
    message.type = speech->type;
    message.delay = speech->delay;
    send_moment(world, &message, sizeof(message));
}

void simulation_campaign_state_send_action(long unit_index, const action_request *request)
{
    c_simulation_world *world = campaign_state_is_host() ? campaign_state_world() : 0;
    if (!world || !world->is_authority())
        return;
    const unit_datum *unit = (const unit_datum *)object_try_and_get_and_verify_type(unit_index, object_type_mask(_hs_type_unit));
    if (!unit || unit->unit.player_index != -1 || unit->object.object_type == _object_type_vehicle ||
        unit->object.gamestate_index == -1)
        return;
    s_action_message message = {};
    message.request = *request;
    if (!action_prepare(&message.request))
        return;
    message.entity_index = entity_from_gamestate(unit->object.gamestate_index);
    if (message.entity_index == -1)
        return;
    message.target_entity_index = -1;
    if (request->action == _action_custom_animation && request->custom_animation.target != -1) {
        const object_datum *target = (const object_datum *)object_try_and_get_and_verify_type(request->custom_animation.target, ~0ul);
        if (target && target->gamestate_index != -1)
            message.target_entity_index = entity_from_gamestate(target->gamestate_index);
    }
    message.header.in_sequence = true;
    message.header.id = k_action_identifier;
    message.game_instance = tls_game_globals()->options.game_instance;
    NETWORK_TRACE("S action tick=%ld entity=%08lx action=%ld", game_time_get(), message.entity_index, request->action);
    send_moment(world, &message, sizeof(message));
}

void simulation_campaign_state_apply_pose(unit_datum *unit)
{
    if (!campaign_state_is_client() || unit->object.object_type != _object_type_biped ||
        unit->unit.player_index != -1 || unit->unit.simulation_player_index != -1 ||
        unit->object.gamestate_index == -1 || unit->object.parent_object_index != -1 ||
        (unit->object.damage_flags & 4) || g_campaign_state.waiting_for_map_reset)
        return;
    const long entity = entity_from_gamestate(unit->object.gamestate_index);
    const auto &remote = g_campaign_state.remote[entity & 255];
    if (!remote.valid || remote.pose.entity != entity || network_time_get() - remote.received > 1100) // a far unit's pose comes about once a second
        return;
    switch (remote.pose.mode) {
    case _string_id_combat: case _string_id_patrol: case _string_id_asleep:
    case _string_id_armored: case _string_id_protected: case _string_id_berserk:
    case _string_id_flee: case _string_id_flaming: case _string_id_stunned:
        unit->unit.animation_state = remote.pose.mode;
        break;
    }
    // Never override a live control stream, an action or a player.
    if (unit->unit.simulation_actor_datum_index == -1 && unit->unit.simulation_player_identifier == -1 &&
        !unit->unit.m_unit_flags.test(_unit_flag_running_blindly) &&
        !unit->unit.m_unit_flags.test(_unit_flag_suppress_control)) {
        unit->unit.throttle.i = remote.pose.x / 127.0f;
        unit->unit.throttle.j = remote.pose.y / 127.0f;
        unit->unit.throttle.k = remote.pose.z / 127.0f;
    }
}

bool simulation_campaign_state_is_client() { return campaign_state_is_client(); }

bool simulation_campaign_state_send_cutscene_skip()
{
    if (!campaign_state_is_client())
        return false;
    c_simulation_world *world = campaign_state_world();
    c_simulation_view *view = world ? world->get_authority_view() : 0;
    const unsigned long now = network_time_get();
    if (view && view->established() && now - g_campaign_state.skip_sent >= 1000) {
        s_request_message request = {};
        request.header.in_sequence = true;
        request.header.id = k_skip_identifier;
        request.game_instance = tls_game_globals()->options.game_instance;
        view->send_message(_network_message_type_test, sizeof(request), &request, false);
        g_campaign_state.skip_sent = now;
    }
    return true;
}

bool simulation_campaign_state_take_cutscene_skip()
{
    const bool requested = g_campaign_state.skip_requested;
    g_campaign_state.skip_requested = false;
    return requested && campaign_state_is_host();
}

void simulation_campaign_state_record_cutscene_skip()
{
    record_simple(_command_cutscene_skip, 0, 0, 0);
}

// ---- the host's world goes back to a checkpoint, or its map starts again

namespace {

// The replicated entities of the checkpoint's objects: the objects and their gamestate entities came back with it, the
// network's half of them did not.
void rebuild_entities(c_simulation_world *world)
{
    c_data_iterator<s_simulation_gamestate_entity_datum> iterator;
    long rebuilt = 0;
    iterator.begin(tls_simulation_gamestate_entity_data());
    while (iterator.next()) {
        s_simulation_gamestate_entity_datum *entity = iterator.get_datum();
        const object_datum *object = entity->entity_index != -1 || entity->object_index == -1 ? 0 :
            (const object_datum *)object_try_and_get_and_verify_type(entity->object_index, ~0ul);
        if (!object || object->gamestate_index != iterator.get_index())
            continue;
        // As simulation_action_object_create: one picked up since counts as it did when it was made, on its own.
        const e_simulation_entity_type type = simulation_entity_type_from_object_creation(object->definition_index, -1,
            (object->recycling_flags & 2) != 0);
        if ((long)type != -1)
            rebuilt += simulation_entity_create(type, entity->object_index, iterator.get_index()) != -1;
    }
    // What describes one to a client names others (what it is attached to), so all of them first.
    iterator.begin(tls_simulation_gamestate_entity_data());
    while (iterator.next())
        if (iterator.get_datum()->entity_index != -1)
            world->m_distributed_world->m_entity_database.entity_capture_creation_data(iterator.get_datum()->entity_index);

    long actors = 0;
    c_object_iterator<unit_datum> units;
    units.begin(object_type_mask(_hs_type_unit), 0);
    while (units.next()) {
        unit_datum *unit = units.get_datum();
        if (unit->unit.simulation_actor_datum_index != -1) {
            unit->unit.simulation_actor_datum_index = world->create_actor(-1, units.get_index());
            ++actors;
        }
    }
    char text[128];
    csnzprintf(text, sizeof(text), "campaign netcode: checkpoint loaded at tick %d, %ld objects and %ld actors are sent again",
        (int)game_time_get(), rebuilt, actors);
    port_net_note(text);
}

} // namespace

void simulation_campaign_state_host_reload_begin()
{
    c_simulation_world *world = campaign_state_world();
    if (!world || !world->is_authority() || !campaign_state_is_host())
        return;
    world->reset_world();
    s_simulation_world_view_iterator iterator;
    world->iterator_begin(&iterator, 20);
    c_simulation_view *view;
    while (world->iterator_next(&iterator, &view))
        view->reopen();
    // The host waits for the others, as it does at the start of a mission.
    world->change_state_joining(g_simulation_globals.watcher->m_machine_valid_mask);
}

void simulation_campaign_state_host_reload_loaded()
{
    if (campaign_state_world() && campaign_state_is_host())
        simulation_gamestate_entities_notify_simulation_world_reset();
}

void simulation_campaign_state_host_reload_end()
{
    c_simulation_world *world = campaign_state_world();
    if (!world || !world->is_authority() || !campaign_state_is_host())
        return;
    rebuild_entities(world);
    g_campaign_state.log.truncate_after(game_time_get());
    restart_host_log();
}

bool simulation_campaign_state_follow_host_reload(c_simulation_view *view)
{
    c_simulation_world *world = campaign_state_world();
    if (!world || world->is_authority() || !campaign_state_is_client() || view != world->get_authority_view())
        return false;
    g_campaign_state.log.clear();
    g_campaign_state.generation = 0;
    g_campaign_state.speech_count = 0;
    g_campaign_state.action_count = 0;
    restart_client_commands();
    g_campaign_state.waiting_for_map_reset = true; // it comes once the view is established again
    view->reopen();
    world->change_state_joining(0);
    return true;
}

bool simulation_campaign_state_protects_object(long object_index)
{
    const object_datum *object = (const object_datum *)object_try_and_get_and_verify_type(object_index, ~0ul);
    return g_applying && object && object->gamestate_index != -1;
}

void simulation_campaign_state_release_object(long object_index)
{
    const object_datum *object = (const object_datum *)object_try_and_get_and_verify_type(object_index, ~0ul);
    if (!object || object->gamestate_index == -1)
        return;
    const long gamestate_index = object->gamestate_index;
    s_simulation_gamestate_entity_datum *entity = (s_simulation_gamestate_entity_datum *)
        datum_try_and_get(tls_simulation_gamestate_entity_data(), gamestate_index);
    if (entity && entity->object_index == object_index)
        entity->object_index = -1;
    object_detach_gamestate_entity(object_index, gamestate_index);
}

bool simulation_campaign_state_applying() { return g_applying; }
long *simulation_campaign_state_applying_arguments() { return g_applying_arguments; }

void simulation_campaign_state_apply()
{
    c_simulation_world *world = campaign_state_world();
    if (!world || world->is_authority() || !campaign_state_is_client())
        return;
    c_simulation_view *view = world->get_authority_view();
    if (!view || !view->established())
        return;
    s_campaign_state &state = g_campaign_state;
    if (!state.requested || state.requested_connection != view->get_connection_identifier()) {
        s_request_message request = {};
        request.header.in_sequence = true;
        request.header.id = k_request_identifier;
        request.game_instance = tls_game_globals()->options.game_instance;
        view->send_message(_network_message_type_test, sizeof(request), &request, false);
        state.requested = true;
        state.requested_connection = view->get_connection_identifier();
    }
    for (long i = 0; i < state.speech_count; ++i)
        speak(state.speech[i]);
    state.speech_count = 0;
    // Each unit's in order: one that has to wait for its unit keeps that unit's later ones waiting by the same rule.
    long waiting = 0;
    for (long i = 0; i < state.action_count; ++i)
        if (!act(state.actions[i]) && network_time_get() - state.actions[i].arrived < k_object_wait_msec)
            state.actions[waiting++] = state.actions[i];
    state.action_count = waiting;
    if (state.waiting_for_map_reset)
        return;

    // The host marks a player as in the game and tells a client so through the multiplayer engine, which a campaign has
    // not. Without it a client counts no players, and a cutscene leaves out what it shows for that number of them.
    c_data_iterator<player_datum> players;
    players.begin(tls_player_data());
    while (players.next()) {
        player_datum *player = players.get_datum();
        if (!(player->flags & 2)) // left the game
            player->flags |= 1;
    }

    for (long made = 0; made < k_commands_per_tick; ++made) {
        command entry;
        const int size = campaign_protocol::decode_command(state.log.words + state.cursor, state.log.count - state.cursor, entry);
        if (!size)
            return;
        const bool history = campaign_protocol::command_is_history(entry.time, state.host_time, game_seconds_to_ticks_round(3.0f));
        const long next = state.cursor + size;
        bool map_changes = false;
        e_result result = _made;
        long missing = -1;
        switch (entry.function) {
        case _command_set_global:
            if (entry.count == 2 && hs_global_is_relayed((short)entry.arguments[0]))
                hs_global_set_from_host((short)entry.arguments[0], entry.arguments[1]);
            else
                result = _refused;
            break;
        case _command_global_event:
            simulation_queue_game_global_event_apply_from_host(entry.arguments[0]);
            break;
        case _command_switch_zone_set:
        case _command_begin_zone_set:
            if (later_zone_switch(next))
                break;
            if (entry.function == _command_switch_zone_set)
                main_switch_zone_set(entry.arguments[0]);
            else
                main_set_active_zone_set(entry.arguments[0]);
            // The host's next commands came after its map had changed. The main loop changes this one's between ticks.
            map_changes = true;
            break;
        case _command_line:
            result = make_line(entry, history, &missing);
            break;
        case _command_allegiance:
            if (entry.count == 1 + k_allegiance_words && (unsigned long)entry.arguments[0] < 2)
                memcpy(entry.arguments[0] ? tls_game_allegiance_globals()->enemy_bits : tls_game_allegiance_globals()->relation_bits,
                    &entry.arguments[1], k_allegiance_words * sizeof(long));
            else
                result = _refused;
            break;
        case _command_checkpoint:
            if (!history)
                chud_messaging_special_save(true);
            break;
        case _command_cutscene_skip:
            // Only the fade: the map reset that follows the host's checkpoint load clears it.
            if (!history) {
                cinematic_globals->skip = true;
                cinematic_globals->start_time = game_time_get();
                cinematic_globals->skip_end_time = 0x7fffffff;
            }
            break;
        default:
            result = make_call(entry, history, &missing);
            break;
        }
        if (result == _object_missing && !history && !object_known_missing(missing) && !game_is_ending(next)) {
            const unsigned long now = network_time_get();
            if (!state.wait_start)
                state.wait_start = now ? now : 1;
            if (now - state.wait_start < k_object_wait_msec)
                return; // in order: what follows can depend on it
            state.missing[state.missing_count++ % k_missing_count] = missing;
        }
        state.wait_start = 0;
        if (result != _made)
            NETWORK_TRACE("S %s tick=%d function=%04x", result == _refused ? "refused" : "object missing", entry.time, entry.function);
        state.cursor = next;
        if (map_changes)
            return;
    }
}
#endif
