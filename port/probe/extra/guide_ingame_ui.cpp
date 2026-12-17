// port/probe/extra (port/GAME-CHANGES.md, "In-game Xbox Guide", "Game invites and lobby codes"): the Guide (the
// console's Xbox Guide) and its toasts (achievements unlocked, game invites) drawn inside the game's frame with
// Halo 3's own UI renderer. PC-only game code, compiled like a game unit; the console build has no such unit (on the
// console the system draws the guide and its notifications itself).
//
// c_rasterizer::end_frame calls guide_ingame_ui_render once per presented frame, after the title's frame is finished
// and before the display surface is resolved to the front buffer: the place the console's system UI is composited over
// a title's frame. Whatever the title drew (gameplay, the HUD, the main menu and lobbies, cinematics, a loading screen)
// is underneath. The guide's state is port/sdk/xam/guide.c's; the view it shows comes through guide_ingame.h, and the
// regions drawn go back there for the game window's mouse.
//
// Everything is drawn the way the game draws its own UI, with the game's functions:
//   - the frosted glass under the guide's card: c_gui_bitmap_widget_render with the widget's blur flag (render data
//     flag 4), i.e. c_screen_postprocess::blur_display (the display resolved, downsampled into surface 51 and blurred
//     with the UI's blur_x / blur_y from the user interface shared globals) drawn back opaque, as the game's blurring
//     widgets draw it (surface 51 carries no alpha), then tinted by the card's fill;
//   - flat and gradient rectangles, hairlines, the selection bar: rasterizer_draw_dynamic_screen_quad with the
//     rasterizer globals' default texture 0 (color_white) and per-vertex colours, the path of draw_quad /
//     rasterizer_quad_screenspace (letterboxes, fades);
//   - text: user_interface_text_render, the text widgets' renderer (c_rasterizer_draw_string over the game's font
//     cache, with its drop shadow), in the game's own fonts from font_package.bin: conduit-32 titles (font 2),
//     conduit-23 headings (4), conduit-18 items and hints (6) and conduit-16 small text (1); the controller buttons are
//     the font's glyphs U+E100 (A) and U+E101 (B), as the game's own "(A) Select (B) Back" footers. Text is measured
//     with c_user_interface_draw_string, the UI's measuring draw string.
//     Fonts and key prompts use native-resolution tiles in a persistent GPU atlas.
//     The game supplies its original controller symbols.
// The colours are the game's UI palette (the user interface globals' text colours: white D8D8D8, hilite D1DAEF, ice
// 698CBC, dim AFBCEB) with Halo 3's amber selection bar.
//
// State: the guide is drawn after c_screen_postprocess::setup_rasterizer_for_postprocess (the game's own reset to a
// 2D state) on the display surface, with the full-frame viewport and scissor; afterwards the render targets, the
// viewport and scissor (as the game records them, g_rasterizer_last_rectangles; the scissor test on or off as it was),
// the z-buffer, stencil and alpha blend modes and the current player view are put back (through the rasterizer's own
// setters, so its state caches stay true) and the samplers are cleared. Other render states are left as the game's 2D
// reset and the guide's draws set them, as after the game's own postprocess; the resolve and present come next. Nothing
// is drawn, and nothing changes, while the guide is closed.
#include <xtl.h>
#include <xgraphics.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "cseries/cseries.h"
#include "math/real_math_types.h"
#include "rasterizer/rasterizer.h"
#include "rasterizer/rasterizer_render_globals_types.h"
#include "rasterizer/rasterizer_vertex_screen_types.h"
#include "rasterizer/rasterizer_global_definitions.h"
#include "rasterizer/rasterizer_viewport_state.h"
#include "rasterizer/rasterizer_states.h"
#include "rasterizer/rasterizer_device_states.h"
#include "rasterizer/rasterizer_stencil.h"
#include "rasterizer/rasterizer_state_globals.h"
#include "rasterizer/dx9/rasterizer_dynamic_screen_geometry_types.h"
#include "rasterizer/dx9/rasterizer_dynamic_screen_calls.h"
#include "render/screen_postprocess.h"
#include "render/views/player_view_types.h"
#include "interface/c_gui_bitmap_widget.h"
#include "interface/user_interface_text_render.h"
#include "text/draw_string.h"
#include "text/draw_string_types.h"
#include "text/font_cache_types.h"
#include "game/game_globals.h"
#include "tag_files/tag_groups.h"
#include "cache/cache_file_tag_resource_runtime_interface.h"
#include "cache/tag_resource_cache_thread_lock.h"
#include "multithreading/thread_tls.h"
#include "d3d/d3dx_decode.h"
#include "online/live.h"
#include "runtime/port_config.h"
#include "guide_controller_icon.h"
#include "guide_layout.h"
#include "slopbox_live_logo.h"
#include "controls_controller_art.h"
#include "input/kbm_glyph.h"
#include "xam/guide_ingame.h"
#include "input/kbm_bindings.h"
#include "port_start_menu_settings.h"
#include "controls_map.h"

