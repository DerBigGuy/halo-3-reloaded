// port/probe/extra (port/GAME-CHANGES.md, "Game invites and lobby codes"): the lobby the players are in, reported to
// the port's game invites (port/sdk/online/invite.h) once per UI update (update_xenon_messages, before the
// notifications are read). PC-only game code, compiled like a game unit; the console build has no such unit.
//
// On the console an invite names the Xbox Live session that has the inviter's presence, which XAM knows from
// XSessionCreate (the port's xlive_offline.cpp reports those too). A System Link lobby has no XSession: its sessions
// are keys the game registers with XNet. So the lobby is read where the game keeps it, as its own post-match rematch
// does (life_cycle_handler_post_match.cpp): the life cycle's squad session, once established, and its managed
// session's security information (managed_session_get_security_information: the session id, the host's secure
// address and the key exchange key, an XSESSION_INFO's layout). A member's is the host's
// (managed_session_create_client keeps the description it joined), so any player in the lobby can share it. Offline
// (session class 0), between sessions or before the life cycle starts there is no lobby another console could join.
#include <xtl.h>
#include <string.h>
#include "cseries/cseries.h"
#include "cseries/crt_xdk.h"
#include "networking/session/network_session_membership.h"
#include "networking/logic/life_cycle/life_cycle_globals_access.h"
#include "networking/logic/life_cycle/life_cycle_globals_types.h"
#include "networking/session/network_managed_session.h"
#include "networking/session/network_session.h"
#include "networking/session/network_session_class.h"
#include "networking/transport/transport_platform_types.h"
#include "networking/transport/transport_security_types.h"
#include "online/invite.h"
#include "online/mp_bots.h"
#include "xam/guide_recent.h"

// Read the same squad/group membership used for gamer cards. Never list
// guests on this console or simulated players as remote Live contacts.
static void remember_players(const c_network_session *session, guide_contact (&out)[32], unsigned &count)
{
    if (!session || !session->established() || session->session_class() != _network_session_class_xbox_live)
        return;
    const c_network_session_membership *members = session->get_session_membership();
    if (!members || !members->has_membership())
        return;
    for (long p = members->get_first_player(); p != -1; p = members->get_next_player(p)) {
        const s_network_session_player *player = members->get_player(p);
        if (!player || player->peer_index == members->local_peer_index() ||
            port_is_virtual_bot_player_id(&player->identifier))
            continue;
        const unsigned __int64 xuid = members->get_player_xuid(p);
        if (!xuid || ((xuid >> 54) & 3) || port_is_virtual_bot_xuid(xuid) || count == 32)
            continue;
        unsigned i = 0;
        while (i < count && out[i].xuid != xuid) ++i;
        if (i == count && port_session_player_gamertag(xuid, out[count].gamertag, sizeof(out[count].gamertag)))
            out[count++].xuid = xuid;
    }
}

typedef char invite_lobby_description_size[
    sizeof(s_transport_session_description) == PORT_INVITE_SESSION_SIZE ? 1 : -1];

extern "C" void invite_lobby_update(void)
{
    port_invite_lobby lobby;
    memset(&lobby, 0, sizeof(lobby));
    // Load saved contacts even when opening the Guide before joining a lobby.
    static unsigned long last;
    const unsigned long now = GetTickCount() | 1u;
    if (!last || now - last >= 1000) {
        last = now;
        guide_contact players[32] = {};
        unsigned count = 0;
        if (g_network_life_cycle_globals.initialized) {
            const c_network_session *squad = g_network_life_cycle_globals.manager.get_active_squad_session();
            const c_network_session *group = g_network_life_cycle_globals.manager.get_group_session();
            remember_players(group, players, count);
            if (group != squad) remember_players(squad, players, count);
        }
        guide_recent_update(players, count);
    }
    if (g_network_life_cycle_globals.initialized) {
        c_network_session *squad = g_network_life_cycle_globals.manager.get_active_squad_session();
        s_transport_session_description description;
        e_transport_platform platform;
        if (squad != NULL && squad->established() && squad->session_class() != _network_session_class_offline &&
            squad->session_class() != _network_session_class_none &&
            managed_session_get_security_information(squad->managed_session_index(), false, &description, &platform) &&
            platform == _transport_platform_xenon) {
            memcpy(lobby.session, &description, sizeof(description));
            lobby.session_class = squad->session_class() == _network_session_class_xbox_live
                                      ? PORT_INVITE_CLASS_LIVE
                                      : PORT_INVITE_CLASS_SYSTEM_LINK;
            lobby.host = squad->is_host();
        }
    }
    port_invite_set_squad(&lobby);
}
