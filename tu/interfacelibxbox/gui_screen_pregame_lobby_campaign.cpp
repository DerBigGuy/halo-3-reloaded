// interfacelibxbox/gui_screen_pregame_lobby_campaign.obj: from the records 0x4c4b58 0x4c4b78 0x4c4b88 0x4c4c10 0x4c4d48 0x4c5068 0x4c50e8 0x4c54e0 0x4c5588 0x4c5618
// @flags /TP /O2 /Oc
#include "game/game_types.h"
#include "interface/session_game_mode_types.h"
#include <stddef.h>
#include "shell/shell.h"
#include "game/player_types.h"
#include "interface/gui_widget_types.h"
#include "interface/gui_game_mode_types.h"
#include "memory/static_arrays.h"
#include <string.h>
#include "interface/gui_screens/scoreboard/gui_screen_scoreboard.h"
#include "interface/user_interface_memory.h"
#include "interface/user_interface_session.h"
#include "text/unicode.h"
#include "main/game_preferences.h"
#include "networking/logic/network_banhammer.h"
#include "interface/gui_screens/pregame_lobby/gui_screen_pregame_lobby_campaign.h"
#include "interface/c_controller.h"
#include "interface/c_gui_bitmap_widget.h"
#include "interface/user_interface_allocation.h"
#include "networking/logic/network_session_interface.h"
#include "networking/logic/network_life_cycle.h"
#include <new.h>
#include "interface/user_interface_messages.h"
#include "interface/c_gui_list_item_widget.h"
#include "interface/gui_data.h"
#include "interface/gui_screens/campaign/campaign_select_difficulty_message.h"
#include "interface/gui_screens/campaign/campaign_select_level_message.h"
#include "main/levels_globals.h"
#include "main/levels.h"
#include "interface/gui_selected_items_difficulty.h"
#include "interface/game_tag_parser.h"
#include "interface/gui_widget.h"
#include "interface/c_gui_screen_widget.h"
#include "interface/gui_screens/pregame_lobby/gui_screen_pregame_lobby.h"
#include "interface/gui_screen_pregame_campaign_dependencies.h"
#include <ppcintrinsics.h>
#include "multithreading/synchronized_value.h"
#include "interface/gui_pregame_setup_manager.h"
#include "saved_games/content_catalogue_types.h"
#include "saved_games/content_item_storage.h"
#include "interface/user_interface_clock.h"
#include "saved_games/campaign_autosave.h"
#include "cseries/language.h"
#include "game/player_configuration.h"
#include "interface/c_gui_text_widget.h"
#include "interface/gui_screen_pregame_lobby_externs.h"
#include "interface/gui_widget_hierarchy.h"

class c_message;
struct s_data_array;

// @address 0x4dc9f0 ?get_start_status_text@c_gui_screen_pregame_lobby_campaign@@UAAJ_N@Z
// @address 0x4dca10 ?get_lobby_header@c_gui_screen_pregame_lobby_campaign@@UAAJXZ
// @address 0x4dca20 ?get_lobby_title@c_gui_screen_pregame_lobby_campaign@@UAAJXZ
// @address 0x4dca50 ?initialize@c_gui_screen_pregame_lobby_campaign@@UAAXXZ
// @address 0x4dd5d8 parse_xml_lobby_campaign_map_name
// @address 0x4dd680 parse_xml_lobby_campaign_difficulty
// @address 0x4dd710 parse_xml_lobby_campaign_insertion_point
// @address 0x4dcf28 ?handle_list_item_chosen@c_gui_screen_pregame_lobby_campaign@@UAA_NPBVc_controller_input_message@@JPAVc_gui_list_item_widget@@PAVc_gui_data@@@Z

long c_gui_screen_pregame_lobby_campaign::get_start_status_text(bool is_leader)
{
    return is_leader ? _pregame_lobby_campaign_string_options_leader_campaign : _pregame_lobby_campaign_string_options_member_campaign;
}

long c_gui_screen_pregame_lobby_campaign::get_lobby_header()
{
    return _pregame_lobby_campaign_string_header_campaign;
}

long c_gui_screen_pregame_lobby_campaign::get_lobby_title()
{
    return _pregame_lobby_campaign_string_title_campaign;
}

