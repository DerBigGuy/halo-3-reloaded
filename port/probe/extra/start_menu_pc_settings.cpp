#include <xtl.h>
// PC categories use the retail Game Controls screen tag. The screen's identity
// stays separate so the window manager can restore its parent's breadcrumb.
#include <new>
#include "interface/c_gui_list_widget.h"
#include "interface/c_gui_text_widget.h"
#include "interface/c_gui_group_widget.h"
#include "interface/gui_data.h"
#include "interface/gui_widget_tree.h"
#include "interface/gui_screens/start_menu/start_menu_pane_screen_widget.h"
#include "interface/gui_screens/start_menu/start_menu_string_ids.h"
#include "interface/user_interface_memory.h"
#include "interface/user_interface_messages.h"
#include "interface/user_interface_sound.h"
#include "tag_files/string_ids.h"
#include "tag_files/tag_groups.h"
#include "interface/list_widget_definition.h"
#include "interface/group_widget_definition.h"
#include "interface/c_gui_bitmap_widget.h"
#include "interface/c_gui_widget.h"
#include "interface/c_player_profile.h"
#include "interface/controller_inline.h"
#include "interface/bitmap_widget_definition.h"
#include "text/ascii_wchar_conversion.h"
#include "text/unicode.h"
#include "interface/gui_screens/start_menu/gui_screen_start_menu.h"
#include "interface/interface_constants.h"
#include "interface/user_interface_text_render.h"
#include "interface/user_interface_window_manager.h"
#include "port_start_menu_settings.h"
#include "runtime/port_config.h"
#include "networking/campaign_netcode_setting.h"
#include "input/kbm_bindings.h"
#include "xam/guide.h"
#include "controls_map.h"
#include "rasterizer/rasterizer.h"
#include "rasterizer/rasterizer_render_globals_types.h"
#include "text/font_cache_types.h"
#include <string.h>
extern const s_tag_block *port_get_screen_widget_groups(long name);

extern "C" bool start_menu_pc_controls_view_input(c_gui_screen_widget *pane, const c_controller_input_message *message);

namespace {
const long k_look_inversion = 0x10114;
const long k_display_group = 0x10012;
const long k_items = _start_menu_string_start_menu_items;
const long k_label = _start_menu_string_display_name;
const long k_hint = _start_menu_string_description;
const long k_value = _string_id_value;

class c_pc_settings_data : public c_gui_ordered_data
{
public:
    explicit c_pc_settings_data(int category) : category(category) {}
    long get_current_item_count_internal() override { return port_settings_row_count(category); }

    bool read(long element, port_settings_row &row)
    {
        return port_settings_read(category, element, element == selected, slot, element == capturing, &row);
    }

    void get_column_names(long *columns, long *count) override
    {
        columns[0] = k_label;
        columns[1] = k_value;
        columns[2] = k_hint;
        *count = 3;
    }

    bool get_text_value(long element, long column, c_static_wchar_string<1024> *out) override
    {
        port_settings_row row;
        if (!read(element, row)) return false;
        const char *text = column == k_label || column == _string_id_name ? row.text :
            column == k_value ? row.detail : column == k_hint ? row.hint : nullptr;
        if (!text) return false;
        if (column == k_hint && row.id == PORT_ROW_SETTING && row.arg == PORT_SETTING_CAMPAIGN_PREDICTED && row.enabled)
            if (const char *status = campaign_netcode_status_hint()) text = status;
        if (column == k_hint && notice && element == selected) text = notice;
        ascii_string_to_wchar_string(text, out->m_string, 1024, 0);
        return true;
    }

    bool get_string_id_value(long element, long column, long *value) override
    {
        if (column != k_display_group || element == NONE || help_group == NONE) return false;
        *value = help_group;
        return true;
    }

    bool get_integer_value(long element, long column, long *out) override
    {
        port_settings_row row;
        if (!read(element, row)) return false;
        if (column == PORT_SETTINGS_KIND_COLUMN) *out = row.id;
        else if (column == PORT_SETTINGS_ARG_COLUMN) *out = row.arg;
        else if (column == PORT_SETTINGS_ENABLED_COLUMN) *out = row.enabled;
        else return false;
        return true;
    }

