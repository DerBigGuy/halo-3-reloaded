// Standalone, one-pass Theater controller for a disposable offline build.
// Never count a render frame, a buffered read or a seek as an applied update.
#ifndef N5_CPU_FIXTURE
#include "saved_games/saved_film.h"
#include "saved_games/saved_film_globals.h"
#include "saved_games/saved_film_timer_storage.h"
#endif
#include "state.h"

extern "C" void port_write_error(const char *);

namespace n5
{
    enum phase { initial, opening, running, complete, leaving, stopped };
    static phase stage;
    static long menu, duration, ticks;
    static unsigned long last_progress;
    static bool setting(const char *key, const char *expected)
    {
        const char *s = getenv(key);
        return s && !strcmp(s, expected);
    }
}

extern "C" void n5_error(const char *message)
{
    if (n5::stage == n5::stopped) return;
    n5::stage = n5::stopped;
    port_write_error("[n5] error ");
    port_write_error(message);
    port_write_error("\n");
    main_globals.loop_exit_requested = 1;
}

static void n5_options(game_options *options)
{
    using namespace n5;
    if (stage != opening) return;
    const char *data = getenv("HALO3_DATA");
    if (!data || !*data || !setting("HALO3_N5", "1") || !setting("HALO3_CONFIG", "0") ||
        !setting("HALO3_LIVE_SERVER", ":") || !setting("HALO3_LAN", "0") ||
        !setting("HALO3_PORT_MAPPING", "0") || !setting("HALO3_MODDED_MAPS", "0") ||
        !setting("HALO3_CUSTOM_BOTS", "0") || getenv("HALO3_PROBE_MAP") || getenv("HALO3_PROBE_RECORD_FILM")) {
        n5_error("expected isolated offline profile");
        return;
    }
    if (!saved_film_initialize_from_name(0, "cache1:\\n5.film")) {
        n5_error("film open failed");
        return;
    }
    const auto &film = g_saved_film_timer_globals.film;
    duration = film.get_current_tick() + film.get_storage_used();
    const auto &recorded = *film.get_options();
    if (film.get_mode() != 0 || film.get_storage_used() || duration != N5_TICKS ||
        recorded.game_mode != 2 || recorded.map_id != 360 || recorded.determinism_version != 4 ||
        recorded.game_tick_rate != 30 || recorded.random_seed != N5_SEED) {
        n5_error("unexpected film header");
        return;
    }
    *options = recorded;
    options->game_playback = 1;
    options->record_saved_film = false;
    options->playback_length_in_ticks = duration;
    options->playback_start_in_ticks = 0;
    port_write_error("[n5] begin 1 " N5_FILM "\n");
    stage = running;
    last_progress = GetTickCount();
}

extern "C" void n5_menu_tick()
{
    using namespace n5;
    if (stage == stopped) return;
    ++menu;
    if (stage == initial && menu == 30) {
        stage = opening;
        last_progress = GetTickCount();
        main_menu_launch();
    } else if (stage == leaving && menu == 45) {
        port_write_error("[n5] end\n");
        stage = stopped;
        main_globals.loop_exit_requested = 1;
    } else if (menu > 240) {
        n5_error("menu transition timed out");
    }
}

extern "C" void n5_tick(long mode, const n5::tick *result)
{
    using namespace n5;
    if (stage == stopped) return;
    if (mode != 2 || stage != running || !result || result->applied != ticks || result->number != ticks) {
        n5_error("missing, extra or out-of-order applied update");
        return;
    }
    line output;
    port_write_error(output.encode(*result));
    last_progress = GetTickCount();
    if (++ticks == duration) stage = complete;
}

extern "C" void n5_frame()
{
    using namespace n5;
    if (stage == initial || stage == stopped || main_globals.loop_exit_requested) return;
    if (GetTickCount() - last_progress > 30000UL) {
        n5_error("no playback progress");
        return;
    }
    if (stage == complete) {
        stage = leaving;
        menu = 0;
        main_menu_launch();
    }
}