// @address 0x1c3400 ?get_gui_game_mode@c_gui_screen_pregame_lobby_campaign@@UAAJXZ
long c_gui_screen_pregame_lobby_campaign::get_gui_game_mode()
{
    return _gui_game_mode_campaign;
}

// @address 0x549f8 ??_7c_load_campaign_select_level_screen_message@@6B@
// @address 0x4bff10 ??_Gc_load_campaign_select_level_screen_message@@UAAPAXI@Z
// @address 0x4bff10 ??_Ec_load_campaign_select_level_screen_message@@UAAPAXI@Z

void c_gui_screen_pregame_lobby_campaign::initialize()
{
    c_gui_screen_pregame_lobby::initialize();
#if !defined(_XBOX) || defined(__clang__)
    set_initial_focus_by_name(_pregame_lobby_campaign_string_lobby_list, _pregame_lobby_string_name, _pregame_lobby_string_start_game);
#else
    set_initial_focus(_pregame_lobby_campaign_string_lobby_list, 4);
#endif
    add_game_tag_parser(new (0, 0, _ui_allocation_marker_dummy)
            c_magic_string_game_tag_parser(L"<lobby-campaign-level", this, parse_xml_lobby_campaign_map_name));
    add_game_tag_parser(new (0, 0, _ui_allocation_marker_dummy)
            c_magic_string_game_tag_parser(L"<lobby-campaign-difficulty", this, parse_xml_lobby_campaign_difficulty));
    add_game_tag_parser(new (0, 0, _ui_allocation_marker_dummy) c_magic_string_game_tag_parser(
        L"<lobby-campaign-insertion", this, parse_xml_lobby_campaign_insertion_point));
}

// @address 0x4dd330 ?update_start_widget@c_gui_screen_pregame_lobby_campaign@@UAAXXZ
// TU2 (12070): new override of the new c_gui_screen_pregame_lobby::update_start_widget virtual. Same as the
// base, except when the campaign can't start only because of players running HALO 3: MYTHIC (the alternate
// title): then the status line shows a hard-coded, per-language message instead of the usual string id.
static const wchar_t *gui_screen_pregame_lobby_campaign_mythic_players_text()
{
    // Retail table: Spanish (Spain) falls back to English and Mexican Spanish gets the Spanish text.
    switch (get_current_language())
    {
    case _language_japanese:
        return L"HALO 3: MYTHIC \u30c7\u30a3\u30b9\u30af (\u30de\u30eb\u30c1\u30d7\u30ec\u30a4\u5c02\u7528\u30c7\u30a3\u30b9\u30af)\u00a0 \u3092\u4f7f\u7528\u3057\u3066\u3044\u308b\u305f\u3081\u3001\u30ad\u30e3\u30f3\u30da\u30fc\u30f3\u306b\u53c2\u52a0\u3067\u304d\u306a\u3044\u30d7\u30ec\u30a4\u30e4\u30fc\u304c\u3044\u307e\u3059";
    case _language_german:
        return L"Ein oder mehr Spieler k\u00f6nnen nicht an der Kampagne teilnehmen, da sie HALO 3: MYTHIC verwenden.\r";
    case _language_french:
        return L"Un ou plusieurs joueurs ne peuvent se joindre \u00e0 la campagne : ils utilisent HALO 3 : MYTHIC.\r";
    case _language_mexican:
        return L"Uno o m\u00e1s jugadores no pueden participar en la Campa\u00f1a porque usan HALO 3: MYTHIC.\r";
    case _language_italian:
        return L"Uno o pi\u00f9 giocatori non possono partecipare alla Campagna perch\u00e9 stanno usando HALO 3: MYTHIC.\r";
    case _language_korean:
        return L"\ud55c \uba85 \uc774\uc0c1\uc758 \ud50c\ub808\uc774\uc5b4\uac00 HALO 3: MYTHIC \ud655\uc7a5 \ud329\uc744 \uc0ac\uc6a9\ud558\uace0 \uc788\uae30 \ub54c\ubb38\uc5d0 \ucea0\ud398\uc778\uc5d0 \ucc38\uac00\ud560 \uc218 \uc5c6\uc2b5\ub2c8\ub2e4.\r";
    case _language_chinese_traditional:
        return L"\u90e8\u5206\u73a9\u5bb6\u7121\u6cd5\u52a0\u5165\u6230\u5f79\u904a\u6232\uff0c\u56e0\u70ba\u4f7f\u7528 HALO 3\uff1aMYTHIC\u3002\r";
    case _language_portuguese:
        return L"Um ou mais jogadores n\u00e3o podem participar em Campanha porque est\u00e3o usando HALO 3: MYTHIC.\r";
    default:
        return L"One or more players cannot participate in Campaign because they are using HALO 3: MYTHIC.";
    }
}