    long help_group = NONE;
    int category, slot = 0;
    long selected = NONE, capturing = NONE;
    const char *notice = nullptr;
};

class c_pc_settings_pane : public c_start_menu_pane_screen_widget
{
public:
    explicit c_pc_settings_pane(long name) :
        c_start_menu_pane_screen_widget(name, NONE), category(name - PORT_SETTINGS_PANE_ID) {}

    void reload_assets() override
    {
        m_core_definition.name = _start_menu_string_start_menu_settings_controls;
        c_gui_screen_widget::reload_assets();
        m_name = PORT_SETTINGS_PANE_ID + category;
    }

    void initialize_datasource() override
    {
        c_gui_screen_widget::initialize_datasource();
        list = get_child_list_widget(k_items);
        if (!list) return;
        void *storage = user_interface_malloc_tracked(sizeof(c_pc_settings_data), nullptr, 0);
        if (!storage) return;
        rows = new (storage) c_pc_settings_data(category);
        // Reuse the help group of Look Inversion (plain descriptive text).
        auto *stock = list->get_data();
        if (stock) {
            for (long h = stock->get_first_element_handle(); h != NONE; h = stock->get_next_element_handle(h)) {
                long name, group;
                if (stock->get_string_id_value(h, _string_id_name, &name) &&
                    stock->get_string_id_value(h, k_display_group, &group)) {
                    if (name == k_look_inversion) rows->help_group = group;
                }
            }
        }
        rows->initialize(PORT_SETTINGS_PANE_ID + category);
        list->m_datasource_name = rows->get_name();
        add_datasource(rows);
        port_settings_prepare(category);
        if (rows->get_current_item_count() > list->get_item_count(false))
            add_scroll_indicators();
        if (auto *title = (c_gui_text_widget *)get_child_widget(_gui_text_widget, _string_id_title)) {
            title->definition.string_list = PORT_SETTINGS_TITLE_ID + category;
            title->definition.core.flags |= 0x40; // uppercase, like the localized retail titles
        }
        // Keep the two-column skin, but read live text rather than localized string IDs.
        for (auto *item = list->get_children(); item; item = item->get_next()) {
            for (auto *child = item->get_children(); child; child = child->get_next()) {
                if (child->get_type() != _gui_text_widget) continue;
                auto *text = (c_gui_text_widget *)child;
                if (text->definition.string_list == _string_id_name || text->definition.string_list == k_value)
                    text->definition.core.flags = (text->definition.core.flags & ~0x100) | 0x80;
            }
        }
    }

    bool get_string_by_string_id(long id, c_static_wchar_string<1024> *out) override
    {
        if (id == PORT_SETTINGS_TITLE_ID + category) {
            int count;
            ascii_string_to_wchar_string(port_settings_categories(&count)[category].title, out->m_string, 1024, 0);
            return true;
        }
        return c_gui_screen_widget::get_string_by_string_id(id, out);
    }

    void dispose() override
    {
        port_settings_cancel(get_screen_index());
        rows = nullptr;
        list = nullptr;
        c_gui_screen_widget::dispose();
    }

    bool handle_list_item_chosen(const c_controller_input_message *, long name,
        c_gui_list_item_widget *item, c_gui_data *data) override
    {
        if (dialog.mode) return true;
        if (!rows || name != k_items || data != rows) return false;
        const long element = item->get_element_handle();
        port_settings_row row;
        if (!rows->read(element, row) || !row.enabled) return false;
        rows->notice = nullptr;
        if (row.id == PORT_ROW_BINDING) {
            rows->capturing = element;
            port_settings_listen(get_screen_index());
        } else {
            port_settings_change(category, element, 1);
            if (row.id == PORT_ROW_RESET) rows->notice = "Every binding is back to its preset default.";
        }
        return true;
    }