namespace {

// ---- the look ----

// The layout is authored for the game's 1152 x 640 frame (k_authored_ui_dimensions[0]) and scaled to another.
const float k_authored_width = 1152.0f;
const float k_authored_height = 640.0f;

// font_package.bin's font ids (font_get_header): only conduit-16 and conduit-18 have the controller button glyphs.
const long k_font_title = 2;   // conduit-32
const long k_font_heading = 4; // conduit-23
const long k_font_body = 6;    // conduit-18
const long k_font_small = 1;   // conduit-16


// Colours, 0xAARRGGBB. Text takes the user interface globals' text colours (wigl text_colors) as the game's text
// widgets do, in the UI's own colour space: its dialogs title in "hilite", write their text and unselected items in
// "ice" and the selected item in "white".
const unsigned long k_white = 0xffd8d8d8;       // "white"
const unsigned long k_hilite = 0xffd1daef;      // "hilite"
const unsigned long k_ice = 0xff698cbc;         // "ice"
const unsigned long k_dim = 0x99afbceb;         // "dim" (0x66afbceb), a little stronger for small text
const unsigned long k_disabled = 0x66afbceb;    // "dim"
const unsigned long k_text_shadow = 0x80000000; // the text widgets' shadow
// Flat colours are given as they show on the display and taken into the UI's colour space by ui_fill_color: the
// display surface holds linear 7e3 colour (the UI's bitmaps are degammaed as they are sampled; a vertex colour is not)
// and the display's gamma ramp lifts it, about out = in^0.585, measured on the game's own dialog text colours.
const unsigned long k_backdrop_top = 0xa8000000;
const unsigned long k_backdrop_bottom = 0xc4000000;
const unsigned long k_card_top = 0xcc142034;    // over the frosted glass
const unsigned long k_card_bottom = 0xe60a101c;
const unsigned long k_card_border = 0x736e8cbc;
const unsigned long k_header_top = 0x4d3c608c;
const unsigned long k_header_bottom = 0x0c3c608c;
const unsigned long k_rule = 0x59afbceb;
const unsigned long k_footer = 0x66000000;
const unsigned long k_pane = 0x330a1220;
const unsigned long k_pane_focused = 0x59203a5c;
const unsigned long k_pane_border = 0x40698cbc;
const unsigned long k_amber = 0xffe38b4f;       // the caret, the focused pane, earned marks, the header's accent
const unsigned long k_bar_unfocused = 0x59698cbc;
// Halo 3's selection bar, measured on the main menu's own frames (a list item's focused bar, 308 x 25 of 1152 x 640):
// flat for its first 2%, then darkening to the right, its last 5% flat again; the colours (at its top and bottom 3
// rows; the rows between are 3.5% darker) at the peak of its pulse and at the trough, as they show on the display.
// The pulse (the list item's focus animation): a cosine of 2000 ms of the UI's clock, at its peak as an item takes
// the focus; the item that loses it flashes back to the peak and fades out in 128 ms (linearly, in linear light).
struct s_bar_stop
{
    float at;
    unsigned long peak, trough;
};
const s_bar_stop k_bar_stops[] = {
    { 0.00f, 0xff7a4d2b, 0xff5c3d30 }, // (122, 77, 43)  (92, 61, 48)
    { 0.02f, 0xff7a4d2b, 0xff5c3d30 },
    { 0.23f, 0xff73492c, 0xff573a30 }, // (115, 73, 44)  (87, 58, 48)
    { 0.40f, 0xff70472b, 0xff55382f }, // (112, 71, 43)  (85, 56, 47)
    { 0.56f, 0xff6b452c, 0xff51372f }, // (107, 69, 44)  (81, 55, 47)
    { 0.72f, 0xff623f2d, 0xff4a3330 }, // ( 98, 63, 45)  (74, 51, 48)
    { 0.85f, 0xff513730, 0xff3d2d31 }, // ( 81, 55, 48)  (61, 45, 49)
    { 0.95f, 0xff433032, 0xff342933 }, // ( 67, 48, 50)  (52, 41, 51)
    { 1.00f, 0xff433032, 0xff342933 },
};
const float k_bar_edge_rows = 3.0f / 25.0f; // the brighter top and bottom rows, of the bar's height
const float k_bar_middle_level = 0.965f;
const unsigned long k_pulse_milliseconds = 2000;
const unsigned long k_unfocus_milliseconds = 128;
const unsigned long k_mark = 0xff98b3d5;        // a list's "more" marks: ice as the text shows it
const unsigned long k_field = 0xbf040810;
const unsigned long k_field_border = 0x99698cbc;

const unsigned long k_fade_in_milliseconds = 140;
const unsigned long k_fade_out_milliseconds = 110;
const unsigned long k_caret_blink_milliseconds = 530;

// Layout, in authored pixels.
const float k_card_width = 620.0f;           // one pane
const float k_card_margin = 40.0f;           // several panes: from the frame's sides
const float k_grid_width = 880.0f;           // 2x2 4-way sign-in grid card
const float k_grid_height = 468.0f;
const float k_grid_gap = 16.0f;
const float k_header_height = 60.0f;
const float k_footer_height = 42.0f;
const float k_padding = 28.0f;
const float k_pane_gap = 10.0f;
const float k_pane_padding = 12.0f;
const float k_row_height = 32.0f;
const float k_line_small = 21.0f;            // conduit-16's line
const float k_line_body = 24.0f;             // conduit-18's line
const float k_tabs_height = 30.0f;           // LB / RB's blades, under the header
const float k_slide = 10.0f;                 // the card rises this far as it fades in
const long k_single_rows = 9;                // rows a one-pane card shows at most
const long k_hint_lines = 3;
const unsigned long k_bracket = 0xb0a8c4e4;  // Halo 2-inspired corner brackets

// ---- the frame being drawn ----

struct s_frame
{
    float width, height;          // the frame (render_globals), in its pixels
    float scale, x, y;            // authored -> frame pixels: x + a * scale
    float text_scale;             // the draw strings' scale for that: scale over their own display glyph scale
                                  // (draw_string: the UI's authored -> render scale at a custom resolution)
    float alpha;                  // the fade
    unsigned long now;            // GetTickCount
    c_rasterizer_texture_ref white;
    guide_ingame_layout *layout;
};

static __forceinline float fx(const s_frame *frame, float a) { return frame->x + a * frame->scale; }
static __forceinline float fy(const s_frame *frame, float a) { return frame->y + a * frame->scale; }

// A flat colour as it is to show on the display, in the UI's colour space (see the colours above).
static unsigned long ui_fill_color(unsigned long color)
{
    static unsigned char table[256];
    static bool built = false;
    if (!built) {
        for (long i = 0; i < 256; i++)
            table[i] = (unsigned char)(255.0 * pow((double)i / 255.0, 1.0 / 0.585) + 0.5);
        built = true;
    }
    return (color & 0xff000000) | ((unsigned long)table[(color >> 16) & 0xff] << 16) |
           ((unsigned long)table[(color >> 8) & 0xff] << 8) | table[color & 0xff];
}

static unsigned long faded(const s_frame *frame, unsigned long color)
{
    unsigned long alpha = (unsigned long)((float)(color >> 24) * frame->alpha + 0.5f);
    if (alpha > 255)
        alpha = 255;
    return (alpha << 24) | (color & 0x00ffffff);
}

static void add_hit(const s_frame *frame, float x0, float y0, float x1, float y1, long target, long pane, long item)
{
    guide_ingame_layout *layout = frame->layout;
    if (layout->hit_count >= GUIDE_INGAME_HITS)
        return;
    guide_ingame_hit *hit = &layout->hits[layout->hit_count++];
    hit->x0 = fx(frame, x0);
    hit->y0 = fy(frame, y0);
    hit->x1 = fx(frame, x1);
    hit->y1 = fy(frame, y1);
    hit->target = target;
    hit->pane = pane;
    hit->item = item;
}

// ---- drawing with the game's UI functions ----

// Match the game's bitmap path for both screen quads and vector drawings.
static void screen_parameters(rasterizer_dynamic_screen_geometry_parameters &parameters,
    const c_rasterizer_texture_ref &texture)
{
    memset(static_cast<void *>(&parameters), 0, sizeof(parameters));
    parameters.scale0.i = parameters.scale0.j = 1.0f;
    parameters.scale1.i = parameters.scale1.j = 1.0f;
    parameters.textures[0] = texture;
    parameters.explicit_shader_index = NONE;
    parameters.alpha_blend_mode = c_rasterizer::_alpha_blend_alpha_blend;
}

// Four screen vertices in display pixels, with their fill colours faded and converted from sRGB.
static void screen_quad(const s_frame *frame, const c_rasterizer_texture_ref &texture, const float (&xs)[4],
    const float (&ys)[4], const float (&us)[4], const float (&vs)[4], const unsigned long (&colors)[4])
{
    if (!texture.valid())
        return;
    rasterizer_dynamic_screen_geometry_parameters parameters;
    screen_parameters(parameters, texture);
    rasterizer_vertex_screen vertices[4];
    for (long i = 0; i < 4; i++) {
        vertices[i].x = xs[i];
        vertices[i].y = ys[i];
        vertices[i].u = us[i];
        vertices[i].v = vs[i];
        vertices[i].color = faded(frame, ui_fill_color(colors[i]));
    }
    rasterizer_draw_dynamic_screen_quad(&parameters, vertices);
}

static void white_quad(const s_frame *frame, const float (&xs)[4], const float (&ys)[4], const float (&us)[4],
    const float (&vs)[4], const unsigned long (&colors)[4])
{
    screen_quad(frame, frame->white, xs, ys, us, vs, colors);
}

// A rectangle in authored pixels, its corners' colours top left, top right, bottom right, bottom left.
static void fill_corners(const s_frame *frame, float x0, float y0, float x1, float y1, unsigned long top_left,
    unsigned long top_right, unsigned long bottom_right, unsigned long bottom_left)
{
    if (x1 <= x0 || y1 <= y0)
        return;
    const float left = fx(frame, x0), right = fx(frame, x1), top = fy(frame, y0), bottom = fy(frame, y1);
    const float xs[4] = { left, right, right, left };
    const float ys[4] = { top, top, bottom, bottom };
    const float us[4] = { 0.0f, 1.0f, 1.0f, 0.0f };
    const float vs[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
    const unsigned long colors[4] = { top_left, top_right, bottom_right, bottom_left };
    white_quad(frame, xs, ys, us, vs, colors);
}

static void fill(const s_frame *frame, float x0, float y0, float x1, float y1, unsigned long color)
{
    fill_corners(frame, x0, y0, x1, y1, color, color, color, color);
}

static void fill_vertical(const s_frame *frame, float x0, float y0, float x1, float y1, unsigned long top,
    unsigned long bottom)
{
    fill_corners(frame, x0, y0, x1, y1, top, top, bottom, bottom);
}

static void fill_horizontal(const s_frame *frame, float x0, float y0, float x1, float y1, unsigned long left,
    unsigned long right)
{
    fill_corners(frame, x0, y0, x1, y1, left, right, right, left);
}

// A 1-pixel frame around the rectangle (in frame pixels: a hairline at any scale).
static void outline(const s_frame *frame, float x0, float y0, float x1, float y1, unsigned long color)
{
    const float pixel = 1.0f / frame->scale;
    fill(frame, x0, y0, x1, y0 + pixel, color);
    fill(frame, x0, y1 - pixel, x1, y1, color);
    fill(frame, x0, y0 + pixel, x0 + pixel, y1 - pixel, color);
    fill(frame, x1 - pixel, y0 + pixel, x1, y1 - pixel, color);
}

static void rule(const s_frame *frame, float x0, float x1, float y, unsigned long color)
{
    fill_horizontal(frame, x0, y, (x0 + x1) * 0.5f, y + 1.0f / frame->scale, color & 0x00ffffff, color);
    fill_horizontal(frame, (x0 + x1) * 0.5f, y, x1, y + 1.0f / frame->scale, color, color & 0x00ffffff);
}

// A triangle pointing up or down (a quad with two corners at its tip): a list's "more" marks.
static void arrow(const s_frame *frame, float x, float y, float size, bool up, unsigned long color)
{
    const float half = size * 0.5f;
    const float base = up ? y + half : y - half, tip = up ? y - half : y + half;
    const float xs[4] = { fx(frame, x - size), fx(frame, x + size), fx(frame, x), fx(frame, x) };
    const float ys[4] = { fy(frame, base), fy(frame, base), fy(frame, tip), fy(frame, tip) };
    const float uvs[4] = { 0.5f, 0.5f, 0.5f, 0.5f };
    const unsigned long colors[4] = { color, color, color, color };
    white_quad(frame, xs, ys, uvs, uvs, colors);
}

// ---- text ----

// The guide's UTF-8 as the game's UTF-16 text: '|' escaped (the draw string's escape character), '\n' as '\r' (its
// line break), what UTF-16 cannot hold or the fonts do not have as '?'. Upper case for titles.
static void to_wide(const char *text, wchar_t *out, long capacity, bool upper)
{
    long length = 0;
    const unsigned char *c = (const unsigned char *)text;
    while (*c != 0 && length < capacity - 2) {
        unsigned long code = *c++;
        if (code >= 0x80) {
            long extra = code >= 0xf0 ? 3 : code >= 0xe0 ? 2 : code >= 0xc0 ? 1 : 0;
            code &= extra == 3 ? 0x07 : extra == 2 ? 0x0f : 0x1f;
            if (extra == 0)
                code = '?';
            for (; extra > 0 && (*c & 0xc0) == 0x80; extra--)
                code = (code << 6) | (*c++ & 0x3f);
            if (extra != 0 || code > 0xffff || (code >= 0xd800 && code < 0xe000) || (code >= 0xe000 && code < 0xf900))
                code = '?'; // the private use area holds the game's glyphs: never from text
        }
        if (code == '\n')
            code = '\r';
        else if (code < 0x20 && code != '\r')
            code = ' ';
        if (upper && code >= 'a' && code <= 'z')
            code -= 'a' - 'A';
        if (code == '|')
            out[length++] = '|';
        out[length++] = (wchar_t)code;
    }
    out[length] = 0;
}

static long wide_length(const wchar_t *text)
{
    long length = 0;
    while (text[length] != 0)
        length++;
    return length;
}

static void wide_copy(wchar_t *out, long capacity, const wchar_t *text)
{
    long i = 0;
    for (; i < capacity - 1 && text[i] != 0; i++)
        out[i] = text[i];
    out[i] = 0;
}

// The text's size in authored pixels (with wrapping when `wrap_width` > 0), measured by the UI's measuring draw string.
static void measure(const s_frame *frame, const wchar_t *text, long font, float wrap_width, float *width,
    float *height)
{
    *width = *height = 0.0f;
    if (text[0] == 0)
        return;
    c_user_interface_draw_string draw;
    c_font_cache cache;
    draw.set_font((e_font_id)font);
    draw.m_justification = _text_justification_left;
    draw.m_scale = frame->text_scale;
    draw.m_flags.set(c_draw_string::_text_flag_wrap_horizontally, wrap_width > 0.0f);
    real_rectangle2d bounds;
    bounds.x0 = 0.0f;
    bounds.y0 = 0.0f;
    bounds.x1 = wrap_width > 0.0f ? wrap_width * frame->scale : 8192.0f;
    bounds.y1 = 8192.0f;
    draw.m_bounds = bounds;
    draw.m_clip_bounds = bounds;
    rectangle2d measured;
    if (draw.compute_wchar_string_bounds(&cache, text, &measured, NULL) && measured.x1 >= measured.x0) {
        *width = (float)(measured.x1 - measured.x0) / frame->scale;
        *height = (float)(measured.y1 - measured.y0) / frame->scale;
    }
}

static float text_width(const s_frame *frame, const wchar_t *text, long font)
{
    float width, height;
    measure(frame, text, font, 0.0f, &width, &height);
    return width;
}

// `text` cut to `width` authored pixels with "..." when it does not fit (the longest prefix that does).
static void fit(const s_frame *frame, const wchar_t *text, long font, float width, wchar_t *out, long capacity)
{
    wide_copy(out, capacity, text);
    if (text_width(frame, out, font) <= width)
        return;
    long low = 0, high = wide_length(text);
    if (high > capacity - 4)
        high = capacity - 4;
    while (low < high) { // the longest prefix + "..." that fits
        const long middle = (low + high + 1) / 2;
        wide_copy(out, middle + 1, text);
        out[middle] = '.';
        out[middle + 1] = '.';
        out[middle + 2] = '.';
        out[middle + 3] = 0;
        if (text_width(frame, out, font) <= width)
            low = middle;
        else
            high = middle - 1;
    }
    while (low > 0 && text[low - 1] == ' ')
        low--;
    wide_copy(out, low + 1, text);
    out[low] = '.';
    out[low + 1] = '.';
    out[low + 2] = '.';
    out[low + 3] = 0;
}

// Text in the box (authored pixels), as a text widget draws it: user_interface_text_render.
static void text(const s_frame *frame, const wchar_t *string, long font, float x0, float y0, float x1, float y1,
    unsigned long color, long justification, bool wrap)
{
    if (string[0] == 0)
        return;
    // the text widget render data with the 1024-character text (the upstream sync moved `text` out of the base type)
    static s_gui_text_widget_extra_large_render_data data; // 2 KB of text: not on the presenting thread's stack
    memset(&data, 0, sizeof(data));
    data.font = font;
    data.style = _text_style_none;
    data.justification = justification;
    data.shadow_style = 1; // a drop shadow
    data.color = faded(frame, color);
    const float shadow_alpha = (float)(k_text_shadow >> 24) * (float)(color >> 24) / 255.0f;
    data.shadow_color = faded(frame, (unsigned long)shadow_alpha << 24);
    data.wrap_horizontally = wrap;
    data.scale = frame->text_scale;
    data.bounds.x0 = fx(frame, x0);
    data.bounds.y0 = fy(frame, y0);
    data.bounds.x1 = fx(frame, x1);
    data.bounds.y1 = fy(frame, y1);
    data.clip_bounds = data.bounds;
    wide_copy(data.text, sizeof(data.text) / sizeof(data.text[0]), string);
    rectangle2d viewport;
    viewport.x0 = 0;
    viewport.y0 = 0;
    viewport.x1 = (short)frame->width;
    viewport.y1 = (short)frame->height;
    port_overlay_text_render(&data, &viewport);
}

// One line, cut with "..." to fit; returns the width drawn.
static float text_line(const s_frame *frame, const char *utf8, long font, float x0, float y, float x1, float line,
    unsigned long color, long justification, bool upper)
{
    wchar_t wide[GUIDE_LABEL * 2], fitted[GUIDE_LABEL * 2];
    to_wide(utf8, wide, GUIDE_LABEL * 2, upper);
    fit(frame, wide, font, x1 - x0, fitted, GUIDE_LABEL * 2);
    text(frame, fitted, font, x0, y, x1, y + line, color, justification, false);
    return text_width(frame, fitted, font);
}

// Wrapped text, at most `lines` lines; returns the height it took.
static float text_block(const s_frame *frame, const char *utf8, long font, float x0, float y, float x1, float line,
    long lines, unsigned long color)
{
    static wchar_t wide[GUIDE_TEXT];
    to_wide(utf8, wide, GUIDE_TEXT, false);
    if (wide[0] == 0)
        return 0.0f;
    float width, height;
    measure(frame, wide, font, x1 - x0, &width, &height);
    long count = (long)((height + line * 0.5f) / line);
    if (count < 1)
        count = 1;
    if (count > lines)
        count = lines;
    text(frame, wide, font, x0, y, x1, y + count * line + 2.0f, color, _text_justification_left, true);
    return count * line;
}

// ---- the guide ----

struct s_pane_box
{
    float x0, y0, x1, y1;
};

// `a` to `b` by `w` (0..1), channel by channel.
static unsigned long mix(unsigned long a, unsigned long b, float w)
{
    unsigned long out = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        const float ca = (float)((a >> shift) & 0xff), cb = (float)((b >> shift) & 0xff);
        out |= (unsigned long)(ca + (cb - ca) * w + 0.5f) << shift;
    }
    return out;
}

static unsigned long scaled(unsigned long color, float level)
{
    return mix(color & 0xff000000, color, level) | (color & 0xff000000);
}

// The focused list's selection bar, Halo 3's (k_bar_stops): `pulse` 1 at the pulse's peak, 0 at its trough; `alpha`
// its own opacity (an item losing the focus fades out).
static void focus_bar(s_frame *frame, float x0, float y0, float x1, float y1, float pulse, float alpha)
{
    const float frame_alpha = frame->alpha;
    frame->alpha *= alpha;
    const float edge = (y1 - y0) * k_bar_edge_rows;
    const long stops = sizeof(k_bar_stops) / sizeof(k_bar_stops[0]);
    for (long i = 0; i + 1 < stops; i++) {
        const float sx0 = x0 + (x1 - x0) * k_bar_stops[i].at, sx1 = x0 + (x1 - x0) * k_bar_stops[i + 1].at;
        if (sx1 <= sx0)
            continue;
        const unsigned long left = mix(k_bar_stops[i].trough, k_bar_stops[i].peak, pulse);
        const unsigned long right = mix(k_bar_stops[i + 1].trough, k_bar_stops[i + 1].peak, pulse);
        fill_horizontal(frame, sx0, y0, sx1, y0 + edge, left, right);
        fill_horizontal(frame, sx0, y0 + edge, sx1, y1 - edge, scaled(left, k_bar_middle_level),
                        scaled(right, k_bar_middle_level));
        fill_horizontal(frame, sx0, y1 - edge, sx1, y1, left, right);
    }
    frame->alpha = frame_alpha;
}

// The pulse at `elapsed` milliseconds of the focus: 1 at its peak (as the item takes it), 0 at the trough.
static float focus_pulse(unsigned long elapsed)
{
    const float phase = (float)(elapsed % k_pulse_milliseconds) / (float)k_pulse_milliseconds;
    return 0.5f + 0.5f * cosf(phase * 6.28318531f);
}

// Which item of a pane's list has had the focus since when, and which lost it when (the pulse and the fade), kept
// from frame to frame; a new opening or page starts afresh, its selected item at the pulse's peak.
struct s_list_focus
{
    unsigned long session, page_serial;
    long item;                  // -1 none
    unsigned long since;
    long leaving;               // the item that lost the focus, fading out; -1 none
    unsigned long leaving_since;
};

static void focus_follow(s_list_focus *focus, const guide_view_pane *pane, unsigned long session,
    unsigned long page_serial, unsigned long now)
{
    if (focus->session != session || focus->page_serial != page_serial) {
        focus->session = session;
        focus->page_serial = page_serial;
        focus->item = pane->selected;
        focus->since = now;
        focus->leaving = -1;
    } else if (focus->item != pane->selected) {
        focus->leaving = focus->item;
        focus->leaving_since = now;
        focus->item = pane->selected;
        focus->since = now;
    }
    if (focus->leaving >= 0 && now - focus->leaving_since >= k_unfocus_milliseconds)
        focus->leaving = -1;
}

// The list of pane `index` in rows from `y` down to `bottom`, scrolled to keep the selection in view (`first` is the
// pane's first row shown, kept from frame to frame). Menu options in capitals, as Halo 3's lists show theirs; a
// player's name as it is.
// A triangle pointing left or right (a quad with two corners at its tip): a selected setting's marks.
static void side_arrow(const s_frame *frame, float x, float y, float size, bool left, unsigned long color)
{
    const float half = size * 0.5f;
    const float base = left ? x + half : x - half, tip = left ? x - half : x + half;
    const float xs[4] = { fx(frame, base), fx(frame, base), fx(frame, tip), fx(frame, tip) };
    const float ys[4] = { fy(frame, y - size), fy(frame, y + size), fy(frame, y), fy(frame, y) };
    const float uvs[4] = { 0.5f, 0.5f, 0.5f, 0.5f };
    const unsigned long colors[4] = { color, color, color, color };
    white_quad(frame, xs, ys, uvs, uvs, colors);
}

static bool draw_spa_icon(const s_frame *frame, unsigned int image_id, float x, float y, float authored_size,
    unsigned long color);

static void draw_list(s_frame *frame, const guide_view_pane *pane, long index, float x0, float x1, float y,
    float bottom, float row_height, long *first, s_list_focus *focus)
{
    long rows = (long)((bottom - y) / row_height);
    if (rows < 1)
        rows = 1;
    if (pane->selected >= 0) {
        if (pane->selected < *first)
            *first = pane->selected;
        if (pane->selected >= *first + rows)
            *first = pane->selected - rows + 1;
    }
    if (*first + rows > pane->item_count)
        *first = pane->item_count > rows ? pane->item_count - rows : 0;
    if (*first < 0)
        *first = 0;
    const bool focused = pane->focused != 0;
    const float text_left = x0 + 20.0f, detail_right = x1 - 12.0f;
    for (long row = 0; row < rows && *first + row < pane->item_count; row++) {
        const long item_index = *first + row;
        const guide_view_item *item = &pane->items[item_index];
        const float top = y + row * row_height, row_bottom = top + row_height - 2.0f;
        const bool selected = item_index == pane->selected;
        if (selected && focused) {
            focus_bar(frame, x0, top, x1, row_bottom, focus_pulse(frame->now - focus->since), 1.0f);
            side_arrow(frame, x0 + 9.0f, top + (row_height - 2.0f) * 0.5f, 4.5f, false, k_white);
        } else if (selected) { // another pane's selection: quieter, still
            fill_horizontal(frame, x0, top, x1, row_bottom, k_bar_unfocused, k_bar_unfocused & 0x00ffffff);
        } else if (focused && item_index == focus->leaving) { // losing the focus: the peak, fading out
            const float fade = (float)(frame->now - focus->leaving_since) / (float)k_unfocus_milliseconds;
            focus_bar(frame, x0, top, x1, row_bottom, 1.0f, fade >= 1.0f ? 0.0f : 1.0f - fade);
        }
        if (item->checked && !(selected && focused)) // signed in, earned: clean amber mark
            fill(frame, x0 + 7.0f, top + row_height * 0.5f - 3.5f, x0 + 11.0f, top + row_height * 0.5f + 2.5f, k_amber);
        const unsigned long color = !item->enabled ? k_disabled : selected ? k_white : k_ice;
        const float line_top = top + (row_height - 2.0f - k_line_body) * 0.5f;
        float item_text_left = text_left;
        if (item->image_id != 0) {
            const float icon_size = 24.0f;
            const float icon_x = text_left + icon_size * 0.5f;
            const float icon_y = top + (row_height - 2.0f) * 0.5f;
            const unsigned long icon_color = item->checked ? 0xffffffff : selected ? 0x99b8b8b8 : 0x66999999;
            if (draw_spa_icon(frame, item->image_id, icon_x, icon_y, icon_size, icon_color))
                item_text_left = text_left + icon_size + 8.0f;
        }
        // the label first; the detail (right-aligned, smaller) in the room it leaves
        wchar_t wide[GUIDE_LABEL * 2], fitted[GUIDE_LABEL * 2];
        to_wide(item->text, wide, GUIDE_LABEL * 2, item->name == 0);
        const float room = detail_right - item_text_left;
        fit(frame, wide, k_font_body, room, fitted, GUIDE_LABEL * 2);
        const float label_width = text_width(frame, fitted, k_font_body);
        text(frame, fitted, k_font_body, item_text_left, line_top, detail_right, line_top + k_line_body + 4.0f, color,
             _text_justification_left, false);
        // shown whole or not at all (a narrow pane: the hint has it)
        wchar_t detail[GUIDE_LABEL * 2];
        to_wide(item->detail, detail, GUIDE_LABEL * 2, false);
        if (detail[0] != 0 && label_width + 18.0f + text_width(frame, detail, k_font_small) <= room) {
            const unsigned long detail_color = !item->enabled ? k_disabled : selected ? 0xccd8d8d8 : 0xcc698cbc;
            text(frame, detail, k_font_small, item_text_left + label_width + 18.0f, line_top + 2.0f, detail_right,
                 line_top + k_line_small + 6.0f, detail_color, _text_justification_right, false);
        }
        add_hit(frame, x0, top, x1, top + row_height, GUIDE_TARGET_ITEM, index, item_index);
    }
    const float mark_x = x1 - 8.0f;
    if (*first > 0) {
        arrow(frame, mark_x, y - 6.0f, 5.0f, true, k_mark);
        add_hit(frame, mark_x - 12.0f, y - 14.0f, mark_x + 12.0f, y + 2.0f, GUIDE_TARGET_SCROLL_UP, index, -1);
    }
    if (*first + rows < pane->item_count) {
        const float mark_y = y + rows * row_height + 6.0f;
        arrow(frame, mark_x, mark_y, 5.0f, false, k_mark);
        add_hit(frame, mark_x - 12.0f, mark_y - 8.0f, mark_x + 12.0f, mark_y + 8.0f, GUIDE_TARGET_SCROLL_DOWN,
                index, -1);
    }
}

// The lines of a read-only field's text ('\n' between them).
static long field_lines(const guide_view_pane *pane)
{
    long lines = 1;
    for (const char *c = pane->field; *c != 0; c++)
        lines += *c == '\n';
    return lines;
}

// The height a pane's field takes.
static float field_height(const guide_view_pane *pane)
{
    return pane->field_readonly ? field_lines(pane) * k_line_body + 16.0f : 34.0f;
}

// A text field: Create Profile's gamertag or a lobby code being typed, with its caret, the end of a text too long for
// it in view (as a text box scrolls); or, read-only, a lobby code to copy down, centred in its lines.
static float draw_field(const s_frame *frame, const guide_view_pane *pane, float x0, float x1, float y)
{
    const float height = field_height(pane);
    fill(frame, x0, y, x1, y + height, k_field);
    static wchar_t wide[GUIDE_FIELD]; // the presenting thread's
    to_wide(pane->field, wide, GUIDE_FIELD, false);
    if (pane->field_readonly) {
        outline(frame, x0, y, x1, y + height, k_field_border);
        text(frame, wide, k_font_body, x0 + 10.0f, y + 7.0f, x1 - 10.0f, y + height - 4.0f, k_white,
             _text_justification_center, false);
        return height;
    }
    outline(frame, x0, y, x1, y + height, pane->focused ? k_card_border : k_field_border);
    // the longest end of the text that fits
    const float room = x1 - x0 - 24.0f;
    const wchar_t *shown = wide;
    if (text_width(frame, wide, k_font_body) > room) {
        long low = 1, high = wide_length(wide); // the first character shown
        while (low < high) {
            const long middle = (low + high) / 2;
            if (text_width(frame, wide + middle, k_font_body) <= room)
                high = middle;
            else
                low = middle + 1;
        }
        shown = wide + low;
    }
    const float text_y = y + (height - k_line_body) * 0.5f - 1.0f;
    text(frame, shown, k_font_body, x0 + 10.0f, text_y, x1 - 10.0f, text_y + k_line_body + 4.0f, k_white,
         _text_justification_left, false);
    if (pane->focused && (frame->now / k_caret_blink_milliseconds) % 2 == 0) {
        const float caret = x0 + 10.0f + text_width(frame, shown, k_font_body) + 2.0f;
        fill(frame, caret, y + 7.0f, caret + 2.0f, y + height - 7.0f, k_amber);
    }
    return height;
}

static const char *osk_tile_label(char key, char literal[2])
{
    switch (key) {
    case '^': return "Aa";
    case ' ': return "SP";
    case '\t': return "^V";
    case '\b': return "DEL";
    case '\r': return "OK";
    default:
        literal[0] = key;
        literal[1] = 0;
        return literal;
    }
}

static float osk_grid_height(long pane_index)
{
    char grid[64];
    int selected = 0, columns = 0;
    if (!guide_ingame_osk((int)pane_index, grid, &selected, &columns) || columns <= 0)
        return 0.0f;
    long count = 0;
    while (grid[count] != 0)
        count++;
    const long rows = (count + columns - 1) / columns;
    return rows > 0 ? rows * 32.0f - 4.0f : 0.0f;
}

// Visual 10x4 OSK tile grid with pulsing amber letter highlight (no brackets).
static float draw_osk_grid(s_frame *frame, long pane_index, float x0, float x1, float y, bool focused)
{
    char grid[64];
    int selected = -1, columns = 0;
    if (!guide_ingame_osk((int)pane_index, grid, &selected, &columns) || columns <= 0)
        return 0.0f;
    long count = 0;
    while (grid[count] != 0)
        count++;
    if (count <= 0)
        return 0.0f;
    const long rows = (count + columns - 1) / columns;
    const float gap = 4.0f;
    const float cell_w = (x1 - x0 - (float)(columns - 1) * gap) / (float)columns;
    const float cell_h = 28.0f;
    const float pulse = focus_pulse(frame->now);
    for (long i = 0; i < count; i++) {
        const long r = i / columns, c = i % columns;
        const float cx0 = x0 + (float)c * (cell_w + gap);
        const float cy0 = y + (float)r * (cell_h + gap);
        const float cx1 = cx0 + cell_w;
        const float cy1 = cy0 + cell_h;
        const bool is_sel = focused && i == selected;
        if (is_sel) {
            focus_bar(frame, cx0, cy0, cx1, cy1, pulse, 1.0f);
            outline(frame, cx0, cy0, cx1, cy1, 0xe6f0b65a);
        } else {
            fill(frame, cx0, cy0, cx1, cy1, 0x66122034);
            outline(frame, cx0, cy0, cx1, cy1, k_pane_border);
        }
        char literal[2];
        const char *label = osk_tile_label(grid[i], literal);
        const bool special = grid[i] == '^' || grid[i] == ' ' || grid[i] == '\t' || grid[i] == '\b' || grid[i] == '\r';
        wchar_t wide[8];
        to_wide(label, wide, 8, false);
        const long font = special ? k_font_small : k_font_body;
        const float line_h = special ? k_line_small : k_line_body;
        const float ty = cy0 + (cell_h - line_h) * 0.5f - 1.0f;
        const unsigned long color = is_sel ? k_white : special ? k_ice : k_hilite;
        text(frame, wide, font, cx0, ty, cx1, ty + line_h + 4.0f, color, _text_justification_center, false);
        add_hit(frame, cx0, cy0, cx1, cy1, GUIDE_TARGET_OSK_KEY, pane_index, i);
    }
    return (float)rows * (cell_h + gap) - gap;
}

// The contents of a pane (below its header): its page's title (when the card's is another page's), text, field, OSK,
// list, hint. `narrow`: one of several panes side by side.
static void draw_pane_body(s_frame *frame, const guide_view_pane *pane, long index, float x0, float y, float x1,
    float bottom, bool show_title, bool narrow, long *first, s_list_focus *focus)
{
    if (show_title && pane->title[0] != 0) {
        text_line(frame, pane->title, k_font_heading, x0, y, x1, 30.0f, k_hilite, _text_justification_left, true);
        y += 34.0f;
    }
    if (pane->body[0] != 0)
        y += text_block(frame, pane->body, k_font_body, x0, y, x1, k_line_body, narrow ? 4 : 5, k_ice) + 10.0f;
    if (pane->has_field)
        y += draw_field(frame, pane, x0, x1, y) + 12.0f;
    const float osk_h = draw_osk_grid(frame, index, x0, x1, y, pane->focused != 0);
    if (osk_h > 0.0f)
        y += osk_h + 10.0f;
    // the hint, from the bottom up
    float hint_height = 0.0f;
    if (pane->hint[0] != 0) {
        static wchar_t wide[GUIDE_TEXT / 4];
        to_wide(pane->hint, wide, GUIDE_TEXT / 4, false);
        float width, height;
        measure(frame, wide, k_font_small, x1 - x0, &width, &height);
        long lines = (long)((height + k_line_small * 0.5f) / k_line_small);
        lines = lines < 1 ? 1 : lines > k_hint_lines ? k_hint_lines : lines;
        hint_height = lines * k_line_small + 10.0f;
        rule(frame, x0, x1, bottom - hint_height - 2.0f, k_rule);
        text(frame, wide, k_font_small, x0, bottom - hint_height + 6.0f, x1, bottom + 2.0f, k_dim,
             _text_justification_left, true);
    }
    if (pane->item_count > 0)
        draw_list(frame, pane, index, x0 - 6.0f, x1 + 6.0f, y + 4.0f, bottom - hint_height - 8.0f, k_row_height, first,
                  focus);
}

// Subtle Halo 2-inspired tech corner brackets around the Guide card.
static void draw_card_brackets(const s_frame *frame, float x0, float y0, float x1, float y1)
{
    const float lh = 26.0f, lv = 20.0f, t = 2.0f;
    // top-left
    fill(frame, x0, y0, x0 + lh, y0 + t, k_bracket);
    fill(frame, x0, y0, x0 + t, y0 + lv, k_bracket);
    // top-right
    fill(frame, x1 - lh, y0, x1, y0 + t, k_bracket);
    fill(frame, x1 - t, y0, x1, y0 + lv, k_bracket);
    // bottom-left
    fill(frame, x0, y1 - t, x0 + lh, y1, k_bracket);
    fill(frame, x0, y1 - lv, x0 + t, y1, k_bracket);
    // bottom-right
    fill(frame, x1 - lh, y1 - t, x1, y1, k_bracket);
    fill(frame, x1 - t, y1 - lv, x1, y1, k_bracket);
}

// A button's glyph: the controller's, or on keyboard and mouse its key's keycap (keycap.h; 0 for an unbound key).
static wchar_t guide_prompt_character(bool kbm, wchar_t button)
{
    if (!kbm) return button;
    unsigned control = port_kbm_glyph_control(button);
    return (wchar_t)port_keycap_character(port_input_guide_button_label(k_kbm_guide, control),
        port_kbm_control_color(control));
}

// A legend's button glyph (gamepad) or keycap (KBM) and its label; returns total width.
static float draw_prompt(const s_frame *frame, bool kbm, wchar_t glyph, const char *label, float x,
    float y_center, unsigned long color, bool centered = false)
{
    const float line_top = y_center - k_line_body * 0.5f - 1.0f;
    wchar_t wide[GUIDE_LABEL + 2];
    wchar_t code = guide_prompt_character(kbm, glyph);
    int prefix = 0;
    if (code) {
        wide[prefix++] = code;
        wide[prefix++] = ' ';
    }
    to_wide(label, wide + prefix, GUIDE_LABEL, true);
    const float width = text_width(frame, wide, k_font_body);
    if (centered)
        x -= width * 0.5f;
    text(frame, wide, k_font_body, x, line_top, x + width + 8.0f, line_top + k_line_body + 4.0f, color,
         _text_justification_left, false);
    return width;
}

// The card's footer: minimal, non-redundant prompts matching the active input device (Gamepad or Keyboard & Mouse).
static void draw_footer(const s_frame *frame, float x0, float y0, float x1, float y1, bool closes, bool has_select)
{
    fill(frame, x0, y0, x1, y1, k_footer);
    rule(frame, x0, x1, y0, k_rule);
    const bool kbm = port_input_last_source_is_kbm() != 0;
    const float y_center = (y0 + y1) * 0.5f;
    float x = x0 + k_padding;
    if (has_select) {
        const float w = draw_prompt(frame, kbm, _ui_character_a_button, "Select", x, y_center, k_white);
        add_hit(frame, x - 6.0f, y0 + 4.0f, x + w + 6.0f, y1 - 4.0f, GUIDE_TARGET_ACCEPT, -1, -1);
        x += w + 28.0f;
    }
    const float bw = draw_prompt(frame, kbm, _ui_character_b_button, closes ? "Close" : "Back", x, y_center, k_white);
    add_hit(frame, x - 6.0f, y0 + 4.0f, x + bw + 6.0f, y1 - 4.0f, GUIDE_TARGET_BACK, -1, -1);
}

// LB / RB (or Q / E on keyboard) blades, under the header of a page the menu leads to.
static void draw_tabs(const s_frame *frame, const guide_view_pane *pane, float x0, float y0, float x1)
{
    const float y1 = y0 + k_tabs_height;
    fill_vertical(frame, x0, y0, x1, y1, 0x40000000, 0x18000000);
    rule(frame, x0, x1, y1 - 1.0f, k_rule);
    const bool kbm = port_input_last_source_is_kbm() != 0;
    const float left = x0 + k_padding, right = x1 - k_padding;
    const wchar_t lb[] = { guide_prompt_character(kbm, _ui_character_left_bumper), 0 };
    const wchar_t rb[] = { guide_prompt_character(kbm, _ui_character_right_bumper), 0 };
    const float lb_width = text_width(frame, lb, k_font_body), rb_width = text_width(frame, rb, k_font_body);
    const float glyph_top = y0 + (k_tabs_height - k_line_body) * 0.5f - 1.0f;
    text(frame, lb, k_font_body, left, glyph_top, left + lb_width + 8.0f, glyph_top + k_line_body + 4.0f, k_white,
         _text_justification_left, false);
    text(frame, rb, k_font_body, right - rb_width - 4.0f, glyph_top, right + 4.0f, glyph_top + k_line_body + 4.0f,
         k_white, _text_justification_right, false);
    add_hit(frame, left - 8.0f, y0, left + lb_width + 8.0f, y1, GUIDE_TARGET_PREVIOUS_TAB, -1, -1);
    add_hit(frame, right - rb_width - 8.0f, y0, right + 8.0f, y1, GUIDE_TARGET_NEXT_TAB, -1, -1);
    const float inner0 = left + lb_width + 12.0f, inner1 = right - rb_width - 12.0f;
    // each label its own width and an even share of the room left, whole while at least 6 pixels separate two (the
    // five blades of a one-pane card); cells of one width, cut to fit, when the labels are too long even for that
    wchar_t labels[GUIDE_TABS][GUIDE_LABEL * 2];
    float widths[GUIDE_TABS], total = 0.0f;
    for (long i = 0; i < pane->tab_count; i++) {
        to_wide(pane->tabs[i], labels[i], GUIDE_LABEL * 2, true);
        widths[i] = text_width(frame, labels[i], k_font_small);
        total += widths[i];
    }
    const float room = inner1 - inner0;
    const bool natural = total + 6.0f * (float)pane->tab_count <= room;
    const float share = natural ? (room - total) / (float)pane->tab_count : room / (float)pane->tab_count;
    const float label_top = y0 + (k_tabs_height - k_line_small) * 0.5f - 2.0f;
    float cx0 = inner0;
    for (long i = 0; i < pane->tab_count; i++) {
        const bool current = i == pane->tab_current;
        const float cell = natural ? widths[i] + share : share;
        wchar_t fitted[GUIDE_LABEL * 2];
        fit(frame, labels[i], k_font_small, natural ? widths[i] + 1.0f : cell - 8.0f, fitted, GUIDE_LABEL * 2);
        const float width = text_width(frame, fitted, k_font_small);
        const float middle = cx0 + cell * 0.5f;
        text(frame, fitted, k_font_small, cx0 + 2.0f, label_top, cx0 + cell - 2.0f, label_top + k_line_small + 4.0f,
             current ? k_white : k_ice, _text_justification_center, false);
        add_hit(frame, cx0, y0, cx0 + cell, y1, GUIDE_TARGET_TAB, -1, i);
        cx0 += cell;
        if (current)
            fill_horizontal(frame, middle - width * 0.5f - 4.0f, y1 - 4.0f, middle + width * 0.5f + 4.0f, y1 - 2.0f,
                            k_amber, k_amber);
    }
}

// The card's header: clean title on the left, concise player/status tag on the right.
static void draw_header(const s_frame *frame, const guide_view *view, float x0, float y0, float x1, const char *title,
    bool signin_grid)
{
    const float y1 = y0 + k_header_height;
    fill_vertical(frame, x0, y0, x1, y1, k_header_top, k_header_bottom);
    rule(frame, x0, x1, y1 - 1.0f, k_rule);
    float right = x1 - k_padding;
    if (signin_grid) {
        long signed_in = 0;
        for (long i = 0; i < view->pane_count; i++)
            if (view->panes[i].item_count > 0 && view->panes[i].items[0].checked)
                signed_in++;
        char summary[32] = "0 OF 4 SIGNED IN";
        summary[0] = (char)('0' + signed_in);
        const float sw = 200.0f;
        text_line(frame, summary, k_font_small, right - sw, y0 + (k_header_height - k_line_small) * 0.5f - 1.0f,
                  right, k_line_small + 4.0f, k_ice, _text_justification_right, true);
        right -= sw + 12.0f;
    } else if (view->pane_count == 1) {
        const guide_view_pane *pane = &view->panes[0];
        const bool show_slot = pane->page == GUIDE_PAGE_SIGNIN;
        const char *tag = show_slot ? pane->heading : pane->status;
        if (tag[0] != 0) {
            wchar_t tag_wide[GUIDE_LABEL * 2];
            to_wide(tag, tag_wide, GUIDE_LABEL * 2, show_slot);
            float tag_w = text_width(frame, tag_wide, k_font_body) + 4.0f;
            const float max_w = (x1 - x0) * 0.42f;
            if (tag_w > max_w)
                tag_w = max_w;
            text_line(frame, tag, k_font_body, right - tag_w, y0 + (k_header_height - k_line_body) * 0.5f - 1.0f, right,
                      k_line_body + 4.0f, show_slot ? k_ice : k_hilite, _text_justification_right, show_slot);
            right -= tag_w + 16.0f;
        }
    }
    // conduit-32, or conduit-23 for a title too long for it (cut with "..." only if even that does not fit)
    wchar_t wide[GUIDE_LABEL * 2];
    to_wide(title, wide, GUIDE_LABEL * 2, true);
    const bool large = text_width(frame, wide, k_font_title) <= right - (x0 + k_padding);
    text_line(frame, title, large ? k_font_title : k_font_heading, x0 + k_padding, y0 + (large ? 9.0f : 15.0f), right,
              large ? 44.0f : 32.0f, k_hilite, _text_justification_left, true);
}

// Ordered 4x4 Bayer dithering during sRGB -> linear 8-bit quantization (matches ui_fill_color's 1/0.585 curve
// without crushing dark gradients into visible 8-bit horizontal bands).
static unsigned long ui_fill_color_dithered(unsigned long color, unsigned int x, unsigned int y)
{
    static const unsigned char k_bayer4[4][4] = {
        { 0, 8, 2, 10 },
        { 12, 4, 14, 6 },
        { 3, 11, 1, 9 },
        { 15, 7, 13, 5 },
    };
    static double linear_table[256];
    static bool built = false;
    if (!built) {
        for (long i = 0; i < 256; i++)
            linear_table[i] = 255.0 * pow((double)i / 255.0, 1.0 / 0.585);
        built = true;
    }
    const double dither = ((double)k_bayer4[y & 3u][x & 3u] + 0.5) / 16.0;
    auto quant = [dither](unsigned long c) -> unsigned long {
        if (c == 0)
            return 0;
        const long v = (long)floor(linear_table[c] + dither);
        return (unsigned long)(v < 0 ? 0 : v > 255 ? 255 : v);
    };
    return (color & 0xff000000u) | (quant((color >> 16) & 0xffu) << 16) | (quant((color >> 8) & 0xffu) << 8) |
           quant(color & 0xffu);
}
// Each immutable picture is decoded and tiled once per D3D device.
struct s_guide_picture
{
    IDirect3DDevice9 *device;
    IDirect3DTexture9 *texture;
    bool uploaded, invalid;
};

static IDirect3DTexture9 *guide_picture_texture(s_guide_picture *picture, const void *bytes, uint32_t size)
{
    if (picture->invalid)
        return NULL;
    IDirect3DDevice9 *device = c_rasterizer::get_device();
    if (device != picture->device) {
        picture->uploaded = false;
        picture->device = device;
    }
    if (picture->uploaded)
        return picture->texture;

    s_port_image_info info = {};
    uint32_t *source = NULL;
    if (!port_image_decode(bytes, size, &info, &source)) {
        picture->invalid = true;
        return NULL;
    }
    if (info.width > 0 && info.height > 0) {
        if (!picture->texture)
            picture->texture = static_cast<IDirect3DTexture9 *>(D3DDevice_CreateTexture(
                info.width, info.height, 1, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, D3DRTYPE_TEXTURE));
        if (picture->texture) {
            D3DLOCKED_RECT lock = {};
            picture->texture->LockRect(0, &lock, NULL, 0);
            if (lock.pBits != NULL && lock.Pitch >= (int)(info.width * sizeof(uint32_t))) {
                uint32_t *dest = static_cast<uint32_t *>(lock.pBits);
                const unsigned int pitch = (unsigned int)lock.Pitch / sizeof(*dest);
                for (unsigned int y = 0; y < info.height; y++) {
                    const uint32_t *row = source + y * info.width;
                    for (unsigned int x = 0; x < info.width; x++)
                        dest[XGAddress2DTiledOffset(x, y, pitch, sizeof(*dest))] =
                            ui_fill_color_dithered(row[x], x, y);
                }
                picture->uploaded = true;
            }
            picture->texture->UnlockRect(0);
        }
    }
    free(source);
    return picture->uploaded ? picture->texture : NULL;
}

extern "C" void *port_get_slopbox_live_logo_texture(void)
{
    IDirect3DDevice9 *device = c_rasterizer::get_device();
    if (!device)
        return NULL;
    static IDirect3DDevice9 *cached_device = NULL;
    static IDirect3DTexture9 *cached_texture = NULL;
    static bool cached_uploaded = false;
    if (device != cached_device) {
        cached_uploaded = false;
        cached_device = device;
    }
    if (cached_uploaded)
        return cached_texture;

    s_port_image_info info = {};
    uint32_t *source = NULL;
    if (!port_image_decode(k_slopbox_live_logo_png, sizeof(k_slopbox_live_logo_png), &info, &source))
        return NULL;
    if (info.width > 0 && info.height > 0) {
        if (!cached_texture)
            cached_texture = static_cast<IDirect3DTexture9 *>(D3DDevice_CreateTexture(
                info.width, info.height, 1, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, D3DRTYPE_TEXTURE));
        if (cached_texture) {
            D3DLOCKED_RECT lock = {};
            cached_texture->LockRect(0, &lock, NULL, 0);
            if (lock.pBits != NULL && lock.Pitch >= (int)(info.width * sizeof(uint32_t))) {
                uint32_t *dest = static_cast<uint32_t *>(lock.pBits);
                const unsigned int pitch = (unsigned int)lock.Pitch / sizeof(*dest);
                for (unsigned int y = 0; y < info.height; y++) {
                    const uint32_t *row = source + y * info.width;
                    for (unsigned int x = 0; x < info.width; x++)
                        dest[XGAddress2DTiledOffset(x, y, pitch, sizeof(*dest))] = ui_fill_color_dithered(row[x], x, y);
                }
                cached_uploaded = true;
            }
            cached_texture->UnlockRect(0);
        }
    }
    free(source);
    return cached_uploaded ? cached_texture : NULL;
}

static bool draw_guide_picture(const s_frame *frame, IDirect3DTexture9 *texture, float cx, float cy,
    float authored_w, float authored_h, unsigned long color)
{
    if (!frame->white.valid() || !texture)
        return false;

    const float w = (float)floor(authored_w * frame->scale + 0.5f);
    const float h = (float)floor(authored_h * frame->scale + 0.5f);
    if (w <= 0.0f || h <= 0.0f)
        return false;
    const float left = (float)floor(fx(frame, cx) - w * 0.5f + 0.5f), right = left + w;
    const float top = (float)floor(fy(frame, cy) - h * 0.5f + 0.5f), bottom = top + h;
    const float xs[] = { left, right, right, left };
    const float ys[] = { top, top, bottom, bottom };
    const float us[] = { 0.0f, 1.0f, 1.0f, 0.0f }, vs[] = { 0.0f, 0.0f, 1.0f, 1.0f };
    const unsigned long colors[] = { color, color, color, color };
    screen_quad(frame, c_rasterizer_texture_ref(texture), xs, ys, us, vs, colors);
    c_rasterizer::set_sampler_texture(0, frame->white);
    return true;
}

static bool draw_disconnected_controller_icon(const s_frame *frame, float cx, float cy, float authored_w,
    float authored_h, unsigned long color)
{
    static s_guide_picture picture = {};
    return draw_guide_picture(frame,
        guide_picture_texture(&picture, k_guide_controller_disconnected_png, sizeof(k_guide_controller_disconnected_png)),
        cx, cy, authored_w, authored_h, color);
}

// Clean Xbox 360 / Halo 2-inspired 2x2 4-way Sign-In grid (P1 TL, P2 TR, P3 BL, P4 BR).
static void draw_signin_grid(s_frame *frame, const guide_view *view, float x0, float y0, float x1, float y1)
{
    const bool kbm = port_input_last_source_is_kbm() != 0;
    const float grid_x0 = x0 + k_padding, grid_x1 = x1 - k_padding;
    const float grid_y0 = y0 + 14.0f, grid_y1 = y1 - 14.0f;
    const float cell_w = (grid_x1 - grid_x0 - k_grid_gap) * 0.5f;
    const float cell_h = (grid_y1 - grid_y0 - k_grid_gap) * 0.5f;

    for (long q = 0; q < GUIDE_PANES && q < view->pane_count; q++) {
        const guide_view_pane *vp = &view->panes[q];
        const long col = q & 1;
        const long row = (q >> 1) & 1;
        const float px0 = grid_x0 + col * (cell_w + k_grid_gap);
        const float py0 = grid_y0 + row * (cell_h + k_grid_gap);
        const float px1 = px0 + cell_w;
        const float py1 = py0 + cell_h;
        const bool focused = vp->focused != 0;
        const bool signed_in = vp->item_count > 0 && vp->items[0].checked != 0;
        const bool connected = vp->item_count > 0 && vp->items[0].name != 0;

        // Quadrant surface (disconnected empty slots are visibly quieter, like Halo 2)
        const unsigned long top_fill = focused ? k_pane_focused : (connected || signed_in) ? k_pane : 0x1f08101c;
        const unsigned long bot_fill = focused ? 0x66122036 : (connected || signed_in) ? 0x2608101c : 0x18060c14;
        fill_vertical(frame, px0, py0, px1, py1, top_fill, bot_fill);
        const unsigned long border = focused ? k_amber : (connected || signed_in) ? k_pane_border : 0x2a698cbc;
        outline(frame, px0, py0, px1, py1, border);
        if (focused) {
            const float pulse = focus_pulse(frame->now);
            const unsigned long accent = mix(0xffb56d3c, k_amber, pulse);
            fill(frame, px0, py0, px0 + 4.0f, py1, accent);
        }

        if (!signed_in && !connected) {
            // Halo 2-inspired disconnected slot: centered Xbox 360 "?" controller silhouette + prompt.
            text_line(frame, vp->heading, k_font_small, px0 + 16.0f, py0 + 10.0f, px1 - 16.0f, k_line_small + 2.0f,
                      focused ? k_hilite : 0x66afbceb, _text_justification_left, false);
            const float cx = (px0 + px1) * 0.5f;
            const unsigned long icon_tint = focused ? 0xffffffffu : 0xccffffffu;
            draw_disconnected_controller_icon(frame, cx, py0 + 60.0f, 103.0f, 74.0f, icon_tint);
            text_line(frame, "CONNECT CONTROLLER", k_font_body, px0 + 16.0f, py0 + 102.0f, px1 - 16.0f,
                      k_line_body + 2.0f, focused ? k_white : k_ice, _text_justification_center, false);
            if (focused) {
                const float action_y = py1 - 22.0f;
                const char *action = (vp->item_count > 0 && vp->items[0].text[0] != 0) ? vp->items[0].text : "Sign In";
                draw_prompt(frame, kbm, _ui_character_a_button, action, px0 + 16.0f, action_y, k_white);
                if (vp->hint[0] != 0)
                    text_line(frame, vp->hint, k_font_small, px0 + 16.0f, action_y - k_line_small - 14.0f,
                              px1 - 16.0f, k_line_small + 4.0f, k_amber, _text_justification_left, false);
            }
            add_hit(frame, px0, py0, px1, py1, GUIDE_TARGET_ITEM, q, 0);
            continue;
        }

        // Profile name / controller status + subtitle
        const float tx0 = px0 + 22.0f;
        const float ty0 = py0 + 22.0f;
        const float tx1 = px1 - 18.0f;
        const unsigned long name_color = focused ? k_white
                                                 : signed_in ? k_hilite
                                                             : connected ? k_hilite : k_dim;
        text_line(frame, vp->status, k_font_heading, tx0, ty0, tx1, 30.0f, name_color,
                  _text_justification_left, false);

        // Subtitle: "Player N  -  Halo 3 Online / Local Profile / Ready to Sign In / Controller Disconnected"
        char sub[GUIDE_LABEL * 2];
        sub[0] = 0;
        long sn = 0;
        const char *p = vp->heading;
        while (*p && sn < (long)sizeof(sub) - 1)
            sub[sn++] = *p++;
        if (vp->body[0] != 0 && strcmp(vp->body, vp->status) != 0) {
            const char *sep = "  -  ";
            while (*sep && sn < (long)sizeof(sub) - 1)
                sub[sn++] = *sep++;
            const char *b = vp->body;
            while (*b && sn < (long)sizeof(sub) - 1)
                sub[sn++] = *b++;
        }
        sub[sn] = 0;
        const unsigned long sub_color = (signed_in && !connected) ? k_amber
                                                                  : (signed_in || connected) ? (focused ? k_hilite : k_ice)
                                                                                             : 0x66afbceb;
        text_line(frame, sub, k_font_small, tx0, ty0 + 32.0f, tx1, k_line_small + 4.0f, sub_color,
                  _text_justification_left, false);

        // Notice (if any) sits above the bottom action prompt across the full card width so it never overlaps MANAGE
        const float action_y = py1 - 26.0f;
        if (focused && vp->hint[0] != 0)
            text_line(frame, vp->hint, k_font_small, tx0, action_y - k_line_small - 14.0f, tx1,
                      k_line_small + 4.0f, k_amber, _text_justification_left, false);

        // Action prompt at bottom of the focused card only (avoids repeating button prompts across all 4 cards)
        if (focused) {
            const char *action = (vp->item_count > 0 && vp->items[0].text[0] != 0) ? vp->items[0].text
                                                                                   : (signed_in ? "Manage" : "Sign In");
            const float aw = draw_prompt(frame, kbm, _ui_character_a_button, action, tx0, action_y, k_white);
            if (signed_in)
                draw_prompt(frame, kbm, _ui_character_y_button, "Sign Out", tx0 + aw + 20.0f, action_y, k_hilite);
        }

        // Whole quadrant is hoverable and clickable
        add_hit(frame, px0, py0, px1, py1, GUIDE_TARGET_ITEM, q, 0);
    }
}

// The rows a one-pane card needs: its text, field, OSK, list and hint, for its height.
static float single_content_height(const s_frame *frame, const guide_view_pane *pane, float inner_width, bool tabs)
{
    float height = 10.0f;
    if (pane->body[0] != 0) {
        static wchar_t wide[GUIDE_TEXT];
        to_wide(pane->body, wide, GUIDE_TEXT, false);
        float width, text_height;
        measure(frame, wide, k_font_body, inner_width, &width, &text_height);
        long lines = (long)((text_height + k_line_body * 0.5f) / k_line_body);
        height += (lines < 1 ? 1 : lines > 5 ? 5 : lines) * k_line_body + 10.0f;
    }
    if (pane->has_field)
        height += field_height(pane) + 12.0f;
    const float osk_h = osk_grid_height(0);
    if (osk_h > 0.0f)
        height += osk_h + 10.0f;
    const long rows = pane->item_count < k_single_rows ? pane->item_count : k_single_rows;
    height += rows * k_row_height + 12.0f;
    const bool reserve_hint = tabs || pane->item_count > 0 || pane->hint[0] != 0;
    if (reserve_hint)
        height += (tabs ? k_hint_lines : 2) * k_line_small + 14.0f;
    return height;
}

struct s_guide_render_state
{
    guide_view view;              // the view drawn (guide_ingame_frame keeps it up to date)
    unsigned int session;         // the view's 32-bit opening counter; 0 none drawn yet
    unsigned long opened_at;      // GetTickCount when that opening was first drawn
    unsigned long closed_at;      // GetTickCount when it closed (fading out); 0 while it shows
    long first[GUIDE_PANES];      // each pane's first row shown
    s_list_focus focus[GUIDE_PANES]; // ... and its selection's pulse and fade
    guide_ingame_layout layout;   // where the parts were drawn (guide_ingame_set_layout)
};

static s_guide_render_state g_guide_render;

// Draws the guide; `card` gets its card's top and bottom (authored pixels).
// The Guide opens at the physical left edge, including on ultrawide screens.
// Keep standalone title dialogs and the four-player sign-in grid centered.
static bool side_page(const guide_view *view)
{
    return view->pane_count == 1 && (view->panes[0].page == GUIDE_PAGE_MENU || view->panes[0].depth > 0 ||
                                    view->panes[0].page == GUIDE_PAGE_BLADE);
}

const unsigned int k_profile_tile = 0xffffffffu;

static void draw_home(s_frame *frame, const guide_view_pane *pane, float left, float top, float right, float bottom)
{
    const float inset = left + 18.0f, end = right - 20.0f;
    const float title_width = text_line(frame, pane->title, k_font_title, inset, top + 9.0f, end,
                                        44.0f, k_hilite, _text_justification_left, true);
    const float name_width = text_line(frame, pane->status, k_font_body, inset + title_width + 48.0f, top + 15.0f,
                                       end, 28.0f, k_hilite, _text_justification_right, false);
    const float tile_x = end - name_width - 21.0f;
    if (!draw_spa_icon(frame, k_profile_tile, tile_x, top + 27.0f, 22.0f, 0xffffffffu))
        fill_vertical(frame, tile_x - 11.0f, top + 16.0f, tile_x + 11.0f, top + 38.0f, 0xffe3fa60, 0xff588613);

    const float x0 = left + 24.0f, x1 = right - 20.0f, tx = x0 + 18.0f;
    for (int i = 0; i < pane->item_count; ++i) {
        const guide_view_item &item = pane->items[i];
        const float y = top + 80.0f + i * 40.5f;
        const bool selected = i == pane->selected;
        if (selected) {
            fill_horizontal(frame, x0, y, x1, y + 32.0f, 0xff976039, 0xfa5d4236);
            side_arrow(frame, x0 + 7.0f, y + 16.0f, 4.0f, false, k_white);
        }
        const unsigned long color = !item.enabled ? k_disabled : selected ? k_white : k_ice;
        const float w = text_line(frame, item.text, k_font_body, tx, y + 5.0f, x1 - 6.0f,
                                  26.0f, color, _text_justification_left, true);
        if (item.id == GUIDE_ITEM_BLADE && item.detail[0] && tx + w + 14.0f < x1)
            text_line(frame, item.detail, k_font_body, tx + w + 10.0f, y + 5.0f, x1 - 4.0f, 26.0f,
                      k_white, _text_justification_left, false);
        add_hit(frame, x0, y - 4.0f, x1, y + 36.5f, GUIDE_TARGET_ITEM, 0, i);
    }
    if (pane->hint[0])
        text_block(frame, pane->hint, k_font_small, x0, bottom - 78.0f, x1, k_line_small, 3, k_hilite);
}

#include "guide_startup_motd.inl"

static void draw_guide(s_frame *frame, const guide_view *view, bool interactive, float card[2])
{
    if (startup_motd_showing(view)) {
        draw_startup_motd(frame, view, interactive);
        return;
    }
    const bool multi = view->pane_count > 1;
    const bool signin_grid = view->pane_count == GUIDE_PANES && view->panes[0].page == GUIDE_PAGE_SIGNIN_GRID;
    for (long i = 0; i < view->pane_count; i++)
        focus_follow(&g_guide_render.focus[i], &view->panes[i], view->session, view->page_serial, frame->now);
    const bool tabs = !multi && view->panes[0].tab_count > 1;
    const bool side = side_page(view);
    const bool home = side && view->panes[0].page == GUIDE_PAGE_MENU;
    // the card
    float x0, x1, y0, y1;
    if (side) {
        guide_side_bounds(frame->x, frame->y, frame->height, frame->scale, home, x0, y0, x1, y1);
    } else if (signin_grid) {
        x0 = (k_authored_width - k_grid_width) * 0.5f;
        x1 = x0 + k_grid_width;
        y0 = (k_authored_height - k_grid_height) * 0.5f;
        y1 = y0 + k_grid_height;
    } else if (multi) {
        x0 = k_card_margin;
        x1 = k_authored_width - k_card_margin;
        y0 = 56.0f;
        y1 = k_authored_height - 56.0f;
    } else {
        x0 = (k_authored_width - k_card_width) * 0.5f;
        x1 = x0 + k_card_width;
        const float content = single_content_height(frame, &view->panes[0], k_card_width - 2.0f * k_padding, tabs);
        float height = k_header_height + (tabs ? k_tabs_height : 0.0f) + content + k_footer_height;
        const float max_height = 560.0f;
        height = height < 240.0f ? 240.0f : height > max_height ? max_height : height;
        y0 = (float)(long)((k_authored_height - height) * 0.5f);
        y1 = y0 + height;
    }
    // the title: one pane's page; several: theirs when they show the same page
    const char *title = view->panes[0].title;
    for (long i = 1; i < view->pane_count; i++)
        if (strcmp(view->panes[i].title, title) != 0)
            title = view->caption;
    // Keep gameplay visible alongside the Guide. Only modal dialogs blur the game.
    if (!side) {
        s_gui_bitmap_widget_render_data blur_data;
        memset(&blur_data, 0, sizeof(blur_data));
        blur_data.flags = 4; // c_screen_postprocess::blur_display under bounds
        blur_data.corners[0].x = 0.0f;
        blur_data.corners[0].y = 0.0f;
        blur_data.corners[1].x = 0.0f;
        blur_data.corners[1].y = frame->height;
        blur_data.corners[2].x = frame->width;
        blur_data.corners[2].y = 0.0f;
        blur_data.corners[3].x = frame->width;
        blur_data.corners[3].y = frame->height;
        blur_data.bitmap_definition_index = NONE;
        const unsigned long blur_a = (unsigned long)(frame->alpha * 255.0f + 0.5f);
        blur_data.tint = ((blur_a > 255u ? 255u : blur_a) << 24) | 0x00ffffffu;
        blur_data.blend_method = c_rasterizer::_alpha_blend_alpha_blend;
        blur_data.shader_definition_index = NONE;
        rectangle2d window;
        window.x0 = 0;
        window.y0 = 0;
        window.x1 = (short)frame->width;
        window.y1 = (short)frame->height;
        c_gui_bitmap_widget_render(&blur_data, &window);
    }
    fill_vertical(frame, -frame->x / frame->scale, -frame->y / frame->scale, (frame->width - frame->x) / frame->scale,
                  (frame->height - frame->y) / frame->scale, side ? 0x5804112a : k_backdrop_top,
                  side ? 0x3804112a : k_backdrop_bottom);
    if (side)
        fill(frame, x0, y0, x1, y1, 0xf30a1326);
    else
        fill_vertical(frame, x0, y0, x1, y1, k_card_top, k_card_bottom);
    outline(frame, x0, y0, x1, y1, k_card_border);
    if (home) {
        draw_home(frame, &view->panes[0], x0, y0, x1, y1);
        card[0] = y0;
        card[1] = y1;
        if (!interactive) frame->layout->hit_count = 0;
        return;
    }
    if (!side) draw_card_brackets(frame, x0, y0, x1, y1);
    draw_header(frame, view, x0, y0, x1, title, signin_grid);
    if (tabs)
        draw_tabs(frame, &view->panes[0], x0, y0 + k_header_height, x1);
    const float body_top = y0 + k_header_height + (tabs ? k_tabs_height : 0.0f) + 12.0f;
    const float body_bottom = y1 - k_footer_height - 10.0f;
    if (signin_grid) {
        draw_signin_grid(frame, view, x0, y0 + k_header_height, x1, y1 - k_footer_height);
    } else if (multi) {
        const float width = (x1 - x0 - 2.0f * k_pane_padding - (view->pane_count - 1) * k_pane_gap) / view->pane_count;
        for (long i = 0; i < view->pane_count; i++) {
            const guide_view_pane *pane = &view->panes[i];
            const float px0 = x0 + k_pane_padding + i * (width + k_pane_gap), px1 = px0 + width;
            fill_vertical(frame, px0, body_top, px1, body_bottom, pane->focused ? k_pane_focused : k_pane, k_pane);
            outline(frame, px0, body_top, px1, body_bottom, pane->focused ? k_card_border : k_pane_border);
            add_hit(frame, px0, body_top, px1, body_bottom, GUIDE_TARGET_PANE, i, -1);
            // the controller and its player
            const float inner0 = px0 + k_pane_padding, inner1 = px1 - k_pane_padding;
            text_line(frame, pane->heading, k_font_small, inner0, body_top + 8.0f, inner1, k_line_small + 4.0f,
                      pane->focused ? k_hilite : k_ice, _text_justification_left, true);
            text_line(frame, pane->status, k_font_body, inner0, body_top + 28.0f, inner1, k_line_body + 4.0f, k_hilite,
                      _text_justification_left, false);
            rule(frame, inner0, inner1, body_top + 58.0f, k_rule);
            draw_pane_body(frame, pane, i, inner0, body_top + 66.0f, inner1, body_bottom - 8.0f,
                           strcmp(pane->title, title) != 0, true, &g_guide_render.first[i], &g_guide_render.focus[i]);
        }
    } else {
        draw_pane_body(frame, &view->panes[0], 0, x0 + k_padding, body_top, x1 - k_padding, body_bottom, false, false,
                       &g_guide_render.first[0], &g_guide_render.focus[0]);
    }
    const bool closes = view->panes[0].depth == 0;
    const bool has_select = signin_grid || multi || view->panes[0].item_count > 0;
    draw_footer(frame, x0, y1 - k_footer_height, x1, y1, closes, has_select);
    card[0] = y0;
    card[1] = y1;
    if (!interactive)
        frame->layout->hit_count = 0; // fading out: nothing to click
}

// ---- toasts (guide_ingame.h): the console's notification pop-ups ----

// The banner: the guide's card in small, at the bottom of the frame above the title-safe edge, over the HUD's free
// middle, and over the guide when it shows.
const float k_toast_width = 488.0f;
const float k_toast_height = 72.0f;      // title and text
const float k_toast_hint_height = 18.0f; // and a hint line
const float k_toast_bottom = 584.0f;     // 640 less the bottom title-safe margin
const float k_toast_emblem = 56.0f;      // the emblem's column
const unsigned long k_toast_gold = 0xfff0b65a;      // the accent bar's middle, the gamerscore
const unsigned long k_toast_gold_edge = 0x60e38b4f; // the accent bar's ends
const unsigned long k_toast_invite = 0xff7fa6d8;    // a game invite's emblem: ice, brighter

const int k_spa_icon_size = 64;
const int k_icon_scale = 4;
const int k_toast_icon_size = k_spa_icon_size * k_icon_scale;
const int k_lanczos_taps = 6;

struct s_lanczos_sample
{
    int first;
    float weight[k_lanczos_taps];
};

static float sinc(float x)
{
    const float radians = 3.14159265358979323846f * x;
    return radians == 0.0f ? 1.0f : (float)sin(radians) / radians;
}

static float clamp(float value, float low, float high)
{
    return value < low ? low : value > high ? high : value;
}

static void build_icon_filter(s_lanczos_sample (&filter)[k_icon_scale])
{
    // At 4x, the sample offsets repeat every four destination pixels.
    for (int phase = 0; phase < k_icon_scale; phase++) {
        const float source = (phase + 0.5f) / k_icon_scale - 0.5f;
        s_lanczos_sample &sample = filter[phase];
        sample.first = (int)floor(source) - 2;
        float total = 0.0f;
        for (int tap = 0; tap < k_lanczos_taps; tap++) {
            const float distance = source - (sample.first + tap);
            sample.weight[tap] = sinc(distance) * sinc(distance / 3.0f);
            total += sample.weight[tap];
        }
        for (int tap = 0; tap < k_lanczos_taps; tap++)
            sample.weight[tap] /= total;
    }
}

struct s_icon_rgba
{
    float channel[4]; // B, G, R, A
};

static unsigned int icon_byte(float value)
{
    return (unsigned int)(clamp(value, 0.0f, 255.0f) + 0.5f);
}

static int icon_source_index(int index)
{
    return index < 0 ? 0 : index >= k_spa_icon_size ? k_spa_icon_size - 1 : index;
}

static void resample_icon(const uint32_t *source, s_icon_rgba *horizontal, uint32_t *output)
{
    s_lanczos_sample filter[k_icon_scale];
    build_icon_filter(filter);
    // Filter premultiplied RGB so hidden colors in transparent texels do not bleed onto the visible icon.
    for (int y = 0; y < k_spa_icon_size; y++) {
        for (int x = 0; x < k_toast_icon_size; x++) {
            const s_lanczos_sample &sample = filter[x % k_icon_scale];
            const int first = x / k_icon_scale + sample.first;
            s_icon_rgba pixel = {};
            for (int tap = 0; tap < k_lanczos_taps; tap++) {
                const uint32_t argb = source[y * k_spa_icon_size + icon_source_index(first + tap)];
                const float alpha = (float)(argb >> 24);
                const float weight = sample.weight[tap] * alpha / 255.0f;
                for (int c = 0; c < 3; c++)
                    pixel.channel[c] += ((argb >> (8 * c)) & 255) * weight;
                pixel.channel[3] += alpha * sample.weight[tap];
            }
            horizontal[y * k_toast_icon_size + x] = pixel;
        }
    }
    for (int y = 0; y < k_toast_icon_size; y++) {
        const s_lanczos_sample &sample = filter[y % k_icon_scale];
        const int first = y / k_icon_scale + sample.first;
        const s_icon_rgba *rows[k_lanczos_taps];
        for (int tap = 0; tap < k_lanczos_taps; tap++)
            rows[tap] = horizontal + icon_source_index(first + tap) * k_toast_icon_size;
        for (int x = 0; x < k_toast_icon_size; x++) {
            s_icon_rgba pixel = {};
            for (int tap = 0; tap < k_lanczos_taps; tap++) {
                for (int c = 0; c < 4; c++)
                    pixel.channel[c] += rows[tap][x].channel[c] * sample.weight[tap];
            }
            const float alpha = pixel.channel[3];
            const unsigned int a = icon_byte(alpha);
            uint32_t argb = a << 24;
            if (a != 0)
                for (int c = 0; c < 3; c++)
                    argb |= icon_byte(pixel.channel[c] * 255.0f / alpha) << (8 * c);
            output[y * k_toast_icon_size + x] = argb;
        }
    }
}

static uint32_t sharpen_icon_pixel(uint32_t center, const uint32_t (&neighbors)[4])
{
    // Unsharp mask with a 4-neighbor blur. Weight it by coverage and keep the correction within the local
    // range so it strengthens detail without ringing past edges or introducing fringes around transparency.
    const float alpha = (float)(center >> 24);
    float weights[4];
    for (int i = 0; i < 4; i++)
        weights[i] = (float)(neighbors[i] >> 24) / 255.0f;
    uint32_t result = center & 0xff000000u;
    for (int shift = 0; shift < 24; shift += 8) {
        const float value = (float)((center >> shift) & 255);
        float low = value, high = value, difference = 0.0f;
        for (int i = 0; i < 4; i++) {
            const float delta = ((float)((neighbors[i] >> shift) & 255) - value) * weights[i];
            const float neighbor = value + delta;
            difference -= delta;
            low = neighbor < low ? neighbor : low;
            high = neighbor > high ? neighbor : high;
        }
        const float amount = clamp(difference * (0.35f / 8.0f) * alpha / 255.0f, -4.0f, 4.0f);
        result |= icon_byte(clamp(value + amount, low, high)) << shift;
    }
    return result;
}

static bool upload_toast_icon(IDirect3DTexture9 *texture, const uint32_t *image)
{
    D3DLOCKED_RECT lock = {};
    texture->LockRect(0, &lock, NULL, 0);
    const bool writable = lock.pBits != NULL && lock.Pitch >= k_toast_icon_size * (int)sizeof(uint32_t);
    if (writable) {
        uint32_t *dest = static_cast<uint32_t *>(lock.pBits);
        const unsigned int pitch = lock.Pitch / sizeof(*dest);
        // A8R8G8B8 is tiled on Xbox. The write lock marks the texels as host-endian for the backend.
        for (int y = 0; y < k_toast_icon_size; y++) {
            const uint32_t *row = image + y * k_toast_icon_size;
            const uint32_t *above = y > 0 ? row - k_toast_icon_size : row;
            const uint32_t *below = y + 1 < k_toast_icon_size ? row + k_toast_icon_size : row;
            for (int x = 0; x < k_toast_icon_size; x++) {
                const uint32_t neighbors[] = {
                    row[x > 0 ? x - 1 : x], row[x + 1 < k_toast_icon_size ? x + 1 : x], above[x], below[x],
                };
                const uint32_t texel = sharpen_icon_pixel(row[x], neighbors);
                dest[XGAddress2DTiledOffset(x, y, pitch, sizeof(*dest))] = ui_fill_color(texel);
            }
        }
    }
    texture->UnlockRect(0);
    return writable;
}

static IDirect3DTexture9 *toast_icon(IDirect3DDevice9 *device, unsigned int image_id)
{
    struct s_cached_icon
    {
        unsigned int image_id;
        unsigned long long last_used;
        IDirect3DTexture9 *storage;
        bool uploaded;
    };
    static s_cached_icon cache[96];
    static IDirect3DDevice9 *cache_device;
    static unsigned long long serial;
    if (device != cache_device) {
        // The port's texture headers and physical memory are device-independent. Reuse the bounded storage,
        // but upload again on the new device so its backend sees the write. The port's D3D Reset is a no-op.
        for (s_cached_icon &entry : cache) {
            entry.image_id = 0;
            entry.last_used = 0;
        }
        cache_device = device;
    }

    s_cached_icon *slot = &cache[0];
    for (s_cached_icon &entry : cache) {
        if (entry.image_id == image_id) {
            entry.last_used = ++serial;
            return entry.uploaded ? entry.storage : NULL;
        }
        if (entry.last_used < slot->last_used)
            slot = &entry;
    }
    slot->image_id = image_id;
    slot->last_used = ++serial;
    slot->uploaded = false;

    const void *data;
    unsigned int size;
    s_port_image_info info;
    uint32_t *source;
    if (image_id == k_profile_tile) {
        // Default Guide tile. Generate its lime rings once in the existing icon cache.
        info.width = info.height = k_spa_icon_size;
        source = (uint32_t *)malloc(k_spa_icon_size * k_spa_icon_size * sizeof(*source));
        if (!source) return NULL;
        for (int y = 0; y < k_spa_icon_size; ++y) {
            for (int x = 0; x < k_spa_icon_size; ++x) {
                const float u = (x + 0.5f) / k_spa_icon_size - 0.46f, v = (y + 0.5f) / k_spa_icon_size;
                const float radius = sqrtf(u*u + v*v);
                const float wave = 0.5f + 0.5f * cosf(radius * 48.0f);
                const float light = wave * wave * (1.0f - v) * 0.87f;
                const unsigned long base = mix(0xffe6fa54, 0xff537b16, v*v);
                source[y*k_spa_icon_size + x] = mix(base, 0xfffbffde, light);
            }
        }
    } else if (!port_spa_image_get(image_id, &data, &size) || !port_image_decode(data, size, &info, &source))
        return NULL;
    if (info.width == k_spa_icon_size && info.height == k_spa_icon_size) {
        const size_t horizontal_count = k_spa_icon_size * k_toast_icon_size;
        s_icon_rgba *horizontal = (s_icon_rgba *)malloc(horizontal_count * sizeof(s_icon_rgba));
        uint32_t *scaled = (uint32_t *)malloc(k_toast_icon_size * k_toast_icon_size * sizeof(uint32_t));
        if (horizontal && scaled) {
            resample_icon(source, horizontal, scaled);
            if (!slot->storage)
                slot->storage = static_cast<IDirect3DTexture9 *>(D3DDevice_CreateTexture(k_toast_icon_size,
                    k_toast_icon_size, 1, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, D3DRTYPE_TEXTURE));
            if (slot->storage)
                slot->uploaded = upload_toast_icon(slot->storage, scaled);
        }
        free(scaled);
        free(horizontal);
    }
    free(source);
    return slot->uploaded ? slot->storage : NULL;
}

static bool draw_spa_icon(const s_frame *frame, unsigned int image_id, float x, float y, float authored_size,
    unsigned long color)
{
    if (image_id == 0 || !frame->white.valid())
        return false;
    IDirect3DTexture9 *texture = toast_icon(c_rasterizer::get_device(), image_id);
    if (!texture)
        return false;

    // The screen quad's -0.5 offset cancels the viewport's +0.5 pixel-center offset. Snap to frame pixels.
    const float size = (float)floor(authored_size * frame->scale + 0.5f);
    if (size <= 0.0f)
        return false;
    const float left = (float)floor(fx(frame, x) - size * 0.5f + 0.5f), right = left + size;
    const float top = (float)floor(fy(frame, y) - size * 0.5f + 0.5f), bottom = top + size;

    const float xs[] = { left, right, right, left };
    const float ys[] = { top, top, bottom, bottom };
    const float us[] = { 0.0f, 1.0f, 1.0f, 0.0f }, vs[] = { 0.0f, 0.0f, 1.0f, 1.0f };
    const unsigned long colors[] = { color, color, color, color };
    // Restore the white texture binding through the rasterizer so its sampler cache and the device agree
    // before later UI draws.
    screen_quad(frame, c_rasterizer_texture_ref(texture), xs, ys, us, vs, colors);
    c_rasterizer::set_sampler_texture(0, frame->white);
    return true;
}

static bool draw_toast_icon(const s_frame *frame, unsigned int image_id, float x, float y)
{
    return draw_spa_icon(frame, image_id, x, y, 48.0f, 0xffffffff);
}

static float ease_out(float t) { return 1.0f - (1.0f - t) * (1.0f - t); }

// A diamond (a square on its corner) centred at (x, y), `radius` from centre to corner.
static void diamond(const s_frame *frame, float x, float y, float radius, unsigned long color)
{
    const float xs[4] = { fx(frame, x), fx(frame, x + radius), fx(frame, x), fx(frame, x - radius) };
    const float ys[4] = { fy(frame, y - radius), fy(frame, y), fy(frame, y + radius), fy(frame, y) };
    const float uvs[4] = { 0.5f, 0.5f, 0.5f, 0.5f };
    const unsigned long colors[4] = { color, color, color, color };
    white_quad(frame, xs, ys, uvs, uvs, colors);
}

// The toast as it shows `elapsed` milliseconds after it began: the banner opens from its centre (its frosted glass with
// it, which is drawn opaque and so cannot fade), then the contents fade in; it holds; the contents fade and it closes.
static void draw_toast(s_frame *frame, const guide_toast *toast, const float *card)
{
    const float in = (float)GUIDE_TOAST_FADE_IN_MILLISECONDS, out = (float)GUIDE_TOAST_FADE_OUT_MILLISECONDS;
    const float elapsed = (float)toast->elapsed;
    const float total = (float)(toast->kind == GUIDE_TOAST_NOTICE ? GUIDE_TOAST_NOTICE_MILLISECONDS
                                                                  : GUIDE_TOAST_MILLISECONDS);
    float open = 1.0f;
    if (elapsed < in)
        open = ease_out(elapsed / in);
    else if (elapsed > total - out)
        open = ease_out((total - elapsed) / out);
    open = open < 0.0f ? 0.0f : open > 1.0f ? 1.0f : open;
    if (open <= 0.02f)
        return;
    const bool hint = toast->hint[0] != 0;
    const float height = k_toast_height + (hint ? k_toast_hint_height : 0.0f);
    const float middle = k_authored_width * 0.5f, half = k_toast_width * 0.5f * open;
    // over the guide's card only when there is no room under or over it (its hints stay in view)
    float y1 = k_toast_bottom;
    if (card != NULL && card[1] + 8.0f + height <= k_authored_height - 4.0f)
        y1 = card[1] + 8.0f + height;
    else if (card != NULL && card[0] - 8.0f - height >= 4.0f)
        y1 = card[0] - 8.0f;
    const float x0 = middle - half, x1 = middle + half, y0 = y1 - height;
    // the card's colours open with it; the contents follow once it is mostly open
    frame->alpha = 1.0f;
    fill_vertical(frame, x0, y0, x1, y1, k_card_top, k_card_bottom);
    outline(frame, x0, y0, x1, y1, k_card_border);
    fill_horizontal(frame, x0, y0, middle, y0 + 3.0f, k_toast_gold_edge, k_toast_gold);
    fill_horizontal(frame, middle, y0, x1, y0 + 3.0f, k_toast_gold, k_toast_gold_edge);
    const float contents = (open - 0.65f) / 0.35f;
    if (contents <= 0.0f)
        return;
    frame->alpha = contents > 1.0f ? 1.0f : contents;
    // The emblem: the disc's achievement icon when available, or the control that opens an invite.
    const float left = middle - k_toast_width * 0.5f;
    const float emblem_x = left + 14.0f + k_toast_emblem * 0.5f, emblem_y = y0 + 3.0f + (height - 3.0f) * 0.5f;
    if (toast->kind != GUIDE_TOAST_INVITE) {
        if (!draw_toast_icon(frame, toast->image_id, emblem_x, emblem_y)) {
            diamond(frame, emblem_x, emblem_y, 22.0f, k_amber);
            diamond(frame, emblem_x, emblem_y, 16.0f, k_card_bottom | 0xff000000);
            diamond(frame, emblem_x, emblem_y, 9.0f, k_toast_gold);
        }
    } else {
        diamond(frame, emblem_x, emblem_y, 22.0f, k_toast_invite);
        diamond(frame, emblem_x, emblem_y, 19.0f, k_card_bottom | 0xff000000);
        wchar_t key[16];
        const char *label = port_input_last_source_is_kbm() ? port_input_kbm_control_label(PORT_XINPUT_GUIDE) : NULL;
        to_wide(label ? label : "Guide", key, 16, true);
        text(frame, key, k_font_small, emblem_x - 28.0f, emblem_y - k_line_small * 0.5f,
             emblem_x + 28.0f, emblem_y + k_line_small, k_white, _text_justification_center, false);
    }
    const float separator = left + 14.0f + k_toast_emblem + 4.0f; // a hairline between the emblem and the text
    fill_vertical(frame, separator, y0 + 12.0f, separator + 1.0f / frame->scale, y1 - 10.0f, k_rule,
                  k_rule & 0x00ffffff);
    // the title over the text (and the gamerscore at its right), the hint under it
    const float tx0 = left + 14.0f + k_toast_emblem + 14.0f, tx1 = left + k_toast_width - 18.0f;
    float detail_width = 0.0f;
    if (toast->detail[0] != 0) {
        wchar_t detail[GUIDE_LABEL * 2];
        to_wide(toast->detail, detail, GUIDE_LABEL * 2, false);
        detail_width = text_width(frame, detail, k_font_body) + 14.0f;
        text(frame, detail, k_font_body, tx1 - detail_width, y0 + 33.0f, tx1, y0 + 33.0f + k_line_body + 4.0f,
             k_toast_gold, _text_justification_right, false);
    }
    text_line(frame, toast->title, k_font_small, tx0, y0 + 12.0f, tx1, k_line_small + 4.0f,
              (toast->kind == GUIDE_TOAST_ACHIEVEMENT || toast->kind == GUIDE_TOAST_NOTICE) ? k_toast_gold : k_toast_invite,
              _text_justification_left, true);
    text_line(frame, toast->text, k_font_body, tx0, y0 + 33.0f, tx1 - detail_width, k_line_body + 4.0f, k_white,
              _text_justification_left, false);
    if (hint)
        text_line(frame, toast->hint, k_font_small, tx0, y0 + 60.0f, tx1, k_line_small + 4.0f, k_dim,
                  _text_justification_left, false);
}

// Tag-resource render access on the presenting thread: get_default_texture_rasterizer_texture_ref and the UI's shaders
// resolve bitmap/geometry handles through g_geometry_globals.manager->m_resource_cache.m_render_access for the current
// thread (tag_resource_available). During boot splashes, map loading and crash frames (main_render_loading_frame,
// main_render_blank_frame, main_crash_render_message), end_frame runs on the main thread without
// tag_resources_lock_render_access (or before a map's resource gestalt is loaded), leaving the thread's access cache
// NULL; attempting to draw the in-game guide there crashes in tag_resource_available at NULL + 0x14.
static bool tag_resources_render_ready()
{
    const c_cache_file_tag_resource_runtime_manager *manager = g_geometry_globals.manager;
    if (manager == NULL || manager->m_cache_file_resource_gestalt_index == NONE)
        return false;
    const long thread = get_current_thread_index();
    const c_tag_resource_thread_access &access = manager->m_resource_cache.m_render_access;
    if (thread < 0 || thread >= access.m_access_cache_count || access.m_per_thread_access_cache == NULL)
        return false;
    const c_tag_resource_cache_file_access_cache *cache = access.m_per_thread_access_cache[thread];
    return cache != NULL && cache->m_resource_handles.begin() != NULL && cache->m_resource_values.begin() != NULL;
}

} // namespace

