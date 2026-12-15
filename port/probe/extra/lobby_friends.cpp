// port/probe/extra (port/GAME-CHANGES.md, "Friends online in the lobby"): what the player is doing, for their friends,
// and the lobby's "Friends online" panel (lobby_friends.h). PC-only game code, compiled like a game unit; the console
// build has no such unit.
//
// Once per UI update on the main thread (port_ui_mouse_tick, after user_interface_update, so the window manager's
// widgets are this update's):
//   - the activity line Live sends with the player's heartbeat (port_live_set_activity), from where the life cycle and
//     the game are, as the game's own rich presence works it out (online_rich_presence.cpp): "In the menus", "In a
//     Custom Games lobby", "Searching: Team Slayer", "FFA Slayer on Construct", "Campaign: Sierra 117", "Forge on
//     Sandtrap", "Watching a film", with how long the match has run;
//   - while a lobby screen is the topmost screen (signed in to Live): its roster's rows, read as the window manager
//     assembles them (under the font cache's lock): this player's own nameplate, for their friends (port_live_set_look),
//     and, with Friends in Lobbies on, the friends online laid out under the last row as more rows of the same widgets
//     (lobby_friends.h), drawn by lobby_friends_render in the UI's render pass.
#include <xtl.h>
#include <string.h>
#include "cseries/cseries.h"
#include "interface/c_gui_text_widget.h"
#include "interface/c_gui_widget.h"
#include "interface/user_interface_text_render.h"
#include "text/draw_string.h"
#include "game/game_globals_inline.h"
#include "game/game_options.h"
#include "game/game_state_accessors.h"
#include "game/game_time_access.h"
#include "game/game_time_inline.h"
#include "game/game_variant.h"
#include "game/game_variant_inline.h"
#include "game/game.h"
#include "game/multiplayer_game_hopper.h"
#include "interface/c_gui_bitmap_widget.h"
#include "interface/c_gui_list_item_widget.h"
#include "interface/c_gui_list_widget.h"
#include "interface/c_gui_screen_widget.h"
#include "interface/gui_game_mode_types.h"
#include "interface/gui_location_manager.h"
#include "interface/gui_roster_data.h"
#include "interface/gui_screens/pregame_lobby/gui_screen_pregame_lobby.h"
#include "interface/hopper_information_types.h"
#include "interface/interface_constants.h"
#include "interface/user_interface_matchmaking.h"
#include "interface/user_interface_networking.h"
#include "interface/user_interface_session.h"
#include "interface/user_interface_window_manager.h"
#include "main/levels.h"
#include "main/levels_globals.h"
#include "memory/tls_globals.h"
#include "networking/logic/life_cycle/life_cycle_globals_access.h"
#include "networking/logic/life_cycle/life_cycle_globals_types.h"
#include "networking/logic/life_cycle/life_cycle_manager.h"
#include "networking/logic/network_session_interface.h"
#include "rasterizer/rasterizer.h"
#include "rasterizer/rasterizer_render_globals_types.h"
#include "text/font_cache_types.h"

#include "online/invite.h"
#include "online/live.h"
#include "runtime/port_config.h"
#include "xam/guide.h"
#include "lobby_friends.h"

extern "C" void port_write_error(const char *text);

