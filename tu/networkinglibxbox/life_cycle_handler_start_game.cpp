// networkinglibxbox/life_cycle_handler_start_game.obj: from the records 0x3b5d90 0x3e0c90 0x3e0d80 0x3e0e28 0x3e0f18 0x3e1048 0x3e1140
// @compiler xdk6130
// @flags /TP /O2 /Oc
#if !defined(_XBOX) || defined(__clang__)
#include "networking/campaign_netcode_setting.h"
#include "interface/gui_game_mode_types.h"
#include "networking/session/network_game_simulation_protocol_types.h"
#include "networking/network_time_access.h"
#include "networking/network_trace.h"
#include "networking/logic/network_life_cycle_session_helpers.h"
#endif
#include "game/game_types.h"
#include "networking/session/network_game_countdown_delayed_reason_types.h"
// @address 0x3cc1a8 ?set@c_peer_request_parameter@@QAA_NPBUs_peer_request@@@Z
// @address 0x3f9ad8 ?update_for_state_transition@c_life_cycle_state_handler_start_game@@UAA?AW4e_life_cycle_state_transition_type@@XZ
// @address 0x3f9da0 ?check_host@c_life_cycle_state_handler_start_game@@CA_NPAVc_network_session@@_NPA_N2@Z
#include <string.h>
#include "networking/transport/transport_security.h"
#include "networking/logic/life_cycle/life_cycle_handler_start_game.h"
#include "networking/logic/network_session_interface.h"
#include "networking/logic/network_join.h"
#include "networking/logic/network_join_queue_types.h"
#include "networking/session/network_session_types.h"
#include "networking/logic/life_cycle/peer_request_types.h"
#include "scenario/scenario.h"
#include "game/game_globals.h"
#include "scenario/scenario_tag.h"
#include "game/player_identifier_types.h"
#include "networking/session/network_session.h"
#include "networking/session/network_session_parameters.h"
// @address 0x3f9e98 ?set@?$c_generic_network_session_parameter@_K@@QAA_NPB_K@Z
// @address 0x3f9c70 ?set_unique_game_parameters@c_life_cycle_state_handler_start_game@@AAAXXZ
// @address 0x3f9b80 ?enter@c_life_cycle_state_handler_start_game@@UAAXPAVc_life_cycle_state_handler@@JPAX@Z
// @address 0x3b7480 ?is_host@c_network_session@@QBA_NXZ
// @address 0x3b7118 ?transport_secure_random@@YAXJPAE@Z
// @address 0x3b8d48 ?set@?$c_generic_network_session_parameter@_N@@QAA_NPB_N@Z
// @address 0x3cbf38 ?set@?$c_generic_network_session_parameter@W4e_campaign_difficulty_level@@@@QAA_NPBW4e_campaign_difficulty_level@@@Z
// @address 0x2073a8 ?generate_random_seed@@YAKXZ
// @address 0x3f99e8 ?update@c_life_cycle_state_handler_start_game@@UAAXXZ
#include "networking/session/network_session_parameters_base.h"
#include "networking/logic/life_cycle/life_cycle_handler_start_game_internals.h"
#include "networking/session/network_session_parameters_generic.h"
#include "networking/logic/life_cycle/life_cycle_state_transition_types.h"
#include "networking/session/network_session_parameter_session_types.h"
#include "networking/logic/life_cycle/life_cycle_handler_types.h"
#include "networking/logic/network_bandwidth_globals.h"
#include "networking/session/network_session_membership_api.h"
#include "math/random_math.h"
#include "networking/session/network_session_parameters_generic_set.h"

