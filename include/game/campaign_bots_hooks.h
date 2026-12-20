#ifndef GAME_CAMPAIGN_BOTS_HOOKS_H
#define GAME_CAMPAIGN_BOTS_HOOKS_H

// PC: bot squadmates for Campaign (port/sdk/online/campaign_bots.h). A bot is a local player of the host machine
// whose actions come from the bot code instead of a controller. The game maps it like any split-screen guest; only
// the views drawn leave it out:
// - player_control.cpp (player_control_update): the bot's action replaces its controller's;
// - players.cpp (players_get_active_user_count) and main_render.cpp (main_render_get_view_layout): the screen is
//   split only between the humans;
// - main.cpp (the main loop, once a frame): in a Campaign lobby, bots sign in to fill the party's empty places.

#if !defined(_XBOX) || defined(__clang__)
struct player_action;
struct s_network_session_player;
bool campaign_bot_is_local_member(long user, const s_network_session_player *player);
extern "C" bool __cdecl port_campaign_bot_user(long user_index);
extern "C" long __cdecl port_campaign_bot_view_count(long local_player_count);
extern "C" void __cdecl port_campaign_bot_action(long user_index, long player_index, player_action *action);
extern "C" void __cdecl port_campaign_bots_tick(void);

static inline bool campaign_bot_user(long user_index) { return port_campaign_bot_user(user_index); }
static inline long campaign_bot_view_count(long local_player_count) { return port_campaign_bot_view_count(local_player_count); }
static inline void campaign_bots_tick() { port_campaign_bots_tick(); }
static inline void campaign_bot_action(long user_index, long player_index, player_action *action)
{
    port_campaign_bot_action(user_index, player_index, action);
}
#endif

#endif // GAME_CAMPAIGN_BOTS_HOOKS_H