    bool handle_controller_input_message(const c_controller_input_message *message) override
    {
        const auto event = message->get_event_type();
        if (dialog.mode) {
            if (event == _event_type_tab_up || event == _event_type_tab_down)
                dialog.step(event == _event_type_tab_up ? -1 : 1);
            else if (event == _event_type_tab_left || event == _event_type_tab_right) {
                if (dialog.mode == k_bind_pick)
                    dialog.slot = 1 - dialog.slot;
                else
                    dialog_click(event == _event_type_tab_left ? k_bind_prev : k_bind_next);
            } else if (event == _event_type_button_press) {
                if (message->get_component() == _controller_component_button_b) dialog_click(k_bind_cancel);
                if (message->get_component() == _controller_component_none) // A / Enter
                    dialog_click(dialog.mode == k_bind_pick ? k_bind_assign : k_bind_apply);
            }
            return true;
        }
        if (rows && (rows->capturing != NONE || map_capture)) {
            if (event == _event_type_button_press && message->get_component() == _controller_component_button_b) {
                if (map_capture)
                    finish_map_capture(k_port_key_escape);
                else
                    finish_capture(k_port_key_escape);
            }
            return true;
        }
        if (is_kbm() && start_menu_pc_controls_view_input(this, message))
            return true;
        if (rows && (event == _event_type_tab_left || event == _event_type_tab_right)) {
            const long element = list->get_focused_element_handle();
            port_settings_row row;
            if (rows->read(element, row) && row.enabled) {
                if (row.id == PORT_ROW_BINDING) rows->slot = (rows->slot + 1) % PORT_KBM_BINDS;
                else if (row.id == PORT_ROW_SETTING) port_settings_change(category, element, event == _event_type_tab_left ? -1 : 1);
                rows->notice = nullptr;
            }
            return true;
        }
        return c_start_menu_pane_screen_widget::handle_controller_input_message(message);
    }

    void update(unsigned long time) override
    {
        if (rows) {
            const int code = port_settings_take_key(get_screen_index());
            if (code && rows->capturing != NONE) finish_capture(code);
            else if (code && map_capture) finish_map_capture(code);
            const long selected = list->get_focused_element_handle();
            if (selected != rows->selected) {
                rows->notice = nullptr;
                rows->selected = selected;
                rows->slot = 0;
            }
        }
        c_start_menu_pane_screen_widget::update(time);
        auto *group = m_current_display_group_widgets[_display_group_type_group];
        if (rows && group) {
            auto *help = static_cast<c_gui_text_widget *>(gui_widget_find_child_by_name(group, _gui_text_widget));
            if (help) {
                help->definition.string_id = k_items;
                help->definition.string_list = k_hint;
                help->definition.core.flags = (help->definition.core.flags & ~0x100) | 0x80;
                // Keyboard & Mouse: the hint is one line over the keyboard map (controls_map.h), which takes its room
                if (is_kbm() && help->get_visible())
                    help->set_visible(false);
            }
        }
        // Dim the text on recycled rows. The item and its focus bar need both focus transitions.
        if (rows) {
            for (auto *child = list->get_children(); child; child = child->get_next()) {
                if (child->get_type() != _gui_list_item_widget) continue;
                auto *item = static_cast<c_gui_list_item_widget *>(child);
                port_settings_row row;
                if (!rows->read(item->get_element_handle(), row)) continue;
                for (auto *text = item->get_children(); text; text = text->get_next()) {
                    if (text->get_type() == _gui_text_widget && text->get_enabled() != !!row.enabled)
                        text->set_enabled(row.enabled);
                }
            }
        }
    }