void c_gui_screen_pregame_lobby_campaign::update_start_widget()
{
    // start status labels (string ids) the Mythic message can replace
    const long k_start_label_players_missing = 0x50006;
    const long k_start_label_leader_missing = 0x50005;
    const unsigned long k_player_on_alternate_title_flag = 0x80000000; // TU2: high bit of client +0x54

    c_gui_text_widget *start_text =
        (c_gui_text_widget *)get_child_widget(_gui_text_widget, _pregame_lobby_string_lobby_status);
    c_gui_widget *start_item = gui_screen_widget_find_list_item_by_value((c_gui_widget *)this,
        _pregame_lobby_string_lobby_list, _pregame_lobby_string_name, _pregame_lobby_string_start_game);
    unsigned long blocking_players = 0;
    bool start_status_is_seven =
        ::user_interface_get_session_game_start_status(0, &blocking_players) == (e_session_game_start_status)7;
    if (start_text)
    {
        long label = (long)gui_screen_pregame_lobby_get_start_label(::network_life_cycle_squad_local_peer_is_leader());
        unsigned long alternate_title_players = 0;
        for (long player_index = 0; player_index < 16; player_index++)
        {
            if (!user_interface_session_is_player_valid(player_index))
                continue;
            const s_player_configuration *configuration = user_interface_session_get_player_data(player_index);
            if (!configuration)
                continue;
            if ((unsigned long)configuration->client.bungienet_user & k_player_on_alternate_title_flag)
                alternate_title_players |= 1UL << player_index;
            else
                alternate_title_players &= ~(1UL << player_index);
        }
        long leader_player_index = user_interface_squad_get_leader_player_index();
        bool players_on_alternate_title =
            label == k_start_label_players_missing && blocking_players == alternate_title_players;
        // PPC slw gives 0 for out-of-range shifts (e.g. no leader, -1); keep that on PC.
        unsigned long leader_mask = (unsigned long)leader_player_index < 32 ? 1UL << leader_player_index : 0;
        bool leader_on_alternate_title =
            label == k_start_label_leader_missing && (leader_mask & alternate_title_players) != 0;
        if (players_on_alternate_title || leader_on_alternate_title)
            start_text->set_text(gui_screen_pregame_lobby_campaign_mythic_players_text());
        else
            start_text->set_text_from_string_id(this, label);
        gui_widget_set_alternate_state(start_text, start_status_is_seven);
    }
    if (start_item)
    {
        bool enabled = ::network_life_cycle_squad_local_peer_is_leader() && !user_interface_squad_in_or_after_countdown() &&
            !start_status_is_seven;
        start_item->set_enabled(enabled);
    }
}

extern "C" {
bool parse_xml_lobby_campaign_map_name(void *context, wchar_t *output, long capacity)
{
    c_static_wchar_string<1024> string;
    e_campaign_id campaign_id;
    e_map_id map_id;
    levels_map_datum level;

    if (network_life_cycle_session_get_map(&campaign_id, &map_id) &&
        levels_try_and_get_datum(g_level_globals.map_levels, map_id, (s_datum *)&level))
    {
        string.set(level.display_name);
    }
    string.copy_to(output, capacity);
    return true;
}

bool parse_xml_lobby_campaign_difficulty(void *context, wchar_t *output, long capacity)
{
    c_static_wchar_string<1024> string;
    c_static_wchar_string<1024> title;
    c_static_wchar_string<1024> description;

    if (c_gui_difficulty_selected_item::find_title_and_description(
            user_interface_game_settings_get_campaign_difficulty(),
            &title,
            &description))
    {
        string.set(title.m_string);
    }
    string.copy_to(output, capacity);
    return true;
}

bool parse_xml_lobby_campaign_insertion_point(void *context, wchar_t *output, long capacity)
{
    e_map_id map_id;
    e_campaign_id campaign_id;
    levels_insertion_datum list;
    bool result = false;

    if (network_life_cycle_session_get_map(&campaign_id, &map_id))
    {
        short index = (short)network_banhammer_find_cheaters_in_current_session();
        if (levels_try_and_get_insertion(map_id, &list) && index >= 0 && index < list.insertion_count)
        {
            ustrnzcpy(output, list.names[index], capacity);
            result = true;
        }
    }
    return result;
}
}