namespace {

const unsigned long k_activity_every_milliseconds = 1000;

// ---- text ----

// Two gamertags are the same (ASCII letters in either case). Its own: the Linux build has no _stricmp.
bool same_gamertag(const char *a, const char *b)
{
    for (;; a++, b++) {
        const char x = *a >= 'A' && *a <= 'Z' ? (char)(*a + 32) : *a;
        const char y = *b >= 'A' && *b <= 'Z' ? (char)(*b + 32) : *b;
        if (x != y)
            return false;
        if (x == 0)
            return true;
    }
}

// UTF-16 to UTF-8, cut to fit (whole characters).
void append_wide(char *out, unsigned long capacity, const wchar_t *wide, unsigned long wide_capacity)
{
    unsigned long n = (unsigned long)strlen(out);
    for (unsigned long i = 0; i < wide_capacity && wide[i] != 0; i++) {
        unsigned long c = (unsigned short)wide[i];
        if (c >= 0xd800 && c < 0xdc00 && i + 1 < wide_capacity && (unsigned short)wide[i + 1] >= 0xdc00 &&
            (unsigned short)wide[i + 1] < 0xe000)
            c = 0x10000 + ((c - 0xd800) << 10) + ((unsigned short)wide[++i] - 0xdc00);
        else if (c >= 0xd800 && c < 0xe000)
            c = '?';
        char bytes[4];
        unsigned long count;
        if (c < 0x80) {
            bytes[0] = (char)c;
            count = 1;
        } else if (c < 0x800) {
            bytes[0] = (char)(0xc0 | (c >> 6));
            bytes[1] = (char)(0x80 | (c & 0x3f));
            count = 2;
        } else if (c < 0x10000) {
            bytes[0] = (char)(0xe0 | (c >> 12));
            bytes[1] = (char)(0x80 | ((c >> 6) & 0x3f));
            bytes[2] = (char)(0x80 | (c & 0x3f));
            count = 3;
        } else {
            bytes[0] = (char)(0xf0 | (c >> 18));
            bytes[1] = (char)(0x80 | ((c >> 12) & 0x3f));
            bytes[2] = (char)(0x80 | ((c >> 6) & 0x3f));
            bytes[3] = (char)(0x80 | (c & 0x3f));
            count = 4;
        }
        if (n + count + 1 > capacity)
            break;
        memcpy(out + n, bytes, count);
        n += count;
    }
    out[n] = 0;
}

void append(char *out, unsigned long capacity, const char *text)
{
    unsigned long n = (unsigned long)strlen(out);
    while (*text != 0 && n + 1 < capacity)
        out[n++] = *text++;
    out[n] = 0;
}

// ---- the activity line ----

// The display name of map `map_id` (a campaign mission when `campaign`), "" for none.
void level_name(bool campaign, long map_id, char *out, unsigned long capacity)
{
    out[0] = 0;
    s_datum level;
    if (map_id != -1 &&
        levels_try_and_get_datum(campaign ? g_level_globals.map_levels : g_level_globals.multiplayer_levels, map_id,
                                 &level))
        append_wide(out, capacity, level.display_name, NUMBEROF(level.display_name));
}

// What the player is doing, and how long the match has run (-1: no match).
void activity(char *out, unsigned long capacity, long *match_seconds)
{
    out[0] = 0;
    *match_seconds = -1;
    const e_gui_game_mode mode = network_life_cycle_squad_session_get_ui_game_mode();
    if (game_in_progress() && !game_is_ui_shell()) {
        if (game_time_initialized())
            *match_seconds = (long)game_ticks_to_seconds((float)game_time_get());
        const game_options &options = tls_game_globals()->options;
        char map[64];
        if (game_is_film_playback_active()) {
            append(out, capacity, "Watching a film");
            *match_seconds = -1;
        } else if (game_is_campaign()) {
            level_name(true, options.map_id, map, sizeof(map));
            append(out, capacity, map[0] != 0 ? "Campaign: " : "Playing Campaign");
            append(out, capacity, map);
        } else {
            level_name(false, options.map_id, map, sizeof(map));
            if (mode == _gui_game_mode_mapeditor) {
                append(out, capacity, "Forge");
            } else {
                const c_game_variant *variant = current_game_variant();
                if (variant != NULL && variant->get_name()[0] != 0)
                    append_wide(out, capacity, variant->get_name(), 16);
                else
                    append(out, capacity, "Multiplayer");
            }
            if (map[0] != 0) {
                append(out, capacity, " on ");
                append(out, capacity, map);
            }
        }
        return;
    }
    long state = _life_cycle_state_none;
    if (g_network_life_cycle_globals.initialized)
        state = g_network_life_cycle_globals.manager.get_current_state();
    const long location = user_interface_networking_get_current_location();
    if (state >= _life_cycle_state_matchmaking_start && state <= _life_cycle_state_matchmaking_prepare_map) {
        const unsigned short hopper = network_squad_session_get_hopper();
        s_hopper_information information;
        if (hopper != 0xffff && user_interface_matchmaking_get_hopper_information(hopper, &information) &&
            information.name[0] != 0) {
            append(out, capacity, "Searching: ");
            append_wide(out, capacity, (const wchar_t *)information.name, NUMBEROF(information.name));
        } else {
            append(out, capacity, "Searching for a match");
        }
        return;
    }
    if (state == _life_cycle_state_post_match || location == _gui_location_postgame_lobby) {
        append(out, capacity, "In a postgame lobby");
        return;
    }
    if (location == _gui_location_pregame_lobby || state == _life_cycle_state_pre_game) {
        switch (mode) {
        case _gui_game_mode_campaign: append(out, capacity, "In a Campaign lobby"); return;
        case _gui_game_mode_matchmaking: append(out, capacity, "In a Matchmaking lobby"); return;
        case _gui_game_mode_multiplayer: append(out, capacity, "In a Custom Games lobby"); return;
        case _gui_game_mode_mapeditor: append(out, capacity, "In a Forge lobby"); return;
        case _gui_game_mode_theater: append(out, capacity, "In the Theater"); return;
        default: break;
        }
    }
    append(out, capacity, "In the menus");
}

// ---- the roster's own widgets ----
//
// The roster's rows are made of these widgets (gui_roster_data.h's columns): the nameplate (a bitmap tinted with the
// player's primary colour), the emblem, the gamertag, the skill and rank sprites and the rank's box. A friend's row is
// drawn from copies of their render data, as the game assembled it for a row of this roster this update.

const long k_widget_name = 0x29c;       // the gamertag (_pregame_lobby_string_name)
const long k_widget_emblem = 0x103b6;
const long k_widget_rank_box = 0x103c6;
// A row with the focus (the pointer on it, or the list's selection) fades these parts out and a larger set in, each
// under its own name: c_gui_roster_list_widget::update.
const long k_widget_plate_focused = 0x103b8;
const long k_widget_name_focused = 0x103b5;
const long k_widget_emblem_focused = 0x103b7;
const long k_widget_skill_focused = 0x103bb;
const long k_widget_rank_focused = 0x103bd;
const long k_widget_rank_box_focused = 0x103c7;
const long k_widget_players_in_game = 0x102c9; // the roster's heading: "1 Player (16 max)"

const unsigned long k_text_ice = 0xff698cbc;     // the UI's text colours (user interface globals)
const unsigned long k_text_hilite = 0xffd1daef;
const unsigned long k_text_dim = 0x80afbceb;
const unsigned long k_unknown_tint = 0xff4c5257; // a nameplate for a friend whose game sends no look: steel

// Render data of any widget: the largest kind kept (a text widget's, with 256 characters).
struct s_render
{
    union
    {
        s_gui_widget_render_data base;
        s_gui_bitmap_widget_render_data bitmap;
        s_gui_text_widget_large_render_data text;
    };
};

struct s_templates
{
    bool plate, name, emblem, skill, rank, rank_box, heading;
    s_render plate_data, name_data, emblem_data, skill_data, rank_data, rank_box_data, heading_data;
    // the rank icon as its row has it (a look's sprite: sequence, frame and place against the plate), and whether the
    // roster's rank value picks the icon's sequence (else its frame): friends whose game sends no look get the icon
    // of the rank the server's statistics give them
    short rank_sprite[6];
    bool rank_by_sequence;
};

bool visible(const s_render &render)
{
    const unsigned long color = render.base.type == _gui_text_widget ? render.text.color : render.bitmap.tint;
    return (color >> 24) != 0;
}

// A roster row's part as it looks without the focus: the row fades it out while its focused twin fades in, so it is
// as visible as the more visible of the two. A part neither of which shows is not there (`*has` false).
void unfocused(s_render *render, bool *has, unsigned long focused_alpha)
{
    if (!*has)
        return;
    const bool text = render->base.type == _gui_text_widget;
    unsigned long color = text ? render->text.color : render->bitmap.tint;
    unsigned long alpha = color >> 24;
    if (focused_alpha > alpha)
        alpha = focused_alpha;
    if (alpha == 0) {
        *has = false;
        return;
    }
    color = (color & 0x00ffffff) | (alpha << 24);
    if (text)
        render->text.color = color;
    else
        render->bitmap.tint = color;
}

// A widget's render data, as the window manager assembles it (the widget's own kind).
void assemble(c_gui_widget *widget, const rectangle2d &viewport, s_render *out)
{
    static union
    {
        s_gui_text_widget_extra_large_render_data text;
        s_gui_bitmap_widget_render_data bitmap;
        char raw[4096];
    } scratch;
    memset(&scratch, 0, sizeof(scratch));
    widget->assemble_render_data((s_gui_widget_render_data *)&scratch, &viewport, _controller0, true, true, true);
    memcpy(out, &scratch, sizeof(*out));
    if (out->base.type == _gui_text_widget)
        out->text.text[NUMBEROF(out->text.text) - 1] = 0;
}

void bounds_of(const s_render &render, float out[4])
{
    out[0] = out[1] = 1e9f;
    out[2] = out[3] = -1e9f;
    for (int i = 0; i < 4; i++) {
        const real_point2d &p = render.base.corners[i];
        out[0] = p.x < out[0] ? p.x : out[0];
        out[1] = p.y < out[1] ? p.y : out[1];
        out[2] = p.x > out[2] ? p.x : out[2];
        out[3] = p.y > out[3] ? p.y : out[3];
    }
}

void move(s_render *render, float dx, float dy)
{
    for (int i = 0; i < 4; i++) {
        render->base.corners[i].x += dx;
        render->base.corners[i].y += dy;
    }
    if (render->base.type == _gui_text_widget) {
        render->text.bounds.x0 += dx;
        render->text.bounds.x1 += dx;
        render->text.bounds.y0 += dy;
        render->text.bounds.y1 += dy;
        render->text.clip_bounds.x0 += dx;
        render->text.clip_bounds.x1 += dx;
        render->text.clip_bounds.y0 += dy;
        render->text.clip_bounds.y1 += dy;
    }
}

// A copy of a text widget's render data in the box (x0, y0, x1, y1), saying `utf8`.
void set_text(s_render *render, const char *utf8, float x0, float y0, float x1, float y1, long justification,
    unsigned long color)
{
    long n = 0;
    const unsigned char *s = (const unsigned char *)utf8;
    while (*s != 0 && n + 1 < (long)NUMBEROF(render->text.text)) {
        unsigned long c = *s++;
        if (c >= 0xf0 && s[0] && s[1] && s[2]) {
            c = ((c & 7) << 18) | ((s[0] & 0x3f) << 12) | ((s[1] & 0x3f) << 6) | (s[2] & 0x3f);
            s += 3;
        } else if (c >= 0xe0 && s[0] && s[1]) {
            c = ((c & 15) << 12) | ((s[0] & 0x3f) << 6) | (s[1] & 0x3f);
            s += 2;
        } else if (c >= 0xc0 && s[0]) {
            c = ((c & 31) << 6) | (s[0] & 0x3f);
            s += 1;
        } else if (c >= 0x80) {
            c = '?';
        }
        render->text.text[n++] = (wchar_t)(c > 0xffff ? '?' : c);
    }
    render->text.text[n] = 0;
    render->text.bounds.x0 = x0;
    render->text.bounds.y0 = y0;
    render->text.bounds.x1 = x1;
    render->text.bounds.y1 = y1;
    render->text.clip_bounds = render->text.bounds;
    render->base.corners[0].x = render->base.corners[1].x = x0;
    render->base.corners[2].x = render->base.corners[3].x = x1;
    render->base.corners[0].y = render->base.corners[2].y = y0;
    render->base.corners[1].y = render->base.corners[3].y = y1;
    render->text.justification = justification;
    if (color != 0)
        render->text.color = color;
    render->text.wrap_horizontally = false;
}

// ---- how a player's nameplate looks, for their friends ----
//
// Sent with their activity (port_live_set_look) as hex: "1", the nameplate's tint, which parts there are, the emblem,
// and the skill and rank sprites with their places (relative to the nameplate's top left, in thousandths of its
// height, so any resolution draws them alike).
struct s_look
{
    unsigned long tint;
    unsigned long parts; // 1 emblem, 2 skill, 4 rank
    unsigned char emblem[6];
    short skill[6];      // sequence, frame, x0, y0, x1, y1
    short rank[6];
};

void hex_put(char *out, unsigned long value, int digits)
{
    static const char k_hex[] = "0123456789abcdef";
    for (int i = digits - 1; i >= 0; i--) {
        out[i] = k_hex[value & 15];
        value >>= 4;
    }
}

bool hex_get(const char *&in, unsigned long *value, int digits)
{
    unsigned long v = 0;
    for (int i = 0; i < digits; i++) {
        const char c = *in++;
        const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
                      : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0)
            return false;
        v = (v << 4) | (unsigned long)d;
    }
    *value = v;
    return true;
}

