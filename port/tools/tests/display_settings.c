// clang -O1 port/tools/tests/display_settings.c port/sdk/runtime/start_menu_settings.c port/sdk/input/kbm_bindings.c -o display_settings
#include "settings_fixture.h"
#include "../../sdk/include/port_start_menu_settings.h"
#include "../../sdk/include/port_binding_edit.h"
#include "../../sdk/include/port_display_settings.h"
#include "../../sdk/include/port_context_settings.h"
#include "../../sdk/xhv/xhv_voice.h"

static int brightness = 2, subtitles = 0;
PORT_MS_ABI int port_display_preference_get(int setting)
{
    if (setting == PORT_DISPLAY_BRIGHTNESS) return brightness;
    if (setting == PORT_DISPLAY_SUBTITLES) return subtitles;
    return -1;
}
PORT_MS_ABI void port_display_preference_set(int setting, int value)
{
    if (setting == PORT_DISPLAY_BRIGHTNESS) brightness = value;
    if (setting == PORT_DISPLAY_SUBTITLES) subtitles = value;
}
unsigned PORT_MS_ABI xhv_voice_devices(xhv_voice_device *out, unsigned capacity)
{
    (void)out; (void)capacity;
    return 0;
}
unsigned PORT_MS_ABI xhv_voice_refresh(void) { return 0; }

static int find_row(int setting)
{
    int count, index = -1;
    const port_settings_category *categories = port_settings_categories(&count);
    for (int c = 0; c < count; ++c)
        for (int i = 0; i < categories[c].row_count; ++i)
            if (categories[c].rows[i].setting == setting) {
                if (c != PORT_DISPLAY_CATEGORY || index != -1) return -1;
                index = i;
            }
    return index;
}

static int check_binding_edits(void)
{
    port_binding_edit edit, pending;
    port_kbm_bindings actual;
    const int side = PORT_KBM_MOUSE(k_port_mouse_4), right = PORT_KBM_MOUSE(k_port_mouse_right);
    const int w = k_port_key_w, s = k_port_key_s;
    writes = 0;
    CHECK(port_settings_plan_binding(&edit, 0, PORT_KBM_PAUSE, 0, side) == PORT_BIND_RESERVED);
    CHECK(port_settings_plan_binding(&edit, w, 0, 0, k_port_key_escape) == PORT_BIND_RESERVED);
    CHECK(port_settings_plan_binding(&edit, w, 0, 0, w) == PORT_BIND_UNCHANGED);

    // Discarding previews must not mutate live bindings or write the file.
    CHECK(port_settings_plan_binding(&pending, w, 0, 0, s) == PORT_BIND_REVIEW);
    CHECK(pending.after.codes[PORT_KBM_MOVE_FORWARD][0] == s && pending.after.codes[PORT_KBM_MOVE_BACK][0] == w);
    CHECK(port_settings_plan_binding(&edit, 0, PORT_KBM_JUMP, 0, side) == PORT_BIND_REVIEW);
    CHECK(edit.after.codes[PORT_KBM_JUMP][0] == side);
    CHECK(port_settings_plan_binding(&edit, 0, PORT_KBM_JUMP, 1, w) == PORT_BIND_REVIEW);
    CHECK(!edit.after.codes[PORT_KBM_MOVE_FORWARD][0]);
    CHECK(port_settings_plan_binding(&edit, PORT_KBM_WHEEL_UP, 0, 0, 0) == PORT_BIND_REVIEW);
    CHECK(edit.before.codes[PORT_KBM_SWITCH_WEAPON][1] == PORT_KBM_WHEEL);
    CHECK(!edit.after.codes[PORT_KBM_SWITCH_WEAPON][1]);
    port_config_kbm_bindings(&actual);
    CHECK(!memcmp(&actual, &pending.before, sizeof(actual)) && !writes);

    CHECK(port_settings_plan_binding(&edit, 0, PORT_KBM_JUMP, 1, side) == PORT_BIND_READY);
    CHECK(port_settings_apply_binding(&edit) == 1 && writes == 1);
    CHECK(!port_settings_apply_binding(&pending) && writes == 1);
    port_config_kbm_bindings(&actual);
    CHECK(actual.codes[PORT_KBM_JUMP][0] == k_port_key_space && actual.codes[PORT_KBM_JUMP][1] == side);
    CHECK(port_settings_plan_binding(&edit, right, 0, 0, k_port_key_k) == PORT_BIND_READY);
    CHECK(edit.after.codes[PORT_KBM_ZOOM][0] == k_port_key_k && edit.after.codes[PORT_KBM_FIRE_LEFT][0] == k_port_key_k);
    CHECK(port_settings_apply_binding(&edit) == 1 && writes == 2);
    CHECK(port_settings_plan_binding(&edit, w, 0, 0, s) == PORT_BIND_REVIEW);
    CHECK(port_settings_apply_binding(&edit) == 1 && writes == 3);
    port_config_kbm_bindings(&actual);
    CHECK(!memcmp(&actual, &edit.after, sizeof(actual)));
    port_config_apply_kbm_preset(PORT_KBM_PRESET_MODERN);
    return 0;
}

