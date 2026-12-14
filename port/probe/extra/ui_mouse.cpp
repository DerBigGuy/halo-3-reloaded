// Title mouse input runs on the main thread, after user_interface_update has settled focus.
#include <math.h>
#include <string.h>

#include "interface/c_gui_bitmap_widget.h"
#include "interface/c_gui_button_key_widget.h"
#include "interface/c_gui_list_item_widget.h"
#include "interface/c_gui_list_widget.h"
#include "interface/c_gui_screen_widget.h"
#include "interface/c_gui_text_widget.h"
#include "interface/event_manager_types.h"
#include "interface/gui_roster_data.h"
#include "interface/gui_screens/start_menu/gui_screen_start_menu.h"
#include "interface/gui_screens/start_menu/start_menu_pane_screen_widget.h"
#include "interface/gui_screens/start_menu/start_menu_string_ids.h"
#include "interface/gui_widget_hierarchy.h"
#include "interface/interface_constants.h"
#include "interface/user_interface_clock.h"
#include "interface/user_interface_messages.h"
#include "interface/user_interface_text_character_types.h"
#include "interface/user_interface_text_render.h"
#include "interface/user_interface_window_manager.h"
#include "memory/static_arrays.h"
#include "memory/tls_globals.h"
#include "rasterizer/rasterizer.h"
#include "rasterizer/rasterizer_render_globals_types.h"
#include "text/draw_string_types.h"
#include "text/font_cache_types.h"

#include "d3d/vulkan_device.h"
#include "input/input_abstraction_keyboard.h"
#include "input/kbm_glyph.h"
#include "input/pointer_viewport.h"
#include "input/port_input.h"
#include "port_start_menu_settings.h"
#include "xam/guide.h"
#include "xam/xam_ui.h"
#include "lobby_friends.h"
#include "controls_map.h"

