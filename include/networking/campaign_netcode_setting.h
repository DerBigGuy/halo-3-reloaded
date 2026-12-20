#ifndef NETWORKING_CAMPAIGN_NETCODE_SETTING_H
#define NETWORKING_CAMPAIGN_NETCODE_SETTING_H

// PC: the Campaign Netcode setting ([network] campaign_predicted, HALO3_CAMPAIGN_PREDICTED; live: Start Menu >
// Settings > Network). Retail campaign co-op runs on the synchronous (lockstep) simulation: no machine but the host
// moves its player until the host has every machine's input for the tick. Predicted runs it on the distributed
// simulation of the multiplayer games: each machine moves its own player at once and the host's objects are
// replicated to it. The default is retail's.
//
// - Every peer in a campaign lobby advertises support, whatever its own setting. The seventeen peer status flags on the
//   wire all have a matchmaking use, and a squad leader keeps some of them after a matchmade game, so one flag proves
//   nothing: the signature is three that cannot go together (the match failed to start, its statistics failed to write,
//   and it was played to the end), next to the version of what the machines send each other. Only the squad session
//   of a campaign lobby carries them: nothing there reads those flags.
// - A host with the setting on starts a campaign game with the session's simulation protocol distributed when every
//   remote peer supports it, life_cycle_handler_start_game.cpp; each machine then takes the distributed simulation as
//   retail does for a multiplayer game (life_cycle_handler_in_game.cpp). Any other game keeps the protocol it had.
// - What a distributed campaign game needs that a multiplayer one does not: main_game.cpp / network_memory.cpp (the
//   distributed world's memory), hs_runtime.cpp (scripts wait for the players), players.cpp (no multiplayer variant),
//   simulation_campaign_state.cpp (the host's scripts' cutscenes, zone sets, objectives and sounds).

#if !defined(_XBOX) || defined(__clang__)
#include "networking/session/network_game_simulation_protocol_types.h"
extern "C" int __cdecl port_config_campaign_leader(void);
extern "C" int __cdecl port_config_campaign_predicted(void); // port/sdk/runtime/port_config.c

enum
{
    // Bump when builds can no longer play a predicted campaign game together (1 to 15).
    k_campaign_predicted_version = 1,
    k_campaign_predicted_version_shift = 2, // status flags 2 to 5
    k_campaign_predicted_signature = (1 << 7) | (1 << 9) | (1 << 15),
    k_campaign_predicted_peer_flags = k_campaign_predicted_signature |
        (k_campaign_predicted_version << k_campaign_predicted_version_shift),
    k_campaign_predicted_peer_mask = k_campaign_predicted_signature | (15 << k_campaign_predicted_version_shift)
};

// The Settings row's hint while a campaign lobby or game is up, 0 otherwise (life_cycle_handler_start_game.cpp).
const char *campaign_netcode_status_hint();

static inline bool campaign_peer_supports_predicted(unsigned long status_flags)
{
    return (status_flags & k_campaign_predicted_peer_mask) == k_campaign_predicted_peer_flags;
}

// The remote peers that have not said they support it. The host knows its own capabilities before its first
// membership update.
template<typename Membership>
static inline unsigned long campaign_missing_support(const Membership *membership)
{
    unsigned long missing = 0;
    for (long i = membership->get_first_peer(); i != -1; i = membership->get_next_peer(i)) {
        if (i != membership->local_peer_index() &&
            !campaign_peer_supports_predicted(membership->get_peer(i)->properties.status_flags.get_unsafe()))
            missing |= 1UL << i;
    }
    return missing;
}

static inline bool campaign_wait_for_support(bool requested, unsigned long missing, unsigned long elapsed_ms)
{
    // One normal peer-properties update (1 s) plus transit time.
    return requested && missing && elapsed_ms < 1500UL;
}

static inline e_network_game_simulation_protocol campaign_simulation_protocol(bool requested, unsigned long missing)
{
    return requested && !missing ? _network_game_simulation_protocol_distributed : _network_game_simulation_protocol_synchronous;
}

static inline bool campaign_netcode_setting_predicted(void)
{
    return port_config_campaign_predicted() != 0;
}

// main_game.cpp: whether the map memory is set up for a campaign game on the distributed simulation.
bool main_game_map_memory_distributed_campaign();
#endif

#endif // NETWORKING_CAMPAIGN_NETCODE_SETTING_H