void look_encode(const s_look &look, char *out)
{
    char *p = out;
    *p++ = '1';
    hex_put(p, look.tint, 8), p += 8;
    hex_put(p, look.parts, 2), p += 2;
    for (int i = 0; i < 6; i++)
        hex_put(p, look.emblem[i], 2), p += 2;
    for (int i = 0; i < 6; i++)
        hex_put(p, (unsigned short)look.skill[i], 4), p += 4;
    for (int i = 0; i < 6; i++)
        hex_put(p, (unsigned short)look.rank[i], 4), p += 4;
    *p = 0;
}

bool look_decode(const char *in, s_look *look)
{
    unsigned long v;
    if (*in++ != '1' || !hex_get(in, &look->tint, 8) || !hex_get(in, &look->parts, 2))
        return false;
    for (int i = 0; i < 6; i++) {
        if (!hex_get(in, &v, 2))
            return false;
        look->emblem[i] = (unsigned char)v;
    }
    for (int i = 0; i < 12; i++) {
        if (!hex_get(in, &v, 4))
            return false;
        (i < 6 ? look->skill : look->rank)[i % 6] = (short)(unsigned short)v;
    }
    return (look->tint >> 24) != 0;
}

void sprite_to_look(const s_render &sprite, const float plate[4], short out[6])
{
    const float h = plate[3] - plate[1];
    float b[4];
    bounds_of(sprite, b);
    out[0] = sprite.bitmap.sprite.sequence_index;
    out[1] = sprite.bitmap.sprite.frame_index;
    for (int i = 0; i < 4; i++)
        out[2 + i] = (short)((b[i] - plate[i & 1]) * 1000.0f / h);
}

