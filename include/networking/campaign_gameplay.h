#ifndef NETWORKING_CAMPAIGN_GAMEPLAY_H
#define NETWORKING_CAMPAIGN_GAMEPLAY_H

#include "game/game_simulation_types.h"

namespace campaign_gameplay {

inline bool lockstep_campaign(long mode, long simulation)
{
    return mode == 1 && (simulation == _game_simulation_synchronous_server ||
                         simulation == _game_simulation_synchronous_client);
}

inline bool nearby_in_loaded_section(unsigned long active, unsigned long player_bsp,
                                     unsigned long source_bsp, float distance_squared)
{
    return player_bsp < 32 && (active & (1ul << player_bsp)) && player_bsp == source_bsp &&
           distance_squared <= 4.0f * 4.0f;
}

inline bool rack_matches(long requested, long parent, long child_gamestate, long parent_gamestate)
{
    // A missing reference can only identify a local-only rack.
    return child_gamestate == -1 && parent != -1 &&
           (requested == parent || (requested == -1 && parent_gamestate == -1));
}

inline signed char axis(float v)
{
    if (!(v >= -1.0f && v <= 1.0f))
        return 0;
    return (signed char)(v * 127.0f);
}

// Units in front of a viewer or in close combat get refreshed more frequently.
// Distant units still age into the budget. Never build a backlog of old poses.
inline unsigned pose_period(float distance_sq, bool in_front, bool firing, bool overflow)
{
    if (distance_sq <= 36 || (in_front && distance_sq <= 400) || (firing && distance_sq <= 900))
        return overflow ? 3 : 6;
    return distance_sq <= 1600 ? 12 : 30;
}

template<class T, unsigned N>
struct recent_queue {
    T items[N];
    unsigned head, count;
    void pop() { head = (head + 1) % N; --count; }
    void push(const T &item) {
        if (count == N) pop();
        items[(head + count++) % N] = item;
    }
    T &front() { return items[head]; }
};

template<class Actor, unsigned N>
inline long free_actor_slot(const Actor (&actors)[N])
{
    for (unsigned i = 0; i < N; ++i)
        if (!actors[i].exists())
            return (long)i;
    return -1;
}

}
#endif
