// PC only (no retail counterpart): the host's scripts in a predicted campaign game. See
// include/networking/simulation_campaign_state.h.
#if !defined(_XBOX) || defined(__clang__)
#include <string.h>
#include "networking/simulation_campaign_state.h"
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
#include "simulation/game_interface/simulation_game_entities.h"
#include "game/game_globals_storage.h"
#include "game/game_runtime_globals.h"
#include "game/game_time_access.h"
#include "game/game_time.h"
#include "game/game_time_inline.h"
#include "hs/hs_function.h"
#include "hs/hs_function_definition.h"
#include "hs/hs_types.h"
#include "interface/chud/chud_messaging.h"
#include "main/main.h"
#include "memory/tls_globals.h"
#include "objects/objects.h"
#include "objects/object_datum.h"
#include "objects/object_name_list.h"
#include "scenario/scenario.h"
#include "scenario/scenario_tag.h"
#include "sound/game_sound_definitions.h"
#include "sound/game_sound.h"
#include "sound/scripted_sound_constants.h"
#include "tag_files/tag_groups.h"
#include "units/unit_dialogue.h"
#include "units/unit_speech_item.h"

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
};

enum
{
    k_batch_identifier = 0xca31,   // host to client: part of the log
    k_request_identifier = 0xca32, // client to host: send it, from the start
    k_speech_identifier = 0xca33,  // host to client: an actor speaks now
    k_log_words = 1 << 17,         // half a megabyte: some twenty thousand commands
    k_function_count_max = 2048,
    k_batches_per_update = 4,
    k_commands_per_tick = 512,
    k_object_wait_msec = 1500,     // an object the host named can still be on its way
    k_missing_count = 16,
    k_speech_count = 16,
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

// The host's side of one client. A view's slot can be used again by another machine.
struct s_recipient
{
    long datum;
    unsigned long connection;
    bool requested;
    long cursor;
};

struct s_campaign_state
{
    campaign_protocol::command_log<k_log_words> log;
    unsigned long generation;
    bool full;

    s_recipient recipients[15]; // host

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
            entry.set(index, campaign_protocol::_argument_entity, entity->entity_index);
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
        for (long batch = 0; (urgent || batch < k_batches_per_update) && recipient->cursor < g_campaign_state.log.count; ++batch) {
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
            const long size = (long)offsetof(s_batch_message, data) + message.words * 4;
            view->send_message(_network_message_type_test, size, &message, false);
            NETWORK_TRACE("S send view=%ld start=%ld words=%ld", view->get_world_view_index(), message.start, message.words);
            recipient->cursor += message.words;
        }
    }
}

void restart_client_commands()
{
    g_campaign_state.cursor = 0;
    g_campaign_state.waiting_for_map_reset = false;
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
        g_campaign_state.full = false;
        ++g_campaign_state.generation;
        for (s_recipient &recipient : g_campaign_state.recipients)
            recipient.cursor = 0;
    }
    restart_client_commands();
    players_predicted_campaign_initialize_for_new_map();
}

void simulation_campaign_state_dispose_from_old_map()
{
    memset(&g_campaign_state, 0, sizeof(g_campaign_state));
    restart_client_commands();
}

void simulation_campaign_state_update()
{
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
        if (!campaign_state_is_host() || !view->is_client_view() || size != (long)sizeof(s_request_message) ||
            request.header.id != k_request_identifier)
            return;
        if (s_recipient *recipient = recipient_for(view)) {
            recipient->requested = true;
            recipient->cursor = 0;
        }
        return;
    }

    if (campaign_state_is_client() && view == world->get_authority_view() && request.header.id == k_speech_identifier) {
        if (size == (long)sizeof(s_speech_message) && g_campaign_state.speech_count < k_speech_count)
            g_campaign_state.speech[g_campaign_state.speech_count++] = *(const s_speech_message *)storage;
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
    message.entity_index = unit.arguments[0];
    message.sound_index = speech->sound_index;
    message.type = speech->type;
    message.delay = speech->delay;
    s_simulation_world_view_iterator iterator;
    world->iterator_begin(&iterator, 20);
    c_simulation_view *view;
    while (world->iterator_next(&iterator, &view)) {
        if (!view->established() || view->observer_channel_backlogged(_network_message_type_test))
            continue;
        const s_recipient *recipient = recipient_for(view);
        if (recipient && recipient->requested)
            view->send_message(_network_message_type_test, sizeof(message), &message, false);
    }
}

bool simulation_campaign_state_active() { return campaign_state_is_host() || campaign_state_is_client(); }
bool simulation_campaign_state_follows_host_zone_set() { return campaign_state_is_client(); }

bool simulation_campaign_state_protects_object(long object_index)
{
    const object_datum *object = (const object_datum *)object_try_and_get_and_verify_type(object_index, ~0ul);
    return g_applying && object && object->gamestate_index != -1;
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
    if (state.waiting_for_map_reset)
        return;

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
        case _command_checkpoint:
            if (!history)
                chud_messaging_special_save(true);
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