void sprite_from_look(s_render *sprite, const short look[6], const float plate[4])
{
    const float h = plate[3] - plate[1];
    sprite->bitmap.sprite.sequence_index = look[0];
    sprite->bitmap.sprite.frame_index = look[1];
    const float x0 = plate[0] + look[2] * h / 1000.0f, y0 = plate[1] + look[3] * h / 1000.0f;
    const float x1 = plate[0] + look[4] * h / 1000.0f, y1 = plate[1] + look[5] * h / 1000.0f;
    sprite->base.corners[0].x = sprite->base.corners[1].x = x0;
    sprite->base.corners[2].x = sprite->base.corners[3].x = x1;
    sprite->base.corners[0].y = sprite->base.corners[2].y = y0;
    sprite->base.corners[1].y = sprite->base.corners[3].y = y1;
}

// ---- the roster ----

const char *g_why = "";

c_gui_screen_widget *lobby_on_top()
{
    c_gui_screen_widget *top = g_window_manager.get_topmost_screen(_console_window);
    g_why = "no screen on top, or it is moving";
    if (top == NULL || top->transitioning_out() || top->transitioning_in())
        return NULL;
    g_why = "the screen on top is not a lobby";
    const e_gui_location location = top->get_gui_location();
    if (location != _gui_location_pregame_lobby && location != _gui_location_postgame_lobby)
        return NULL;
    return top;
}

