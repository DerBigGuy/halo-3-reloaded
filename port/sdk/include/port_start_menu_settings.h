#pragma once
#include "../runtime/port_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

// Private string IDs resolved only by the Start Menu Settings screen.
#define PORT_SETTINGS_TITLE_ID 0x70000000
#define PORT_SETTINGS_HINT_ID  0x71000000
#define PORT_SETTINGS_RESET_LABEL "Reset PC Defaults"
#define PORT_SETTINGS_RESET_HINT "Restore PC options to their defaults. Keyboard & Mouse, in Game Controls, has its own reset."

#define PORT_SETTING_VALUES 12

typedef struct {
    int setting;   // port_setting
    const char *label;
    const char *about;  // the hint: what it does
    const char *values[PORT_SETTING_VALUES + 1]; // as halo3.ini has them; 0 ends
    const char *names[PORT_SETTING_VALUES];
} port_setting_descriptor;

typedef struct {
    const char *title, *hint;
    const port_setting_descriptor *rows;
    int row_count, has_bindings; // a binding per port_kbm_action follows the settings on this card
} port_settings_category;

// Returns immutable, process-lifetime descriptors in menu order and writes their number to count.
PORT_MS_ABI const port_settings_category *port_settings_categories(int *count);

#define PORT_SETTINGS_PANE_ID 0x72000000
enum { PORT_SETTINGS_KIND_COLUMN = 0x73000000, PORT_SETTINGS_ARG_COLUMN, PORT_SETTINGS_ENABLED_COLUMN };
enum { PORT_ROW_SETTING, PORT_ROW_BINDING, PORT_ROW_RESET };
typedef struct {
    int id, arg, enabled;
    char text[64], detail[96], hint[256];
} port_settings_row;

PORT_MS_ABI int port_settings_is_pane(int name);
PORT_MS_ABI int port_settings_row_count(int category);
PORT_MS_ABI void port_settings_prepare(int category);
PORT_MS_ABI int port_settings_read(int category, int index, int focused, int slot, int capturing, port_settings_row *row);
PORT_MS_ABI int port_settings_change(int category, int index, int step);
PORT_MS_ABI void port_settings_listen(int owner);
PORT_MS_ABI void port_settings_cancel(int owner);
PORT_MS_ABI int port_settings_take_key(int owner);
PORT_MS_ABI int port_settings_listening(int owner);
PORT_MS_ABI void port_settings_reset_defaults(void);

// Game Controls' two views: Halo 3's own Controller page and the Keyboard & Mouse page (this card, which the Settings
// list leaves out: the categories before it are the ones listed, and the Reset row keeps the id after the last).
PORT_MS_ABI int port_settings_kbm_category(void);
PORT_MS_ABI int port_settings_listed_count(void);
// The keyboard map's view of the bindings (port/sdk/input/kbm_bindings.h codes): every action's two inputs
// (`out`: PORT_SETTINGS_ACTIONS x 2), an input's and an action's names, and whether an action is fixed (Pause).
#define PORT_SETTINGS_ACTIONS 26
PORT_MS_ABI void port_settings_binding_codes(unsigned char *out);
PORT_MS_ABI const char *port_settings_code_label(int code);
PORT_MS_ABI const char *port_settings_action_label(int action);
PORT_MS_ABI int port_settings_action_fixed(int action);
// Two codes name the same input (equal, or the wheel and one of its directions).
PORT_MS_ABI int port_settings_codes_overlap(int a, int b);

#ifdef __cplusplus
}
#endif