// ---- Game Controls' view switch and keyboard map (controls_map.h) ----

namespace {

// From the page's title text (its top left), in authored pixels: the switch's middle; the hint's line under the list
// (the list's own hint is hidden: the map takes its room); the map's top middle; the footer's "Not bound" chips (their
// right end, clear of the footer's prompts).
const float k_switch_dx = 424.0f, k_switch_dy = 16.0f;
const float k_hint_dx = 0.0f, k_hint_dy = 251.0f, k_hint_width = 740.0f;
const float k_map_dx = 364.0f, k_map_dy = 284.0f;
const float k_chips_right = 740.0f, k_chips_dy = 470.0f;
const float k_key = 29.5f;        // a key's unit
const float k_key_gap = 3.0f;     // between two keys
const float k_map_units = 22.1f;  // the map's width in keys: the keyboard, the arrows and the mouse
const float k_legend_scale = 0.9f;
const unsigned long k_lit_fill = 0x993d6a99, k_lit_border = 0xd0a3c3dc;

struct s_map_key
{
    unsigned char code; // port_kbm_code; 0: a key no binding takes (drawn, never lit)
    float x, y, w;      // in keys
    const char *legend;
};

// A keyboard without its number pad (Halo 3's bindings take none of it), its function row a little shorter.
const float k_row_f = 0.0f, k_row_h_f = 0.8f;
#define ROW(n) (0.95f + (float)((n) - 1))
const s_map_key k_map_keys[] = {
    { k_port_key_escape, 0, k_row_f, 1, "Esc" },
    { k_port_key_f1, 2, k_row_f, 1, "F1" }, { k_port_key_f2, 3, k_row_f, 1, "F2" },
    { k_port_key_f3, 4, k_row_f, 1, "F3" }, { k_port_key_f4, 5, k_row_f, 1, "F4" },
    { k_port_key_f5, 6.5f, k_row_f, 1, "F5" }, { k_port_key_f6, 7.5f, k_row_f, 1, "F6" },
    { k_port_key_f7, 8.5f, k_row_f, 1, "F7" }, { k_port_key_f8, 9.5f, k_row_f, 1, "F8" },
    { k_port_key_f9, 11, k_row_f, 1, "F9" }, { k_port_key_f10, 12, k_row_f, 1, "F10" },
    { k_port_key_f11, 13, k_row_f, 1, "F11" }, { k_port_key_f12, 14, k_row_f, 1, "F12" },
    { k_port_key_grave, 0, ROW(1), 1, "`" }, { k_port_key_1, 1, ROW(1), 1, "1" }, { k_port_key_2, 2, ROW(1), 1, "2" },
    { k_port_key_3, 3, ROW(1), 1, "3" }, { k_port_key_4, 4, ROW(1), 1, "4" }, { k_port_key_5, 5, ROW(1), 1, "5" },
    { k_port_key_6, 6, ROW(1), 1, "6" }, { k_port_key_7, 7, ROW(1), 1, "7" }, { k_port_key_8, 8, ROW(1), 1, "8" },
    { k_port_key_9, 9, ROW(1), 1, "9" }, { k_port_key_0, 10, ROW(1), 1, "0" }, { k_port_key_minus, 11, ROW(1), 1, "-" },
    { k_port_key_equals, 12, ROW(1), 1, "=" }, { k_port_key_backspace, 13, ROW(1), 2, "Back" },
    { k_port_key_tab, 0, ROW(2), 1.5f, "Tab" }, { k_port_key_q, 1.5f, ROW(2), 1, "Q" },
    { k_port_key_w, 2.5f, ROW(2), 1, "W" }, { k_port_key_e, 3.5f, ROW(2), 1, "E" }, { k_port_key_r, 4.5f, ROW(2), 1, "R" },
    { k_port_key_t, 5.5f, ROW(2), 1, "T" }, { k_port_key_y, 6.5f, ROW(2), 1, "Y" }, { k_port_key_u, 7.5f, ROW(2), 1, "U" },
    { k_port_key_i, 8.5f, ROW(2), 1, "I" }, { k_port_key_o, 9.5f, ROW(2), 1, "O" }, { k_port_key_p, 10.5f, ROW(2), 1, "P" },
    { k_port_key_lbracket, 11.5f, ROW(2), 1, "[" }, { k_port_key_rbracket, 12.5f, ROW(2), 1, "]" },
    { k_port_key_backslash, 13.5f, ROW(2), 1.5f, "\\" },
    { k_port_key_capslock, 0, ROW(3), 1.75f, "Caps" }, { k_port_key_a, 1.75f, ROW(3), 1, "A" },
    { k_port_key_s, 2.75f, ROW(3), 1, "S" }, { k_port_key_d, 3.75f, ROW(3), 1, "D" }, { k_port_key_f, 4.75f, ROW(3), 1, "F" },
    { k_port_key_g, 5.75f, ROW(3), 1, "G" }, { k_port_key_h, 6.75f, ROW(3), 1, "H" }, { k_port_key_j, 7.75f, ROW(3), 1, "J" },
    { k_port_key_k, 8.75f, ROW(3), 1, "K" }, { k_port_key_l, 9.75f, ROW(3), 1, "L" },
    { k_port_key_semicolon, 10.75f, ROW(3), 1, ";" }, { k_port_key_apostrophe, 11.75f, ROW(3), 1, "'" },
    { k_port_key_return, 12.75f, ROW(3), 2.25f, "Enter" },
    { k_port_key_lshift, 0, ROW(4), 2.25f, "Shift" }, { k_port_key_z, 2.25f, ROW(4), 1, "Z" },
    { k_port_key_x, 3.25f, ROW(4), 1, "X" }, { k_port_key_c, 4.25f, ROW(4), 1, "C" }, { k_port_key_v, 5.25f, ROW(4), 1, "V" },
    { k_port_key_b, 6.25f, ROW(4), 1, "B" }, { k_port_key_n, 7.25f, ROW(4), 1, "N" }, { k_port_key_m, 8.25f, ROW(4), 1, "M" },
    { k_port_key_comma, 9.25f, ROW(4), 1, "," }, { k_port_key_period, 10.25f, ROW(4), 1, "." },
    { k_port_key_slash, 11.25f, ROW(4), 1, "/" }, { k_port_key_rshift, 12.25f, ROW(4), 2.75f, "Shift" },
    { k_port_key_lctrl, 0, ROW(5), 1.25f, "Ctrl" }, { 0, 1.25f, ROW(5), 1.25f, "" },
    { k_port_key_lalt, 2.5f, ROW(5), 1.25f, "Alt" }, { k_port_key_space, 3.75f, ROW(5), 6.25f, "Space" },
    { k_port_key_ralt, 10, ROW(5), 1.25f, "Alt" }, { 0, 11.25f, ROW(5), 1.25f, "" }, { 0, 12.5f, ROW(5), 1.25f, "" },
    { k_port_key_rctrl, 13.75f, ROW(5), 1.25f, "Ctrl" },
    { k_port_key_insert, 15.35f, ROW(1), 1, "Ins" }, { k_port_key_home, 16.35f, ROW(1), 1, "Home" },
    { k_port_key_pageup, 17.35f, ROW(1), 1, "PgUp" }, { k_port_key_delete, 15.35f, ROW(2), 1, "Del" },
    { k_port_key_end, 16.35f, ROW(2), 1, "End" }, { k_port_key_pagedown, 17.35f, ROW(2), 1, "PgDn" },
    { k_port_key_up, 16.35f, ROW(4), 1, "" }, { k_port_key_left, 15.35f, ROW(5), 1, "" },
    { k_port_key_down, 16.35f, ROW(5), 1, "" }, { k_port_key_right, 17.35f, ROW(5), 1, "" },
};
#undef ROW

#include "controls_mouse.inl"

// The Controller view's drawing: under the list (the view has no hint line: the labels take the room), centred as the
// keyboard map is, this tall (authored pixels: at 1280, 1920, 2560, 3840 and 5760 wide, 209, 317, 423, 635 and 940
// pixels, one of its sizes, so it is drawn 1:1), its top labels over it.
const float k_pad_dy = 272.0f, k_pad_height = 188.0f, k_pad_label_scale = 0.85f;

// Size `index` of the drawing, decoded and uploaded once per device.
IDirect3DTexture9 *controller_art_texture(int index)
{
    const int count = (int)(sizeof(k_controls_controller_art) / sizeof(k_controls_controller_art[0]));
    static IDirect3DDevice9 *devices[8];
    static IDirect3DTexture9 *textures[8];
    static bool uploaded[8];
    IDirect3DDevice9 *device = c_rasterizer::get_device();
    if (!device || index < 0 || index >= count || index >= 8)
        return NULL;
    if (devices[index] != device) {
        devices[index] = device;
        uploaded[index] = false;
    }
    if (uploaded[index])
        return textures[index];
    const s_controls_controller_art &art = k_controls_controller_art[index];
    s_port_image_info info = {};
    uint32_t *source = NULL;
    if (!port_image_decode(art.png, art.size, &info, &source))
        return NULL;
    if (info.width > 0 && info.height > 0) {
        if (!textures[index])
            textures[index] = static_cast<IDirect3DTexture9 *>(D3DDevice_CreateTexture(
                info.width, info.height, 1, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, D3DRTYPE_TEXTURE));
        if (textures[index]) {
            D3DLOCKED_RECT lock = {};
            textures[index]->LockRect(0, &lock, NULL, 0);
            if (lock.pBits != NULL && lock.Pitch >= (int)(info.width * sizeof(uint32_t))) {
                uint32_t *dest = static_cast<uint32_t *>(lock.pBits);
                const unsigned int pitch = (unsigned int)lock.Pitch / sizeof(*dest);
                for (unsigned int y = 0; y < info.height; y++) {
                    const uint32_t *row = source + y * info.width;
                    for (unsigned int x = 0; x < info.width; x++)
                        dest[XGAddress2DTiledOffset(x, y, pitch, sizeof(*dest))] = ui_fill_color_dithered(row[x], x, y);
                }
                uploaded[index] = true;
            }
            textures[index]->UnlockRect(0);
        }
    }
    free(source);
    return uploaded[index] ? textures[index] : NULL;
}

// What each button does in the profile's Button Layout, as Halo 3's own Button Layout screen names it (plus the Guide
// button), placed as the mockup has them: Game Menu and Guide over the middle, the triggers' over their corners, the rest
// in a column either side; each label underlined, its line run level and then turned to its button (a dot on it).
enum e_pad_button { k_pad_lt, k_pad_lb, k_pad_back, k_pad_ls, k_pad_dpad, k_pad_start, k_pad_guide,
    k_pad_rt, k_pad_rb, k_pad_x, k_pad_y, k_pad_b, k_pad_a, k_pad_rs, k_pad_button_count };
enum { k_pad_left, k_pad_centre, k_pad_right };
// In the drawing's units (659 x 519): the label's side, where its text ends (left: its right end; right: its start;
// centre: its middle), its underline's height, where its line turns (k_pad_none: straight on), and the button.
const float k_pad_none = -10000.0f;
struct s_pad_place
{
    int side;
    float text_x, line_y, turn_x, turn_y, x, y;
};
const s_pad_place k_pad_places[k_pad_button_count] = {
    { k_pad_left, 110.0f, -10.0f, k_pad_none, k_pad_none, 154.0f, 28.0f },       // LT
    { k_pad_left, -40.0f, 52.0f, 90.0f, 52.0f, 112.0f, 92.0f },                  // LB
    { k_pad_left, -40.0f, 118.0f, 279.8f, 118.0f, 279.8f, 181.7f },              // Back
    { k_pad_left, -40.0f, 180.7f, k_pad_none, k_pad_none, 157.7f, 180.7f },      // left stick
    { k_pad_left, -40.0f, 290.9f, k_pad_none, k_pad_none, 238.5f, 290.9f },      // D-pad
    { k_pad_centre, 376.4f, -10.0f, 376.4f, -10.0f, 376.4f, 181.7f },            // Start
    { k_pad_centre, 296.0f, 52.0f, 328.7f, 52.0f, 328.7f, 114.7f },              // Guide
    { k_pad_right, 555.0f, -10.0f, k_pad_none, k_pad_none, 539.0f, 28.0f },      // RT
    { k_pad_right, 700.0f, 52.0f, 575.0f, 52.0f, 548.0f, 92.0f },                // RB
    { k_pad_right, 700.0f, 110.0f, 462.0f, 110.0f, 455.0f, 183.0f },             // X
    { k_pad_right, 700.0f, 168.0f, 530.0f, 168.0f, 500.1f, 137.9f },             // Y
    { k_pad_right, 700.0f, 226.0f, 575.0f, 226.0f, 546.4f, 184.3f },             // B
    { k_pad_right, 700.0f, 284.0f, 530.0f, 284.0f, 500.1f, 225.5f },             // A
    { k_pad_right, 700.0f, 342.0f, 450.0f, 342.0f, 416.3f, 282.2f },             // right stick
};
const char *const k_pad_default[k_pad_button_count] = {
    "Use Left Weapon", "Reload/Swap Left Weapon", "Multiplayer Score", "Crouch", "Team Chat", "Game Menu", "Guide",
    "Use Right Weapon", "Action/Reload Right Weapon", "Use Equipment", "Swap Weapons", "Melee Attack", "Jump",
    "Zoom View",
};
// The layouts' differences from Default (e_button_presets order: Default, Southpaw, Boxer, Green Thumb, Bumper Jumper,
// Walkie Talkie).
struct s_pad_label
{
    int preset, button;
    const char *label;
};
const s_pad_label k_pad_layouts[] = {
    { 1, k_pad_lt, "Use Right Weapon" }, { 1, k_pad_rt, "Use Left Weapon" },
    { 2, k_pad_lt, "Melee/Use Left Weapon" }, { 2, k_pad_b, "Throw Grenade" },
    { 3, k_pad_b, "Zoom View" }, { 3, k_pad_rs, "Melee Attack" },
    { 4, k_pad_lb, "Jump" }, { 4, k_pad_rb, "Melee Attack" }, { 4, k_pad_b, "Action/Reload Right" },
    { 4, k_pad_a, "Reload/Swap Left" },
    { 5, k_pad_lb, "Team Chat" }, { 5, k_pad_rb, "Melee Attack" }, { 5, k_pad_x, "Reload/Swap Left Weapon" },
    { 5, k_pad_b, "Action/Reload Right" }, { 5, k_pad_dpad, "Use Equipment" },
};

const char *pad_label(int preset, int button)
{
    for (size_t i = 0; i < sizeof(k_pad_layouts) / sizeof(k_pad_layouts[0]); i++)
        if (k_pad_layouts[i].preset == preset && k_pad_layouts[i].button == button)
            return k_pad_layouts[i].label;
    return k_pad_default[button];
}

void map_line(const s_frame *frame, float x0, float y0, float x1, float y1, float width, unsigned long color);

// The labels and their lines for the controller drawn at (left, top), `scale` authored pixels to its unit.
void map_controller_labels(s_frame *frame, int preset, float left, float top, float scale)
{
    const unsigned long line = 0xffb8c6e6, ink = 0xffd8d8d8;
    const float text_scale = frame->text_scale;
    frame->text_scale *= k_pad_label_scale;
    const float line_height = k_line_small * k_pad_label_scale;
    for (int button = 0; button < k_pad_button_count; button++) {
        const s_pad_place &place = k_pad_places[button];
        wchar_t wide[64];
        to_wide(pad_label(preset, button), wide, 64, false);
        const float width = text_width(frame, wide, k_font_small);
        const float tx = left + place.text_x * scale, ly = top + place.line_y * scale;
        float x0 = tx - width * 0.5f, x1 = tx + width * 0.5f; // the text's extent
        if (place.side == k_pad_left) {
            x0 = tx - width;
            x1 = tx;
        } else if (place.side == k_pad_right) {
            x0 = tx;
            x1 = tx + width;
        }
        text(frame, wide, k_font_small, x0 - 4.0f, ly - line_height - 2.0f, x1 + 4.0f, ly + 2.0f, ink,
             _text_justification_center, false);
        // the underline, run on to where the line turns (or the button), then on to the button
        const float bx = left + place.x * scale, by = top + place.y * scale;
        const bool turns = place.turn_x != k_pad_none;
        const float turn_x = turns ? left + place.turn_x * scale : bx, turn_y = turns ? top + place.turn_y * scale : by;
        if (place.side == k_pad_centre) {
            map_line(frame, x0, ly, x1, ly, 1.4f, line);
        } else {
            const float from = place.side == k_pad_left ? x0 : x1, to = place.side == k_pad_left ? x1 : x0;
            map_line(frame, from, ly, to, ly, 1.4f, line);
            if (turns)
                map_line(frame, to, ly, turn_x, ly, 1.4f, line);
            else
                map_line(frame, to, ly, bx, by, 1.4f, line);
        }
        if (turns)
            map_line(frame, turn_x, turn_y, bx, by, 1.4f, line);
        diamond(frame, bx, by, 3.0f, line);
    }
    frame->text_scale = text_scale;
}

// The controller, from the size as tall as it shows (or the next taller), at its own pixels when that is within a few
// percent: sharp at any resolution; then its labels.
void map_controller(s_frame *frame, float ax, float ay, int preset)
{
    if (!frame->white.valid())
        return;
    const int count = (int)(sizeof(k_controls_controller_art) / sizeof(k_controls_controller_art[0]));
    const float shown = k_pad_height * frame->scale;
    int index = count - 1;
    for (int i = 0; i < count; i++)
        if ((float)k_controls_controller_art[i].height >= shown - 1.5f) {
            index = i;
            break;
        }
    IDirect3DTexture9 *texture = controller_art_texture(index);
    if (!texture)
        return;
    const s_controls_controller_art &art = k_controls_controller_art[index];
    float h = (float)art.height, w = (float)art.width;
    if (h > shown * 1.04f || h < shown - 1.5f) {
        w = (float)floor(w * shown / h + 0.5f);
        h = (float)floor(shown + 0.5f);
    }
    const float left = (float)floor(fx(frame, ax + k_map_dx) - w * 0.5f + 0.5f), right = left + w;
    const float top = (float)floor(fy(frame, ay + k_pad_dy) + 0.5f), bottom = top + h;
    const float xs[] = { left, right, right, left };
    const float ys[] = { top, top, bottom, bottom };
    const float us[] = { 0.0f, 1.0f, 1.0f, 0.0f }, vs[] = { 0.0f, 0.0f, 1.0f, 1.0f };
    const unsigned long colors[] = { 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff };
    screen_quad(frame, c_rasterizer_texture_ref(texture), xs, ys, us, vs, colors);
    c_rasterizer::set_sampler_texture(0, frame->white);
    map_controller_labels(frame, preset, (left - frame->x) / frame->scale, (top - frame->y) / frame->scale,
                          h / frame->scale / 519.0f);
}

// The actions an input presses (a bit each).
unsigned long map_actions(const controls_map_view &view, int code)
{
    unsigned long actions = 0;
    for (int action = 0; action < k_controls_map_actions; action++)
        for (int slot = 0; slot < 2; slot++)
            if (view.codes[action][slot] && port_settings_codes_overlap(view.codes[action][slot], code))
                actions |= 1ul << action;
    return actions;
}

struct s_map_drawn
{
    controls_map_hit hits[k_controls_map_hits];
    int count;
    float hover_x0, hover_y0, hover_x1, hover_y1; // the hovered place, authored
    bool hovered;                                 // drawn this frame (a chip just bound is gone)
};

void map_hit(const s_frame *frame, s_map_drawn *drawn, float x0, float y0, float x1, float y1, int target)
{
    if (drawn->count >= k_controls_map_hits)
        return;
    controls_map_hit &hit = drawn->hits[drawn->count++];
    hit.x0 = fx(frame, x0);
    hit.y0 = fy(frame, y0);
    hit.x1 = fx(frame, x1);
    hit.y1 = fy(frame, y1);
    hit.target = target;
}

void map_hovered(s_map_drawn *drawn, float x0, float y0, float x1, float y1)
{
    drawn->hover_x0 = x0;
    drawn->hover_y0 = y0;
    drawn->hover_x1 = x1;
    drawn->hover_y1 = y1;
    drawn->hovered = true;
}

float map_pulse(const s_frame *frame)
{
    return 0.5f + 0.5f * cosf((float)(frame->now % 900u) / 900.0f * 6.2831853f);
}

struct s_key_style
{
    unsigned long fill, border, ink;
};

// An input's look: lit when something uses it (Halo 3's ice blue), pulsing amber while it is being changed,
// brighter under the mouse.
s_key_style map_style(const s_frame *frame, const controls_map_view &view, int hover, int code)
{
    s_key_style style = { 0x40101a2a, 0x40698cbc, k_disabled };
    if (!code) {
        style.fill = 0x200a1220;
        style.border = 0x24698cbc;
        style.ink = 0;
        return style;
    }
    const unsigned long actions = map_actions(view, code);
    const bool capture = view.capture_code && port_settings_codes_overlap(view.capture_code, code);
    if (capture) {
        style.fill = mix(0x99e38b4f, 0x40e38b4f, map_pulse(frame));
        style.border = k_amber;
        style.ink = k_white;
    } else if (actions) {
        style.fill = k_lit_fill;
        style.border = k_lit_border;
        style.ink = k_white;
    }
    if (hover == code) {
        style.border = k_hilite;
        const unsigned long alpha = (style.fill >> 24) + 0x30;
        style.fill = (style.fill & 0x00ffffff) | ((alpha > 0xff ? 0xff : alpha) << 24);
    }
    return style;
}

void map_legend(s_frame *frame, const char *legend, float x0, float y0, float x1, float y1, unsigned long ink)
{
    if (!legend[0] || !ink)
        return;
    wchar_t wide[16];
    to_wide(legend, wide, 16, false);
    const float text_scale = frame->text_scale;
    frame->text_scale *= k_legend_scale;
    // a long legend ("PgUp") shrinks to fit its key
    const float width = text_width(frame, wide, k_font_small), room = x1 - x0 - 4.0f;
    float scale = k_legend_scale;
    if (width > room && width > 0.0f) {
        scale *= room / width;
        scale = scale < 0.5f ? 0.5f : scale;
        frame->text_scale = text_scale * scale;
    }
    const float line = k_line_small * scale, cy = (y0 + y1) * 0.5f;
    text(frame, wide, k_font_small, x0 - 8.0f, cy - line * 0.5f - 1.0f, x1 + 8.0f, cy + line, ink,
         _text_justification_center, false);
    frame->text_scale = text_scale;
}

// One keyboard key.
void map_key(s_frame *frame, s_map_drawn *drawn, const controls_map_view &view, int hover, int code, float x0, float y0,
    float x1, float y1, const char *legend)
{
    const s_key_style style = map_style(frame, view, hover, code);
    if (code && hover == code)
        map_hovered(drawn, x0, y0, x1, y1);
    fill(frame, x0, y0, x1, y1, style.fill);
    outline(frame, x0, y0, x1, y1, style.border);
    if (code)
        map_hit(frame, drawn, x0, y0, x1, y1, code);
    const float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
    if (code == k_port_key_up || code == k_port_key_down)
        arrow(frame, cx, cy, 5.0f, code == k_port_key_up, style.ink);
    else if (code == k_port_key_left || code == k_port_key_right)
        side_arrow(frame, cx, cy, 5.0f, code == k_port_key_left, style.ink);
    else
        map_legend(frame, legend, x0, y0, x1, y1, style.ink);
}

// A quad in authored pixels, its corners in order round it.
void map_quad(const s_frame *frame, const float (&x)[4], const float (&y)[4], unsigned long top, unsigned long bottom)
{
    const float xs[4] = { fx(frame, x[0]), fx(frame, x[1]), fx(frame, x[2]), fx(frame, x[3]) };
    const float ys[4] = { fy(frame, y[0]), fy(frame, y[1]), fy(frame, y[2]), fy(frame, y[3]) };
    const float uvs[4] = { 0.5f, 0.5f, 0.5f, 0.5f };
    const unsigned long colors[4] = { top, top, bottom, bottom };
    white_quad(frame, xs, ys, uvs, uvs, colors);
}

// A line `width` frame pixels thick.
void map_line(const s_frame *frame, float x0, float y0, float x1, float y1, float width, unsigned long color)
{
    const float dx = x1 - x0, dy = y1 - y0, length = sqrtf(dx * dx + dy * dy);
    if (length <= 0.0f)
        return;
    const float half = width * 0.5f / frame->scale;
    const float nx = -dy / length * half, ny = dx / length * half;
    const float x[4] = { x0 + nx, x1 + nx, x1 - nx, x0 - nx };
    const float y[4] = { y0 + ny, y1 + ny, y1 - ny, y0 - ny };
    map_quad(frame, x, y, color, color);
}

// One native triangle batch for the mouse. Only the render thread touches
// the mesh and scratch vertices. The screen draw normalizes them in place.
void map_mouse(s_frame *frame, s_map_drawn *drawn, const controls_map_view &view, int hover, float x0, float y0)
{
    namespace mouse = controls_mouse;
    static mouse::mesh shape = {};
    static rasterizer_vertex_screen vertices[mouse::mesh::capacity];
    const float unit = 5.0f * k_key / mouse::height;
    const float scale = unit * frame->scale;
    if (scale <= 0.0f || !frame->white.valid()) return;
    if (shape.scale != scale) shape.build(scale);
    const float x = x0 + 20.5f * k_key - mouse::width * unit * 0.5f;
    const float y = y0 + 0.95f * k_key;
    const int codes[] = {0, PORT_KBM_MOUSE(k_port_mouse_left), PORT_KBM_MOUSE(k_port_mouse_right),
        PORT_KBM_WHEEL_UP, PORT_KBM_MOUSE(k_port_mouse_middle), PORT_KBM_WHEEL_DOWN,
        PORT_KBM_MOUSE(k_port_mouse_5), PORT_KBM_MOUSE(k_port_mouse_4)};
    static_assert(sizeof(codes) / sizeof(codes[0]) == mouse::part_count, "Mouse input regions");
    static_assert(sizeof(k_map_keys) / sizeof(k_map_keys[0]) + sizeof(shape.hits) / sizeof(shape.hits[0]) +
        2 + k_controls_map_actions <= k_controls_map_hits, "Keep room for every unbound action");

    for (const mouse::hit &hit : shape.hits) {
        const int code = codes[hit.region];
        const float l = x + hit.x0 * unit, t = y + hit.y0 * unit;
        const float r = x + hit.x1 * unit, b = y + hit.y1 * unit;
        map_hit(frame, drawn, l, t, r, b, code);
        if (hover == code) {
            if (hit.region == mouse::left || hit.region == mouse::right)
                map_hovered(drawn, l, y, r, y + 143.0f * unit);
            else
                map_hovered(drawn, l, t, r, b);
        }
    }

    unsigned long colors[mouse::part_count];
    for (int i = 0; i < mouse::part_count; ++i) {
        const bool button = i == mouse::left || i == mouse::right;
        unsigned long color = mouse::ink;
        if (button)
            color = map_style(frame, view, hover, codes[i]).fill;
        else if (codes[i]) {
            // Narrow wheel and thumb regions sit over the button fill. Use
            // the lit key's edge colour so the parts stay distinguishable.
            if (view.capture_code && port_settings_codes_overlap(view.capture_code, codes[i]))
                color = mix(k_amber, k_white, map_pulse(frame));
            else if (hover == codes[i])
                color = 0xffffffff;
            else
                color = map_actions(view, codes[i]) ? k_lit_border : 0x90768ca9;
        }
        colors[i] = faded(frame, ui_fill_color(color));
    }
    const float origin_x = fx(frame, x), origin_y = fy(frame, y);
    long count = 0;
    for (int i = 0; i < shape.count; ++i) {
        const mouse::vertex &v = shape.vertices[i];
        const unsigned long color = colors[v.region];
        if (!color) continue;
        rasterizer_vertex_screen &out = vertices[count++];
        out.x = origin_x + v.p.x * scale;
        out.y = origin_y + v.p.y * scale;
        out.u = out.v = 0.5f;
        out.color = v.transparent ? color & 0x00ffffff : color;
    }
    rasterizer_dynamic_screen_geometry_parameters parameters;
    screen_parameters(parameters, frame->white);
    rasterizer_draw_dynamic_screen_triangles(&parameters, vertices, count);
}

// A box of lines over the hovered place.
void map_tooltip_box(s_frame *frame, const s_map_drawn &drawn, const wchar_t (*lines)[64], const unsigned long *colors,
    long count)
{
    float width = 0.0f;
    for (long i = 0; i < count; i++) {
        const float w = text_width(frame, lines[i], k_font_small);
        width = w > width ? w : width;
    }
    width += 20.0f;
    const float height = (float)count * k_line_small + 12.0f;
    float x0 = (drawn.hover_x0 + drawn.hover_x1 - width) * 0.5f;
    float y0 = drawn.hover_y0 - height - 6.0f;
    if (y0 < 8.0f)
        y0 = drawn.hover_y1 + 6.0f;
    const float left = -frame->x / frame->scale + 8.0f, right = (frame->width - frame->x) / frame->scale - 8.0f;
    x0 = x0 < left ? left : x0 + width > right ? right - width : x0;
    fill_vertical(frame, x0, y0, x0 + width, y0 + height, k_card_top | 0xff000000, k_card_bottom | 0xff000000);
    outline(frame, x0, y0, x0 + width, y0 + height, k_card_border);
    fill(frame, x0, y0, x0 + width, y0 + 2.0f, k_amber);
    for (long i = 0; i < count; i++)
        text(frame, lines[i], k_font_small, x0 + 10.0f, y0 + 6.0f + (float)i * k_line_small, x0 + width,
             y0 + 6.0f + (float)(i + 1) * k_line_small + 4.0f, colors[i], _text_justification_left, false);
}

// What the hovered input does.
void map_tooltip(s_frame *frame, const s_map_drawn &drawn, const controls_map_view &view, int code)
{
    wchar_t lines[6][64];
    unsigned long colors[6];
    long count = 0;
    if (code >= k_controls_target_action) {
        to_wide(port_settings_action_label(code - k_controls_target_action), lines[count], 64, false);
        colors[count++] = k_amber;
        to_wide(view.capture_action == code - k_controls_target_action ? "Press a key or mouse button" : "Click to bind",
                lines[count], 64, false);
        colors[count++] = k_dim;
        map_tooltip_box(frame, drawn, lines, colors, count);
        return;
    }
    const unsigned long actions = map_actions(view, code);
    to_wide(port_settings_code_label(code), lines[count], 64, true);
    colors[count++] = k_amber;
    bool changeable = false;
    for (int action = 0; action < k_controls_map_actions && count < 5; action++) {
        if (!(actions >> action & 1))
            continue;
        to_wide(port_settings_action_label(action), lines[count], 64, false);
        colors[count++] = k_white;
        changeable = changeable || !port_settings_action_fixed(action);
    }
    if (count == 1) {
        to_wide("Click to assign", lines[count], 64, false);
        colors[count++] = k_dim;
    } else if (view.capture_code == code) {
        to_wide("Press the new key or button", lines[count], 64, false);
        colors[count++] = k_amber;
    } else if (changeable) {
        to_wide("Click to change", lines[count], 64, false);
        colors[count++] = k_dim;
    } else {
        to_wide("Cannot change", lines[count], 64, false);
        colors[count++] = k_dim;
    }
    map_tooltip_box(frame, drawn, lines, colors, count);
}

// The row in focus's hint (or what the page says now), on one line under the list when it fits.
void map_hint(s_frame *frame, const controls_map_view &view, float ax, float ay)
{
    if (!view.hint[0])
        return;
    wchar_t wide[256];
    to_wide(view.hint, wide, 256, false);
    const float x0 = ax + k_hint_dx, y0 = ay + k_hint_dy, x1 = x0 + k_hint_width;
    const unsigned long color = 0xffb8c6e6;
    if (text_width(frame, wide, k_font_body) <= k_hint_width) {
        text(frame, wide, k_font_body, x0, y0, x1, y0 + k_line_body + 4.0f, color, _text_justification_left, false);
        return;
    }
    // a longer one in the small font, a little smaller still if that fits it on the line; else two lines
    const float width = text_width(frame, wide, k_font_small), text_scale = frame->text_scale;
    if (width <= k_hint_width / 0.85f) {
        if (width > k_hint_width)
            frame->text_scale *= k_hint_width / width;
        text(frame, wide, k_font_small, x0, y0 + 2.0f, x1, y0 + k_line_small + 6.0f, color, _text_justification_left,
             false);
        frame->text_scale = text_scale;
        return;
    }
    frame->text_scale *= 0.85f;
    text(frame, wide, k_font_small, x0, y0 - 4.0f, x1, y0 - 4.0f + k_line_small * 1.7f + 4.0f, color,
         _text_justification_left, true);
    frame->text_scale = text_scale;
}

// The actions nothing presses, as chips that take the next key pressed, at the footer's right.
void map_unbound(s_frame *frame, s_map_drawn *drawn, const controls_map_view &view, int hover, float ax, float ay)
{
    wchar_t names[k_controls_map_actions][64];
    float widths[k_controls_map_actions];
    int actions[k_controls_map_actions], count = 0;
    float total = 0.0f;
    for (int action = 0; action < k_controls_map_actions; action++) {
        if (view.codes[action][0] || view.codes[action][1] || port_settings_action_fixed(action))
            continue;
        to_wide(port_settings_action_label(action), names[count], 64, false);
        widths[count] = text_width(frame, names[count], k_font_small) + 16.0f;
        total += widths[count] + 6.0f;
        actions[count++] = action;
    }
    if (!count)
        return;
    wchar_t label[32];
    to_wide("Not bound:", label, 32, true);
    const float label_width = text_width(frame, label, k_font_small);
    const float y0 = ay + k_chips_dy, y1 = y0 + k_line_small + 6.0f;
    float x = ax + k_chips_right - total - label_width - 4.0f;
    text(frame, label, k_font_small, x, y0 + 2.0f, x + label_width + 8.0f, y1, k_dim, _text_justification_left, false);
    x += label_width + 10.0f;
    for (int i = 0; i < count; i++) {
        const float width = widths[i];
        const int target = k_controls_target_action + actions[i];
        const bool capture = view.capture_action == actions[i], hovered = hover == target;
        unsigned long fill_color = 0x40101a2a, border = 0xb0e38b4f;
        if (capture)
            fill_color = mix(0x99e38b4f, 0x40e38b4f, map_pulse(frame));
        if (hovered) {
            border = k_hilite;
            fill_color = capture ? fill_color : 0x70101a2a;
            map_hovered(drawn, x, y0, x + width, y1);
        }
        fill(frame, x, y0, x + width, y1, fill_color);
        outline(frame, x, y0, x + width, y1, border);
        text(frame, names[i], k_font_small, x, y0 + 2.0f, x + width, y1, k_white, _text_justification_center, false);
        map_hit(frame, drawn, x, y0, x + width, y1, target);
        x += width + 6.0f;
    }
}

// Draw only the dialog's own hit targets while it covers the controls screen.
void map_binding_dialog(s_frame *frame, s_map_drawn *drawn, const controls_map_view &view, int hover, float ax, float ay)
{
    const auto &d = view.dialog;
    const bool pick = d.mode == k_bind_pick;
    const float row = 29.0f, width = 660.0f;
    const float height = 150.0f + row * (d.count < k_bind_rows ? d.count : k_bind_rows);
    const float x = ax + k_map_dx - width * 0.5f, y = ay + 225.0f - height * 0.5f;
    const float right = x + width, bottom = y + height;
    const float left = x + 18.0f, end = right - 18.0f;
    fill(frame, -frame->x / frame->scale, -frame->y / frame->scale,
         (frame->width - frame->x) / frame->scale, (frame->height - frame->y) / frame->scale, 0x99030710);
    fill_vertical(frame, x, y, right, bottom, k_card_top | 0xff000000, k_card_bottom | 0xff000000);
    outline(frame, x, y, right, bottom, k_card_border);
    fill(frame, x, y, right, y + 2.0f, k_amber);

    char title[64] = "Assign ";
    if (pick) strncat(title, port_settings_code_label(d.code), sizeof(title) - strlen(title) - 1);
    text_line(frame, pick ? title : "Review binding changes", k_font_heading, left, y + 9, end, 30,
              k_hilite, _text_justification_left, true);
    text_line(frame, pick ? "Pick an action for the first free slot, or select a slot directly." :
              "Check the changes below before applying them.", k_font_small, left, y + 40, end, 23,
              k_white, _text_justification_left, false);

    const float action_end = left + 250, middle = action_end + (pick ? 187 : 100), last = middle + 137;
    auto label = [&](const char *name, float l, float r, float top, unsigned long color, bool heading = false) {
        text_line(frame, name, k_font_small, l + 7, top + 3, r - 6, row - 3, color, _text_justification_left, heading);
    };
    const float header = y + 66;
    label("Action", left, action_end, header, k_dim, true);
    label(pick ? "Primary" : "Slot", action_end, middle, header, k_dim, true);
    label(pick ? "Alternate" : "Current", middle, pick ? end : last, header, k_dim, true);
    if (!pick) label("New", last, end, header, k_dim, true);
    fill(frame, left, header + 26, end, header + 27, k_card_border);
    auto binding = [](int code) { return code ? port_settings_code_label(code) : "Unbound"; };
    for (int i = d.first(); i < d.last(); ++i) {
        const float t = header + row * (i - d.first() + 1);
        const int a = pick ? d.entries[i] : d.entries[i] / PORT_KBM_BINDS;
        const int target = k_bind_cell + 3 * i;
        const bool selected = i == d.cursor && (pick || d.count > k_bind_rows);
        if (selected) focus_bar(frame, left, t, end, t + row, map_pulse(frame), 0.9f);
        else if (i % 2 == 0) fill(frame, left, t, end, t + row, 0x181e436c);
        if (pick) {
            const float columns[] = {left, action_end, middle, end};
            for (int j = 0; j < 3; ++j) {
                const float l = columns[j], r = columns[j + 1];
                map_hit(frame, drawn, l, t, r, t + row, target + j);
                if (hover == target + j) fill(frame, l, t, r, t + row, k_lit_fill);
                if (selected && j == d.slot + 1) outline(frame, l, t, r, t + row, k_hilite);
                if (j) {
                    const int code = d.edit.before.codes[a][j - 1];
                    label(binding(code), l, r, t, code || selected ? k_white : k_dim);
                }
            }
        } else {
            const int slot = d.entries[i] % PORT_KBM_BINDS;
            const int old = d.edit.before.codes[a][slot], next = d.edit.after.codes[a][slot];
            label(slot ? "Alternate" : "Primary", action_end, middle, t, k_dim);
            label(binding(old), middle, last, t, k_white);
            label(binding(next), last, end, t, next ? k_hilite : k_amber);
        }
        label(port_settings_action_label(a), left, action_end, t, k_white);
    }
    fill(frame, left, bottom - 48, end, bottom - 47, k_card_border);
    auto button = [&](int target, float l, float r, const char *name) {
        map_hit(frame, drawn, l, bottom - 40, r, bottom - 9, target);
        if (hover == target) fill(frame, l, bottom - 40, r, bottom - 9, k_lit_fill);
        outline(frame, l, bottom - 40, r, bottom - 9, hover == target ? k_hilite : k_card_border);
        text_line(frame, name, k_font_small, l + 4, bottom - 36, r - 4, 27, k_white, _text_justification_center, false);
    };
    if (d.count > k_bind_rows) {
        static_assert(k_controls_map_actions * PORT_KBM_BINDS <= 9 * k_bind_rows, "Single digit page numbers");
        char page[] = "1 / 1";
        page[0] += d.first() / k_bind_rows;
        page[4] += (d.count - 1) / k_bind_rows;
        button(k_bind_prev, left, left + 96, "Previous");
        text_line(frame, page, k_font_small, left + 96, bottom - 36, left + 160, 27, k_hilite, _text_justification_center, false);
        button(k_bind_next, left + 160, left + 238, "Next");
    }
    button(k_bind_cancel, end - 292, end - 164, "Esc  Cancel");
    button(pick ? k_bind_assign : k_bind_apply, end - 154, end, pick ? "Enter  Assign" : "Enter  Apply");
}

void draw_controls_map(s_frame *frame, const controls_map_view &view, int hover)
{
    const float frame_alpha = frame->alpha;
    frame->alpha = view.alpha;
    s_map_drawn drawn;
    drawn.count = 0;
    drawn.hovered = false;
    const float ax = (view.x - frame->x) / frame->scale, ay = (view.y - frame->y) / frame->scale;
    if (view.dialog.mode) {
        map_binding_dialog(frame, &drawn, view, hover, ax, ay);
        controls_map_set_hits(drawn.hits, drawn.count);
        frame->alpha = frame_alpha;
        return;
    }

    // the switch: < CONTROLLER > / < KEYBOARD & MOUSE >
    {
        wchar_t name[32];
        to_wide(view.view == k_controls_view_kbm ? "Keyboard & Mouse" : "Controller", name, 32, true);
        const float cx = ax + k_switch_dx, cy = ay + k_switch_dy;
        const float half = text_width(frame, name, k_font_heading) * 0.5f;
        text(frame, name, k_font_heading, cx - half - 4.0f, cy - k_line_body * 0.5f - 3.0f, cx + half + 4.0f,
             cy + k_line_body, k_hilite, _text_justification_center, false);
        const float lx = cx - half - 22.0f, rx = cx + half + 22.0f;
        side_arrow(frame, lx, cy, 8.0f, true, hover == k_controls_target_previous ? k_white : k_ice);
        side_arrow(frame, rx, cy, 8.0f, false, hover == k_controls_target_next ? k_white : k_ice);
        map_hit(frame, &drawn, lx - 14.0f, cy - 14.0f, lx + 12.0f, cy + 14.0f, k_controls_target_previous);
        map_hit(frame, &drawn, rx - 12.0f, cy - 14.0f, rx + 14.0f, cy + 14.0f, k_controls_target_next);
    }

    if (view.view == k_controls_view_controller) {
        map_controller(frame, ax, ay, view.button_preset);
    } else if (view.view == k_controls_view_kbm) {
        map_hint(frame, view, ax, ay);
        const float x0 = ax + k_map_dx - k_map_units * k_key * 0.5f, y0 = ay + k_map_dy;
        const float gap = k_key_gap * 0.5f;
        for (size_t i = 0; i < sizeof(k_map_keys) / sizeof(k_map_keys[0]); i++) {
            const s_map_key &key = k_map_keys[i];
            const float h = key.y == k_row_f ? k_row_h_f : 1.0f;
            map_key(frame, &drawn, view, hover, key.code, x0 + key.x * k_key + gap, y0 + key.y * k_key + gap,
                    x0 + (key.x + key.w) * k_key - gap, y0 + (key.y + h) * k_key - gap, key.legend);
        }
        map_mouse(frame, &drawn, view, hover, x0, y0);
        map_unbound(frame, &drawn, view, hover, ax, ay);
        if (hover > 0 && drawn.hovered)
            map_tooltip(frame, drawn, view, hover);
    }
    controls_map_set_hits(drawn.hits, drawn.count);
    frame->alpha = frame_alpha;
}

} // namespace

