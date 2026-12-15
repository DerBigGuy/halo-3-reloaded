#ifndef INTERFACE_PC_CONTEXT_SETTINGS_H
#define INTERFACE_PC_CONTEXT_SETTINGS_H

#include "port_context_settings.h"
#include "interface/c_gui_list_widget.h"
#include "interface/c_gui_screen_widget.h"
#include "interface/gui_data.h"
#include "interface/gui_screens/start_menu/start_menu_string_ids.h"
#include "interface/user_interface_memory.h"
#include "text/ascii_wchar_conversion.h"
#include "text/unicode.h"
#include "tag_files/string_ids.h"

namespace pc_context_settings
{
    // Each option has a label and a range of IDs for live values. Text widgets
    // cache the last string ID, so a change must also change the ID.
    enum { data_id = 0x73010000, first_id = 0x73010100, stride = 32,
           option_column = 0x73010200 };

    inline bool resolve(long id, c_static_wchar_string<1024> *text)
    {
        if (id < first_id || id >= first_id + stride * PORT_CONTEXT_COUNT)
            return false;
        int option = (id - first_id) / stride;
        port_settings_row row;
        if (!port_context_read(option, &row))
            return false;
        bool lobby = option == PORT_CONTEXT_COOP || option == PORT_CONTEXT_BACKFILL;
        bool label = (id - first_id) % stride == 0;
        ascii_string_to_wchar_string(lobby || label ? row.text : row.detail, text->m_string, 1024, 0);
        if (lobby)
        {
            wchar_t detail[96];
            ascii_string_to_wchar_string(row.detail, detail, NUMBEROF(detail), 0);
            text->append(L": ");
            text->append(detail);
        }
        if (!row.enabled && (lobby || !label))
            text->append(L" (Locked)");
        return true;
    }

    // Keep the original datasource alive and let it answer all retail rows,
    // including the profile-dependent controller values and submenu targets.
    class c_rows : public c_gui_ordered_data
    {
    public:
        c_rows(c_gui_data *source, long position, int option) :
            m_source(source), m_position(position), m_option(option),
            m_added(option == PORT_CONTEXT_AIMING ? PORT_CONTEXT_GUIDE_SHORTCUT - PORT_CONTEXT_AIMING + 1 : 1) {}

        long get_current_item_count_internal() { return m_source->get_current_item_count() + m_added; }
        void get_column_names(long *columns, long *count) { m_source->get_column_names(columns, count); }
        bool get_element(long h, void *out, long size)
        {
            return !inserted(h) && m_source->get_element(original(h), out, size);
        }
        bool get_integer_value(long h, long key, long *value)
        {
            if (!inserted(h))
                return m_source->get_integer_value(original(h), key, value);
            if (key != option_column) return false;
            *value = m_option + h - m_position;
            return true;
        }
        bool get_text_value(long h, long key, c_static_wchar_string<1024> *text)
        {
            return !inserted(h) && m_source->get_text_value(original(h), key, text);
        }
        bool get_invoked_control(long h, long *control)
        {
            return !inserted(h) && m_source->get_invoked_control(original(h), control);
        }
        bool get_string_id_value(long h, long key, long *value)
        {
            if (!inserted(h))
                return m_source->get_string_id_value(original(h), key, value);
            const int option = m_option + h - m_position;
            const long id = first_id + option * stride;
            // The controller page draws two columns. Lobbies use a single label.
            if (key == _string_id_name || key == _start_menu_string_display_name)
            {
                if (m_added > 1) { *value = id; return true; }
            }
            else if (key != _string_id_value)
                return false;
            port_settings_row row;
            if (!port_context_read(option, &row)) return false;
            *value = id + 2 + row.arg;
            return true;
        }
    private:
        bool inserted(long h) const { return h >= m_position && h < m_position + m_added; }
        long original(long h) const { return h < m_position ? h : h - m_added; }
        c_gui_data *m_source;
        long m_position;
        int m_option, m_added;
    };

    inline void install(c_gui_screen_widget *screen, c_gui_list_widget *list, int option, long before = NONE)
    {
        if (!list || screen->m_datasource_count >= NUMBEROF(screen->m_datasource)) return;
        c_gui_data *source = list->get_data();
        if (!source || source->get_name() == data_id) return;
        long position = source->get_current_item_count();
        if (before != NONE)
        {
            long h = source->get_first_element_handle();
            while (h != NONE)
            {
                long name;
                if (source->get_string_id_value(h, _string_id_name, &name) && name == before) break;
                h = source->get_next_element_handle(h);
            }
            if (h == NONE) return;
            position = h;
        }
        void *storage = user_interface_malloc_tracked(sizeof(c_rows), 0, 0);
        if (!storage) return;
        c_rows *rows = new (storage) c_rows(source, position, option);
        rows->initialize(data_id);
        screen->add_datasource(rows);
        list->m_datasource_name = data_id;
    }

    inline bool change(c_gui_data *data, long handle, int step, bool allowed = true)
    {
        long option;
        if (!data || data->get_name() != data_id || !data->get_integer_value(handle, option_column, &option))
            return false;
        if (allowed) port_context_change(option, step);
        return true;
    }
}
#endif
