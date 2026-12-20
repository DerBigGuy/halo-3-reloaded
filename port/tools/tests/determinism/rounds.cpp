// Windows CPU fixture for the time-limit branch. Keep the state and timer
// arithmetic in the extracted methods. No scoring, player physics, events,
// network, stat storage or object allocation in this fixture.
#include <cstdio>
#include <cstdlib>

struct game_globals_storage { struct { long game_simulation = 1; } options; bool game_finished_state; };
struct clock_state { long ticks_per_second = 30, time; };
struct game_state {
    long game_engine_index, game_engine_state = 1, desired_game_engine_state = 1;
    long round_start_time, round_index, timer_seconds, state_change_timer, flags;
    struct { void dispose_from_old_round() {} } candy_monitor_manager;
};
static game_globals_storage globals;
static auto *game_globals = &globals;
static clock_state clock_data;
static auto *game_time_globals = &clock_data;
static game_state state;
static auto *game_engine_globals = &state;
struct { bool active, finished; } g_game_results_globals;

struct c_game_engine {
    long get_time_left_in_ticks(long ticks, bool, bool) const { return ticks; }
    void prepare_for_new_state(long) const {}
    void player_hump(long) const {}
    long get_score_to_win_round() const { return 25; }
};
static c_game_engine engine;
static auto current_game_engine() { return &engine; }
static auto current_game_engine_entry() { return &engine; }
static auto get_current_entry() { return &engine; }
static auto game_engine_time_current_engine(long) { return &engine; }

struct traits_stub {
    struct {
        long m_shield_multiplier;
        void set_shield_multiplier_setting(long, bool) {}
    } m_shield_vitality_traits;
};
struct rules_stub {
    long round_time_limit_minutes, lives_per_round;
    traits_stub base_player_traits;
    auto get_active_variant() { return &engine; }
};
static rules_stub rules;
static auto current_game_variant() { return &rules; }
static auto game_engine_get_current_variant() { return &rules; }
struct player_datum { long count, flags; traits_stub traits; };
template<typename T> struct c_data_iterator {
    struct { long index; } m_iterator;
    T *m_datum;
    void begin(void *) {}
};
static void *player_data;
static bool c_data_iterator_advance(c_data_iterator<void> *) { return false; }
struct c_player_in_game_iterator {
    c_data_iterator<player_datum> m_iterator;
    void begin() {}
    bool next() { return false; }
};
struct c_game_statborg { bool m_stats_started; };
static c_game_statborg *game_engine_get_statborg() { return nullptr; }
static void game_statborg_start_stats(c_game_statborg *) {}
struct s_game_engine_event_data {
    long type, data, event, identifier, flags, cause_player_index, cause_team_index;
    long effect_player_index, effect_team_index, data_word;
};
static void game_engine_initialize_event(int, int, s_game_engine_event_data *) {}
static void game_engine_send_event(s_game_engine_event_data *) {}
static void simulation_action_game_engine_globals_update(int) {}
static void simulation_action_game_engine_player_update(int, int) {}
static void game_engine_initialize_for_new_round() {}
static bool thread_state_test() { return false; }
static bool game_is_finished() { return false; }
static long game_time_get() { return clock_data.time; }
static long game_tick_rate() { return clock_data.ticks_per_second; }
static float game_tick_length() { return 1.0f / game_tick_rate(); }
static long game_engine_choose_winner_index() { return -1; }
enum { game_engine_end_condition_round_end_time_ran_out, game_engine_end_condition_game_end_exceeded_maximum_rounds };
static void game_engine_end_game(long) { std::abort(); }
void game_engine_end_round_internal(bool);
static void game_engine_end_round_with_winner(long, bool, long) { game_engine_end_round_internal(false); }

#include "engine.inl"

int main(int argc, char **argv)
{
    if (argc != 2) return 1;
    rules.round_time_limit_minutes = std::atoi(argv[1]);
    for (int flags; (flags = std::getchar()) != EOF;) {
        flags -= 'A';
        if (flags & 1) {
            game_engine_update_after_game_update_state();
            game_engine_check_for_round_winner();
            game_engine_update_after_game();
            ++clock_data.time;
        }
        std::printf("%ld %ld %d %ld %ld %ld %ld %ld\n", clock_data.time, game_engine_get_round(),
                    (int)game_engine_in_round(), state.game_engine_state, state.desired_game_engine_state,
                    state.round_start_time, state.timer_seconds, state.state_change_timer);
    }
    return 0;
}