static int check_context_settings(void)
{
    int count, privacy = -1;
    const port_settings_category *categories = port_settings_categories(&count);
    for (int c = 0; c < count; ++c) {
        for (int r = 0; r < categories[c].row_count; ++r) {
            int setting = categories[c].rows[r].setting;
            CHECK(setting != PORT_SETTING_CONTROLLER_AIMING && setting != PORT_SETTING_VIBRATION);
            CHECK(setting != PORT_SETTING_COOP_4P && setting != PORT_SETTING_BOT_BACKFILL);
            if (setting == PORT_SETTING_BOT_TELEMETRY) {
                CHECK(privacy == -1 && r == 0 && !strcmp(categories[c].title, "Privacy"));
                privacy = c;
            }
        }
    }
    CHECK(privacy >= 0 && privacy < port_settings_listed_count());
    CHECK(port_settings_kbm_category() == port_settings_listed_count());
    port_settings_row row;
    CHECK(!port_context_read(PORT_CONTEXT_COUNT, &row) && !port_context_change(-1, 1));
    CHECK(port_context_read(PORT_CONTEXT_AIMING, &row) && !strcmp(row.detail, "Original"));
    CHECK(port_context_change(PORT_CONTEXT_AIMING, 1) && port_config_controller_aiming() == 1);
    CHECK(port_context_change(PORT_CONTEXT_VIBRATION, -1) && port_config_vibration() == 75);
    CHECK(!port_config_guide_shortcut());
    CHECK(port_context_change(PORT_CONTEXT_GUIDE_SHORTCUT, 1) && port_config_guide_shortcut());
    CHECK(port_context_read(PORT_CONTEXT_GUIDE_SHORTCUT, &row) && !strcmp(row.detail, "Back + Start"));
    CHECK(port_context_change(PORT_CONTEXT_COOP, 1) && !port_config_coop_4p());
    CHECK(port_context_change(PORT_CONTEXT_BACKFILL, 1) && port_config_bot_backfill() == 1);
    CHECK(port_context_change(PORT_CONTEXT_BACKFILL, 1) && port_config_bot_backfill() == 2);
    CHECK(port_context_read(PORT_CONTEXT_BACKFILL, &row) && !strcmp(row.detail, "Humans Only"));
    CHECK(port_settings_read(privacy, 0, 1, 0, 0, &row) && !strcmp(row.detail, "Match Summary"));
    unsigned epoch = port_config_bot_telemetry_epoch();
    CHECK(port_settings_change(privacy, 0, -1) && port_config_bot_telemetry() == 0);
    CHECK(port_config_bot_telemetry_epoch() == epoch + 1);
    CHECK(!port_config_set(PORT_SETTING_BOT_TELEMETRY, "off"));
    CHECK(port_config_bot_telemetry_epoch() == epoch + 1);
    CHECK(!port_config_diagnostics());
    CHECK(port_settings_read(privacy, 1, 1, 0, 0, &row) && !strcmp(row.detail, "Off"));
    CHECK(port_settings_change(privacy, 1, 1) && port_config_diagnostics() == 1);
    CHECK(port_settings_change(privacy, 1, 1) && port_config_diagnostics() == 2);
    CHECK(port_settings_change(privacy, 1, -1) && port_config_diagnostics() == 1);
    memset(&g_config, 0, sizeof(g_config));
    port_config_init();
    CHECK(port_config_controller_aiming() == 1 && port_config_vibration() == 75);
    CHECK(port_config_guide_shortcut());
    CHECK(!port_config_coop_4p() && port_config_bot_backfill() == 2 && port_config_bot_telemetry() == 0);
    port_settings_reset_defaults();
    CHECK(port_config_controller_aiming() == 0 && port_config_vibration() == 100);
    CHECK(!port_config_guide_shortcut());
    CHECK(port_config_coop_4p() && port_config_bot_backfill() == 0 && port_config_bot_telemetry() == 0);
    CHECK(port_config_diagnostics() == 1);
    memset(&g_config, 0, sizeof(g_config));
    launch_name = "HALO3_DIAGNOSTICS";
    launch_value = "share";
    port_config_init();
    CHECK(port_config_diagnostics() == 2);
    memset(&g_config, 0, sizeof(g_config));
    launch_name = "HALO3_BOT_TELEMETRY";
    launch_value = "full";
    port_config_init();
    CHECK(port_config_bot_telemetry() == 2);
    memset(&g_config, 0, sizeof(g_config));
    launch_name = "HALO3_BOT_BACKFILL";
    launch_value = "delay";
    port_config_init();
    CHECK(port_context_read(PORT_CONTEXT_BACKFILL, &row) && !row.enabled);
    CHECK(!port_context_change(PORT_CONTEXT_BACKFILL, 1) && port_config_bot_backfill() == 1);
#if defined(_WIN32)
    int network = -1, provider = -1;
    for (int c = 0; c < count; ++c)
        for (int r = 0; r < categories[c].row_count; ++r)
            if (categories[c].rows[r].setting == PORT_SETTING_HTTPS_PROVIDER) {
                CHECK(network == -1 && !strcmp(categories[c].title, "Network"));
                network = c;
                provider = r;
            }
    CHECK(network >= 0 && !port_config_use_openssl());
    CHECK(port_settings_read(network, provider, 0, 0, 0, &row) && !strcmp(row.detail, "Windows (Schannel)"));
    CHECK(port_settings_change(network, provider, 1));
    CHECK(port_config_restart_pending(PORT_SETTING_HTTPS_PROVIDER) && !port_config_use_openssl());
    launch_name = launch_value = NULL;
    memset(&g_config, 0, sizeof(g_config));
    port_config_init();
    CHECK(port_config_use_openssl() && !port_config_restart_pending(PORT_SETTING_HTTPS_PROVIDER));
    CHECK(port_settings_read(network, provider, 0, 0, 0, &row) && !strcmp(row.detail, "OpenSSL"));
    CHECK(port_settings_change(network, provider, -1) && port_config_use_openssl());
    memset(&g_config, 0, sizeof(g_config));
    port_config_init();
    CHECK(!port_config_use_openssl() && !port_config_restart_pending(PORT_SETTING_HTTPS_PROVIDER));
    launch_name = "HALO3_HTTPS_PROVIDER";
    launch_value = "openssl";
    memset(&g_config, 0, sizeof(g_config));
    port_config_init();
    CHECK(port_config_use_openssl() && !port_settings_change(network, provider, -1));
#endif
    return 0;
}

