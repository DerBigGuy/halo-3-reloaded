// Exercise the live setting and INI writer without touching a user's file.
// clang port/tools/tests/custom_bot_count.c port/sdk/input/kbm_bindings.c -o custom_bot_count.exe
#include "settings_fixture.h"
#include "../../sdk/online/campaign_bot_count.h"
#include "../../sdk/online/campaign_bot_skill.h"

int main(void)
{
    copy_string(ini, sizeof(ini), "[network]\ncustom_bots = 7\n");
    port_config_init();
    CHECK(!port_config_custom_bots_locked() && port_config_custom_bots() == 7);
    CHECK(port_config_campaign_bots() == 0);
    CHECK(port_config_set(PORT_SETTING_CAMPAIGN_BOTS, "3") > 0);
    CHECK(port_config_campaign_bots() == 3 && port_config_custom_bots() == 7);
    CHECK(port_config_set(PORT_SETTING_CAMPAIGN_BOTS, "4") <= 0);
    CHECK(port_config_campaign_bots() == 3);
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
    CHECK(port_config_campaign_bots() == 3);
    memset(&g_config, 0, sizeof(g_config));
    launch_name = "HALO3_CAMPAIGN_BOTS";
    launch_value = "1";
    port_config_init();
    CHECK(port_config_locked(PORT_SETTING_CAMPAIGN_BOTS));
    CHECK(port_config_campaign_bots() == 1 && port_config_custom_bots() == 15);
    CHECK(campaign_bot_count(3, 1, 1, 1, 0) == 3);
    CHECK(campaign_bot_count(3, 1, 1, 1, 1) == 2);
    CHECK(campaign_bot_count(3, 2, 1, 1, 1) == 1);
    CHECK(campaign_bot_count(3, 3, 2, 1, 1) == 0);
    CHECK(campaign_bot_count(3, 1, 1, 0, 0) == 1);
    CHECK(campaign_bot_count(3, 1, 2, 0, 0) == 0);
    CHECK(campaign_bot_count(3, 0, 0, 1, 0) == 0);
    CHECK(campaign_bot_count(1, 1, 1, 1, 0) == 1);
    CHECK(campaign_bot_count(0, 1, 1, 1, 0) == 0);
    CHECK(campaign_bot_tier(-1) == 1 && campaign_bot_tier(4) == 1);
    for (int level = 0; level < 4; ++level) {
        CHECK(campaign_bot_tier(level) == level);
        if (level == 0)
            continue;
        CHECK(k_bot_skill[level].react_ms < k_bot_skill[level - 1].react_ms);
        CHECK(k_bot_skill[level].aim_gain > k_bot_skill[level - 1].aim_gain);
        CHECK(k_bot_skill[level].aim_turn_rate > k_bot_skill[level - 1].aim_turn_rate);
        CHECK(k_bot_skill[level].lead_accuracy > k_bot_skill[level - 1].lead_accuracy);
        CHECK(k_bot_hand[level].steady < k_bot_hand[level - 1].steady);
        CHECK(k_bot_hand[level].track < k_bot_hand[level - 1].track);
        CHECK(k_bot_hand[level].track_delay <= k_bot_hand[level - 1].track_delay);
    }
    return 0;
}