bool c_peer_request_parameter::set(const s_peer_request *value)
{
    bool result = false;
    if (set_allowed())
    {
        // match: 0x3cbf38: pointer __restrict qualifier prevents alias reload
        s_peer_request *__restrict current = &m_current;
        if (memcmp(current, value, sizeof(s_peer_request)) != 0 || !get_allowed())
        {
            *current = *value;
            set_update_required();
        }
        result = true;
    }
    return result;
}
e_life_cycle_state_transition_type c_life_cycle_state_handler_start_game::update_for_state_transition()
{
    e_life_cycle_state_transition_type transition = _life_cycle_state_transition_none;
    c_life_cycle_state_manager *manager = m_manager;
    c_network_session *squad = manager->m_active_squad_session;
    e_network_session_mode mode = squad->get_session_parameters()->m_parameters.session_mode.get();
    switch (mode)
    {
    case 2:
        transition = _life_cycle_state_transition_continue;
        break;
    case 3:
        manager->request_state_change(_life_cycle_state_in_game, 0, 0);
        transition = _life_cycle_state_transition_change;
        break;
    }
    return transition;
}
static __forceinline bool life_cycle_handler_start_game_delegating_host(const c_network_session *session)
{
    bool result = false;
    if (session->m_local_state == 8 && !session->m_local_state_data.host_handoff.host_leaving)
        result = true;
    return result;
}
static __forceinline bool life_cycle_handler_start_game_host_established(const c_network_session *session)
{
    return session->m_local_state == 6;
}
bool c_life_cycle_state_handler_start_game::check_host(
    c_network_session *session, bool allow_delegation,
    bool *require_random_delegation, bool *attempted_delegation)
{
    bool result = false;

    if ((session)->is_host())
    {
        bool can_delegate = allow_delegation;
        if (!network_bandwidth_globals.online_network_environment)
            can_delegate = false;

        if (!can_delegate)
        {
            result = true;
        }
        else
        {
            if (life_cycle_handler_start_game_delegating_host(session))
            {
                result = false;
            }
            else if (!life_cycle_handler_start_game_host_established(session))
            {
                result = false;
            }
            else if (!*attempted_delegation)
            {
                bool previous_require_random_delegation = *require_random_delegation;
                *require_random_delegation = false;
                *attempted_delegation = true;
                if ((session)->host_delegate_host(-1, true, previous_require_random_delegation))
                {
                    result = false;
                }
                else
                {
                    result = true;
                }
            }
            else
            {
                result = true;
            }
        }
    }
    else
    {
        *attempted_delegation = false;
        result = false;
    }

    return result;
}
template <>
bool c_generic_network_session_parameter<unsigned __int64>::set(const unsigned __int64 *parameter)
{
    bool result = false;
    if (set_allowed())
    {
        if (memcmp(&m_data, parameter, sizeof(m_data)) != 0 || !get_allowed())
        {
            m_data = *parameter;
            set_update_required();
        }
        result = true;
    }
    return result;
}
#if !defined(_XBOX) || defined(__clang__)
// Reset on every start, including rematches.
static unsigned long s_campaign_start_time;

// Iron sends everyone back to the checkpoint when one player dies, which a predicted game does not do
// (networking/simulation_campaign_state.h): a game with it stays lockstep.
static bool campaign_iron_skull(const c_network_session_parameters::s_network_session_parameters_internal &parameters)
{
    const long *skulls = parameters.campaign_active_primary_skulls.get();
    return skulls && (*skulls & 1) != 0;
}