c_gui_text_widget *find_text(c_gui_widget *widget, long name, int depth)
{
    for (c_gui_widget *child = widget->get_children(); child != nullptr; child = child->get_next()) {
        if (!child->should_render(nullptr) || child->get_type() == _gui_list_widget)
            continue;
        if (child->get_type() == _gui_text_widget && child->get_name() == name)
            return static_cast<c_gui_text_widget *>(child);
        if (depth < 3)
            if (c_gui_text_widget *found = find_text(child, name, depth + 1))
                return found;
    }
    return nullptr;
}

// The lobby's roster: the templates (from any of its rows), the last row's nameplate, and this player's look when
// their own row is in it (`own`).
bool read_roster(c_gui_screen_widget *top, const rectangle2d &viewport, s_templates *t, float last_plate[4],
    s_look *own, bool *own_found)
{
    memset(t, 0, sizeof(*t));
    *own_found = false;
    g_why = "the lobby has no roster";
    c_gui_list_widget *roster = top->get_child_list_widget(_pregame_lobby_string_roster);
    if (roster == NULL || !roster->should_render(nullptr))
        return false;
    char me[32] = "";
    if (const char *tag = port_live_gamertag())
        append(me, sizeof(me), tag);
    long last_index = -1;
    for (c_gui_widget *child = roster->get_children(); child != nullptr; child = child->get_next()) {
        if (child->get_type() != _gui_list_item_widget || !child->should_render(nullptr))
            continue;
        auto *item = static_cast<c_gui_list_item_widget *>(child);
        if (item->get_element_handle() == -1)
            continue;
        s_render plate = {}, name = {}, emblem = {}, skill = {}, rank = {}, box = {};
        bool has_plate = false, has_name = false, has_emblem = false, has_skill = false, has_rank = false,
             has_box = false, rank_by_sequence = false;
        // how far each part's focused twin has faded in (its alpha)
        unsigned long plate_focus = 0, name_focus = 0, emblem_focus = 0, skill_focus = 0, rank_focus = 0, box_focus = 0;
        for (c_gui_widget *part = item->get_children(); part != nullptr; part = part->get_next()) {
            if (!part->should_render(nullptr))
                continue;
            s_render render;
            assemble(part, viewport, &render);
            const long id = part->get_name();
            const e_gui_widget_type type = part->get_type();
            const unsigned long alpha = (type == _gui_text_widget ? render.text.color : render.bitmap.tint) >> 24;
            if (type == _gui_bitmap_widget && id == k_widget_plate_focused)
                plate_focus = alpha > plate_focus ? alpha : plate_focus;
            else if (type == _gui_text_widget && id == k_widget_name_focused)
                name_focus = alpha > name_focus ? alpha : name_focus;
            else if (type == _gui_bitmap_widget && id == k_widget_emblem_focused)
                emblem_focus = alpha > emblem_focus ? alpha : emblem_focus;
            else if (type == _gui_bitmap_widget && id == k_widget_skill_focused)
                skill_focus = alpha > skill_focus ? alpha : skill_focus;
            else if (type == _gui_bitmap_widget && id == k_widget_rank_focused)
                rank_focus = alpha > rank_focus ? alpha : rank_focus;
            else if (type == _gui_bitmap_widget && id == k_widget_rank_box_focused)
                box_focus = alpha > box_focus ? alpha : box_focus;
            else if (type == _gui_bitmap_widget && id == _roster_data_column_base_color && !has_plate)
                plate = render, has_plate = true;
            else if (type == _gui_text_widget && id == k_widget_name && !has_name)
                name = render, has_name = true;
            else if (type == _gui_bitmap_widget && id == k_widget_emblem && !has_emblem)
                emblem = render, has_emblem = true;
            else if (type == _gui_bitmap_widget && id == _roster_data_column_skill && !has_skill)
                skill = render, has_skill = true;
            else if (type == _gui_bitmap_widget && id == _roster_data_column_rank && !has_rank) {
                rank = render, has_rank = true;
                // c_gui_bitmap_widget::update_render_state: flag 6 takes the value as the frame, else flag 7 as the
                // sequence
                const unsigned long flags = static_cast<c_gui_bitmap_widget *>(part)->get_core_definition()->flags;
                rank_by_sequence = !((flags >> 6) & 1) && ((flags >> 7) & 1);
            }
            else if (type == _gui_bitmap_widget && id == k_widget_rank_box && !has_box)
                box = render, has_box = true;
        }
        // a focused row is the same row: its parts are there, as visible as they or their focused twins are
        unfocused(&plate, &has_plate, plate_focus);
        unfocused(&name, &has_name, name_focus);
        unfocused(&emblem, &has_emblem, emblem_focus);
        unfocused(&skill, &has_skill, skill_focus);
        unfocused(&rank, &has_rank, rank_focus);
        unfocused(&box, &has_box, box_focus);
        if (!has_plate || !has_name)
            continue; // not a player's row ("press A to join", a search slot)
        float b[4];
        bounds_of(plate, b);
        if (b[2] - b[0] < 1.0f || b[3] - b[1] < 1.0f)
            continue;
        if (item->get_list_item_index() > last_index) {
            last_index = item->get_list_item_index();
            memcpy(last_plate, b, sizeof(b));
            // the last row's parts are where friends' rows copy them from
            t->plate = true, t->plate_data = plate;
            t->name = true, t->name_data = name;
            if (has_emblem)
                t->emblem = true, t->emblem_data = emblem;
            if (has_box)
                t->rank_box = true, t->rank_box_data = box;
        }
        if (has_skill && !t->skill)
            t->skill = true, t->skill_data = skill;
        if (has_rank && !t->rank) {
            t->rank = true, t->rank_data = rank;
            sprite_to_look(rank, b, t->rank_sprite);
            t->rank_by_sequence = rank_by_sequence;
        }
        char tag[64] = "";
        append_wide(tag, sizeof(tag), name.text.text, NUMBEROF(name.text.text));
        if (me[0] != 0 && same_gamertag(tag, me)) {
            memset(own, 0, sizeof(*own));
            own->tint = plate.bitmap.tint;
            if (has_emblem) {
                own->parts |= 1;
                memcpy(own->emblem, &emblem.bitmap.emblem, sizeof(own->emblem));
            }
            if (has_skill) {
                own->parts |= 2;
                sprite_to_look(skill, b, own->skill);
            }
            if (has_rank) {
                own->parts |= 4;
                sprite_to_look(rank, b, own->rank);
            }
            *own_found = true;
        }
    }
    g_why = "the roster has no player rows";
    if (last_index < 0)
        return false;
    if (c_gui_text_widget *heading = find_text(top, k_widget_players_in_game, 0)) {
        assemble(heading, viewport, &t->heading_data);
        t->heading = visible(t->heading_data);
    }
    if (!t->heading)
        t->heading_data = t->name_data;
    g_why = "";
    return true;
}