    void update_render_state(unsigned long time) override
    {
        c_start_menu_pane_screen_widget::update_render_state(time);
        if (!rows) return;
        for (auto *item = list->get_children(); item; item = item->get_next()) {
            if (item->get_type() != _gui_list_item_widget) continue;
            c_gui_text_widget *label = nullptr, *value = nullptr;
            for (auto *child = item->get_children(); child; child = child->get_next()) {
                if (child->get_type() != _gui_text_widget || child->get_enabled()) continue;
                auto *text = static_cast<c_gui_text_widget *>(child);
                if (text->definition.string_list == _string_id_name) label = text;
                if (text->definition.string_list == k_value) value = text;
            }
            // The retail skin supplies a disabled tint only for the name column.
            if (label && value)
                value->get_animated_state()->color = label->get_animated_state()->color;
        }
    }

private:
    void add_scroll_indicators()
    {
        // The Emblem picker has Start Menu's vertical scroll arrow art and animations.
        const auto *groups = port_get_screen_widget_groups(_start_menu_string_start_menu_settings_appearance_emblem);
        if (!groups) return;
        auto *group = static_cast<const s_group_widget_block *>((void *)groups->address);
        for (long i = 0; i < groups->count; ++i) {
            const auto *definition = &group[i].definition;
            if (!definition->list_widgets.count && group[i].group_widget_template.index != NONE)
                definition = TAG_GET('grup', s_group_widget_definition, group[i].group_widget_template.index);
            auto *blocks = static_cast<const s_list_widget_block *>((void *)definition->list_widgets.address);
            for (long j = 0; j < definition->list_widgets.count; ++j) {
                const auto *donor = &blocks[j].definition;
                if (donor->previous.index == NONE && blocks[j].list_widget_template.index != NONE)
                    donor = TAG_GET('lst3', s_list_widget_definition, blocks[j].list_widget_template.index);
                if (donor->previous.index == NONE || donor->next.index == NONE) continue;
                list->m_definition.more_items_preceeding_bitmap_index = donor->previous.index;
                list->m_definition.more_items_following_bitmap_index = donor->next.index;
                list->create_and_add_additional_items_indicators_bitmaps();
                for (auto *item = list->get_children(); item; item = item->get_next()) {
                    if (item->get_type() != _gui_list_item_widget) continue;
                    long index = static_cast<c_gui_list_item_widget *>(item)->get_list_item_index();
                    auto *indicator = index == 0 ? list->get_more_items_preceeding_indicator() :
                        index == list->get_item_count(false) - 1 ? list->get_more_items_following_indicator() : nullptr;
                    auto *bar = gui_widget_find_child_by_name(item, _gui_bitmap_widget);
                    if (!bar || !indicator) continue;
                    auto *core = indicator->get_core_definition();
                    const auto &row = bar->get_core_definition()->authored_bounds;
                    auto &bounds = core->authored_bounds;
                    const float width = bounds.x1 - bounds.x0, height = bounds.y1 - bounds.y0;
                    bounds.x0 = row.x1 + width * 0.25f;
                    bounds.y0 = (row.y0 + row.y1 - height) * 0.5f;
                    bounds.x1 = bounds.x0 + width;
                    bounds.y1 = bounds.y0 + height;
                    core->current_bounds = bounds;
                    scale_and_position_rectangle_for_display_resolution(_gui_bitmap_widget, &core->current_bounds,
                        static_cast<e_widget_anchoring>(core->unknown));
                }
                return;
            }
        }
    }

public:
    bool is_kbm() const { return category == port_settings_kbm_category(); }

    // The keyboard map's state for controls_map_update.
    void publish(controls_map_view *view)
    {
        view->dialog = dialog;
        view->focused_action = -1;
        view->capture_code = map_capture > 0 ? map_capture : 0;
        view->capture_action = map_capture < 0 ? -map_capture - 1 : -1;
        view->hint[0] = 0;
        if (!rows || !list)
            return;
        port_settings_row row;
        const long focused = list->get_focused_element_handle();
        const char *hint = rows->notice && focused == rows->selected ? rows->notice :
            rows->read(focused, row) ? row.hint : "";
        strncpy(view->hint, hint, sizeof(view->hint) - 1);
        view->hint[sizeof(view->hint) - 1] = 0;
    }