const char *campaign_netcode_status_hint()
{
    c_network_session *session = 0;
    if (!network_life_cycle_in_squad_session(&session) || !session->established())
        return 0;
    const auto &params = session->get_session_parameters()->m_parameters;
    const e_gui_game_mode *mode = params.ui_game_mode.get();
    if (!mode || *mode != _gui_game_mode_campaign)
        return 0;
    const e_network_game_simulation_protocol *protocol = params.simulation_protocol.get();
    if (params.session_mode.get() == _network_session_mode_in_game && protocol) {
        if (*protocol == _network_game_simulation_protocol_distributed)
            return "Active game: Predicted. This setting applies the next time you host.";
        if (*protocol == _network_game_simulation_protocol_synchronous)
            return "Active game: Lockstep (Original). This setting applies the next time you host.";
        return 0;
    }
    if (!session->is_host())
        return "The host chooses the netcode for this lobby. Your setting applies when you host.";
    if (!campaign_netcode_setting_predicted())
        return "This lobby will use Lockstep (Original). Select Predicted for immediate local movement.";
    if (campaign_iron_skull(params))
        return "This lobby will use Lockstep (Original): the Iron skull needs checkpoint reloads.";
    if (campaign_missing_support(&session->m_session_membership))
        return "Waiting for players to confirm Predicted support. If any remain unconfirmed at launch, the game will use Lockstep.";
    return "Predicted is ready. All players in this lobby support it.";
}
#endif
void c_life_cycle_state_handler_start_game::update()
{
    c_network_session *session = m_manager->m_active_squad_session;
    bool ready = true;
    ready = ready && session->is_host();
#if !defined(_XBOX) || defined(__clang__)
    if (ready) {
        const auto &params = session->get_session_parameters()->m_parameters;
        const e_gui_game_mode *mode = params.ui_game_mode.get();
        const e_network_game_simulation_protocol *protocol = params.simulation_protocol.get();
        // Keep pumping the lobby while waiting. Do not generate participants or a seed until ready.
        if (mode && *mode == _gui_game_mode_campaign && protocol && *protocol != _network_game_simulation_protocol_local &&
            campaign_wait_for_support(campaign_netcode_setting_predicted(), campaign_missing_support(&session->m_session_membership),
                network_time_get() - s_campaign_start_time))
            return;
    }
#endif
    ready = ready && setup_initial_participants(session);
    ready = ready && c_life_cycle_state_handler_start_game::check_host(session, m_allow_delegation, &m_require_random_delegation, &m_attempted_delegation);
    if (ready)
    {
        c_network_session_parameters::s_network_session_parameters_internal *parameters = &session->get_session_parameters()->m_parameters;
        set_unique_game_parameters();
        parameters->countdown_timer.set(false, 0, _network_game_countdown_delayed_reason_none, (s_player_identifier const *)0);
        parameters->session_mode.set(_network_session_mode_in_game);
    }
}
static __forceinline int life_cycle_handler_start_game_out_of_range(long value)
{
    if (value < 0)
        return 1;
    if (value >= 12)
        return 1;
    return 0;
}
static __forceinline c_network_session_parameters::s_network_session_parameters_internal *life_cycle_handler_start_game_parameters(c_network_session *session)
{
    return &session->get_session_parameters()->m_parameters;
}
static __forceinline const c_network_session_membership *life_cycle_handler_start_game_membership(const c_network_session *session)
{
    return &session->m_session_membership;
}
static __forceinline void life_cycle_handler_start_game_set_join_queue_mode(e_network_join_queue_mode join_queue_mode)
{
    if (g_network_join_data.join_queue_mode != join_queue_mode)
        network_join_flush_join_queue();
    g_network_join_data.join_queue_mode = join_queue_mode;
}
void c_life_cycle_state_handler_start_game::enter(c_life_cycle_state_handler *previous, long entry_data_size, void *entry_data)
{
    c_network_session *session = m_manager->m_active_squad_session;
    c_life_cycle_state_handler::enter(previous, 0, 0);
#if !defined(_XBOX) || defined(__clang__)
    s_campaign_start_time = network_time_get();
#endif
    c_network_session_parameters::s_network_session_parameters_internal *parameters = life_cycle_handler_start_game_parameters(session);
    m_attempted_delegation = false;
    m_allow_delegation = true;
    m_require_random_delegation = false;
    session->m_close_session_for_matchmaking = false;
    if (parameters->start_mode.get_allowed() && *parameters->start_mode.get() == 3)
        m_allow_delegation = false;
    if (session->is_host() && parameters->session_mode.get() == 2)
        session->get_session_parameters()->clear_parameters_with_mask(0x100ui64);
    network_group_session_set_disable_host_election(0);
    life_cycle_handler_start_game_set_join_queue_mode(_network_join_open_to_join_squad);
}
#if !defined(_XBOX) || defined(__clang__)
// The Campaign Netcode setting (networking/campaign_netcode_setting.h): a campaign co-op game this machine hosts is
// distributed when the setting is on and every peer's build can play it; synchronous, as retail has it, otherwise.
// Recomputed on each start: the lobby keeps its parameters from one game to the next.
static void life_cycle_handler_start_game_choose_campaign_netcode(c_network_session *session,
    c_network_session_parameters::s_network_session_parameters_internal *parameters, const e_gui_game_mode *game_mode)
{
    if (!game_mode || *game_mode != _gui_game_mode_campaign)
        return;
    const e_network_game_simulation_protocol *current = parameters->simulation_protocol.get();
    if (!current || *current == _network_game_simulation_protocol_local)
        return;
    const bool iron = campaign_iron_skull(*parameters);
    const bool requested = campaign_netcode_setting_predicted() && !iron;
    const unsigned long missing = requested ? campaign_missing_support(life_cycle_handler_start_game_membership(session)) : 0;
    const e_network_game_simulation_protocol before = *current;
    const e_network_game_simulation_protocol protocol = campaign_simulation_protocol(requested, missing);
    bool applied = true;
    if (protocol != before)
        // (the campaign-difficulty setter is the one instantiated for these enum parameters, as in
        // life_cycle_handler_matchmaking_start.cpp)
        applied = ((c_generic_network_session_parameter<e_campaign_difficulty_level> *)&parameters->simulation_protocol)
            ->set((const e_campaign_difficulty_level *)&protocol);
    char text[192];
    const e_network_game_simulation_protocol *after = parameters->simulation_protocol.get();
    csnzprintf(text, sizeof(text), "campaign netcode selection: requested=%s protocol=%d->%d missing-peer-mask=0x%lx reason=%s",
        requested ? "predicted" : "original", (int)before, after ? (int)*after : -1, missing,
        !applied || !after || *after != protocol ? "protocol change failed" :
        missing ? "remote support unconfirmed" : requested ? "supported" : iron ? "iron skull" : "host setting");
    port_net_note(text);
}
#endif