static int check_graphics_quality_settings(void)
{
    int count = 0, graphics = -1;
    const port_settings_category *categories = port_settings_categories(&count);
    for (int c = 0; c < count; ++c)
        if (!strcmp(categories[c].title, "Graphics"))
            graphics = c;
    CHECK(graphics >= 0);
    int r_shadow = -1, r_ao = -1, r_cas = -1, r_material = -1, r_reflections = -1;
    for (int r = 0; r < categories[graphics].row_count; ++r) {
        int s = categories[graphics].rows[r].setting;
        if (s == PORT_SETTING_SHADOW_QUALITY) r_shadow = r;
        if (s == PORT_SETTING_AMBIENT_OCCLUSION) r_ao = r;
        if (s == PORT_SETTING_MATERIAL_DETAIL) r_material = r;
        if (s == PORT_SETTING_SHARPENING) r_cas = r;
        if (s == PORT_SETTING_REFLECTIONS) r_reflections = r;
    }
    CHECK(r_shadow >= 0 && r_ao >= 0 && r_cas >= 0 && r_reflections >= 0);
    // Halo 3's own behaviour is the default of each
    CHECK(port_config_shadow_quality() == 0u);
    CHECK(port_config_ambient_occlusion() == 0u);
    CHECK(port_config_sharpening() == 0u);
    CHECK(port_config_reflections() == 0u);
    port_settings_row row;
    CHECK(port_settings_read(graphics, r_reflections, 0, 0, 0, &row) && !strcmp(row.detail, "Original"));
    CHECK(port_settings_change(graphics, r_reflections, 1) && port_config_reflections() == 512u);
    CHECK(port_settings_read(graphics, r_reflections, 0, 0, 0, &row) && !strcmp(row.detail, "High (512)"));
    CHECK(port_settings_change(graphics, r_reflections, 1) && port_config_reflections() == 1024u);
    CHECK(port_settings_read(graphics, r_reflections, 0, 0, 0, &row) && !strcmp(row.detail, "Ultra (1024)"));
    CHECK(port_settings_read(graphics, r_shadow, 0, 0, 0, &row) && !strcmp(row.detail, "Original"));
    CHECK(port_settings_change(graphics, r_shadow, 1) && port_config_shadow_quality() == 1u);
    CHECK(port_settings_read(graphics, r_shadow, 0, 0, 0, &row) && !strcmp(row.detail, "Soft"));
    CHECK(port_settings_read(graphics, r_ao, 0, 0, 0, &row) && !strcmp(row.detail, "Off (Original)"));
    CHECK(port_settings_change(graphics, r_ao, 1) && port_config_ambient_occlusion() == 1u);
    CHECK(port_settings_read(graphics, r_ao, 0, 0, 0, &row) && !strcmp(row.detail, "Medium"));
    CHECK(port_settings_change(graphics, r_ao, 1) && port_config_ambient_occlusion() == 2u);
    CHECK(port_settings_read(graphics, r_ao, 0, 0, 0, &row) && !strcmp(row.detail, "High"));
    CHECK(port_settings_read(graphics, r_cas, 0, 0, 0, &row) && !strcmp(row.detail, "Off (Original)"));
    CHECK(port_settings_change(graphics, r_cas, 1) && port_config_sharpening() == 1u);
    CHECK(port_settings_read(graphics, r_cas, 0, 0, 0, &row) && !strcmp(row.detail, "Low"));
    CHECK(port_settings_change(graphics, r_cas, 1) && port_config_sharpening() == 2u);
    CHECK(port_settings_read(graphics, r_cas, 0, 0, 0, &row) && !strcmp(row.detail, "Medium"));
    CHECK(port_settings_change(graphics, r_cas, 1) && port_config_sharpening() == 3u);
    CHECK(port_settings_read(graphics, r_cas, 0, 0, 0, &row) && !strcmp(row.detail, "High"));
    CHECK(r_material >= 0 && port_config_material_detail() == 0u);
    CHECK(port_settings_change(graphics, r_material, 1));
    CHECK(port_config_material_detail() == 0u);
    // read back from the saved halo3.ini
    memset(&g_config, 0, sizeof(g_config));
    port_config_init();
    CHECK(port_config_shadow_quality() == 1u);
    CHECK(port_config_ambient_occlusion() == 2u);
    CHECK(port_config_sharpening() == 3u);
    CHECK(port_config_reflections() == 1024u);
    CHECK(port_config_material_detail() == 1u);
    // Reset to Defaults is Halo 3's own behaviour again
    port_settings_reset_defaults();
    CHECK(port_config_shadow_quality() == 0u);
    CHECK(port_config_ambient_occlusion() == 0u);
    CHECK(port_config_sharpening() == 0u);
    CHECK(port_config_reflections() == 0u);
    return 0;
}

