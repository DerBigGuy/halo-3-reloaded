// PC Start Menu panes. Keep the retail tag names for layout and use separate
// pane IDs for breadcrumbs, so Back restores the selected file and page.
#include "port_blam_menu.h"
#include "../online/blam_files.h"
#include "interface/gui_screens/start_menu/gui_screen_start_menu.h"
#include "interface/c_gui_text_widget.h"
#include "interface/c_gui_group_widget.h"
#include "interface/gui_widget_tree.h"
#include "interface/user_interface_messages.h"
#include "text/utf8_conversion.h"
#include "text/unicode.h"
#include "cseries/cseries.h"

extern "C" unsigned __cdecl port_blam_request(unsigned, unsigned, const char *);
extern "C" int __cdecl port_blam_poll(unsigned, blam_page *);
extern "C" const char *__cdecl port_blam_action(unsigned, const blam_file *, int);
extern "C" int __cdecl port_blam_keyboard(unsigned, int, wchar_t *);
extern "C" int __cdecl port_blam_thumb_acquire(const blam_file *, const void **, unsigned *);
extern "C" void __cdecl port_blam_thumb_release(const void *);

namespace {
const long k_items = _start_menu_string_start_menu_items;
const long k_label = _start_menu_string_display_name;
const long k_hint = _start_menu_string_description;
const long k_value = _string_id_value;
const long k_display_group = 0x10012;
const long k_look_inversion = 0x10114;
const char *const categories[] = {"All Files", "Maps", "Gametypes", "Films and Clips", "Screenshots", "Search Files"};
const char *const hints[] = {
    "Browse all Halo 3 files on Blam Network.",
    "Browse custom Forge maps.",
    "Browse custom game variants.",
    "Browse Xbox 360 saved films and clips.",
    "Browse community screenshots.",
    "Search Halo 3 files by name."
};

struct blam_browser
{
    blam_page page;
    unsigned generation, category, number, selected;
    int state;
    char search[64];

    void request(unsigned target)
    {
        number = target;
        selected = 0;
        state = 0;
        generation = port_blam_request(category, number, search);
    }
};
blam_browser browsers[4];

void blam_text(const char *text, wchar_t *out, long capacity)
{
    utf8_string_to_wchar_string((const utf8 *)text, out, capacity, nullptr);
}

class c_blam_rows : public c_gui_ordered_data
{
public:
    c_blam_rows(long id, unsigned user) : actions(id == BLAM_ACTIONS), user(user) {}
    long get_current_item_count_internal() override { return actions ? 2 : 6; }

    void get_column_names(long *columns, long *count) override
    {
        columns[0] = k_label;
        columns[1] = k_value;
        columns[2] = k_hint;
        *count = 3;
    }

    bool get_text_value(long element, long column, c_static_wchar_string<1024> *out) override
    {
        if (element < 0 || element >= get_current_item_count_internal()) return false;
        const char *label, *hint;
        char details[768];
        if (actions) {
            auto &browser = browsers[user];
            const auto &file = browser.page.files[browser.selected];
            label = element ? "Open on Blam Network" : blam_film(&file) ? "Install for Theater" : "Download and Install";
            const char *status = element ? web_status : download_status;
            csnzprintf(details, sizeof(details), "%s\n%s   %s   %u KB\n%s", file.name, file.author, file.date,
                       file.size / 1024 + !!(file.size % 1024), status ? status : file.description);
            hint = details;
        } else {
            label = categories[element];
            hint = hints[element];
        }
        const char *text = column == k_label || column == _string_id_name ? label :
                           column == k_value ? "" : column == k_hint ? hint : nullptr;
        if (!text) return false;
        blam_text(text, out->m_string, 1024);
        return true;
    }

    bool get_string_id_value(long element, long column, long *value) override
    {
        if (column != k_display_group || element == NONE || help_group == NONE) return false;
        *value = help_group;
        return true;
    }

    long help_group = NONE;
    bool actions;
    unsigned user;
    const char *download_status = nullptr, *web_status = nullptr;
};

class c_blam_menu : public c_start_menu_pane_screen_widget
{
public:
    explicit c_blam_menu(long id) : c_start_menu_pane_screen_widget(id, NONE), id(id) {}

