#ifndef ITEMS_HIT_REGISTRATION_H
#define ITEMS_HIT_REGISTRATION_H

#include "game/game_simulation_types.h"

// PC multiplayer. This is per-query state only, never a tag or a network flag.
// Bits 1..14 of object_flags select object types. Only a marked projectile
// query may look back over the tip of its last uninterrupted segment.
namespace hit_registration
{
    static const unsigned long continuing_round = 0x80000000UL;
    static const float lookback = 0.25f;

    enum
    {
        battle_rifle = 11,
        carbine = 12,
        sniper_rifle = 14,
        beam_rifle = 15
    };

    inline bool precision_round(unsigned char report)
    {
        return report == battle_rifle || report == carbine || report == sniper_rifle || report == beam_rifle;
    }

    inline bool barrel_already_updated(long game_mode, int simulation, bool host_live_fire,
        short prediction_type, unsigned char report)
    {
        // weapon_update has already advanced the host's firing error on this
        // barrel. A client-originated event still needs its first increment.
        return game_mode == 2 && simulation == _game_simulation_distributed_server && host_live_fire &&
            prediction_type == 2 && (report == battle_rifle || report == carbine);
    }

    inline bool can_check_entry(unsigned char report, float travelled, bool collided, bool player_shot,
        float radius, float gravity)
    {
        return player_shot && !collided && travelled >= lookback && radius == 0.0f && gravity == 0.0f &&
            precision_round(report);
    }

    inline bool continuous_target(long object_index, long current_unit, int ticks_with_unit, unsigned long player_flags)
    {
        // game_engine_update_player starts at zero on a new life. The
        // teleporter sets bit 9 until the player clears its receiving area.
        return object_index == current_unit && ticks_with_unit > 0 && !(player_flags & (1UL << 9));
    }
}

#endif