namespace {

struct pointer_hit {
    rectangle2d viewport;
    real_point2d point; // in the responding window, as in assemble_render_data
};

bool locate_pointer(const port_ui_mouse_event &event, e_window_index window, pointer_hit &hit)
{
    const int width = c_rasterizer::render_globals.width, height = c_rasterizer::render_globals.height;
    int target_w = width, target_h = height;
    port_vk_presented_extent(&target_w, &target_h);
    float u, v;
    if (!port_pointer_in_frame(event.x, event.y, event.width, event.height, target_w, target_h, &u, &v))
        return false;

    // The UI renderer already applied the authoring scale/anchoring to current_bounds.
    // Its window is in display pixels (including a split-screen origin); HD is 1:1.
    hit.viewport = g_window_manager.m_window_bounds[window];
    const float x = u * (float)width / g_interface_aspect_ratio_scaling.i;
    const float y = v * (float)height / g_interface_aspect_ratio_scaling.j;
    if (x < hit.viewport.x0 || x >= hit.viewport.x1 || y < hit.viewport.y0 || y >= hit.viewport.y1)
        return false;
    hit.point.x = x - hit.viewport.x0;
    hit.point.y = y - hit.viewport.y0;
    return true;
}

bool contains_uv(c_gui_widget *widget, const pointer_hit &hit, float pad, float *out_u = nullptr, float *out_v = nullptr)
{
    // The base renderer takes get_current_bounds through the widget's animated scale,
    // rotation, translation and depth projection, yielding a parallelogram in window pixels.
    s_gui_widget_render_data data;
    widget->c_gui_widget::assemble_render_data(&data, &hit.viewport, _controller0, true, true, true);
    const real_point2d *p = data.corners;
    const float ax = p[2].x - p[0].x, ay = p[2].y - p[0].y;
    const float bx = p[1].x - p[0].x, by = p[1].y - p[0].y;
    const float dx = hit.point.x - p[0].x, dy = hit.point.y - p[0].y;
    const float det = ax * by - ay * bx;
    if (det == 0.0f)
        return false;
    const float u = (dx * by - dy * bx) / det, v = (ax * dy - ay * dx) / det;
    float pu = 0.0f, pv = 0.0f;
    if (pad > 0.0f) {
        const float alen = sqrtf(ax * ax + ay * ay);
        const float blen = sqrtf(bx * bx + by * by);
        if (alen > 0.0f)
            pu = pad / alen;
        if (blen > 0.0f)
            pv = pad / blen;
    }
    if (u < -pu || u >= 1.0f + pu || v < -pv || v >= 1.0f + pv)
        return false;
    if (out_u)
        *out_u = u < 0.0f ? 0.0f : u > 1.0f ? 1.0f : u;
    if (out_v)
        *out_v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
    return true;
}

bool contains(c_gui_widget *widget, const pointer_hit &hit)
{
    return contains_uv(widget, hit, 0.0f);
}

struct rect2f {
    float x0, y0, x1, y1;
    bool valid;
};

void rect_reset(rect2f &r)
{
    r.x0 = r.y0 = r.x1 = r.y1 = 0.0f;
    r.valid = false;
}

void rect_union(rect2f &dst, float x0, float y0, float x1, float y1)
{
    if (x1 <= x0 || y1 <= y0)
        return;
    if (!dst.valid) {
        dst.x0 = x0;
        dst.y0 = y0;
        dst.x1 = x1;
        dst.y1 = y1;
        dst.valid = true;
    } else {
        if (x0 < dst.x0) dst.x0 = x0;
        if (y0 < dst.y0) dst.y0 = y0;
        if (x1 > dst.x1) dst.x1 = x1;
        if (y1 > dst.y1) dst.y1 = y1;
    }
}

void rect_union(rect2f &dst, const rect2f &src)
{
    if (src.valid)
        rect_union(dst, src.x0, src.y0, src.x1, src.y1);
}

bool widget_aabb(c_gui_widget *widget, const pointer_hit &hit, rect2f &out, real_point2d *anchor = nullptr)
{
    s_gui_widget_render_data data;
    widget->c_gui_widget::assemble_render_data(&data, &hit.viewport, _controller0, true, true, true);
    const real_point2d *p = data.corners;
    if (anchor)
        *anchor = p[0];
    float min_x = p[0].x, max_x = p[0].x;
    float min_y = p[0].y, max_y = p[0].y;
    for (int i = 1; i < 4; ++i) {
        if (p[i].x < min_x) min_x = p[i].x;
        if (p[i].x > max_x) max_x = p[i].x;
        if (p[i].y < min_y) min_y = p[i].y;
        if (p[i].y > max_y) max_y = p[i].y;
    }
    rect_reset(out);
    if (max_x - min_x > 0.5f && max_y - min_y > 0.5f)
        rect_union(out, min_x, min_y, max_x, max_y);
    return out.valid;
}

// Measure a text widget's rendered glyph ink bounds in the responding viewport,
// matching the exact scale, alignment, rotation, and clipping of user_interface_text_render.
bool measure_text_ink(c_gui_text_widget *label, const pointer_hit &hit, rectangle2d &ink,
    real_point2d *out_point = nullptr, real_rectangle2d *out_clip = nullptr)
{
    s_gui_text_widget_extra_large_render_data data;
    label->assemble_render_data(&data, &hit.viewport, _controller0, true, true, true);
    if (!data.text[0] || !(data.color >> 24))
        return false;
    c_user_interface_draw_string draw;
    draw.set_font(static_cast<e_font_id>(data.font));
    draw.m_initial_line = data.shadow_style;
    draw.m_style = static_cast<e_text_style>(data.style);
    draw.m_justification = static_cast<e_text_justification>(data.justification);
    draw.m_flags.set(c_draw_string::_text_flag_wrap_horizontally, data.wrap_horizontally);
    draw.m_flags.set(c_draw_string::_text_flag_align_bottom, data.align_vertically);
    draw.m_bounds = data.bounds;
    draw.m_clip_bounds = data.clip_bounds;
    draw.set_scale(data.scale);
    draw.m_tab_count = data.tab_count;
    memcpy(draw.m_tab_stops, data.tabs, data.tab_count * sizeof(data.tabs[0]));

    real_point2d point = hit.point;
    if (data.rotation != 0.0f) {
        const auto *state = label->get_animated_state();
        const float ox = data.rotation_origin.x - hit.viewport.x0, oy = data.rotation_origin.y - hit.viewport.y0;
        const float dx = point.x - ox, dy = point.y - oy;
        point.x = ox + state->rotation_cosine * dx + state->rotation_sine * dy;
        point.y = oy - state->rotation_sine * dx + state->rotation_cosine * dy;
    }
    if (out_point)
        *out_point = point;
    if (out_clip)
        *out_clip = data.clip_bounds;

    c_font_cache cache;
    return draw.compute_wchar_string_bounds(&cache, data.text, &ink, nullptr) &&
           ink.x1 > ink.x0 && ink.y1 > ink.y0;
}

bool contains_text(c_gui_text_widget *label, const pointer_hit &hit, float pad = 0.0f, float *out_u = nullptr)
{
    rectangle2d ink;
    real_point2d point;
    real_rectangle2d clip;
    if (!measure_text_ink(label, hit, ink, &point, &clip))
        return false;
    if (point.x < clip.x0 - pad || point.x >= clip.x1 + pad ||
        point.y < clip.y0 - pad || point.y >= clip.y1 + pad)
        return false;
    if (point.x < (float)ink.x0 - pad || point.x >= (float)ink.x1 + pad ||
        point.y < (float)ink.y0 - pad || point.y >= (float)ink.y1 + pad)
        return false;
    if (out_u) {
        const float w = (float)(ink.x1 - ink.x0);
        float u = w > 0.0f ? (point.x - (float)ink.x0) / w : 0.0f;
        *out_u = u < 0.0f ? 0.0f : u > 1.0f ? 1.0f : u;
    }
    return true;
}

// The retail button skin is one stretched bitmap behind one or more labels.
// Its focus animation fades the bar out on unselected rows, but its footprint
// is the same target before and after focus. Compound and nested skins have
// their own artwork.
c_gui_widget *row_face(c_gui_list_item_widget *item)
{
    c_gui_widget *bitmap = nullptr, *nameplate = nullptr;
    int bitmap_count = 0;
    bool has_label = false;
    for (auto *child = item->get_children(); child; child = child->get_next()) {
        if (child->get_type() == _gui_text_widget) {
            has_label = true;
        } else if (child->get_type() == _gui_bitmap_widget) {
            bitmap = child;
            ++bitmap_count;
            if (child->get_name() == _roster_data_column_base_color && child->should_render(nullptr))
                nameplate = child;
        } else {
            return nullptr;
        }
    }
    if (nameplate)
        return nameplate; // the stable player row behind the emblem and status artwork
    if (!has_label || bitmap_count != 1 || bitmap->get_name() || !bitmap->should_render(nullptr) ||
        !(bitmap->get_core_definition()->flags & 8))
        return nullptr;
    auto *focused = bitmap->get_widget_animation_definition(_animation_state_focused_ambient);
    return focused && focused != bitmap->get_widget_animation_definition(_animation_state_unfocused_ambient) ? bitmap : nullptr;
}

void controller_event(e_event_type type, e_controller_component component)
{
    s_event_record event = { type, _controller0, component, (short)(type == _event_type_button_press ? 255 : -1) };
    g_window_manager.handle_global_controller_event(&event);
}

struct list_item_geometry {
    c_gui_list_item_widget *item;
    c_gui_widget *face;
    real_point2d anchor;
    rect2f raw;
    rect2f text_core;
    rect2f vis_bmp;
    float cx, cy;
    bool core_is_text;
};

void collect_item_children(c_gui_widget *widget, const pointer_hit &hit, bool inspect_locked,
    float vp_w, float vp_h, list_item_geometry &geom, rect2f &bmp_union)
{
    for (auto *child = widget->get_children(); child; child = child->get_next()) {
        if ((!inspect_locked && !child->get_enabled()) || !child->should_render(nullptr))
            continue;
        const auto type = child->get_type();
        if (type == _gui_screen_widget || type == _gui_list_widget)
            continue;
        if (type == _gui_text_widget) {
            if (child->get_animated_state()->color.alpha > 0.0f) {
                auto *tw = static_cast<c_gui_text_widget *>(child);
                rect2f aabb;
                if (widget_aabb(child, hit, aabb))
                    rect_union(geom.raw, aabb);
                rectangle2d ink;
                if (measure_text_ink(tw, hit, ink)) {
                    rect_union(geom.text_core, (float)ink.x0, (float)ink.y0, (float)ink.x1, (float)ink.y1);
                    rect_union(geom.raw, (float)ink.x0, (float)ink.y0, (float)ink.x1, (float)ink.y1);
                }
            }
        } else if (type == _gui_bitmap_widget) {
            rect2f aabb;
            if (widget_aabb(child, hit, aabb) &&
                (aabb.x1 - aabb.x0) < vp_w * 0.95f && (aabb.y1 - aabb.y0) < vp_h * 0.95f) {
                rect_union(bmp_union, aabb);
                if (child->get_animated_state()->color.alpha > 0.0f)
                    rect_union(geom.vis_bmp, aabb);
            }
        }
        collect_item_children(child, hit, inspect_locked, vp_w, vp_h, geom, bmp_union);
    }
}

c_gui_list_item_widget *find_row(c_gui_widget *widget, const pointer_hit &hit, bool inspect_locked = false);

// Hit-test a list coherently: use row_face() directly for standard stretched-bar rows
// and nameplates, and for compound/multi-bitmap/text-only rows clamp oversized artwork
// to sibling row/column pitch around rendered ink bounds, breaking overlaps by closest center.
c_gui_list_item_widget *find_row_in_list(c_gui_list_widget *list, const pointer_hit &hit, bool inspect_locked)
{
    if (list->non_interactive() || list->is_submenu_that_needs_disposal() ||
        list->is_animation_active(_animation_state_unload_as_submenu))
        return nullptr;

    // Nested lists (such as an active submenu) take priority over outer list items.
    for (auto *child = list->get_children(); child; child = child->get_next()) {
        if ((!inspect_locked && !child->get_enabled()) || !child->should_render(nullptr) ||
            child->get_type() == _gui_screen_widget)
            continue;
        if (child->get_type() == _gui_list_widget) {
            if (auto *nested = find_row(child, hit, inspect_locked))
                return nested;
        } else {
            for (auto *grand = child->get_children(); grand; grand = grand->get_next()) {
                if (grand->get_type() != _gui_screen_widget &&
                    (inspect_locked || grand->get_enabled()) && grand->should_render(nullptr)) {
                    if (auto *nested = find_row(grand, hit, inspect_locked))
                        return nested;
                }
            }
        }
    }
    if (list->has_active_submenu())
        return nullptr;

    const float vp_w = (float)(hit.viewport.x1 - hit.viewport.x0);
    const float vp_h = (float)(hit.viewport.y1 - hit.viewport.y0);
    const float ui_scale = g_interface_authoring_to_target_dimensions_scaling.i > 0.0f
        ? g_interface_authoring_to_target_dimensions_scaling.i : 1.0f;

    list_item_geometry items[64];
    int count = 0;
    for (auto *child = list->get_children(); child && count < 64; child = child->get_next()) {
        if (child->get_type() != _gui_list_item_widget ||
            (!inspect_locked && !child->get_enabled()) || !child->should_render(nullptr))
            continue;
        auto *item = static_cast<c_gui_list_item_widget *>(child);
        const long index = item->get_list_item_index();
        if (!item->can_receive_focus() || index < 0 ||
            index + list->get_scroll_position() >= list->get_selectable_item_count())
            continue;

        list_item_geometry &g = items[count];
        g.item = item;
        g.face = row_face(item);
        rect_reset(g.raw);
        rect_reset(g.text_core);
        rect_reset(g.vis_bmp);

        rect2f self_box;
        if (widget_aabb(item, hit, self_box, &g.anchor))
            rect_union(g.raw, self_box);

        if (g.face) {
            if (item->get_animated_state()->color.alpha <= 0.0f)
                continue;
            rect2f face_box;
            if (!widget_aabb(g.face, hit, face_box))
                continue;
            g.raw = face_box;
            g.core_is_text = false;
            g.cx = (face_box.x0 + face_box.x1) * 0.5f;
            g.cy = (face_box.y0 + face_box.y1) * 0.5f;
            ++count;
            continue;
        }

        rect2f bmp_union;
        rect_reset(bmp_union);
        collect_item_children(item, hit, inspect_locked, vp_w, vp_h, g, bmp_union);

        if (bmp_union.valid) {
            const float margin = 24.0f * ui_scale;
            if (!g.text_core.valid ||
                (bmp_union.y0 < g.text_core.y1 + margin && bmp_union.y1 > g.text_core.y0 - margin))
                rect_union(g.raw, bmp_union);
        }

        if (!g.raw.valid)
            continue;
        const rect2f &core = g.text_core.valid ? g.text_core : (g.vis_bmp.valid ? g.vis_bmp : g.raw);
        g.core_is_text = g.text_core.valid;
        g.cx = (core.x0 + core.x1) * 0.5f;
        g.cy = (core.y0 + core.y1) * 0.5f;
        ++count;
    }
    if (count == 0)
        return nullptr;

    float slot_x[64], slot_y[64];
    bool anchors_vary = false;
    for (int i = 0; i < count; ++i) {
        slot_x[i] = items[i].anchor.x;
        slot_y[i] = items[i].anchor.y;
        if (i > 0 && (fabsf(slot_x[i] - slot_x[0]) > 1.5f || fabsf(slot_y[i] - slot_y[0]) > 1.5f))
            anchors_vary = true;
    }
    if (!anchors_vary) {
        for (int i = 0; i < count; ++i) {
            const rect2f &core = items[i].text_core.valid ? items[i].text_core :
                                 (items[i].vis_bmp.valid ? items[i].vis_bmp : items[i].raw);
            slot_x[i] = core.x0;
            slot_y[i] = items[i].cy;
        }
    }

    const float align_tol = 6.0f * ui_scale;
    float dx_step = 0.0f, dy_step = 0.0f;
    for (int i = 0; i < count; ++i) {
        for (int j = i + 1; j < count; ++j) {
            const float adx = fabsf(slot_x[i] - slot_x[j]);
            const float ady = fabsf(slot_y[i] - slot_y[j]);
            if (adx <= align_tol && ady > 2.0f && (dy_step == 0.0f || ady < dy_step))
                dy_step = ady;
            if (ady <= align_tol && adx > 2.0f && (dx_step == 0.0f || adx < dx_step))
                dx_step = adx;
        }
    }
    if (dx_step == 0.0f && dy_step == 0.0f && count >= 2) {
        for (int i = 0; i + 1 < count; ++i) {
            const float adx = fabsf(slot_x[i + 1] - slot_x[i]);
            const float ady = fabsf(slot_y[i + 1] - slot_y[i]);
            if (ady >= adx && ady > 2.0f && (dy_step == 0.0f || ady < dy_step))
                dy_step = ady;
            else if (adx > 2.0f && (dx_step == 0.0f || adx < dx_step))
                dx_step = adx;
        }
    }

    c_gui_list_item_widget *best = nullptr;
    float best_dist = 1e30f;
    for (int i = 0; i < count; ++i) {
        list_item_geometry &g = items[i];
        bool matched = false;
        if (g.face) {
            matched = contains(g.face, hit);
        } else {
            float hx0 = g.raw.x0, hx1 = g.raw.x1;
            float hy0 = g.raw.y0, hy1 = g.raw.y1;

            float max_h = dy_step;
            if (max_h <= 0.0f && g.core_is_text) {
                const float th = g.text_core.y1 - g.text_core.y0;
                const float limit = th * 2.5f > 36.0f * ui_scale ? th * 2.5f : 36.0f * ui_scale;
                if ((hy1 - hy0) > limit)
                    max_h = th * 2.0f > 32.0f * ui_scale ? th * 2.0f : 32.0f * ui_scale;
            }
            if (max_h > 0.0f && (hy1 - hy0) > max_h) {
                if (g.core_is_text) {
                    float y0 = g.cy - max_h * 0.5f;
                    float y1 = g.cy + max_h * 0.5f;
                    if (y0 < hy0) {
                        y0 = hy0;
                        y1 = y0 + max_h;
                    } else if (y1 > hy1) {
                        y1 = hy1;
                        y0 = y1 - max_h;
                    }
                    if (g.text_core.y0 < y0) y0 = g.text_core.y0;
                    if (g.text_core.y1 > y1) y1 = g.text_core.y1;
                    hy0 = y0;
                    hy1 = y1;
                } else {
                    hy1 = hy0 + max_h;
                }
            }

            if (dx_step > 0.0f && (hx1 - hx0) > dx_step) {
                if (g.core_is_text) {
                    float x0 = g.cx - dx_step * 0.5f;
                    float x1 = g.cx + dx_step * 0.5f;
                    if (x0 < hx0) {
                        x0 = hx0;
                        x1 = x0 + dx_step;
                    } else if (x1 > hx1) {
                        x1 = hx1;
                        x0 = x1 - dx_step;
                    }
                    if (g.text_core.x0 < x0) x0 = g.text_core.x0;
                    if (g.text_core.x1 > x1) x1 = g.text_core.x1;
                    hx0 = x0;
                    hx1 = x1;
                } else {
                    hx1 = hx0 + dx_step;
                }
            }
            matched = hit.point.x >= hx0 && hit.point.x < hx1 && hit.point.y >= hy0 && hit.point.y < hy1;
        }
        if (!matched)
            continue;

        float dist;
        if (dy_step > 0.0f && dx_step == 0.0f)
            dist = fabsf(hit.point.y - g.cy);
        else if (dx_step > 0.0f && dy_step == 0.0f)
            dist = fabsf(hit.point.x - g.cx);
        else {
            const float ddx = hit.point.x - g.cx;
            const float ddy = hit.point.y - g.cy;
            dist = ddx * ddx + ddy * ddy;
        }
        if (!best || dist < best_dist) {
            best = g.item;
            best_dist = dist;
        }
    }
    return best;
}

c_gui_list_item_widget *find_row(c_gui_widget *widget, const pointer_hit &hit, bool inspect_locked)
{
    if ((!inspect_locked && !widget->get_enabled()) || !widget->should_render(nullptr))
        return nullptr;
    if (widget->get_type() == _gui_list_widget)
        return find_row_in_list(static_cast<c_gui_list_widget *>(widget), hit, inspect_locked);
    for (auto *child = widget->get_children(); child; child = child->get_next()) {
        // Nested screens have their own window-manager stack entry and input ownership.
        if (child->get_type() == _gui_screen_widget)
            continue;
        if (auto *item = find_row(child, hit, inspect_locked))
            return item;
    }
    return nullptr;
}

struct indicator_hit {
    c_gui_list_widget *list;
    int direction; // -1 previous (left/up), +1 next (right/down)
};

bool hit_list_indicator(c_gui_list_widget *list, const pointer_hit &hit, int *direction)
{
    if (!list || !list->get_enabled() || !list->should_render(nullptr) || list->non_interactive() ||
        list->is_submenu_that_needs_disposal() || list->is_animation_active(_animation_state_unload_as_submenu))
        return false;
    c_gui_bitmap_widget *prev = list->get_more_items_preceeding_indicator();
    if (prev && prev->get_enabled() && prev->should_render(nullptr) && prev->get_animated_state()->color.alpha > 0.0f &&
        (list->list_wraps() || list->list_has_more_elements_preceeding()) && contains_uv(prev, hit, 8.0f)) {
        *direction = -1;
        return true;
    }
    c_gui_bitmap_widget *next = list->get_more_items_following_indicator();
    if (next && next->get_enabled() && next->should_render(nullptr) && next->get_animated_state()->color.alpha > 0.0f &&
        (list->list_wraps() || list->list_has_more_elements_following()) && contains_uv(next, hit, 8.0f)) {
        *direction = 1;
        return true;
    }
    return false;
}

bool find_list_indicator(c_gui_widget *widget, const pointer_hit &hit, indicator_hit &out)
{
    if (!widget->get_enabled() || !widget->should_render(nullptr))
        return false;
    if (widget->get_type() == _gui_list_widget) {
        auto *list = static_cast<c_gui_list_widget *>(widget);
        int dir = 0;
        if (hit_list_indicator(list, hit, &dir)) {
            out.list = list;
            out.direction = dir;
            return true;
        }
    }
    for (auto *child = widget->get_children(); child; child = child->get_next()) {
        if (child->get_type() == _gui_screen_widget)
            continue;
        if (find_list_indicator(child, hit, out))
            return true;
    }
    return false;
}

void emit_list_step(c_gui_list_widget *list, int direction)
{
    const bool back = direction < 0;
    if (list->scrolls_horizontally())
        controller_event(back ? _event_type_tab_left : _event_type_tab_right,
                         back ? _controller_component_dpad_left : _controller_component_dpad_right);
    else
        controller_event(back ? _event_type_tab_up : _event_type_tab_down,
                         back ? _controller_component_dpad_up : _controller_component_dpad_down);
}

long count_visible_list_items(c_gui_list_widget *list)
{
    long count = 0;
    for (auto *child = list->get_children(); child; child = child->get_next()) {
        if (child->get_type() != _gui_list_item_widget)
            continue;
        auto *item = static_cast<c_gui_list_item_widget *>(child);
        const long index = item->get_list_item_index();
        if (item->get_enabled() && item->should_render(nullptr) && item->can_receive_focus() && index >= 0 &&
            index + list->get_scroll_position() < list->get_selectable_item_count())
            ++count;
    }
    return count;
}

// Start/Pause menu tabs: support both the root pane's header tab title and the parent's
// horizontal sidebar list (including clickable tab arrows, direct multi-tab jumping, and wheel cycling).
bool handle_tab_title(c_gui_screen_widget *screen, const pointer_hit &hit, port_ui_mouse_action action)
{
    auto *parent = screen->get_parent_screen();
    if (!parent || parent->get_name() != _start_menu_string_start_menu)
        return false;
    auto *start = static_cast<c_start_menu_screen_widget *>(parent);
    if (!start->m_root_pane_shown || start->m_breadcrumbs.count() != 1)
        return false;
    auto *tabs = start->get_child_list_widget(_start_menu_string_start_menu_sidebar);
    if (!tabs || !tabs->get_data())
        return false;

    const bool on_game = tabs->get_focused_element_handle() == _start_menu_sidebar_game;
    constexpr long top_menu_display_item1 = 0x1010d;
    long title_name = on_game ? top_menu_display_item1 : start_menu_get_game_screen_name();
    if (title_name == -1)
        title_name = _start_menu_string_top_menu_display_item0;
    if (auto *title = screen->get_child_text_widget(title_name)) {
        if (title->should_render(nullptr) && contains_text(title, hit, 4.0f)) {
            const bool next = action == port_ui_mouse_choose ? on_game : action == port_ui_mouse_down;
            controller_event(next ? _event_type_tab_right : _event_type_tab_left,
                             next ? _controller_component_dpad_right : _controller_component_dpad_left);
            return true;
        }
    }

    int arrow_dir = 0;
    if (action == port_ui_mouse_choose && hit_list_indicator(tabs, hit, &arrow_dir)) {
        controller_event(arrow_dir > 0 ? _event_type_tab_right : _event_type_tab_left,
                         arrow_dir > 0 ? _controller_component_dpad_right : _controller_component_dpad_left);
        return true;
    }

    auto *tab_item = find_row(tabs, hit);
    if (!tab_item)
        return false;
    if (action == port_ui_mouse_up || action == port_ui_mouse_down) {
        const bool next = action == port_ui_mouse_down;
        controller_event(next ? _event_type_tab_right : _event_type_tab_left,
                         next ? _controller_component_dpad_right : _controller_component_dpad_left);
        return true;
    }
    if (action != port_ui_mouse_choose)
        return false;

    c_gui_data *data = tabs->get_data();
    const long focused_handle = tabs->get_focused_element_handle();
    const long target_handle = tab_item->get_element_handle();
    if (target_handle != -1 && target_handle != focused_handle) {
        int steps_right = 0, steps_left = 0;
        for (long h = data->get_next_element_handle(focused_handle), k = 1; h != -1 && k <= 16;
             h = data->get_next_element_handle(h), ++k) {
            if (h == target_handle) {
                steps_right = (int)k;
                break;
            }
        }
        for (long h = data->get_previous_element_handle(focused_handle), k = 1; h != -1 && k <= 16;
             h = data->get_previous_element_handle(h), ++k) {
            if (h == target_handle) {
                steps_left = (int)k;
                break;
            }
        }
        if (steps_right == 1) {
            controller_event(_event_type_tab_right, _controller_component_dpad_right);
            return true;
        }
        if (steps_left == 1) {
            controller_event(_event_type_tab_left, _controller_component_dpad_left);
            return true;
        }
        long pane_name = -1;
        if (data->get_string_id_value(target_handle, _start_menu_string_screen_name, &pane_name) &&
            pane_name != -1 && pane_name != 0) {
            const bool go_right = steps_right > 0 && (steps_left == 0 || steps_right <= steps_left);
            tabs->set_focused_element_handle(target_handle, true);
            c_gui_screen_widget *pane = start->m_pane != -1
                ? static_cast<c_gui_screen_widget *>(start->get_child_widget(_gui_screen_widget, start->m_pane))
                : nullptr;
            const float translation = pane && start_menu_pane_is_valid_type(pane)
                ? static_cast<c_start_menu_pane_screen_widget *>(pane)->m_translation
                : 0.0f;
            const float rotation = pane && start_menu_pane_is_valid_type(pane)
                ? static_cast<c_start_menu_pane_screen_widget *>(pane)->m_rotation
                : 0.0f;
            start->load_pane(pane_name, true,
                             go_right ? _screen_transition_start_menu_next : _screen_transition_start_menu_previous,
                             -1, -1, translation, rotation);
            window_manager_play_input_sound(screen->m_core_definition.sound_override_index,
                                            go_right ? _event_type_tab_right : _event_type_tab_left,
                                            go_right ? _controller_component_dpad_right : _controller_component_dpad_left);
            return true;
        }
        return false;
    }

    if (count_visible_list_items(tabs) > 1)
        return true; // clicked the already-active tab

    // Single-slot tab title: left half steps back, right half steps forward.
    float u = 0.5f;
    contains_uv(tab_item, hit, 0.0f, &u);
    const bool has_prev = data->get_previous_element_handle(focused_handle) != -1;
    const bool has_next = data->get_next_element_handle(focused_handle) != -1;
    const bool next = u >= 0.5f ? has_next : !has_prev;
    if (!has_prev && !has_next)
        return false;
    controller_event(next ? _event_type_tab_right : _event_type_tab_left,
                     next ? _controller_component_dpad_right : _controller_component_dpad_left);
    return true;
}

struct prompt_binding {
    e_event_type type;
    e_controller_component component;
    float weight_offset;
};

bool glyph_to_binding(wchar_t ch, e_event_type &type, e_controller_component &component)
{
    type = _event_type_button_press;
    switch (ch) {
    case _ui_character_a_button:      component = _controller_component_none; return true;
    case _ui_character_b_button:      component = _controller_component_button_b; return true;
    case _ui_character_x_button:      component = _controller_component_button_x; return true;
    case _ui_character_y_button:      component = _controller_component_button_y; return true;
    case _ui_character_right_bumper:  component = (e_controller_component)4; return true;
    case _ui_character_left_bumper:   component = (e_controller_component)5; return true;
    case _ui_character_left_trigger:  component = (e_controller_component)6; return true;
    case _ui_character_right_trigger: component = (e_controller_component)7; return true;
    case _ui_character_dpad_up:       type = _event_type_tab_up; component = _controller_component_dpad_up; return true;
    case _ui_character_dpad_down:     type = _event_type_tab_down; component = _controller_component_dpad_down; return true;
    case _ui_character_dpad_left:     type = _event_type_tab_left; component = _controller_component_dpad_left; return true;
    case _ui_character_dpad_right:    type = _event_type_tab_right; component = _controller_component_dpad_right; return true;
    case _ui_character_start_button:  component = _controller_component_button_start; return true;
    case _ui_character_back_button:   component = _controller_component_button_back; return true;
    case _ui_character_left_thumb:    component = _controller_component_button_left_thumb; return true;
    case _ui_character_right_thumb:   component = _controller_component_button_right_thumb; return true;
    default: return false;
    }
}

// A key prompt's keycap (keycap.h) is this many letters of the prompt's text wide per keycap height of its width
// (measured on the Campaign lobby's bar: 9.2 pixel letters, 23 pixel keys).
const float k_keycap_letters_per_height = 2.5f;

// The width of a keyboard and mouse prompt, in the letters of text the weights below count: its keycap, as wide for
// its height as its baked strike, or the label in brackets when the pack has no key for it.
float kbm_label_weight(const char *label)
{
    const unsigned character = port_keycap_character(label, k_keycap_silver);
    // the record's native s_font_cache_character_metrics: advance, pixel count, width, height (shorts)
    const unsigned char *record = character ? (const unsigned char *)port_keycap_record(character, 24) : nullptr;
    if (record) {
        short width, height;
        memcpy(&width, record + 4, sizeof(width));
        memcpy(&height, record + 6, sizeof(height));
        if (width > 0 && height > 0)
            return k_keycap_letters_per_height * (float)width / (float)height;
    }
    return label && label[0] ? (float)strlen(label) + 2.0f : 7.0f; // "[label]", or "Unbound"
}

float glyph_display_weight(wchar_t ch, bool kbm)
{
    if (!kbm)
        return 2.0f;
    const unsigned control = port_kbm_glyph_control(ch);
    return kbm_label_weight(control ? port_input_kbm_control_label(control) : nullptr);
}

// A keycap character of a rendered prompt (keycap.h): the button whose key it shows, the first of the prompt glyphs
// whose key has its label.
bool match_keycap(wchar_t ch, e_event_type &type, e_controller_component &component, float &weight)
{
    const char *label = port_keycap_label((unsigned)ch);
    if (!label)
        return false;
    weight = kbm_label_weight(label);
    for (wchar_t glyph = _ui_character_a_button; glyph <= _ui_character_right_thumb; ++glyph) {
        const char *bound = port_input_kbm_control_label(port_kbm_glyph_control(glyph));
        if (bound && strcmp(bound, label) == 0 && glyph_to_binding(glyph, type, component))
            return true;
    }
    type = _event_type_none;
    return true;
}

bool match_kbm_token(const wchar_t *s, int &len, e_event_type &type, e_controller_component &component)
{
    if (*s != L'[')
        return false;
    struct { const wchar_t *tok; e_controller_component comp; } const k_tokens[] = {
        { L"[Enter]", _controller_component_none },
        { L"[ENTER]", _controller_component_none },
        { L"[Esc]",   _controller_component_button_b },
        { L"[ESC]",   _controller_component_button_b },
        { L"[F1]",    _controller_component_button_start },
        { L"[X]",     _controller_component_button_x },
        { L"[Y]",     _controller_component_button_y },
        { L"[Q]",     (e_controller_component)5 },
        { L"[E]",     (e_controller_component)4 },
        { L"[PgUp]",  (e_controller_component)6 },
        { L"[PGUP]",  (e_controller_component)6 },
        { L"[PgDn]",  (e_controller_component)7 },
        { L"[PGDN]",  (e_controller_component)7 },
        { L"[Tab]",   _controller_component_button_back },
        { L"[TAB]",   _controller_component_button_back },
    };
    for (unsigned i = 0; i < sizeof(k_tokens) / sizeof(k_tokens[0]); ++i) {
        const wchar_t *t = k_tokens[i].tok;
        int k = 0;
        while (t[k] != 0 && s[k] == t[k])
            ++k;
        if (t[k] == 0) {
            len = k;
            type = _event_type_button_press;
            component = k_tokens[i].comp;
            return true;
        }
    }
    return false;
}

int parse_button_key_prompts(const wchar_t *raw, const wchar_t *rendered, prompt_binding *out, int cap, float &total_weight)
{
    int count = 0;
    total_weight = 0.0f;
    const bool kbm = port_input_last_source_is_kbm() != 0;
    if (raw && raw[0] != 0) {
        for (const wchar_t *p = raw; *p != 0; ++p) {
            e_event_type type;
            e_controller_component comp;
            if (glyph_to_binding(*p, type, comp)) {
                if (count < cap) {
                    out[count].type = type;
                    out[count].component = comp;
                    out[count].weight_offset = total_weight;
                    ++count;
                }
                total_weight += glyph_display_weight(*p, kbm);
            } else {
                total_weight += (*p == L' ' || *p == L'\t') ? 0.6f : 1.0f;
            }
        }
    }
    if (count > 0 || !rendered || rendered[0] == 0)
        return count;
    total_weight = 0.0f;
    for (const wchar_t *p = rendered; *p != 0; ) {
        e_event_type type;
        e_controller_component comp;
        int tok_len = 0;
        float keycap_weight = 0.0f;
        if (match_keycap(*p, type, comp, keycap_weight)) {
            if (type != _event_type_none && count < cap) {
                out[count].type = type;
                out[count].component = comp;
                out[count].weight_offset = total_weight;
                ++count;
            }
            total_weight += keycap_weight;
            ++p;
        } else if (glyph_to_binding(*p, type, comp)) {
            if (count < cap) {
                out[count].type = type;
                out[count].component = comp;
                out[count].weight_offset = total_weight;
                ++count;
            }
            total_weight += 2.0f;
            ++p;
        } else if (match_kbm_token(p, tok_len, type, comp)) {
            if (count < cap) {
                out[count].type = type;
                out[count].component = comp;
                out[count].weight_offset = total_weight;
                ++count;
            }
            total_weight += (float)tok_len;
            p += tok_len;
        } else {
            total_weight += (*p == L' ' || *p == L'\t') ? 0.6f : 1.0f;
            ++p;
        }
    }
    return count;
}

bool handle_prompt_text_widget(c_gui_screen_widget *screen, c_gui_widget *string_owner, c_gui_text_widget *tw,
    const pointer_hit &hit, bool require_tight_bounds)
{
    if (!tw->get_enabled() || !tw->should_render(nullptr) || tw->get_animated_state()->color.alpha <= 0.0f)
        return false;

    const float ui_scale = g_interface_authoring_to_target_dimensions_scaling.i > 0.0f
        ? g_interface_authoring_to_target_dimensions_scaling.i : 1.0f;
    const float pad = 6.0f * ui_scale;

    float frac = 0.0f;
    if (!contains_text(tw, hit, pad, &frac)) {
        if (require_tight_bounds || !contains_uv(tw, hit, pad, &frac))
            return false;
    }

    c_static_wchar_string<1024> raw;
    if (tw->definition.string_list != 0 && tw->definition.string_list != -1) {
        if (!string_owner || !string_owner->get_string_by_string_id(tw->definition.string_list, &raw))
            screen->get_string_by_string_id(tw->definition.string_list, &raw);
    }
    const wchar_t *rendered = tw->get_text();
    prompt_binding bindings[16];
    float total_weight = 0.0f;
    const int count = parse_button_key_prompts(raw.get_string(), rendered, bindings, 16, total_weight);
    if (count <= 0)
        return false;

    int chosen = 0;
    if (count > 1 && total_weight > 0.0f) {
        const float target = frac * total_weight;
        for (int i = 0; i < count; ++i) {
            if (target >= bindings[i].weight_offset)
                chosen = i;
        }
    }
    controller_event(bindings[chosen].type, bindings[chosen].component);
    return true;
}

bool handle_button_key_widget(c_gui_screen_widget *screen, c_gui_button_key_widget *key_group, c_gui_widget *widget,
    const pointer_hit &hit)
{
    if (!widget->get_enabled() || !widget->should_render(nullptr))
        return false;
    for (auto *child = widget->get_children(); child; child = child->get_next()) {
        if (child->get_type() == _gui_screen_widget)
            continue;
        if (handle_button_key_widget(screen, key_group, child, hit))
            return true;
    }
    if (widget->get_type() != _gui_text_widget)
        return false;
    return handle_prompt_text_widget(screen, key_group, static_cast<c_gui_text_widget *>(widget), hit, false);
}

bool scan_button_keys_in_tree(c_gui_screen_widget *screen, c_gui_widget *widget, const pointer_hit &hit, bool standalone_text)
{
    if (!widget || !widget->get_enabled() || !widget->should_render(nullptr))
        return false;
    for (auto *child = widget->get_children(); child; child = child->get_next()) {
        const auto type = child->get_type();
        if (type == _gui_screen_widget || type == _gui_list_widget)
            continue;
        if (!standalone_text && type == _gui_button_key_widget) {
            if (handle_button_key_widget(screen, static_cast<c_gui_button_key_widget *>(child), child, hit))
                return true;
            continue;
        }
        if (standalone_text && type == _gui_text_widget) {
            if (handle_prompt_text_widget(screen, screen, static_cast<c_gui_text_widget *>(child), hit, true))
                return true;
            continue;
        }
        if (type == _gui_group_widget && scan_button_keys_in_tree(screen, child, hit, standalone_text))
            return true;
    }
    return false;
}

bool handle_button_keys(c_gui_screen_widget *screen, const pointer_hit &hit)
{
    auto scan_screen = [&](c_gui_screen_widget *owner) -> bool {
        if (!owner || !owner->get_enabled() || !owner->should_render(nullptr))
            return false;
        if (scan_button_keys_in_tree(owner, owner, hit, false))
            return true;
        return scan_button_keys_in_tree(owner, owner, hit, true);
    };
    if (scan_screen(screen))
        return true;
    auto *parent = screen->get_parent_screen();
    if (parent && parent->get_name() == _start_menu_string_start_menu && scan_screen(parent))
        return true;
    return false;
}

bool handle_pointer(c_gui_screen_widget *screen, e_window_index window, const port_ui_mouse_event &event)
{
    if (port_settings_listening(screen->get_screen_index()))
        return true;
    if ((event.action == port_ui_mouse_up || event.action == port_ui_mouse_down) &&
        controls_map_scroll(event.action == port_ui_mouse_up ? -1 : 1))
        return true;
    if (event.action == port_ui_mouse_back) {
        controller_event(_event_type_button_press, _controller_component_button_b);
        return true;
    }
    // the lobby's friends panel (lobby_friends.h): its Invites are over the frame, not the screen's widgets
    if (event.action == port_ui_mouse_move || event.action == port_ui_mouse_choose) {
        const int width = c_rasterizer::render_globals.width, height = c_rasterizer::render_globals.height;
        int target_w = width, target_h = height;
        port_vk_presented_extent(&target_w, &target_h);
        float u, v;
        const bool in_frame = port_pointer_in_frame(event.x, event.y, event.width, event.height, target_w, target_h, &u, &v);
        // Game Controls' view switch and keyboard map (controls_map.h): drawn over the frame too
        if (controls_map_pointer(in_frame ? u * (float)width : -1.0f, in_frame ? v * (float)height : -1.0f,
                                 event.action == port_ui_mouse_choose))
            return true;
        if (lobby_friends_pointer(in_frame ? u * (float)width : -1.0f, in_frame ? v * (float)height : -1.0f,
                                  event.action == port_ui_mouse_choose))
            return true;
    }
    if (screen->m_suppress_focus)
        return false;
    c_font_cache_scope_lock render_lock; // the window manager publishes viewport and widget render state under this lock
    pointer_hit hit;
    const bool wheel = event.action == port_ui_mouse_up || event.action == port_ui_mouse_down;
    auto *focused = screen->get_focused_widget();
    auto *list = focused ? gui_widget_get_parent_list_widget(focused) : nullptr;
    auto *root = list && list->is_submenu() ? static_cast<c_gui_widget *>(list) : screen;
    const bool inside = locate_pointer(event, window, hit);

    // Check list scroll / option arrows before row hit-testing so small arrows on horizontal
    // option lists or submenus are not shadowed by wider row bounds.
    if (inside && event.action == port_ui_mouse_choose) {
        indicator_hit arrow = { nullptr, 0 };
        if (find_list_indicator(root, hit, arrow)) {
            if (arrow.list != list) {
                const long handle = arrow.list->get_focused_element_handle();
                if (handle != -1)
                    screen->transfer_focus_to_list(arrow.list, handle, true, true);
            }
            emit_list_step(arrow.list, arrow.direction);
            return true;
        }
    }

    auto *item = inside ? find_row(root, hit, port_settings_is_pane(screen->get_name())) : nullptr;
    if (!item && inside && root == screen && event.action != port_ui_mouse_move && handle_tab_title(screen, hit, event.action))
        return true;
    if (!item && inside && event.action == port_ui_mouse_choose && handle_button_keys(screen, hit))
        return true;

    if (item && focused != item) {
        auto *hovered = gui_widget_get_parent_list_widget(item);
        if (!wheel || hovered != list) {
            screen->transfer_focus_to_list(hovered, item->get_element_handle(), true, true);
            if (screen->get_focused_widget() != item)
                return false;
            list = hovered;
            g_user_interface_globals.last_input.set(g_user_interface_globals.milliseconds.peek());
            window_manager_play_input_sound(screen->m_core_definition.sound_override_index,
                _event_type_tab_down, _controller_component_dpad_down);
        }
    }
    if (item && event.action == port_ui_mouse_choose) {
        controller_event(_event_type_button_press, _controller_component_none); // A
        return true;
    }
    if (!item && inside && root != screen && event.action == port_ui_mouse_choose) {
        // Clicking outside an active dropdown/submenu dismisses it.
        controller_event(_event_type_button_press, _controller_component_button_b);
        return true;
    }
    if (wheel && list) {
        const bool up = event.action == port_ui_mouse_up;
        if (list->scrolls_horizontally())
            controller_event(up ? _event_type_tab_left : _event_type_tab_right,
                             up ? _controller_component_dpad_left : _controller_component_dpad_right);
        else
            controller_event(up ? _event_type_tab_up : _event_type_tab_down,
                             up ? _controller_component_dpad_up : _controller_component_dpad_down);
        return true;
    }
    return false;
}

} // namespace

void port_ui_mouse_tick()
{
    lobby_friends_update(); // after user_interface_update: this update's widgets
    controls_map_update();
    e_window_index window = _console_window;
    c_gui_screen_widget *screen = input_abstraction_keyboard_screen(&window);
    // Keep cursor mode active while a title screen is underneath the Guide so closing the Guide
    // does not briefly recapture or hide the cursor for a frame.
    port_input_set_ui_cursor_mode(screen != nullptr);

    const bool active = screen != nullptr && !guide_showing() && !port_xam_ui_showing();

    // Messages are consumed at the next UI update. Keep subsequent actions ordered and
    // discard input aimed at a screen that was replaced (including dialog overlays).
    static long previous_screen = -1;
    const long index = active ? screen->get_screen_index() : -1;
    const bool ready = active && index == previous_screen && !screen->transitioning_in() &&
        !screen->transitioning_out() && !screen->m_reload_next_frame;
    previous_screen = index;
    port_ui_mouse_event event;
    while (active && port_input_next_ui_mouse_event(&event))
        if (ready && handle_pointer(screen, window, event))
            break;
}
