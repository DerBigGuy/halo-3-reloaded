#ifndef NETWORKING_SIMULATION_CAMPAIGN_STATE_H
#define NETWORKING_SIMULATION_CAMPAIGN_STATE_H

// PC only: a predicted campaign game's scripts (networking/campaign_netcode_setting.h). Retail's distributed simulation
// creates a mission's scripts on the host only, and replicates the units, vehicles, weapons, crates and devices they
// move, but nothing else they do: cutscenes, cameras, fades, titles, objectives, music, HUD, the zone set the mission
// is in, and the scenery and effects each machine keeps for itself. The host logs the calls its scripts make to the
// functions in k_campaign_relay_functions (hs_function_definitions.cpp) with their arguments, and sends the log to each
// client in order. A client makes the same calls, at its own script update.
//
// The log travels in the channel's reliable, ordered "test" message, which no released build sends and this one sends
// only in a predicted campaign game, where every machine has said it understands it.

#if !defined(_XBOX) || defined(__clang__)

class c_network_channel;
struct hs_function_definition;
struct unit_speech_item;

enum { k_simulation_campaign_state_message_size_max = 1024 };

enum e_campaign_relay_flags
{
    _campaign_relay_state = 0,         // leaves the game in some state: always made, however late
    _campaign_relay_transient = 1 << 0, // a moment (a sound, an effect, a title): not made while catching up
    _campaign_relay_local = 1 << 1,     // only on an object this machine has to itself; a replicated one follows the host's
};

struct s_campaign_relay_function
{
    void (*evaluate)(short function_index, long thread_index, bool initialize);
    unsigned long flags;
};
extern const s_campaign_relay_function k_campaign_relay_functions[]; // hs_function_definitions.cpp, ends with 0
extern const long k_campaign_relay_function_table_count;             // hs_function_table's entries

// A new map: forget everything. A map reset: the host's log starts again, a client's is made again from its start.
void simulation_campaign_state_initialize_for_new_map(bool map_reset);
void simulation_campaign_state_dispose_from_old_map();

// The host, once a simulation update: sends each client what it has not had.
void simulation_campaign_state_update();
// From the channel message handler.
void simulation_campaign_state_receive(c_network_channel *channel, long message_storage_size, const void *message);

// The host, from its scripts' threads (hs_runtime.cpp): a function is about to run with these arguments.
void simulation_campaign_state_record_call(short function_index, long argument_count, const long *arguments);
// The host: one of its scripts set a global the engine reads.
void simulation_campaign_state_record_global(short global_index, long value);
// The host, from main_switch_zone_set and main_set_active_zone_set: the mission goes to (or starts to load) a zone set.
void simulation_campaign_state_record_zone_set(long zone_set_index, bool begin);
// The host, from simulation_queue_game_global_event_apply and game_won: the events that end the game.
void simulation_campaign_state_record_global_event(long event_type);

// The host, from ai_scripting_play_sound_internal: a script has an actor say a line.
void simulation_campaign_state_record_line(long unit_index, long sound_index, long playback_label, float scale);
// The host, from ai_dialogue_queue_update: an actor speaks for itself. Sent as it happens and not logged: there are
// many, and a machine that catches up has missed them.
void simulation_campaign_state_send_speech(long unit_index, const unit_speech_item *speech);

// A client, at its script update (hs_runtime_update): makes the calls that have arrived.
void simulation_campaign_state_apply();
// While it does, hs_arguments_evaluate and hs_return have no script thread. The arguments are 0 otherwise.
bool simulation_campaign_state_applying();
long *simulation_campaign_state_applying_arguments();

// Whether this is a predicted campaign game at all. Nothing in one loads a checkpoint: the replicated objects would
// not go back with it. main.cpp drops the requests, players.cpp starts no cutscene skip (retail's is such a load), and
// when everyone is dead the players come back where the last checkpoint was (players_predicted_campaign_respawn).
bool simulation_campaign_state_active();
// The host, from game_save_update: a checkpoint is done, for the clients' message.
void simulation_campaign_state_record_checkpoint();
// players.cpp, for game.cpp and simulation_campaign_state.cpp; the host only.
void players_predicted_campaign_initialize_for_new_map();
void players_predicted_campaign_update();
void players_predicted_campaign_respawn();

// players.cpp: true on a client, whose zone set is the one the host sends, not the one its own player walked into.
bool simulation_campaign_state_follows_host_zone_set();
// objects.cpp: while a client makes the host's call, a replicated object is not its to delete.
bool simulation_campaign_state_protects_object(long object_index);

// hs_runtime.cpp: gives an engine global the value the host's script gave it.
void hs_global_set_from_host(short global_index, long value);
bool hs_global_is_relayed(short global_index);
// simulation_queue_global_events.cpp: applies an event that ends the game as the host's simulation queue does there.
void simulation_queue_game_global_event_apply_from_host(long event_type);
#endif

#endif // NETWORKING_SIMULATION_CAMPAIGN_STATE_H