bool c_gui_screen_pregame_lobby_campaign::handle_list_item_chosen(
    const c_controller_input_message *message, long list, c_gui_list_item_widget *chosen, c_gui_data *data)
{
    bool handled = false;
    if (list == _pregame_lobby_campaign_string_lobby_list)
    {
        long action = -1;
        if (data->get_string_id_value(chosen->get_element_handle(), _pregame_lobby_campaign_string_target, &action))
        {
            switch (action)
            {
            case _pregame_lobby_campaign_string_level:
            {
                e_campaign_id campaign_id = _campaign_id_pre_game_fallback;
                e_map_id map_id = _map_id_pre_game_fallback;
                network_life_cycle_session_get_map(&campaign_id, &map_id);
                c_load_campaign_select_level_screen_message *load = (c_load_campaign_select_level_screen_message *)user_interface_malloc_tracked(
                    sizeof(c_load_campaign_select_level_screen_message), 0, 0);
                if (load)
                {
                    long name = m_name;
                    e_controller_index controller = message->m_controller;
                    e_window_index window = get_render_window();
                    new (load) c_load_campaign_select_level_screen_message(controller, window, name, 1, campaign_id, map_id);
                    load->set_parent_screen_index(m_screen_index);
                    ::user_interface_messaging_post(load);
                }
                handled = true;
                break;
            }
            case _pregame_lobby_campaign_string_difficulty:
            {
                c_load_campaign_select_difficulty_screen_message *load = (c_load_campaign_select_difficulty_screen_message *)user_interface_malloc_tracked(
                    sizeof(c_load_campaign_select_difficulty_screen_message), 0, 0);
                if (load)
                {
                    long name = m_name;
                    e_controller_index controller = message->m_controller;
                    e_campaign_difficulty_level difficulty = user_interface_game_settings_get_campaign_difficulty();
                    e_window_index window = get_render_window();
                    new (load) c_load_campaign_select_difficulty_screen_message(
                        controller, window, name, 2, _campaign_id_pre_game_fallback, _map_id_none, difficulty);
                    load->set_parent_screen_index(m_screen_index);
                    ::user_interface_messaging_post(load);
                }
                handled = true;
                break;
            }
            }
        }
    }
    if (!handled)
    {
        handled = c_gui_screen_pregame_lobby::handle_list_item_chosen(message, list, chosen, data);
    }
    return handled;
}


static __forceinline bool gui_screen_pregame_lobby_campaign_controller_has_saved_game_state(e_controller_index controller)
{
    bool result = false;
    if (saved_game_files_get_personal_storage_content_item(controller, false) != -1)
        result = true;
    return result;
}

// @address 0x4dcea8 ?get_start_button_name@c_gui_screen_pregame_lobby_campaign@@UAAJXZ
long c_gui_screen_pregame_lobby_campaign::get_start_button_name()
{
    bool resume = false;
    e_controller_index controller = user_interface_networking_get_saved_game_controller();
    const long max_coop_players = saved_game_files_get_max_coop_players();
    if ((unsigned long)controller <= 3 &&
        m_player_count >= 1 &&
        m_player_count <= max_coop_players &&
        user_interface_squad_get_local_player_count() == m_player_count)
    {
        resume = true;
    }
    return resume ? _pregame_lobby_campaign_string_start_campaign_resume : _pregame_lobby_campaign_string_start_campaign_new;
}

static __forceinline unsigned long gui_screen_pregame_lobby_campaign_milliseconds()
{
    unsigned long result = g_user_interface_globals.milliseconds.peek();
    return result;
}