// ---- the list, laid out on the main thread and drawn on the render thread ----

const long k_rows = 8;
const long k_entries = 2 + k_rows * 8;

struct s_row
{
    unsigned long long xuid;
    char gamertag[32];
    bool can_invite;
    float target[4]; // the Invite's place, in the frame's pixels
};

volatile long g_lock;
s_render g_entries[k_entries];
long g_entry_count;
rectangle2d g_entries_window;
s_row g_rows[k_rows];
long g_row_count;
long g_hover = -1; // the row whose Invite the mouse is on (main thread)

struct s_lock
{
    s_lock()
    {
        while (_InterlockedExchange(&g_lock, 1) != 0)
            port_spin_wait_hint();
    }
    ~s_lock() { _InterlockedExchange(&g_lock, 0); }
};

// Invites sent lately (main thread)
const unsigned long k_invited_for = 60000;
struct s_invited
{
    unsigned long long xuid;
    unsigned long at;
};
s_invited g_invited[k_rows];

bool invited_lately(unsigned long long xuid, unsigned long now)
{
    for (long i = 0; i < k_rows; i++)
        if (g_invited[i].xuid == xuid && g_invited[i].at != 0 && now - g_invited[i].at < k_invited_for)
            return true;
    return false;
}

void number(char *out, unsigned long capacity, long value)
{
    char digits[12];
    long at = 0;
    do {
        digits[at++] = (char)('0' + value % 10);
        value /= 10;
    } while (value > 0 && at < 11);
    char text[12];
    for (long i = 0; i < at; i++)
        text[i] = digits[at - 1 - i];
    text[at] = 0;
    append(out, capacity, text);
}

void clear()
{
    s_lock lock;
    g_entry_count = 0;
    g_row_count = 0;
}