    // The base input handler queries the active pane through this virtual slot.
    // As the active pane, answer directly to avoid recursing into that query.
    bool controller_event_should_go_to_parent(const c_controller_input_message *) override { return false; }

    void reload_assets() override
    {
        m_core_definition.name = _start_menu_string_start_menu_settings_controls;
        c_gui_screen_widget::reload_assets();
        m_name = id;
    }

    void initialize_datasource() override
    {
        c_gui_screen_widget::initialize_datasource();
        user = get_any_responding_controller();
        list = get_child_list_widget(k_items);
        if (!list) return;
        void *storage = user_interface_malloc_tracked(sizeof(c_blam_rows), nullptr, 0);
        if (!storage) return;
        rows = new (storage) c_blam_rows(id, user);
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
        rows->initialize(id);
        list->m_datasource_name = rows->get_name();
        add_datasource(rows);
        if (auto *title = (c_gui_text_widget *)get_child_widget(_gui_text_widget, _string_id_title)) {
            title->definition.string_list = id;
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

    bool get_string_by_string_id(long key, c_static_wchar_string<1024> *out) override
    {
        if (key != id) return c_gui_screen_widget::get_string_by_string_id(key, out);
        auto &browser = browsers[user];
        blam_text(id == BLAM_ACTIONS ? browser.page.files[browser.selected].name : "Blam Network", out->m_string, 1024);
        return true;
    }

    void browse(unsigned category, const wchar_t *query)
    {
        auto &browser = browsers[user];
        browser.category = category;
        wchar_string_to_utf8_string(query, browser.search, sizeof(browser.search), nullptr);
        browser.request(1);
        auto *menu = (c_start_menu_screen_widget *)get_parent_screen();
        if (menu) menu->load_pane(BLAM_FILES, false, _screen_transition_custom0, -1, -1, m_translation, m_rotation);
    }

    void keyboard(int start)
    {
        wchar_t query[64];
        int result = port_blam_keyboard(user, start, query);
        searching = result == 0;
        if (result > 0) browse(0, query);
    }

    bool handle_list_item_chosen(const c_controller_input_message *, long name, c_gui_list_item_widget *item, c_gui_data *) override
    {
        if (!rows || name != k_items || searching) return false;
        unsigned index = item->get_element_handle();
        if (index >= (unsigned)rows->get_current_item_count_internal()) return false;
        if (rows->actions) {
            auto &browser = browsers[user];
            const auto *file = &browser.page.files[browser.selected];
            if (index) {
                web_requested = true;
                port_blam_action(user, file, 2);
            }
            else download_notice = port_blam_action(user, file, 1);
        } else if (index == 5) keyboard(1);
        else browse(index, L"");
        return true;
    }

    void update(unsigned long time) override
    {
        if (searching && !transitioning_out()) keyboard(0);
        if (rows && rows->actions) {
            auto &browser = browsers[user];
            const auto *file = &browser.page.files[browser.selected];
            rows->download_status = port_blam_action(user, file, 0);
            if (!rows->download_status) rows->download_status = download_notice;
            if (web_requested) rows->web_status = port_blam_action(user, file, 3);
        }
        c_start_menu_pane_screen_widget::update(time);
        auto *group = m_current_display_group_widgets[_display_group_type_group];
        if (rows && group) {
            auto *help = static_cast<c_gui_text_widget *>(gui_widget_find_child_by_name(group, _gui_text_widget));
            if (help) {
                help->definition.string_id = k_items;
                help->definition.string_list = k_hint;
                help->definition.core.flags = (help->definition.core.flags & ~0x100) | 0x80;
            }
        }
    }

private:
    long id;
    unsigned user = 0;
    bool web_requested = false;
    const char *download_notice = nullptr;
    bool searching = false;
    c_gui_list_widget *list = nullptr;
    c_blam_rows *rows = nullptr;
};

// Stock File Share looks up Live transfers by XUID and slot number. Blam slots
// are page-local, and the API supplies ISO dates instead of console timestamps.
class c_blam_slots : public c_gui_file_share_slots_datasource
{
public:
    c_blam_slots(c_online_files_enumerator *source, unsigned user, blam_browser *browser)
        : c_gui_file_share_slots_datasource(source, user, false), browser(browser) {}

    void update() override
    {
        m_slot_count = m_enumerator->get_quota_slot_count();
        for (long i = 0; i < m_slot_count; ++i) {
            m_slots[i].type = 2;
            m_slots[i].file = m_enumerator->get_file_share_slot(i)->description;
        }
    }

    bool get_text_value(long index, long column, c_static_wchar_string<1024> *out) override
    {
        if (index < 0 || index >= m_slot_count) return false;
        if (browser->state <= 0 || (unsigned)index >= browser->page.count) {
            out->set(column == _start_menu_string_filename || column == _start_menu_string_name ?
                     m_slots[index].file.metadata.name : L"");
            return true;
        }
        // The details panel uses the second metadata line for every file type.
        if (column == _file_share_item_string_date || column == _string_id_metadata_line_2) {
            const char *date = browser->page.files[index].date;
            blam_text(*date ? date : "-", out->m_string, 1024);
            return true;
        }
        return c_gui_file_share_slots_datasource::get_text_value(index, column, out);
    }

    bool get_integer_value(long index, long column, long *value) override
    {
        if (column == _start_menu_string_bnet_pro_important) {
            *value = 0;
            return true;
        }
        return c_gui_file_share_slots_datasource::get_integer_value(index, column, value);
    }

private:
    blam_browser *browser;
};

class c_blam_grid : public c_gui_start_menu_hq_service_record_file_share
{
public:
    c_blam_grid() : c_gui_start_menu_hq_service_record_file_share(BLAM_FILES) {}

    void reload_assets() override
    {
        // Favourites has fixed category headings. Blam pages are in API order.
        m_core_definition.name = _start_menu_string_start_menu_file_share;
        c_gui_screen_widget::reload_assets();
        m_name = BLAM_FILES;
    }

    bool get_string_by_string_id(long key, c_static_wchar_string<1024> *out) override
    {
        if (key == _start_menu_string_download) {
            out->set(L"Select a file for download options. Change pages with the arrow tiles or X / Y.");
            return true;
        }
        return c_gui_screen_widget::get_string_by_string_id(key, out);
    }

    void initialize() override
    {
        browser = &browsers[get_any_responding_controller()];
        m_owner_xuid = 0;
        m_player_xuid = m_enumerator.m_owner_xuid = (unsigned __int64)-256;
        m_quota_used = NONE;
        m_content_available = true;
        m_content_busy = false;
        populate();
        c_gui_start_menu_hq_service_record_pane::initialize();
    }

    void initialize_datasource() override
    {
        c_gui_screen_widget::initialize_datasource();
        auto *slots = new(0, 0, _ui_allocation_marker_dummy) c_blam_slots(
            &m_enumerator, get_any_responding_controller(), browser);
        if (!slots) return;
        if (slots->initialize(_start_menu_string_slots)) {
            slots->update();
            add_datasource(slots);
        } else {
            slots->~c_blam_slots();
            user_interface_free(slots);
        }
    }

    void dispose() override
    {
        // Disposing the bitmaps waits for their decodes, so the pinned JPEGs are free to go.
        c_gui_screen_widget::dispose();
        for (auto &thumb : thumbs) {
            if (thumb.data) port_blam_thumb_release(thumb.data);
            thumb = {};
        }
    }

    // Screenshots have no map image: show the picture itself, letterboxed like Settings > Screenshots.
    void show_thumb(c_gui_custom_bitmap_widget *widget, const blam_file *file)
    {
        if (!widget) return;
        const unsigned long long want = file && file->type == 13 ? file->unique : 0;
        s_thumb *thumb = nullptr, *spare = nullptr;
        for (auto &entry : thumbs) {
            if (entry.widget == widget) { thumb = &entry; break; }
            if (!entry.widget && !spare) spare = &entry;
        }
        if (thumb && thumb->unique == want) return;
        if (thumb) {
            // A map image that took over has already reset the widget.
            if (thumb->data) {
                if (!widget->m_loaded_map_image[0]) widget->share_bitmap(widget);
                port_blam_thumb_release(thumb->data);
            }
            *thumb = {};
            spare = thumb;
        }
        const void *data;
        unsigned size;
        if (!want || !spare || port_blam_thumb_acquire(file, &data, &size) != 1) return;
        if (!gui_custom_bitmap_widget_load_bitmap_from_buffer(widget, false, (const char *)data, (long)size, 1)) {
            port_blam_thumb_release(data);
            data = nullptr;
        }
        // Keep the widget's own map-image loader from resetting the picture.
        widget->m_map_image[0] = widget->m_loaded_map_image[0] = 0;
        *spare = {widget, want, data};
    }

    void populate()
    {
        memset(m_enumerator.m_slots, 0, sizeof(m_enumerator.m_slots));
        unsigned count = browser->state > 0 ? browser->page.count : 0;
        for (unsigned i = 0; i < count; ++i) {
            auto &slot = m_enumerator.m_slots[i];
            const auto &file = browser->page.files[i];
            slot.state = 2;
            auto &md = slot.description.metadata;
            md.unique_id = file.unique;
            md.file_type = file.type <= 13 ? file.type : 0;
            md.size_in_bytes = file.size;
            md.map_id = file.map;
            md.game_engine_type = file.engine <= 10 ? file.engine : 0;
            md.length_seconds = file.seconds;
            md.campaign_id = md.campaign_difficulty = NONE;
            blam_text(file.name[0] ? file.name : "Untitled", md.name, 16);
            csnzprintf(md.author, sizeof(md.author), "%s", file.author);
            csnzprintf(md.description, sizeof(md.description), "%s", file.description);
        }
        next = previous = NONE;
        if (!count) {
            marker(count++, browser->state < 0 ? "Retry" : browser->state ? "No files" : "Loading...");
        } else {
            if (browser->number > 1) marker(previous = count++, "Previous Page");
            if (browser->number < browser->page.pages) marker(next = count++, "Next Page");
        }
        m_file_count = m_enumerator.m_visible_slots = m_enumerator.m_quota_slots = count;
    }

    void marker(long index, const char *name)
    {
        auto &slot = m_enumerator.m_slots[index];
        slot.state = 2;
        auto &md = slot.description.metadata;
        md.map_id = md.campaign_id = NONE;
        blam_text(name, md.name, 16);
        csnzprintf(md.description, sizeof(md.description), "%s", name);
    }

    void refresh()
    {
        populate();
        auto *list = get_child_list_widget(k_items);
        if (list && list->get_data()) {
            list->get_data()->update();
            transfer_focus_to_list(list, 0, false, false);
        }
    }

    void page(unsigned target)
    {
        browser->request(target);
        refresh();
    }

    bool handle_controller_input_message(const c_controller_input_message *message) override
    {
        if (message->get_event_type() == _event_type_button_press && browser->state > 0) {
            if (message->get_component() == _controller_component_button_x && previous != NONE) {
                page(browser->number - 1);
                return true;
            }
            if (message->get_component() == _controller_component_button_y && next != NONE) {
                page(browser->number + 1);
                return true;
            }
        }
        return c_start_menu_pane_screen_widget::handle_controller_input_message(message);
    }

    bool handle_list_item_chosen(const c_controller_input_message *, long name, c_gui_list_item_widget *item, c_gui_data *) override
    {
        if (name != k_items) return false;
        long index = item->get_element_handle();
        if (index < 0 || !browser->state) return true;
        if (browser->state < 0) page(browser->number);
        else if (index == next) page(browser->number + 1);
        else if (index == previous) page(browser->number - 1);
        else if ((unsigned)index < browser->page.count) {
            browser->selected = index;
            auto *menu = (c_start_menu_screen_widget *)get_parent_screen();
            if (menu) menu->load_pane(BLAM_ACTIONS, false, _screen_transition_custom0, -1, -1, m_translation, m_rotation);
        }
        return true;
    }

    void update(unsigned long time) override
    {
        if (!browser->state && !transitioning_out()) {
            browser->state = port_blam_poll(browser->generation, &browser->page);
            if (browser->state) refresh();
        }
        c_start_menu_pane_screen_widget::update(time);
        update_slots();
        update_empty();
        const long hidden[] = {_start_menu_string_need_live_account, _start_menu_string_need_hdd,
            _start_menu_string_need_hdd_and_live_account, _start_menu_string_failed, _start_menu_string_in_progress,
            _start_menu_string_owner, _start_menu_string_not_owner};
        for (long group : hidden) set_child_visible(_gui_group_widget, group, false);
        // Storage quota belongs to a player's File Share, not the archive.
        set_child_visible(_gui_bitmap_widget, _start_menu_string_progress, false);
        set_child_visible(_gui_bitmap_widget, _start_menu_string_progress_border, false);
        set_child_visible(_gui_text_widget, _start_menu_string_quota_remaining, false);
        auto *list = get_child_list_widget(k_items);
        // Page controls occupy ordinary selectable slots, but have no file icon.
        if (list) {
            for (auto *item = gui_widget_find_child_by_name(list, _gui_list_item_widget); item;
                 item = gui_widget_get_next_list_item(item, true)) {
                long index = item->get_element_handle();
                if (index < 0 || (browser->state > 0 && (unsigned)index < browser->page.count)) continue;
                gui_start_menu_hq_service_record_file_share_show_child(item, _gui_bitmap_widget, _start_menu_string_type, false);
                gui_start_menu_hq_service_record_file_share_show_child(item, _gui_bitmap_widget, _start_menu_string_map, false);
                gui_start_menu_hq_service_record_file_share_show_child(item, _gui_bitmap_widget, _start_menu_string_game_variant, false);
                auto *label = (c_gui_text_widget *)item->get_child_widget(_gui_text_widget, _start_menu_string_display_name);
                if (label && index < m_file_count) {
                    label->set_visible(true);
                    label->set_text(index == next ? L">>" : index == previous ? L"<<" :
                                    browser->state < 0 ? L"!" : L"...");
                }
            }
        }
        auto *info = get_child_widget(_gui_group_widget, _start_menu_string_file_info_block);
        const bool file_selected = list && browser->state > 0 &&
            (unsigned)list->get_focused_element_handle() < browser->page.count;
        if (info) info->set_visible(file_selected);
        if (info) {
            auto *preview = (c_gui_custom_bitmap_widget *)info->get_child_widget(_gui_bitmap_widget, _start_menu_string_game_variant);
            if (preview && file_selected && list->get_data())
                gui_start_menu_hq_service_record_file_share_set_map_image(preview, list->get_data(),
                    list->get_focused_element_handle(), 1);
            // The focused screenshot first, so it downloads ahead of the rest of the page.
            show_thumb(preview, file_selected ? &browser->page.files[list->get_focused_element_handle()] : nullptr);
        }
        if (list) {
            for (auto *item = gui_widget_find_child_by_name(list, _gui_list_item_widget); item;
                 item = gui_widget_get_next_list_item(item, true)) {
                long index = item->get_element_handle();
                show_thumb((c_gui_custom_bitmap_widget *)item->get_child_widget(_gui_bitmap_widget, _start_menu_string_game_variant),
                    index >= 0 && browser->state > 0 && (unsigned)index < browser->page.count ? &browser->page.files[index] : nullptr);
            }
        }
        if (auto *title = (c_gui_text_widget *)get_child_widget(_gui_text_widget, _string_id_title)) {
            char text[160];
            const char *label = browser->search[0] ? "Search Results" : categories[browser->category];
            if (browser->state > 0 && browser->page.count) {
                if (list && !file_selected && list->get_focused_element_handle() >= 0)
                    label = list->get_focused_element_handle() == next ? "Next Page" : "Previous Page";
                csnzprintf(text, sizeof(text), "%s   %u / %u", label, browser->number, browser->page.pages);
            }
            else csnzprintf(text, sizeof(text), "%s   %s", label, browser->state < 0 ? "Failed - Retry" :
                            browser->state ? "No files found" : "Loading...");
            wchar_t wide[160];
            blam_text(text, wide, 160);
            title->set_text(wide);
        }
    }
private:
    struct s_thumb
    {
        c_gui_custom_bitmap_widget *widget;
        unsigned long long unique;
        const void *data;
    };
    s_thumb thumbs[32] = {};
    blam_browser *browser = nullptr;
    long next = NONE, previous = NONE;
};
}

c_gui_screen_widget *port_allocate_blam_pane(long name)
{
    if (name == BLAM_FILES) return new(0, 0, _ui_allocation_marker_dummy) c_blam_grid();
    return new(0, 0, _ui_allocation_marker_dummy) c_blam_menu(name);
}
