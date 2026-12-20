// Stand-ins for an offline two-player game. Compile the same observer,
// serializer and frame controller as the disposable playback build.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "fixture_settings.h"
#define N5_CPU_FIXTURE

struct game_options {
    int game_mode = 2, map_id = 360, determinism_version = 4, game_tick_rate = 30;
    unsigned random_seed = N5_SEED;
    bool record_saved_film = true;
    int game_playback, playback_length_in_ticks, playback_start_in_ticks;
};
static struct { game_options options; } game;
static auto game_globals = &game;
static struct { bool loop_exit_requested; } main_globals;
static struct {
    int get_mode() const { return 0; }
    int get_storage_used() const { return 0; }
    int get_current_tick() const { return N5_TICKS; }
    game_options original;
    const auto *get_options() const { return &original; }
} film;
static struct { decltype(film) &film; } g_saved_film_timer_globals{film};
static bool saved_film_initialize_from_name(int, const char *s) { return !strcmp(s, "cache1:\\n5.film"); }
static unsigned long now;
static unsigned long GetTickCount() { return now; }
static int launches;
static void main_menu_launch() { ++launches; }
extern "C" void port_write_error(const char *s) { std::fputs(s, stdout); }

struct vector3 { float n[3]; };
struct object_datum {
    int parent_object_index = -1;
    vector3 position, linear_velocity, forward, up;
    float body_vitality, shield_vitality;
};
static object_datum objects[2];
static object_datum *object_try_and_get_and_verify_type(int slot, unsigned long) { return &objects[slot]; }
struct player_datum {
    struct { struct { int team; } host; } configuration;
    int unit_index, respawn_timer, death_timer, count;
};
static player_datum players[2];
static bool reverse;
struct c_player_in_game_iterator {
    int index;
    void begin() { index = -1; }
    bool next() { return ++index < 2; }
    int get_absolute_index() { return reverse ? 1 - index : index; }
    int get_index() { return get_absolute_index() + 65536; }
    const player_datum *get_datum() { return &players[get_absolute_index()]; }
};
static int game_engine_get_player_score(int index, bool combined) { return (index & 1) + combined; }
static long game_engine_get_round() { return 0; }
static bool game_engine_in_round() { return true; }
static struct { int game_engine_state, desired_game_engine_state, round_start_time, timer_seconds, state_change_timer; } engine;
static auto game_engine_globals = &engine;
static struct { int time; } clock_data;
static auto game_time_globals = &clock_data;
static unsigned random_value;
static unsigned *tls_random_seed() { return &random_value; }
static struct { int current; int peek() { return current; } } g_saved_film_playback_tick;
struct s_simulation_update_metadata { int film_storage_used; };
struct simulation_update {
    int update_number;
    unsigned flags, player_valid_mask;
    int verify_game_time;
    unsigned verify_random;
};

#include "driver.inl"
#include "observe.inl"

int main(int argc, char **argv)
{
    const char *test = argc > 1 ? argv[1] : "ok";
    reverse = !strcmp(test, "reverse");
    for (int i = 0; i < 30; ++i) n5_menu_tick();
    n5_options(&game.options);
    if (!strcmp(test, "stall")) {
        now = 30001;
        n5_frame();
        return 0;
    }
    if (game.options.game_playback != 1 || game.options.record_saved_film || launches != 1) return 1;
    random_value = 0x80000000u;
    for (int i = 0; i < N5_TICKS; ++i) {
        unsigned before = random_value++;
        clock_data.time = i + 1;
        g_saved_film_playback_tick.current = i;
        for (int p = 0; p < 2; ++p) {
            players[p].unit_index = i == 2 && p == 0 ? -1 : p;
            players[p].count = -1;
            players[p].configuration.host.team = p;
            objects[p].position.n[0] = float(i + p + 1);
            objects[p].linear_velocity.n[2] = -0.5f;
            objects[p].forward.n[0] = objects[p].up.n[2] = 1;
            objects[p].body_vitality = objects[p].shield_vitality = 1;
        }
        if (i == 4 && !strcmp(test, "drift"))
            objects[1].position.n[0] = 0x1.800002p+2f; // one bit above 6.0f
        int applied = i + (i == 4 && !strcmp(test, "skip"));
        n5::observed({i, 1, 3, i, before}, {applied}, i, before);
        n5_frame();
        if (main_globals.loop_exit_requested) return 0;
    }
    if (launches != 2) return 1;
    for (int i = 0; i < 45; ++i) n5_menu_tick();
    return !main_globals.loop_exit_requested;
}