// The list's render data from the templates, the friends online, the place under the roster.
void lay_out(const s_templates &t, const float last_plate[4], const rectangle2d &viewport, unsigned long now)
{
    static port_live_friend_presence online[k_rows];
    unsigned int total = 0;
    const unsigned int count = port_live_friends_online(online, k_rows, &total);
    port_invite_lobby current;
    const char *why = "";
    const bool can_invite = port_invite_current_lobby(&current, &why) != 0;

    static s_render entries[k_entries];
    static s_row rows[k_rows];
    long entry_count = 0, row_count = 0;
    const float h = last_plate[3] - last_plate[1];
    const float x0 = last_plate[0], x1 = last_plate[2];
    float plate_top;
    // the heading, "N Friends online", as the roster's own heading
    {
        float heading[4], name_plate[4];
        bounds_of(t.heading_data, heading);
        bounds_of(t.plate_data, name_plate);
        s_render *e = &entries[entry_count++];
        *e = t.heading_data;
        char text[48] = "";
        if (total == 0) {
            append(text, sizeof(text), "No friends online");
        } else {
            number(text, sizeof(text), (long)total);
            append(text, sizeof(text), total == 1 ? " Friend online" : " Friends online");
        }
        const float top = last_plate[3] + 0.35f * h;
        const float height = heading[3] > heading[1] ? heading[3] - heading[1] : 1.25f * h;
        set_text(e, text, heading[0], top, heading[2], top + height, t.heading ? t.heading_data.text.justification
                                                                                 : _text_justification_left, 0);
        plate_top = top + 0.94f * h;
    }
    const float limit = (float)(viewport.y1 - viewport.y0) * 0.86f;
    const float pitch = 2.25f * h;
    long shown = (long)((limit - plate_top - 2.0f * h) / pitch) + 1;
    if (shown < (long)total)
        shown = (long)((limit - plate_top - 2.0f * h - 0.9f * h) / pitch) + 1;
    shown = shown < 0 ? 0 : shown > (long)count ? (long)count : shown;
    float template_plate[4];
    bounds_of(t.plate_data, template_plate);
    for (long i = 0; i < shown; i++, plate_top += pitch) {
        const port_live_friend_presence *f = &online[i];
        const float dy = plate_top - template_plate[1];
        float plate[4] = { template_plate[0], plate_top, template_plate[2], plate_top + h };
        s_look look;
        const bool looks = f->look[0] != 0 && look_decode(f->look, &look);
        // the nameplate, in their colour
        s_render *e = &entries[entry_count++];
        *e = t.plate_data;
        move(e, 0.0f, dy);
        const unsigned long plate_tint = looks ? (look.tint | 0xff000000) : k_unknown_tint;
        e->bitmap.tint = plate_tint;
        if (t.rank_box) {
            e = &entries[entry_count++];
            *e = t.rank_box_data;
            move(e, 0.0f, dy);
        }
        if (looks && (look.parts & 1) && t.emblem) {
            e = &entries[entry_count++];
            *e = t.emblem_data;
            move(e, 0.0f, dy);
            memcpy(&e->bitmap.emblem, look.emblem, sizeof(look.emblem));
        }
        if (looks && (look.parts & 2) && t.skill) {
            e = &entries[entry_count++];
            *e = t.skill_data;
            sprite_from_look(e, look.skill, plate);
        }
        if (looks && (look.parts & 4) && t.rank) {
            e = &entries[entry_count++];
            *e = t.rank_data;
            sprite_from_look(e, look.rank, plate);
        } else if (!looks && f->has_stats && t.rank) {
            // their game sends no look (an older version): the rank icon from the server's statistics, worked out
            // as the game does its own (multiplayer_game_hopper.cpp) and shown as the roster shows it
            long difference, rank, grade;
            multiplayer_game_hopper_compute_experience_rank(f->experience, f->experience_penalty, f->highest_skill,
                &difference, &rank, &grade);
            const long icon = rank >= 0 && rank < 14 && grade >= 0 && grade < 4
                ? g_experience_rank_icon_element_handles[rank][grade] : -1;
            if (icon != -1) {
                short sprite[6];
                memcpy(sprite, t.rank_sprite, sizeof(sprite));
                sprite[t.rank_by_sequence ? 0 : 1] = (short)icon;
                e = &entries[entry_count++];
                *e = t.rank_data;
                sprite_from_look(e, sprite, plate);
            }
        }
        // the gamertag, where the roster writes its players'
        e = &entries[entry_count++];
        *e = t.name_data;
        move(e, 0.0f, dy);
        float name[4];
        bounds_of(*e, name);
        // A friend's plate can differ from the local row used as the template.
        const unsigned long brightness = 299 * ((plate_tint >> 16) & 255) +
            587 * ((plate_tint >> 8) & 255) + 114 * (plate_tint & 255);
        const unsigned long ink = brightness >= 160000 ? 0xff000000 : 0xffffffff;
        if (ink == 0xff000000) {
            e->text.shadow_style = 0;
            e->text.shadow_color = 0;
        }
        set_text(e, f->gamertag, name[0], name[1], name[2], name[3], e->text.justification, ink);
        // under it: what they are doing, and Invite or their match's clock
        const bool in_match = f->state == PORT_LIVE_IN_MATCH || f->match_seconds >= 0;
        char status[80] = "";
        append(status, sizeof(status), f->with_you ? "In your lobby" : f->activity[0] != 0 ? f->activity
                                                     : in_match ? "In a match" : "Online");
        char right[16] = "";
        unsigned long right_color = t.heading_data.text.color;
        const bool offer = can_invite && !in_match && !f->with_you;
        const bool sent = offer && invited_lately(f->xuid, now);
        if (offer && !sent) {
            append(right, sizeof(right), "Invite");
            right_color = g_hover == i ? k_text_hilite : k_text_ice;
        } else if (sent) {
            append(right, sizeof(right), "Invited");
            right_color = k_text_dim;
        } else if (f->match_seconds >= 0) {
            number(right, sizeof(right), f->match_seconds / 60);
            append(right, sizeof(right), f->match_seconds % 60 < 10 ? ":0" : ":");
            number(right, sizeof(right), f->match_seconds % 60);
        }
        const float line_top = plate[3] + 0.08f * h, line_bottom = line_top + 1.25f * h;
        const float right_width = right[0] != 0 ? 2.3f * h : 0.0f;
        e = &entries[entry_count++];
        *e = t.heading_data;
        set_text(e, status, x0, line_top, x1 - right_width, line_bottom, _text_justification_left, 0);
        if (right[0] != 0) {
            e = &entries[entry_count++];
            *e = t.heading_data;
            set_text(e, right, x1 - right_width, line_top, x1, line_bottom, _text_justification_right, right_color);
        }
        s_row *row = &rows[row_count++];
        row->xuid = f->xuid;
        memcpy(row->gamertag, f->gamertag, sizeof(row->gamertag));
        row->gamertag[sizeof(row->gamertag) - 1] = 0;
        row->can_invite = offer && !sent;
        // the Invite's place in the frame's pixels (the window's, through the UI's aspect scaling)
        const float sx = g_interface_aspect_ratio_scaling.i, sy = g_interface_aspect_ratio_scaling.j;
        row->target[0] = (x1 - right_width + viewport.x0) * sx;
        row->target[1] = (line_top + viewport.y0) * sy;
        row->target[2] = (x1 + 0.2f * h + viewport.x0) * sx;
        row->target[3] = (line_top + 0.9f * h + viewport.y0) * sy;
    }
    if ((long)total > shown) {
        s_render *e = &entries[entry_count++];
        *e = t.heading_data;
        char more[24] = "+";
        number(more, sizeof(more), (long)total - shown);
        append(more, sizeof(more), " more");
        set_text(e, more, x0, plate_top - 0.2f * h, x1, plate_top + 1.05f * h, _text_justification_left, k_text_dim);
    }
    (void)x1;
    s_lock lock;
    memcpy(g_entries, entries, sizeof(entries[0]) * entry_count);
    g_entry_count = entry_count;
    g_entries_window = viewport;
    memcpy(g_rows, rows, sizeof(rows[0]) * row_count);
    g_row_count = row_count;
    if (g_hover >= g_row_count)
        g_hover = -1;
}

} // namespace