    // A key of the map clicked: the next key or button pressed takes what it does. Or a "Not bound" chip: the next key
    // or button pressed is the action's.
    void map_click(int code)
    {
        if (!rows || rows->capturing != NONE || map_capture || transitioning_out())
            return;
        if (dialog.mode) {
            dialog_click(code);
            return;
        }
        if (code >= k_controls_target_action + PORT_SETTINGS_ACTIONS)
            return;
        if (code >= k_controls_target_action) {
            const int action = code - k_controls_target_action;
            strcpy(notice_text, "Press a key or mouse button for ");
            strncat(notice_text, port_settings_action_label(action), sizeof(notice_text) - strlen(notice_text) - 1);
            strncat(notice_text, ". Esc cancels.", sizeof(notice_text) - strlen(notice_text) - 1);
            rows->notice = notice_text;
            rows->selected = list->get_focused_element_handle();
            map_capture = -action - 1;
            port_settings_listen(get_screen_index());
            return;
        }
        unsigned char codes[PORT_SETTINGS_ACTIONS][PORT_KBM_BINDS];
        port_settings_binding_codes(&codes[0][0]);
        char names[96] = "";
        bool fixed = false;
        int count = 0;
        for (int action = 0; action < PORT_SETTINGS_ACTIONS; ++action) {
            bool on = false;
            for (int slot = 0; slot < PORT_KBM_BINDS; ++slot)
                on = on || (codes[action][slot] && port_settings_codes_overlap(codes[action][slot], code));
            if (!on)
                continue;
            if (port_settings_action_fixed(action)) {
                fixed = true;
                continue;
            }
            if (count++ < 3) {
                if (names[0])
                    strncat(names, count == 2 ? " and " : ", ", sizeof(names) - strlen(names) - 1);
                strncat(names, port_settings_action_label(action), sizeof(names) - strlen(names) - 1);
            }
        }
        rows->selected = list->get_focused_element_handle();
        if (count == 0) {
            if (fixed) {
                rows->notice = "Esc always opens the pause menu. It cannot change.";
                return;
            }
            rows->notice = nullptr;
            dialog = {};
            dialog.mode = k_bind_pick;
            dialog.code = code;
            memcpy(dialog.edit.before.codes, codes, sizeof(codes));
            for (int a = 0; a < PORT_SETTINGS_ACTIONS; ++a)
                if (!port_settings_action_fixed(a))
                    dialog.entries[dialog.count++] = a;
            dialog.step(0);
            return;
        }
        strcpy(notice_text, "Press the new key or mouse button for ");
        strncat(notice_text, names, sizeof(notice_text) - strlen(notice_text) - 1);
        strncat(notice_text, ". Delete unbinds. Esc cancels.", sizeof(notice_text) - strlen(notice_text) - 1);
        rows->notice = notice_text;
        map_capture = code;
        port_settings_listen(get_screen_index());
    }

    bool dialog_step(int delta) { return dialog.step(delta); }

private:
    void apply_binding()
    {
        const int saved = port_settings_apply_binding(&dialog.edit);
        dialog.mode = k_bind_none;
        rows->notice = saved > 0 ? "Bindings updated." : saved < 0 ? "Bindings updated for this session only. Could not save." :
            "Bindings changed while editing. Try again.";
    }

    void propose(int from, int action, int slot, int to)
    {
        dialog.mode = k_bind_none;
        const int status = port_settings_plan_binding(&dialog.edit, from, action, slot, to);
        if (status == PORT_BIND_REVIEW)
            dialog.review();
        else if (status == PORT_BIND_READY)
            apply_binding();
        else
            rows->notice = status == PORT_BIND_RESERVED ? "That key is reserved." : "Not changed.";
    }

    void dialog_click(int target)
    {
        if (target == k_bind_cancel) {
            dialog.mode = k_bind_none;
            rows->notice = "Not changed.";
        } else if (target == k_bind_prev || target == k_bind_next) {
            dialog.page(target == k_bind_prev ? -1 : 1);
        } else if (dialog.mode == k_bind_review) {
            if (target == k_bind_apply) apply_binding();
        } else if (dialog.select(target)) {
            propose(0, dialog.entries[dialog.cursor], dialog.slot, dialog.code);
        }
    }

    void finish_map_capture(int code)
    {
        const int from = map_capture;
        map_capture = 0;
        port_settings_cancel(get_screen_index());
        if (code == k_port_key_escape) {
            rows->notice = "Not changed.";
            return;
        }
        const int to = code == k_port_key_delete ? PORT_KBM_NONE : code;
        if (from < 0) propose(0, -from - 1, 0, to);
        else propose(from, 0, 0, to);
    }