extern "C" unsigned long g_rasterizer_resolved_surface_mask[7];

extern "C" void guide_ingame_ui_render(void)
{
    s_guide_render_state *state = &g_guide_render;
    // drawable: the map's globals (the rasterizer globals' white texture, the UI's blur), a live tag-resource render
    // access cache on this thread, and a frame to draw into; a guide opened while not (at boot or between maps) shows
    // in its own window instead (guide_ingame.h)
    const bool drawable = global_game_globals && global_game_globals->rasterizer_globals_ref.index != NONE &&
                          tag_resources_render_ready() && c_rasterizer::get_device() != NULL &&
                          c_rasterizer::render_globals.width > 0 && c_rasterizer::render_globals.height > 0;
    const bool showing = guide_ingame_frame(&state->view, drawable) != 0;
    const unsigned long now = GetTickCount();
    // the guide: showing, fading out, or not drawn
    bool guide = true;
    if (showing) {
        if (state->session != state->view.session) {
            state->session = state->view.session;
            state->opened_at = now;
            for (long i = 0; i < GUIDE_PANES; i++)
                state->first[i] = 0;
        }
        state->closed_at = 0;
    } else if (state->session == 0) {
        guide = false; // nothing drawn yet: the usual case
    } else {
        if (state->closed_at == 0)
            state->closed_at = now;
        if (now - state->closed_at >= k_fade_out_milliseconds || state->view.pane_count <= 0) {
            state->session = 0;
            guide = false;
        }
    }
    guide = guide && state->view.pane_count > 0 && drawable;
    // a toast, over the guide (asked every frame, the guide shown or not: its clock runs in drawable frames)
    guide_toast toast;
    // Hold other notifications until the player dismisses the full-screen announcement.
    const bool toast_shows = guide_ingame_toast_frame(now, drawable && !(guide && startup_motd_showing(&state->view)), &toast) != 0;
    // Game Controls' view switch and keyboard map, under the guide (it is not drawn while the guide shows)
    controls_map_view map_view;
    int map_hover = 0;
    const bool map_shows = drawable && controls_map_snapshot(&map_view, &map_hover);
    if (!guide && !toast_shows && !map_shows)
        return; // nothing to draw: no state touched
    s_frame frame;
    frame.width = (float)c_rasterizer::render_globals.width;
    frame.height = (float)c_rasterizer::render_globals.height;
    // A minimised window may briefly have no drawable area during a mode switch.
    if (frame.width <= 0 || frame.height <= 0)
        return;
    frame.scale = guide_fit_scale(frame.width, frame.height, k_authored_width, k_authored_height);
    frame.x = (frame.width - k_authored_width * frame.scale) * 0.5f;
    frame.y = (frame.height - k_authored_height * frame.scale) * 0.5f;
    {
        // a draw string scales its glyphs by the display's glyph scale itself (1 at 1152x640; at a custom resolution the
        // UI's own authored -> render scale, the same fit as frame.scale): text takes the rest of frame.scale
        const c_user_interface_draw_string reference;
        const float display_scale = reference.get_scale_internal() / reference.get_scale();
        frame.text_scale = display_scale > 0.0f ? frame.scale / display_scale : frame.scale;
    }
    frame.now = now;
    if (showing) {
        const unsigned long elapsed = now - state->opened_at;
        frame.alpha = elapsed >= k_fade_in_milliseconds ? 1.0f : (float)elapsed / (float)k_fade_in_milliseconds;
    } else {
        frame.alpha = 1.0f - (float)(now - state->closed_at) / (float)k_fade_out_milliseconds;
    }
    frame.alpha = frame.alpha < 0.0f ? 0.0f : frame.alpha > 1.0f ? 1.0f : frame.alpha;
    const c_rasterizer_globals *globals =
        (const c_rasterizer_globals *)tag_get('rasg', global_game_globals->rasterizer_globals_ref.index);
    frame.white = globals != NULL && globals->m_default_textures_refs.count() > 0
                      ? globals->get_default_texture_rasterizer_texture_ref(0)
                      : c_rasterizer_texture_ref();
    memset(&state->layout, 0, sizeof(state->layout));
    state->layout.session = state->view.session;
    state->layout.page_serial = state->view.page_serial;
    state->layout.width = frame.width;
    state->layout.height = frame.height;
    frame.layout = &state->layout;

    // the state the frame left, put back afterwards
    const c_rasterizer::e_surface targets[4] = {
        c_rasterizer::get_render_target(0), c_rasterizer::get_render_target(1),
        c_rasterizer::get_render_target(2), c_rasterizer::get_render_target(3),
    };
    unsigned long saved_resolved_mask[7];
    memcpy(saved_resolved_mask, g_rasterizer_resolved_surface_mask, sizeof(saved_resolved_mask));
    const s_rasterizer_last_rectangles rectangles = g_rasterizer_last_rectangles;
    DWORD scissor_test = FALSE, cull_mode = D3DCULL_CCW;
    c_rasterizer::get_device()->GetRenderState(D3DRS_SCISSORTESTENABLE, &scissor_test);
    c_rasterizer::get_device()->GetRenderState(D3DRS_CULLMODE, &cull_mode);
    const long z_buffer_mode = g_rasterizer_current_z_buffer_mode;
    const c_rasterizer::e_stencil_mode stencil_mode = g_rasterizer_stencil_mode;
    const c_rasterizer::e_alpha_blend_mode alpha_blend_mode = c_rasterizer::get_current_alpha_blend_mode();
    c_player_view *player_view = c_player_view::get_current(); // the guide covers the whole frame, as the UI view
    c_player_view::set_current(NULL);

    c_screen_postprocess::setup_rasterizer_for_postprocess(false);
    c_rasterizer::set_render_target(0, c_rasterizer::_surface_display);
    for (long i = 1; i < 4; i++)
        c_rasterizer::set_render_target(i, c_rasterizer::_surface_none);
    c_rasterizer::set_stencil_mode(c_rasterizer::_stencil_mode_off);
    rectangle2d bounds;
    bounds.x0 = 0;
    bounds.y0 = 0;
    bounds.x1 = (short)frame.width;
    bounds.y1 = (short)frame.height;
    c_rasterizer::begin(bounds, bounds);

    if (map_shows)
        draw_controls_map(&frame, map_view, map_hover);
    float card[2] = { 0.0f, 0.0f };
    if (guide) {
        // the card rises into place as it fades in (easing out), and sinks back a little as it fades out
        const float frame_y = frame.y;
        frame.y += (showing ? 1.0f - ease_out(frame.alpha) : 0.5f * (1.0f - frame.alpha)) * k_slide * frame.scale;
        draw_guide(&frame, &state->view, showing, card);
        frame.y = frame_y;
        if (showing)
            guide_ingame_set_layout(&state->layout);
    }
    if (toast_shows)
        draw_toast(&frame, &toast, guide ? card : NULL);

    c_rasterizer::clear_sampler_textures(0);
    for (long i = 0; i < 4; i++)
        c_rasterizer::set_render_target(i, targets[i]);
    c_rasterizer::set_depth_stencil_surface(c_rasterizer::_surface_none);
    memcpy(g_rasterizer_resolved_surface_mask, saved_resolved_mask, sizeof(saved_resolved_mask));
    // the viewport and scissor as the game records them (its own setters' z range is always 0..1), the scissor test
    // on or off as it was
    c_rasterizer::set_viewport(rectangles.viewport, 0.0f, 1.0f);
    c_rasterizer::set_scissor_rect(scissor_test ? &rectangles.scissor : NULL);
    c_rasterizer::get_device()->SetRenderState(D3DRS_CULLMODE, cull_mode);
    g_rasterizer_last_rectangles = rectangles;
    c_rasterizer::set_z_buffer_mode((c_rasterizer::e_z_buffer_mode)z_buffer_mode);
    c_rasterizer::set_stencil_mode(stencil_mode);
    if (c_rasterizer::get_current_alpha_blend_mode() != alpha_blend_mode) { // the rasterizer's cache (retail 0x81dab8)
        c_rasterizer::set_current_alpha_blend_mode(alpha_blend_mode);
        rasterizer_set_device_alpha_blend_mode(c_rasterizer::get_device(), alpha_blend_mode);
    }
    c_player_view::set_current(player_view);
}
