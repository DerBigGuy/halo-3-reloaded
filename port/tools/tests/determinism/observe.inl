// Included only by the generated copy of game.cpp. Read the completed update
// on the simulation thread before its queues are destroyed.
#ifndef N5_CPU_FIXTURE
#include "game/game_engine_scoring_globals.h"
#include "game/game_engine_globals.h"
#include "saved_games/saved_film_tick.h"
#endif
#include "state.h"

extern "C" void n5_error(const char *);
extern "C" void n5_tick(long mode, const n5::tick *result);

namespace n5
{
    static bool collect_players(tick &t)
    {
        unsigned seen = 0;
        c_player_in_game_iterator it;
        it.begin();
        while (it.next()) {
            unsigned slot = it.get_absolute_index();
            if (slot >= 2 || (seen & (1u << slot))) return false;
            seen |= 1u << slot;
            auto &p = t.slots[slot];
            const auto *datum = it.get_datum();
            p.team = datum->configuration.host.team;
            p.score = game_engine_get_player_score(it.get_index(), true);
            p.pending = game_engine_get_player_score(it.get_index(), false);
            p.respawn = datum->respawn_timer;
            p.death = datum->death_timer;
            p.lives = datum->count;
            if (datum->unit_index == -1) continue;
            const auto *unit = (const object_datum *)object_try_and_get_and_verify_type(datum->unit_index, ~0UL);
            if (!unit) return false;
            p.present = 1;
            p.attached = unit->parent_object_index != -1;
            for (int i = 0; i < 3; ++i) {
                p.position[i] = unit->position.n[i];
                p.velocity[i] = unit->linear_velocity.n[i];
                p.forward[i] = unit->forward.n[i];
                p.up[i] = unit->up.n[i];
            }
            p.body = unit->body_vitality;
            p.shield = unit->shield_vitality;
        }
        return seen == 3;
    }

    static void observed(const simulation_update &update, const s_simulation_update_metadata &metadata,
                         long before, unsigned seed)
    {
        const auto &options = game_globals->options;
        if (options.game_mode == 3) return;
        if (options.game_mode != 2 || options.game_playback != 1 || !game_engine_globals) {
            n5_error("unexpected game mode");
            return;
        }
        tick t = {};
        t.applied = metadata.film_storage_used;
        if (t.applied != g_saved_film_playback_tick.peek()) {
            n5_error("playback tick disagrees with the applied update");
            return;
        }
        t.number = update.update_number;
        t.flags = (unsigned short)update.flags;
        t.mask = update.player_valid_mask;
        t.verify_time = update.verify_game_time;
        t.verify_seed = update.verify_random;
        t.before = before;
        t.seed_before = seed;
        t.after = game_time_globals->time;
        t.seed_after = *tls_random_seed();
        t.map = options.map_id;
        t.round = game_engine_get_round();
        t.active = game_engine_in_round();
        t.state = game_engine_globals->game_engine_state;
        t.desired = game_engine_globals->desired_game_engine_state;
        t.start = game_engine_globals->round_start_time;
        t.remaining = game_engine_globals->timer_seconds;
        t.timer = game_engine_globals->state_change_timer;
        if (!collect_players(t)) {
            n5_error("missing player, extra player or unavailable unit");
            return;
        }
        n5_tick(2, &t);
    }
}