    bool controller_event_should_go_to_parent(const c_controller_input_message *) override { return false; }
    void finish_capture(int code)
    {
        port_settings_row row;
        if (rows->read(rows->capturing, row)) {
            if (code == k_port_key_escape) rows->notice = "Not changed.";
            else propose(0, row.arg, rows->slot, code == k_port_key_delete ? PORT_KBM_NONE : code);
        }
        port_settings_cancel(get_screen_index());
        rows->capturing = NONE;
    }
    int category;
    controls_binding_dialog dialog = {};
    c_pc_settings_data *rows = nullptr;
    c_gui_list_widget *list = nullptr;
    int map_capture = 0; // the input the keyboard map is moving (port_kbm_code), or -1 - the action a chip binds; 0 none
    char notice_text[192];
};
}

c_gui_screen_widget *port_allocate_settings_pane(long name)
{
    void *storage = user_interface_malloc_tracked(sizeof(c_pc_settings_pane), nullptr, 0);
    return storage ? new (storage) c_pc_settings_pane(name) : nullptr;
}

// ---- Game Controls' views (controls_map.h) ----

namespace {
volatile long g_map_lock;
struct s_map_lock
{
    s_map_lock()
    {
        while (_InterlockedExchange(&g_map_lock, 1) != 0)
            port_spin_wait_hint();
    }
    ~s_map_lock() { _InterlockedExchange(&g_map_lock, 0); }
};
controls_map_view g_map_view;                          // the main thread's, for the render thread
controls_map_hit g_map_hits[k_controls_map_hits];      // the render thread's, for the mouse
int g_map_hit_count;
int g_map_hover;                                       // the target under the mouse (main thread)

const long k_controls_pane = _start_menu_string_start_menu_settings_controls;

long kbm_pane_name() { return PORT_SETTINGS_PANE_ID + port_settings_kbm_category(); }

// Game Controls' page on top of the Start Menu (in whichever window it shows), settled or coming in: the Start Menu
// and its panes are screens of their own, the pane over its menu (the outgoing pane of a switch is not it).
c_gui_screen_widget *controls_page()
{
    if (guide_showing())
        return nullptr;
    const long kbm = kbm_pane_name();
    for (int window = 0; window < 5; window++) {
        const long count = g_window_manager.m_screen_count[window].peek();
        for (long i = count - 1; i >= 0 && i >= count - 3; i--) {
            c_gui_screen_widget *screen = g_window_manager.m_screens[window][i];
            if (!screen || screen->transitioning_out())
                continue;
            if (screen->get_name() != k_controls_pane && screen->get_name() != kbm)
                break; // something else is on top (a dialog, a submenu's screen)
            c_gui_screen_widget *menu = screen->get_parent_screen();
            if (menu && menu->get_name() == _start_menu_string_start_menu && !menu->transitioning_out() &&
                static_cast<c_start_menu_screen_widget *>(menu)->m_pane == screen->get_name())
                return screen;
        }
    }
    return nullptr;
}

// Game Controls to its other view, in place of this one (the Start Menu's breadcrumb too, so B goes back to Settings).
void switch_view(c_gui_screen_widget *pane, bool next)
{
    auto *menu = static_cast<c_start_menu_screen_widget *>(pane->get_parent_screen());
    if (!menu || menu->get_name() != _start_menu_string_start_menu || menu->m_breadcrumbs.count() == 0 ||
        pane->transitioning_in() || pane->transitioning_out() || port_settings_listening(pane->get_screen_index()))
        return;
    const long target = pane->get_name() == k_controls_pane ? kbm_pane_name() : k_controls_pane;
    menu->m_breadcrumbs.get_top()->screen = target;
    const auto *from = static_cast<c_start_menu_pane_screen_widget *>(pane);
    menu->load_pane_direct(target, next ? _screen_transition_start_menu_next : _screen_transition_start_menu_previous,
        -1, -1, from->m_translation, from->m_rotation);
}
} // namespace

extern "C" bool start_menu_pc_controls_view_input(c_gui_screen_widget *pane, const c_controller_input_message *message)
{
    // LB and RB (Q and E on the keyboard): the Start Menu's components 5 and 4
    if (message->get_event_type() != _event_type_button_press)
        return false;
    const long component = message->get_component();
    if (component != 4 && component != 5)
        return false;
    switch_view(pane, component == 4);
    return true;
}