void lobby_friends_update()
{
    const unsigned long now = GetTickCount();
    // the activity line, once a second (the clock in it moves; Live sends a new line only when its text changes)
    static unsigned long activity_at;
    static bool setting_on;
    if (activity_at == 0 || now - activity_at >= k_activity_every_milliseconds) {
        activity_at = now == 0 ? 1 : now;
        setting_on = port_config_lobby_friends() != 0;
        if (port_live_signed_in()) {
            char line[PORT_LIVE_ACTIVITY_MAX];
            long seconds;
            activity(line, sizeof(line), &seconds);
            port_live_set_activity(line, (int)seconds);
        }
    }
    if (!port_live_signed_in()) {
        clear();
        return;
    }
    // the lobby's roster (read whether the list shows or not: it gives this player's look to their friends)
    static s_templates templates;
    float last_plate[4];
    s_look own;
    bool own_found = false, found = false;
    const rectangle2d viewport = g_window_manager.m_window_bounds[_console_window];
    if (c_gui_screen_widget *top = lobby_on_top()) {
        c_font_cache_scope_lock render_lock; // the window manager's render state is published under it
        found = read_roster(top, viewport, &templates, last_plate, &own, &own_found);
    }
    if (own_found) {
        char look[PORT_LIVE_LOOK_MAX];
        look_encode(own, look);
        port_live_set_look(look);
    }
    const bool shows = found && setting_on && !guide_showing();
    // diagnostics: why the list shows or not, each time that changes
    static const char *logged = "?";
    const char *state = !setting_on ? "Friends in Lobbies is off" : guide_showing() ? "the Guide shows"
                        : found ? "shows" : g_why;
    if (state != logged) {
        logged = state;
        char line[128] = "lobby friends: ";
        append(line, sizeof(line), state);
        append(line, sizeof(line), "\n");
        port_write_error(line);
    }
    if (!shows) {
        clear();
        return;
    }
    lay_out(templates, last_plate, viewport, now);
}

bool lobby_friends_pointer(float x, float y, bool choose)
{
    long hit = -1;
    s_row row;
    {
        s_lock lock;
        for (long i = 0; i < g_row_count; i++) {
            const float *t = g_rows[i].target;
            if (g_rows[i].can_invite && x >= t[0] && x < t[2] && y >= t[1] && y < t[3]) {
                hit = i;
                row = g_rows[i];
                break;
            }
        }
        if (choose && hit >= 0)
            g_rows[hit].can_invite = false;
    }
    g_hover = hit;
    if (hit < 0)
        return false;
    if (choose) {
        long slot = 0;
        for (long i = 1; i < k_rows; i++)
            if (g_invited[i].at < g_invited[slot].at)
                slot = i;
        g_invited[slot].xuid = row.xuid;
        g_invited[slot].at = GetTickCount() | 1;
        port_live_friend_invite(row.xuid, row.gamertag);
    }
    return true;
}

// The UI render pass (user_interface_render_windows), after the console window's screens: the list, drawn as the
// window manager draws its widgets.
extern "C" void lobby_friends_render(long user_index, const rectangle2d *window_bounds, bool is_screenshot)
{
    static s_render entries[k_entries]; // the render thread's
    long count;
    {
        s_lock lock;
        count = g_entry_count;
        if (count == 0 || window_bounds == NULL || memcmp(window_bounds, &g_entries_window, sizeof(rectangle2d)) != 0)
            return;
        memcpy(entries, g_entries, sizeof(entries[0]) * count);
    }
    for (long i = 0; i < count; i++)
        gui_widget_render_data(user_index, &entries[i].base, window_bounds, is_screenshot);
}