void c_life_cycle_state_handler_start_game::set_unique_game_parameters()
{
    c_network_session *session = m_manager->m_active_squad_session;
    if (session->is_host())
    {
        c_network_session_parameters::s_network_session_parameters_internal *parameters = life_cycle_handler_start_game_parameters(session);
        bool theater = false;
        const e_gui_game_mode *game_mode = parameters->ui_game_mode.get();
        if (game_mode != 0 && *game_mode == 4)
            theater = true;
        if (!theater)
        {
            union
            {
                unsigned __int64 game_instance;
                unsigned long random_seed;
                long language;
                long determinism_version;
            } parameter_value;
            parameter_value.game_instance = 0;
            transport_secure_random(8, (unsigned char *)&parameter_value.game_instance);
            parameters->game_instance.set(&parameter_value.game_instance);
            parameter_value.random_seed = generate_random_seed();
            // match: 0x3f9c70: the unsigned-long random-seed setter shares this campaign-difficulty COMDAT.
            ((c_generic_network_session_parameter<e_campaign_difficulty_level> *)&parameters->random_seed)
                ->set((const e_campaign_difficulty_level *)&parameter_value.random_seed);
            long language = 0;
            if (global_scenario != 0)
            {
                long cache_language = global_game_globals->language;
                if (life_cycle_handler_start_game_out_of_range(cache_language) == 0)
                    language = cache_language;
            }
            parameter_value.language = language;
            parameters->language.set(&parameter_value.language);
            parameter_value.determinism_version = network_session_membership_get_common_determinism_version(life_cycle_handler_start_game_membership(session));
            parameters->determinism_version.set(&parameter_value.determinism_version);
#if !defined(_XBOX) || defined(__clang__)
            life_cycle_handler_start_game_choose_campaign_netcode(session, parameters, game_mode);
#endif
        }
        bool search = false;
        parameters->end_game.set(&search);
        s_peer_request none;
        memset(&none, 0, sizeof(none));
        ((c_peer_request_parameter *)&parameters->request_campaign_quit)->set(&none);
    }
}