void controls_map_update()
{
    controls_map_view view;
    memset(&view, 0, sizeof(view));
    view.focused_action = view.capture_action = -1;
    c_gui_screen_widget *page = controls_page();
    c_gui_widget *title = page ? page->get_child_widget(_gui_text_widget, _string_id_title) : nullptr;
    if (title) {
        static s_gui_text_widget_extra_large_render_data data;
        {
            c_font_cache_scope_lock render_lock; // the window manager's render state is published under it
            const rectangle2d viewport = g_window_manager.m_window_bounds[page->get_render_window()];
            memset(&data, 0, sizeof(data));
            title->assemble_render_data(&data, &viewport, _controller0, true, true, true);
            view.x = (data.bounds.x0 + viewport.x0) * g_interface_aspect_ratio_scaling.i;
            view.y = (data.bounds.y0 + viewport.y0) * g_interface_aspect_ratio_scaling.j;
        }
        view.alpha = (float)(data.color >> 24) / 255.0f;
        if (page->get_name() == k_controls_pane) {
            view.view = k_controls_view_controller;
            const long controller = page->get_any_responding_controller();
            if (controller >= 0 && controller <= 3 && controller_get((e_controller_index)controller)->in_use())
                view.button_preset =
                    controller_get((e_controller_index)controller)->get_player_profile_interface()->get_button_preset();
            // Halo 3's own hint gives its room to the controller and its labels (the mockup's page has none)
            c_gui_group_widget *group = page->m_current_display_group_widgets[c_gui_screen_widget::_display_group_type_group];
            auto *help = group ? static_cast<c_gui_text_widget *>(gui_widget_find_child_by_name(group, _gui_text_widget))
                               : nullptr;
            if (help) {
                if (help->get_visible())
                    help->set_visible(false);
            }
        } else {
            view.view = k_controls_view_kbm;
            static_cast<c_pc_settings_pane *>(page)->publish(&view);
            port_settings_binding_codes(&view.codes[0][0]);
        }
    }
    s_map_lock lock;
    g_map_view = view;
    if (!view.view)
        g_map_hit_count = 0;
}

bool controls_map_scroll(int delta)
{
    auto *page = controls_page();
    return page && page->get_name() == kbm_pane_name() && static_cast<c_pc_settings_pane *>(page)->dialog_step(delta);
}

bool controls_map_pointer(float x, float y, bool choose)
{
    int target = 0;
    {
        s_map_lock lock;
        if (g_map_view.view && g_map_view.alpha > 0.5f)
            for (int i = 0; i < g_map_hit_count && !target; i++) {
                const controls_map_hit &hit = g_map_hits[i];
                if (x >= hit.x0 && x < hit.x1 && y >= hit.y0 && y < hit.y1)
                    target = hit.target;
            }
        // A render snapshot can lag one tick behind opening or closing a dialog.
        const bool modal = g_map_view.dialog.mode != k_bind_none;
        if (modal != (target >= k_bind_cancel)) {
            g_map_hover = 0;
            return true;
        }
        g_map_hover = target;
    }
    if (!target)
        return false;
    if (choose) {
        c_gui_screen_widget *page = controls_page();
        if (!page)
            return true;
        if (target < 0)
            switch_view(page, target == k_controls_target_next);
        else if (page->get_name() != k_controls_pane)
            static_cast<c_pc_settings_pane *>(page)->map_click(target);
    }
    return true;
}

bool controls_map_snapshot(controls_map_view *view, int *hover)
{
    s_map_lock lock;
    *view = g_map_view;
    *hover = g_map_hover;
    return view->view != k_controls_view_none && view->alpha > 0.0f;
}

void controls_map_set_hits(const controls_map_hit *hits, int count)
{
    s_map_lock lock;
    if (count > k_controls_map_hits)
        count = k_controls_map_hits;
    memcpy(g_map_hits, hits, sizeof(hits[0]) * count);
    g_map_hit_count = count;
}