int main(void)
{
    copy_string(ini, sizeof(ini), "[display]\nresolution = native\nres_scale = 2\n");
    port_config_init();
    const int display = PORT_DISPLAY_CATEGORY;
    port_settings_prepare(display);
    const int light = find_row(PORT_DISPLAY_BRIGHTNESS), subs = find_row(PORT_DISPLAY_SUBTITLES);
    const int resolution = find_row(PORT_SETTING_RESOLUTION), scale = find_row(PORT_SETTING_RES_SCALE);
    CHECK(light >= 0 && subs >= 0 && resolution >= 0 && scale == resolution + 1);
    port_settings_row row;
    writes = 0;
    CHECK(port_settings_read(display, light, 0, 0, 0, &row) && !strcmp(row.detail, "Default"));
    CHECK(port_settings_read(display, subs, 0, 0, 0, &row) && !strcmp(row.detail, "Auto"));
    for (int i = 0; i < 6; ++i) {
        CHECK(port_settings_change(display, light, 1));
        CHECK(brightness == (3 + i) % 5);
        CHECK(port_settings_change(display, subs, -1));
        CHECK(subtitles == 2 - i % 3);
    }
    CHECK(port_settings_change(display, subs, 1));
    CHECK(port_settings_read(display, subs, 0, 0, 0, &row) && !strcmp(row.detail, "On"));
    CHECK(writes == 0);
    const int motion = find_row(PORT_SETTING_MULTIPLAYER_MOTION);
    CHECK(motion >= 0 && port_config_live(PORT_SETTING_MULTIPLAYER_MOTION));
    CHECK(!port_config_current_multiplayer_motion());
    CHECK(port_settings_read(display, motion, 0, 0, 0, &row) && !strcmp(row.detail, "Smooth"));
    CHECK(port_settings_change(display, motion, 1) && port_config_current_multiplayer_motion());
    CHECK(port_settings_read(display, motion, 0, 0, 0, &row) && !strcmp(row.detail, "Current Tick"));
    CHECK(port_settings_change(display, motion, -1) && !port_config_current_multiplayer_motion());
    CHECK(port_settings_change(display, motion, 1) && port_config_current_multiplayer_motion());
    CHECK(port_settings_read(display, scale, 0, 0, 0, &row) && row.enabled && !strcmp(row.detail, "2x"));
    CHECK(port_config_set(PORT_SETTING_RESOLUTION, "1920x1080") > 0);
    CHECK(port_settings_read(display, scale, 0, 0, 0, &row) && !row.enabled && strstr(row.hint, "Original"));
    CHECK(!port_settings_change(display, scale, 1));
    CHECK(port_config_set(PORT_SETTING_RESOLUTION, "native") > 0);
    CHECK(port_settings_read(display, scale, 0, 0, 0, &row) && row.enabled && !strcmp(row.detail, "2x"));
    port_settings_reset_defaults();
    CHECK(brightness == 3 && subtitles == 1);
    CHECK(!port_config_current_multiplayer_motion());
    CHECK(port_settings_read(display, scale, 0, 0, 0, &row) && !strcmp(row.detail, "1x (Original)"));
    CHECK(!check_graphics_quality_settings());
    CHECK(!check_binding_edits());
    return check_context_settings();
}
