// Exercise the live setting and INI writer without touching a user's file.
// clang port/tools/tests/custom_bot_count.c port/sdk/input/kbm_bindings.c -o custom_bot_count.exe
#include "settings_fixture.h"

int main(void)
{
    copy_string(ini, sizeof(ini), "[network]\ncustom_bots = 7\n");
    port_config_init();
    CHECK(!port_config_custom_bots_locked() && port_config_custom_bots() == 7);
    writes = 0;
    for (int i = 0; i <= 15; ++i) {
        port_config_set_custom_bots(i);
        CHECK(port_config_custom_bots() == i);
        char line[32];
        snprintf(line, sizeof(line), "custom_bots = %d\n", i);
        CHECK(strstr(ini, line));
    }
    port_config_set_custom_bots(15);
    port_config_set_custom_bots(16);
    port_config_set_custom_bots(-1);
    CHECK(port_config_custom_bots() == 15 && writes == 16);
    memset(&g_config, 0, sizeof(g_config));
    launch_name = "HALO3_CUSTOM_BOTS";
    launch_value = "4";
    port_config_init();
    CHECK(port_config_custom_bots_locked());
    port_config_set_custom_bots(6);
    CHECK(port_config_custom_bots() == 4 && writes == 16);
    memset(&g_config, 0, sizeof(g_config));
    launch_value = 0;
    port_config_init();
    CHECK(!port_config_custom_bots_locked() && port_config_custom_bots() == 15);
    return 0;
}