static __forceinline bool gui_screen_pregame_lobby_campaign_content_ready(const c_content_catalogue *catalogue)
{
    return ((catalogue->m_flags.value >> 1) & 1) != 0;
}
// match: 0x4dcb88: without it the intrinsic memcpy lowers late, reordering the r3/r5 call setup and swapping r27/r28 colors across update
#pragma function(memcpy)
// @address 0x4dcb88 ?update@c_gui_screen_pregame_lobby_campaign@@UAAXK@Z
void c_gui_screen_pregame_lobby_campaign::update(unsigned long milliseconds)
{
    e_controller_index controller = _controller_index_none;
    c_gui_screen_pregame_lobby::update(milliseconds);
    if (user_interface_squad_exists() && user_interface_get_session_game_mode() == _session_game_mode_pregame)
    {
        c_gui_bitmap_widget *difficulty =
            static_cast<c_gui_bitmap_widget *>(get_child_widget(_gui_bitmap_widget, _pregame_lobby_campaign_string_difficulty_image));
        if (difficulty)
            difficulty->set_sprite_frame(user_interface_game_settings_get_campaign_difficulty());
        long player_count = user_interface_squad_get_player_count();
        s_gui_screen_pregame_lobby_campaign_players players = {};
        for (long player_index = 0; player_index < 16; ++player_index)
        {
            if (user_interface_squad_is_player_valid(player_index))
            {
                const s_player_identifier *identifier = user_interface_squad_get_player_identifier(player_index);
                players.identifiers[player_index] = *identifier;
            }
        }
        if (m_player_count != -1 &&
            (player_count != m_player_count || memcmp(&players, &m_players, sizeof(players)) != 0))
        {
            const long max_coop_players = saved_game_files_get_max_coop_players();
            if (player_count >= 1 && player_count <= max_coop_players &&
                user_interface_squad_get_local_player_count() == player_count)
            {
                global_preferences_get_mode_setup(&g_pregame_setup_manager, 0);
                controller = user_interface_networking_get_saved_game_controller();
                if (controller == _controller_index_none) {
                    m_saved_game_controller = _controller_index_none;
                    __lwsync();
                    _InterlockedExchange(&g_user_interface_globals.active_controller.value, -1);
                }
            } else {
                m_saved_game_controller = _controller_index_none;
                __lwsync();
                _InterlockedExchange(&g_user_interface_globals.active_controller.value, -1);
            }
        }
        m_player_count = player_count;
        memcpy(&m_players, &players, sizeof(m_players));
    }
    bool loading = false;
    bool was_loading = m_loading_screen_time != 0;
    if ((unsigned long)controller <= 3)
        m_saved_game_controller = controller;
    long saved_controller = m_saved_game_controller;
    if (m_saved_game_controller >= 0 && saved_controller < 4)
    {
        const c_content_catalogue *catalogue = &g_content_catalogue_globals.catalogues[saved_controller];
        if (content_catalogue_has_storage_device(catalogue))
        {
            if (gui_screen_pregame_lobby_campaign_content_ready(catalogue))
            {
                user_interface_initialize_coop_game_settings(this, (e_controller_index)saved_controller);
                m_saved_game_controller = _controller_index_none;
            }
            else
                loading = true;
        }
    }
    if (loading)
    {
        if (!was_loading)
        {
            e_controller_index loading_controller = m_saved_game_controller;
            void *memory = user_interface_malloc_tracked(sizeof(c_load_in_progress_screen_message), 0, 0);
            if (memory)
            {
                c_load_in_progress_screen_message *message = new (memory) c_load_in_progress_screen_message(
                    loading_controller, get_render_window(), _pregame_lobby_campaign_string_pregame_selection_enumeration_in_progress_title,
                    _pregame_lobby_campaign_string_pregame_selection_enumeration_in_progress_message);
                if (message)
                {
                    message->m_parent_screen_index = m_screen_index;
                    ::user_interface_messaging_post((c_message const *)message);
                    m_loading_screen_time = gui_screen_pregame_lobby_campaign_milliseconds();
                }
            }
            __lwsync();
            _InterlockedExchange(&g_user_interface_globals.active_controller.value, -1);
        }
    }
    else if (was_loading)
    {
        c_gui_screen_widget *screen = static_cast<c_gui_screen_widget *>(get_child_widget(_gui_screen_widget, _pregame_lobby_campaign_string_in_progress));
        if (screen && !screen->transitioning_out() && gui_screen_pregame_lobby_campaign_milliseconds() - m_loading_screen_time >= 3000)
        {
            screen->transition_out_with_transition_type(0, _screen_transition_normal);
            m_loading_screen_time = 0;
        }
    }
}

