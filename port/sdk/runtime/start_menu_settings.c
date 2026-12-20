#include "../include/port_start_menu_settings.h"
#include "../include/port_binding_edit.h"
#include "../include/port_display_settings.h"
#include "../include/port_context_settings.h"
#include "../input/port_input.h"
#include "../xhv/xhv_voice.h"
#include "port_config.h"
#include "config_host.h"
#include "menu_text.h"
#include "port_runtime.h"

static xhv_voice_device g_mic_devices[XHV_VOICE_MAX_DEVICES];
static unsigned g_mic_device_count;

// The Resolution row (k_display_rows[k_resolution_row]) lists presets of the shape Aspect Ratio picks (from Summer's
// halo-3 port, v0.10.0): refresh_resolutions fills it when the Display card opens and when Aspect Ratio changes.
enum { k_resolution_row = 2 };
static port_setting_descriptor k_display_rows[] = {
    { PORT_SETTING_WINDOW_MODE, "Window Mode", "Windowed, borderless (no frame, over the work area) or fullscreen.",
      { "windowed", "borderless", "fullscreen" }, { "Windowed", "Borderless", "Fullscreen" } },
    { PORT_SETTING_ASPECT_RATIO, "Aspect Ratio", "The shape of the Resolution presets: Auto matches your display, or choose 16:9, 16:10 or 21:9 ultrawide.",
      { "auto", "16:9", "16:10", "21:9" }, { "Auto (Display)", "16:9", "16:10", "21:9 (Ultrawide)" } },
    { PORT_SETTING_RESOLUTION, "Resolution", "Choose Original to use Resolution Scale. Wider resolutions expand the view while menus and the HUD stay at 16:9.",
      { "native" }, { "Original (1152x640)" } },
    { PORT_SETTING_RES_SCALE, "Resolution Scale", "Multiplies the original 1152x640 render size. Higher values improve detail and use more GPU memory.",
      { "1", "2", "3" }, { "1x (Original)", "2x", "3x" } },
    { PORT_SETTING_FPS_CAP, "FPS Cap", "Limits the frame rate. At 30 FPS, frame interpolation is always off.",
      { "30", "60", "120", "144", "240", "0" }, { "30", "60", "120", "144", "240", "Uncapped" } },
    { PORT_SETTING_MULTIPLAYER_MOTION, "Multiplayer Motion",
      "Above 30 FPS, Current Tick shows the latest positions in live multiplayer. Movement looks less smooth.",
      { "smooth", "current" }, { "Smooth", "Current Tick" } },
    { PORT_SETTING_FRAME_INTERPOLATION, "Frame Interpolation", "Smooths movement above 30 FPS. Turn off to see movement at 30 Hz while keeping your FPS cap.",
      { "0", "1" }, { "Off", "On" } },
    { PORT_SETTING_VSYNC, "VSync", "Auto syncs only at 30 FPS. On Windows, select On and match FPS Cap to your display's refresh rate.",
      { "auto", "1", "0" }, { "Auto", "On", "Off" } },
    { PORT_DISPLAY_BRIGHTNESS, "Brightness", "Adjust how light or dark the picture looks.",
      { "0", "1", "2", "3", "4" }, { "Darkest", "Darker", "Default", "Brighter", "Brightest" } },
    { PORT_DISPLAY_SUBTITLES, "Subtitles", "Auto shows subtitles when the cinematic audio and game languages differ.",
      { "0", "1", "2" }, { "Auto", "On", "Off" } },
};

static const port_setting_descriptor k_graphics_rows[] = {
    { PORT_SETTING_DRAW_DISTANCE, "Draw Distance", "Extends object and decorator visibility and keeps higher object detail farther away.",
      { "1", "2", "4" }, { "Original", "High (2x)", "Ultra (4x)" } },
    { PORT_SETTING_ANISOTROPY, "Anisotropic Filtering", "Sharpens textures viewed at oblique angles.",
      { "0", "4", "8", "16" }, { "Original", "4x", "8x", "16x" } },
    { PORT_SETTING_ANTIALIASING, "Anti-Aliasing", "Smooths jagged 3D edges before the HUD and text are drawn.",
      { "off", "fxaa", "smaa" }, { "Off (Original)", "FXAA", "SMAA" } },
    { PORT_SETTING_SHARPENING, "Image Sharpening", "Sharpens the 3D picture. The HUD and text are left as they are.",
      { "off", "low", "medium", "high" }, { "Off (Original)", "Low", "Medium", "High" } },
    { PORT_SETTING_MATERIAL_DETAIL, "Material Detail", "Deeper bumps and grooves on surfaces up close. Restart to apply.",
      { "original", "enhanced" }, { "Original", "Enhanced" } },
    { PORT_SETTING_SHADOW_RES, "Shadow Resolution", "Increases dynamic shadow map resolution.",
      { "512", "1024", "2048" }, { "Original (512)", "High (1024)", "Ultra (2048)" } },
    { PORT_SETTING_SHADOW_QUALITY, "Shadow Quality", "Smooth shadow edges that soften with distance. Shadows reach further out.",
      { "original", "soft" }, { "Original", "Soft" } },
    { PORT_SETTING_AMBIENT_OCCLUSION, "Ambient Occlusion", "Shades corners and where objects meet the ground.",
      { "off", "medium", "high" }, { "Off (Original)", "Medium", "High" } },
    { PORT_SETTING_REFLECTIONS, "Reflections", "Sharper reflections in metal and glass. Needs Vulkan. Restart after turning it on.",
      { "original", "512", "1024" }, { "Original", "High (512)", "Ultra (1024)" } },
    { PORT_SETTING_SPLITSCREEN_QUALITY, "Split-Screen Quality", "Keeps full single-player graphics detail in split-screen instead of console reductions.",
      { "0", "1" }, { "Original", "Full" } },
};

// Field of View has no list: it steps a degree at a time (field_of_view_step).
static const port_setting_descriptor k_gameplay_rows[] = {
    { PORT_SETTING_FIELD_OF_VIEW, "Field of View",
      "How wide the view is, in degrees: 70 (Halo 3's own) to 90. The weapon in hand widens with it.",
      { 0 }, { 0 } },
    { PORT_SETTING_NATIVE_STREAMING, "Native Streaming",
      "Use native map and sound reads. Turn off to use the compatibility reader.",
      { "0", "1" }, { "Off", "On" } },
    { PORT_SETTING_CROSSHAIR_POSITION, "Crosshair Position",
      "Lowered: Halo 3's own reticle below center. Centered: moves the first-person reticle and aim to the middle of the screen.",
      { "lowered", "centered" }, { "Lowered (Original)", "Centered" } },
    { PORT_SETTING_EXTENDED_COLORS, "Extended Colors",
      "Add Jet Black, Black and Zombie to Appearance > Colors.",
      { "0", "1" }, { "Off", "On" } },
    { PORT_SETTING_SPLITSCREEN_SYMMETRIC_HUD, "Split-Screen HUD Margins", "Symmetric gives each player equal margins. Retail TV uses the outer edges of the display.",
      { "0", "1" }, { "Retail TV", "Symmetric" } },
    { PORT_SETTING_CAMPAIGN_BOTS, "Campaign Bots",
      "Bots match the mission difficulty. Halo 3 Online and System Link keep one slot open for a player. Changes apply in the lobby.",
      { "0", "1", "2", "3" }, { "Off", "1", "2", "3" } },
};

static const port_setting_descriptor k_context_rows[PORT_CONTEXT_COUNT] = {
    [PORT_CONTEXT_AIMING] = { PORT_SETTING_CONTROLLER_AIMING, "Controller Aiming",
      "Modern reduces the dead zone and smooths diagonal movement and turning. Both modes use the same aim assist.",
      { "original", "modern" }, { "Original", "Modern" } },
    [PORT_CONTEXT_VIBRATION] = { PORT_SETTING_VIBRATION, "Controller Vibration", "Adjust rumble strength for all controllers.",
      { "0", "25", "50", "75", "100" }, { "Off", "25%", "50%", "75%", "100%" } },
    [PORT_CONTEXT_GUIDE_SHORTCUT] = { PORT_SETTING_GUIDE_SHORTCUT, "Guide Shortcut",
      "Hold Back and press Start to open the Guide when Steam or the system uses the Guide button.",
      { "0", "1" }, { "Off", "Back + Start" } },
    [PORT_CONTEXT_COOP] = { PORT_SETTING_COOP_4P, "4-Player Campaign Co-op", "Allow up to four players in local and System Link campaign co-op.",
      { "0", "1" }, { "Off", "On" } },
    [PORT_CONTEXT_BACKFILL] = { PORT_SETTING_BOT_BACKFILL, "Bot Backfill",
      "Fill empty slots after a short search, wait 45 seconds for people first, or play with humans only.",
      { "normal", "delay", "off" }, { "Normal", "Delay 45s", "Humans Only" } },
};

// The volumes have no list: they step ten percent at a time (volume_step).
static const port_setting_descriptor k_audio_rows[] = {
    { PORT_SETTING_AUDIO_CHANNELS, "Speakers",
      "Stereo, or 5.1 Surround: sound from the center, subwoofer and rear speakers too, as Halo 3 mixed it on the Xbox 360.",
      { "2", "6" }, { "Stereo", "5.1 Surround" } },
    { PORT_SETTING_VOLUME_MASTER, "Master Volume", "All of the game's sound. The volumes below are parts of it.",
      { 0 }, { 0 } },
    { PORT_SETTING_VOLUME_MUSIC, "Music", "The soundtrack.", { 0 }, { 0 } },
    { PORT_SETTING_VOLUME_DIALOGUE, "Dialogue", "Characters' voices, Cortana, cutscenes and the multiplayer announcer.",
      { 0 }, { 0 } },
    { PORT_SETTING_VOLUME_EFFECTS, "Sound Effects", "Weapons, explosions, vehicles, footsteps and ambience.",
      { 0 }, { 0 } },
    { PORT_SETTING_VOLUME_INTERFACE, "Menu Sounds", "The sounds of the menus.", { 0 }, { 0 } },
    { PORT_SETTING_VOLUME_VOICE_CHAT, "Voice Chat", "Other players' voices in voice chat.", { 0 }, { 0 } },
    { PORT_SETTING_MIC_DEVICE, "Microphone", "Voice chat input device for multiplayer and co-op.",
      { "off", "default" }, { "Off", "System Default" } },
    { PORT_SETTING_BOT_VOICE_FEEDBACK, "Voice Command Feedback",
      "Show the words recognized by Bot Voice Commands on your HUD before the bots reply.",
      { "0", "1" }, { "Off", "On" } },
    { PORT_SETTING_BOT_VOICE, "Bot Voice Commands",
      "Say \"follow me\", \"get on the gun\", \"let me drive\" or \"hold there\" to steer your team's bots in games you host. Needs the microphone and a speech model.",
      { "0", "1" }, { "Off", "On" } },
};

static const port_setting_descriptor k_network_rows[] = {
    { PORT_SETTING_LAN, "System Link (LAN)", "System Link games with other PCs on this network.",
      { "1", "0" }, { "On", "Off" } },
    { PORT_SETTING_UPNP, "Automatic Port Forwarding",
      "Asks your router (UPnP / NAT-PMP) to open the game's UDP port so other players connect to you directly.",
      { "1", "0" }, { "On", "Off" } },
    { PORT_SETTING_LOBBY_FRIENDS, "Friends in Lobbies",
      "Lists your friends online under the players in a lobby, with what they are doing and an Invite.",
      { "0", "1" }, { "Off", "On" } },
    { PORT_SETTING_CAMPAIGN_LEADER, "Prefer Party Leader as Host",
      "When this PC selects a campaign host, favour the party leader if they tie for the best network score.",
      { "0", "1" }, { "Off", "On" } },
    { PORT_SETTING_CAMPAIGN_PREDICTED, "Campaign Netcode (Beta)",
      "Predicted: in campaign co-op you host, each player's moves and shots happen at once, as in multiplayer. For testing. Every player needs a build with it, or the game stays Lockstep.",
      { "0", "1" }, { "Lockstep (Original)", "Predicted" } },
    { PORT_SETTING_MODDED_MAPS, "Modded Maps",
      "Load unsigned maps from trusted sources. Disables Halo 3 Online and System Link until turned off and restarted.",
      { "0", "1" }, { "Off", "On" } },
#if defined(_WIN32)
    { PORT_SETTING_HTTPS_PROVIDER, "HTTPS Provider (Beta)",
      "Halo 3 Online uses Windows Schannel by default. If sign-in fails, try OpenSSL and restart the game.",
      { "schannel", "openssl" }, { "Windows (Schannel)", "OpenSSL" } },
#endif
};

// The Keyboard & Mouse page's settings ([input]): what the mouse does, the crouch key's mode and the preset the
// bindings start from. The mouse decimal rows have no list: they step by tenths (decimal_setting_step).
static const port_setting_descriptor k_kbm_rows[] = {
    { PORT_SETTING_KBM_PRESET, "Preset",
      "Modern, or Classic (grenade on the right mouse button, zoom on the middle). Sets every binding.",
      { "modern", "classic" }, { "Modern", "Classic" } },
    { PORT_SETTING_MOUSE_SENSITIVITY, "Mouse Sensitivity",
      "How far the view turns as the mouse moves: 0.1 to 10.0 (1.0 is 0.022 degrees a count).",
      { 0 }, { 0 } },
    { PORT_SETTING_MOUSE_ACCELERATION, "Mouse Acceleration",
      "Scales mouse look speed up with faster movement: Off (0.0) to 2.0.",
      { 0 }, { 0 } },
    { PORT_SETTING_MOUSE_ZOOM_SENSITIVITY, "Zoom Sensitivity",
      "Look speed while zoomed or scoped: 0.1x to 3.0x (1.0x: unchanged).",
      { 0 }, { 0 } },
    { PORT_SETTING_MOUSE_VEHICLE_SENSITIVITY, "Vehicle Sensitivity",
      "Look speed in a vehicle seat: 0.1x to 3.0x (1.0x: unchanged).",
      { 0 }, { 0 } },
    { PORT_SETTING_RAW_MOUSE, "Raw Mouse",
      "On: the view follows the mouse exactly. Off: the mouse moves a right stick.",
      { "1", "0" }, { "On", "Off" } },
    { PORT_SETTING_INVERT_MOUSE_Y, "Invert Mouse Y",
      "On: moving the mouse forward looks down. A controller keeps its own setting.", { "0", "1" },
      { "Off", "On" } },
    { PORT_SETTING_CROUCH_HOLD, "Crouch Mode",
      "Hold: crouch while the key is down. Toggle: a press crouches, the next (or a jump) stands.",
      { "1", "0" }, { "Hold", "Toggle" } },
    { PORT_SETTING_DUAL_WIELD_BY_HAND, "Dual Wield Buttons",
      "By Hand: left click fires the left weapon, right click the right one (as on MCC). Triggers: left click fires the right weapon, as the right trigger does.",
      { "0", "1" }, { "Triggers", "By Hand" } },
};
static const port_setting_descriptor k_privacy_rows[] = {
    { PORT_SETTING_BOT_TELEMETRY, "Bot Training Telemetry",
      "Match Summary (default) shares gameplay and bot stats linked by player hash for bot research. Off sends nothing. Full Recording adds playback, route graphs, bot decisions, shot, input, timing, audio underrun and connection diagnostics.",
      { "off", "summary", "full" }, { "Off", "Match Summary", "Full Recording" } },
    { PORT_SETTING_DIAGNOSTICS, "Game Diagnostics",
      "Numeric crashes, hardware, timing, network and gameplay events. Local stays on this PC. Share sends reports online and can match a shared Full Recording. Restart to enable.",
      { "off", "local", "share" }, { "Off", "Local", "Share" } },
};

#define ROW_COUNT(rows) (int)(sizeof(rows) / sizeof((rows)[0]))
static const port_settings_category k_categories[] = {
    [PORT_DISPLAY_CATEGORY] = { "Display", "Window mode, resolution, frame rate, brightness and subtitles.", k_display_rows, ROW_COUNT(k_display_rows), 0 },
    { "Graphics", "Image quality, draw distance and split-screen detail.", k_graphics_rows, ROW_COUNT(k_graphics_rows), 0 },
    { "Gameplay / HUD", "Field of view, crosshair position, extended colors and split-screen HUD margins.", k_gameplay_rows, ROW_COUNT(k_gameplay_rows), 0 },
    { "Audio", "Stereo or 5.1 speakers, the volume of music, dialogue, sound effects, menus and voice chat, the microphone and bot voice commands.", k_audio_rows, ROW_COUNT(k_audio_rows), 0 },
    { "Network", "System Link, port forwarding, lobby friends, campaign netcode and modded maps.", k_network_rows, ROW_COUNT(k_network_rows), 0 },
    { "Privacy", "Choose what to record or share for bot training and game diagnostics.", k_privacy_rows, ROW_COUNT(k_privacy_rows), 0 },
    // Not in the Settings list: Game Controls' Keyboard & Mouse view (LB / RB, or Q / E, switch the views).
    { "Game Controls", "Mouse look, crouch behavior and key bindings.", k_kbm_rows, ROW_COUNT(k_kbm_rows), 1 },
};

static int resolution_supported(unsigned long w, unsigned long h)
{
    // custom render targets are halved by MSAA and split-screen and must fit the game's address space
    return w >= 640 && w <= 7680 && h >= 360 && h <= 4320 && !(w & 1) && !(h & 1) && w * h <= 5120ul * 2160;
}

// The even width of a `tier`-pixel-high frame of shape w:h.
static unsigned resolution_tier_width(unsigned w, unsigned h, unsigned tier)
{
    if (!w || !h) { w = 16; h = 9; }
    unsigned long long pairs = ((unsigned long long)tier * w + h) / (2ull * h);
    return pairs <= 3840 ? (unsigned)pairs * 2 : 0;
}

static unsigned aspect_ratio_width(unsigned display_w, unsigned display_h, const char *aspect, unsigned tier)
{
    if (same_text(aspect, "16:9")) return resolution_tier_width(16, 9, tier);
    if (same_text(aspect, "16:10")) return resolution_tier_width(16, 10, tier);
    if (same_text(aspect, "21:9")) return tier == 1440 ? 3440 : resolution_tier_width(64, 27, tier);
    return resolution_tier_width(display_w, display_h, tier);
}

static unsigned resolution_height(const char *value)
{
    while (*value && *value != 'x') value++;
    if (*value != 'x') return 0;
    unsigned h = 0;
    for (value++; *value >= '0' && *value <= '9'; value++) h = h * 10 + (unsigned)(*value - '0');
    return h;
}

static char g_resolution_values[PORT_SETTING_VALUES][24];
static char g_resolution_names[PORT_SETTING_VALUES][48];

// One more Resolution preset, w x h, unless unsupported or listed already. exact: the display's own size.
static void add_resolution(int *count, unsigned w, unsigned h, int exact)
{
    if (*count >= PORT_SETTING_VALUES - 1 || !resolution_supported(w, h)) return; // (room kept for a custom one)
    char *value = g_resolution_values[*count], *name = g_resolution_names[*count];
    value[0] = 0;
    append_number(value, sizeof(g_resolution_values[0]), w);
    append(value, sizeof(g_resolution_values[0]), "x");
    append_number(value, sizeof(g_resolution_values[0]), h);
    for (int i = 0; i < *count; ++i)
        if (same_text(g_resolution_values[i], value)) return;
    name[0] = 0;
    if (exact) append(name, sizeof(g_resolution_names[0]), "Native Display");
    else if (w == 3840 && h == 2160) append(name, sizeof(g_resolution_names[0]), "4K");
    else {
        append_number(name, sizeof(g_resolution_names[0]), h);
        append(name, sizeof(g_resolution_names[0]), "p");
    }
    append(name, sizeof(g_resolution_names[0]), " (");
    append(name, sizeof(g_resolution_names[0]), value);
    append(name, sizeof(g_resolution_names[0]), ")");
    ++*count;
}

static void refresh_resolutions(void)
{
    static const unsigned tiers[] = { 540, 720, 900, 1080, 1440, 2160 };
    port_setting_descriptor *row = &k_display_rows[k_resolution_row];
    port_display_mode mode = { 0, 0, 0 };
    port_config_host_display_mode(&mode);
    char aspect[PORT_CONFIG_VALUE], current[PORT_CONFIG_VALUE];
    port_config_value(PORT_SETTING_ASPECT_RATIO, aspect, sizeof(aspect));
    port_config_value(PORT_SETTING_RESOLUTION, current, sizeof(current));
    const int is_auto = !aspect[0] || same_text(aspect, "auto");
    copy(g_resolution_values[0], sizeof(g_resolution_values[0]), "native");
    copy(g_resolution_names[0], sizeof(g_resolution_names[0]), "Original (1152x640)");
    int count = 1;
    for (unsigned i = 0; i < sizeof(tiers) / sizeof(tiers[0]); ++i) {
        if (same_text(aspect, "16:10") && tiers[i] == 900)
            add_resolution(&count, 1280, 800, 0);
        add_resolution(&count, aspect_ratio_width(mode.width, mode.height, aspect, tiers[i]), tiers[i], 0);
    }
    if (is_auto)
        add_resolution(&count, mode.width, mode.height, 1);
    int listed = 0;
    for (int i = 0; i < count; ++i)
        listed |= same_text(g_resolution_values[i], current);
    if (!listed && current[0] && text_length(current) < sizeof(g_resolution_values[0])) {
        copy(g_resolution_values[count], sizeof(g_resolution_values[0]), current);
        copy(g_resolution_names[count], sizeof(g_resolution_names[0]), "Custom (");
        append(g_resolution_names[count], sizeof(g_resolution_names[0]), current);
        append(g_resolution_names[count], sizeof(g_resolution_names[0]), ")");
        ++count;
    }
    for (int i = 0; i < count; ++i) {
        row->values[i] = g_resolution_values[i];
        row->names[i] = g_resolution_names[i];
    }
    row->values[count] = 0;
}

// Aspect Ratio: the new shape, and the resolution of that shape at the same height when there is one.
static int aspect_ratio_step(const char *next_aspect)
{
    int changed = port_config_set(PORT_SETTING_ASPECT_RATIO, next_aspect) > 0;
    if (!port_config_locked(PORT_SETTING_RESOLUTION)) {
        char current[PORT_CONFIG_VALUE];
        port_config_value(PORT_SETTING_RESOLUTION, current, sizeof(current));
        port_display_mode mode = { 0, 0, 0 };
        port_config_host_display_mode(&mode);
        unsigned height = resolution_height(current);
        if (height != 0) { // (the game's own 1152x640 stays as it is)
            const unsigned width = aspect_ratio_width(mode.width, mode.height, next_aspect, height);
            if (resolution_supported(width, height)) {
                char next[24];
                next[0] = 0;
                append_number(next, sizeof(next), width);
                append(next, sizeof(next), "x");
                append_number(next, sizeof(next), height);
                changed |= port_config_set(PORT_SETTING_RESOLUTION, next) > 0;
            }
        }
    }
    refresh_resolutions();
    return changed;
}

PORT_MS_ABI const port_settings_category *port_settings_categories(int *count)
{
    *count = ROW_COUNT(k_categories);
    return k_categories;
}

#define SENSITIVITY_STEP 10 // hundredths: mouse decimal settings step by 0.1

static int setting_value_count(const port_setting_descriptor *row)
{
    int count = 0;
    while (count < PORT_SETTING_VALUES && row->values[count] != 0)
        count++;
    return count;
}

// The index of `value` among the row's values, -1 when it is none of them (halo3.ini may hold another: fps_cap 75).
static int setting_index(const port_setting_descriptor *row, const char *value)
{
    for (int i = 0; i < setting_value_count(row); i++)
        if (same_text(row->values[i], value))
            return i;
    return -1;
}

static int is_decimal_setting(int setting)
{
    return setting == PORT_SETTING_MOUSE_SENSITIVITY || setting == PORT_SETTING_MOUSE_ACCELERATION ||
           setting == PORT_SETTING_MOUSE_ZOOM_SENSITIVITY || setting == PORT_SETTING_MOUSE_VEHICLE_SENSITIVITY;
}

static int mic_voice_disabled(void)
{
    const char *v = port_config_host_getenv("HALO3_VOICE");
    return v != 0 && same_text(v, "0");
}

static int mic_test_tone_active(void)
{
    const char *v = port_config_host_getenv("HALO3_VOICE_TEST_TONE");
    return v != 0 && same_text(v, "1");
}

static void mic_setting_detail(const char *value, char *out, unsigned long capacity)
{
    if (value[0] == 0 || same_text(value, "off")) {
        copy(out, capacity, "Off");
        return;
    }
    if (same_text(value, "default")) {
        copy(out, capacity, "System Default");
        return;
    }
    for (unsigned i = 0; i < g_mic_device_count; i++) {
        if (same_text(g_mic_devices[i].id, value)) {
            copy(out, capacity, g_mic_devices[i].name);
            return;
        }
    }
    copy(out, capacity, value);
}

static int mic_setting_step(int step)
{
    char value[PORT_CONFIG_VALUE];
    port_config_value(PORT_SETTING_MIC_DEVICE, value, sizeof(value));
    const int count = 2 + (int)g_mic_device_count;
    int index = -1;
    if (value[0] == 0 || same_text(value, "off"))
        index = 0;
    else if (same_text(value, "default"))
        index = 1;
    else {
        for (unsigned i = 0; i < g_mic_device_count; i++) {
            if (same_text(g_mic_devices[i].id, value)) {
                index = 2 + (int)i;
                break;
            }
        }
    }
    const int next = index < 0 ? (step > 0 ? 0 : count - 1) : ((index + step) % count + count) % count;
    const char *target = next == 0 ? "off" : next == 1 ? "default" : g_mic_devices[next - 2].id;
    return port_config_set(PORT_SETTING_MIC_DEVICE, target) > 0;
}

// A mouse decimal setting in hundredths, as the game uses it now.
static unsigned long decimal_setting_now(int setting)
{
    switch (setting) {
    case PORT_SETTING_MOUSE_ACCELERATION:
        return (unsigned long)(port_config_mouse_acceleration() * 100.0f + 0.5f);
    case PORT_SETTING_MOUSE_ZOOM_SENSITIVITY:
        return (unsigned long)(port_config_mouse_zoom_sensitivity() * 100.0f + 0.5f);
    case PORT_SETTING_MOUSE_VEHICLE_SENSITIVITY:
        return (unsigned long)(port_config_mouse_vehicle_sensitivity() * 100.0f + 0.5f);
    default:
        return (unsigned long)(port_config_mouse_sensitivity() * 100.0f + 0.5f);
    }
}

// Hundredths as halo3.ini takes them: "1.0", "2.5", "0.75".
static void sensitivity_text(unsigned long hundredths, char *out, unsigned long capacity)
{
    out[0] = 0;
    append_number(out, capacity, hundredths / 100ul);
    append(out, capacity, ".");
    append_number(out, capacity, hundredths / 10ul % 10ul);
    if (hundredths % 10ul != 0)
        append_number(out, capacity, hundredths % 10ul);
}

// How a mouse decimal setting shows on the Keyboard & Mouse page.
static void decimal_setting_detail(int setting, char *out, unsigned long capacity)
{
    const unsigned long hundredths = decimal_setting_now(setting);
    if (setting == PORT_SETTING_MOUSE_ACCELERATION && hundredths == 0ul) {
        copy(out, capacity, "Off");
        return;
    }
    sensitivity_text(hundredths, out, capacity);
    if (setting == PORT_SETTING_MOUSE_ZOOM_SENSITIVITY || setting == PORT_SETTING_MOUSE_VEHICLE_SENSITIVITY)
        append(out, capacity, "x");
}

// A mouse decimal setting a tenth up (`step` 1) or down (-1), within its bounds (no wrap: a scale, not a list; a value
// between tenths goes to the next tenth). Returns whether it changed.
static int decimal_setting_step(int setting, int step)
{
    unsigned long min_v = 10ul, max_v = 1000ul;
    if (setting == PORT_SETTING_MOUSE_ACCELERATION) {
        min_v = 0ul;
        max_v = 200ul;
    } else if (setting == PORT_SETTING_MOUSE_ZOOM_SENSITIVITY || setting == PORT_SETTING_MOUSE_VEHICLE_SENSITIVITY) {
        min_v = 10ul;
        max_v = 300ul;
    }
    const unsigned long now = decimal_setting_now(setting);
    unsigned long next;
    if (step > 0) {
        next = now / SENSITIVITY_STEP * SENSITIVITY_STEP + SENSITIVITY_STEP;
        if (next > max_v)
            next = max_v;
    } else {
        const unsigned long snapped =
            (now + SENSITIVITY_STEP - 1) / SENSITIVITY_STEP * SENSITIVITY_STEP;
        next = snapped > SENSITIVITY_STEP ? snapped - SENSITIVITY_STEP : 0ul;
        if (next < min_v)
            next = min_v;
    }
    char text[16];
    sensitivity_text(next, text, sizeof(text));
    return port_config_set(setting, text) > 0;
}

// Field of View, a degree wider (`step` 1) or narrower (-1), within 70 .. 90 (no wrap: a scale, not a list).
static int field_of_view_step(int step)
{
    int degrees = (int)(port_config_field_of_view() + 0.5f) + (step > 0 ? 1 : -1);
    if (degrees < 70)
        degrees = 70;
    if (degrees > 90)
        degrees = 90;
    char text[8];
    text[0] = 0;
    append_number(text, sizeof(text), (unsigned long)degrees);
    return port_config_set(PORT_SETTING_FIELD_OF_VIEW, text) > 0;
}

static int is_volume_setting(int setting)
{
    return setting >= PORT_SETTING_VOLUME_MASTER && setting <= PORT_SETTING_VOLUME_VOICE_CHAT;
}

// A volume, ten percent louder (`step` 1) or quieter (-1), within 0 .. 100 (no wrap: a scale, not a list). A value
// between steps (halo3.ini's 75) goes to the next step that way.
static int volume_step(int setting, int step)
{
    const int percent = port_config_volume_percent(setting);
    int next = step > 0 ? (percent / 10 + 1) * 10 : ((percent + 9) / 10 - 1) * 10;
    if (next < 0)
        next = 0;
    if (next > 100)
        next = 100;
    char text[8];
    text[0] = 0;
    append_number(text, sizeof(text), (unsigned long)next);
    return port_config_set(setting, text) > 0;
}

// Steps setting `setting` to the next (`step` 1) or previous (-1) of its row's values (one it has not: to the first,
// or the last). The keyboard preset applies its bindings with it. Returns whether it changed.
static int setting_step(const port_setting_descriptor *row, int step)
{
    const int setting = row->setting;
    if (port_config_locked(setting))
        return 0;
    if (setting == PORT_SETTING_MIC_DEVICE) {
        if (mic_voice_disabled() || mic_test_tone_active())
            return 0;
        return mic_setting_step(step);
    }
    if (is_decimal_setting(setting))
        return decimal_setting_step(setting, step);
    if (setting == PORT_SETTING_FIELD_OF_VIEW)
        return field_of_view_step(step);
    if (is_volume_setting(setting))
        return volume_step(setting, step);
    char value[PORT_CONFIG_VALUE];
    port_config_value(setting, value, sizeof(value));
    const int count = setting_value_count(row), index = setting_index(row, value);
    const int next = index < 0 ? (step > 0 ? 0 : count - 1) : ((index + step) % count + count) % count;
    if (setting == PORT_SETTING_KBM_PRESET)
        return port_config_apply_kbm_preset(port_kbm_preset_of(row->values[next], text_length(row->values[next])));
    if (setting == PORT_SETTING_ASPECT_RATIO)
        return aspect_ratio_step(row->values[next]);
    const int changed = port_config_set(setting, row->values[next]) > 0;
    if (setting == PORT_SETTING_RESOLUTION)
        refresh_resolutions(); // (a custom size stepped away from leaves the list)
    return changed;
}

// A setting's row: its value, whether it can change and why not, what it does.
static void setting_item(const port_setting_descriptor *row, port_settings_row *item, int context)
{
    char *locked_why = item->hint;
    const unsigned long why_capacity = sizeof(item->hint);
    item->id = PORT_ROW_SETTING;
    item->arg = row->setting;
    copy(item->text, sizeof(item->text), row->label);
    if (row->setting < 0) {
        const int index = port_display_preference_get(row->setting);
        item->enabled = index >= 0 && index < setting_value_count(row);
        copy(item->detail, sizeof(item->detail), item->enabled ? row->names[index] : "Unavailable");
        copy(item->hint, sizeof(item->hint), row->about);
        return;
    }
    char value[PORT_CONFIG_VALUE];
    port_config_value(row->setting, value, sizeof(value));
    const int index = setting_index(row, value);
    if (context) item->arg = index;
    if (is_decimal_setting(row->setting))
        decimal_setting_detail(row->setting, item->detail, sizeof(item->detail));
    else if (row->setting == PORT_SETTING_MIC_DEVICE)
        mic_setting_detail(value, item->detail, sizeof(item->detail));
    else if (row->setting == PORT_SETTING_FIELD_OF_VIEW) {
        const unsigned long degrees = (unsigned long)(port_config_field_of_view() + 0.5f);
        item->detail[0] = 0;
        append_number(item->detail, sizeof(item->detail), degrees);
        if (degrees == 70ul)
            append(item->detail, sizeof(item->detail), " (Original)");
    }
    else if (is_volume_setting(row->setting)) {
        const int percent = port_config_volume_percent(row->setting);
        item->detail[0] = 0;
        if (percent == 0)
            append(item->detail, sizeof(item->detail), "Off");
        else {
            append_number(item->detail, sizeof(item->detail), (unsigned long)percent);
            append(item->detail, sizeof(item->detail), "%");
        }
    }
    else if (row->setting == PORT_SETTING_VIBRATION && index < 0) {
        copy(item->detail, sizeof(item->detail), value);
        append(item->detail, sizeof(item->detail), "%");
    } else
        copy(item->detail, sizeof(item->detail), index >= 0 ? row->names[index] : value);
    const int restart = port_config_restart_pending(row->setting);

    item->enabled = !port_config_locked(row->setting);
    copy(locked_why, why_capacity, "Set for this launch by ");
    append(locked_why, why_capacity, port_config_variable(row->setting));
    append(locked_why, why_capacity, ": a launch option wins over the settings.");

    if (row->setting == PORT_SETTING_LAN && port_config_modded_maps()) {
        copy(item->detail, sizeof(item->detail), "Off");
        item->enabled = 0;
        copy(locked_why, why_capacity, "Turn off Modded Maps and restart Halo 3 to use System Link.");
    }
    if (row->setting == PORT_SETTING_MIC_DEVICE) {
        if (mic_voice_disabled()) {
            copy(item->detail, sizeof(item->detail), "Off");
            item->enabled = 0;
            copy(locked_why, why_capacity, "Disabled for this launch by HALO3_VOICE=0.");
        } else if (mic_test_tone_active()) {
            copy(item->detail, sizeof(item->detail), "Test Voice");
            item->enabled = 0;
            copy(locked_why, why_capacity, "Set for this launch by HALO3_VOICE_TEST_TONE=1.");
        }
    }
    if (row->setting == PORT_SETTING_RES_SCALE) {
        char resolution[PORT_CONFIG_VALUE];
        port_config_value(PORT_SETTING_RESOLUTION, resolution, sizeof(resolution));
        if (!same_text(resolution, "native")) {
            copy(item->detail, sizeof(item->detail), "1x (Custom Resolution)");

            item->enabled = 0;
            copy(locked_why, why_capacity, "Set Resolution to Original (1152x640) to change Resolution Scale.");
        }
    }
    if (!item->enabled) return;
    copy(item->hint, sizeof(item->hint), row->about);
    append(item->hint, sizeof(item->hint), port_config_live(row->setting) ? " Applies now."
                                             : restart ? " Restart Halo 3 to apply the change."
                                                       : " Applies when Halo 3 starts.");
}

PORT_MS_ABI int port_context_read(int option, port_settings_row *row)
{
    if ((unsigned)option >= PORT_CONTEXT_COUNT || !row)
        return 0;
    __builtin_memset(row, 0, sizeof(*row));
    setting_item(&k_context_rows[option], row, 1);
    return 1;
}

PORT_MS_ABI int port_context_change(int option, int step)
{
    if ((unsigned)option >= PORT_CONTEXT_COUNT || (step != 1 && step != -1))
        return 0;
    if (!setting_step(&k_context_rows[option], step))
        return 0;
    port_config_save();
    return 1;
}

PORT_MS_ABI int port_settings_is_pane(int name)
{
    return name >= PORT_SETTINGS_PANE_ID && name < PORT_SETTINGS_PANE_ID + ROW_COUNT(k_categories);
}

PORT_MS_ABI int port_settings_row_count(int category)
{
    if ((unsigned)category >= ROW_COUNT(k_categories))
        return 0;
    const port_settings_category *c = &k_categories[category];
    // the bindings themselves are Game Controls' keyboard map (start_menu_pc_settings.cpp), not rows
    return c->row_count + (c->has_bindings ? 1 : 0);
}

PORT_MS_ABI void port_settings_prepare(int category)
{
    const port_settings_category *c = &k_categories[category];
    if (c->rows == k_display_rows)
        refresh_resolutions();
    for (int i = 0; i < c->row_count; ++i)
        if (c->rows[i].setting == PORT_SETTING_MIC_DEVICE)
            g_mic_device_count = xhv_voice_devices(g_mic_devices, XHV_VOICE_MAX_DEVICES);
}

PORT_MS_ABI int port_settings_read(int category, int index, int focused, int slot, int capturing, port_settings_row *row)
{
    if (index < 0 || index >= port_settings_row_count(category))
        return 0;
    __builtin_memset(row, 0, sizeof(*row));
    const port_settings_category *c = &k_categories[category];
    if (index < c->row_count) {
        setting_item(&c->rows[index], row, 0);
        // Game Controls' hint is one line under its list (the map takes the rest) and all of it applies at once
        static const char k_live[] = " Applies now.";
        const int length = (int)text_length(row->hint), live = (int)sizeof(k_live) - 1;
        if (c->has_bindings && length >= live && same_text(row->hint + length - live, k_live))
            row->hint[length - live] = 0;
        return 1;
    }
    if (c->has_bindings && index == c->row_count) {
        row->id = PORT_ROW_RESET;
        row->enabled = 1;
        copy(row->text, sizeof(row->text), "Reset KBM Defaults");
        copy(row->hint, sizeof(row->hint), "Restore mouse settings and all bindings for the selected preset.");
        return 1;
    }
    (void)focused;
    (void)slot;
    (void)capturing;
    return 0;
}

PORT_MS_ABI int port_settings_change(int category, int index, int step)
{
    port_settings_row row;
    if (!port_settings_read(category, index, 0, 0, 0, &row) || !row.enabled)
        return 0;
    int changed = 0;
    if (row.id == PORT_ROW_SETTING) {
        if (row.arg < 0) {
            const int count = setting_value_count(&k_categories[category].rows[index]);
            const int current = port_display_preference_get(row.arg);
            const int next = ((current + step) % count + count) % count;
            if (current == next) return 0;
            port_display_preference_set(row.arg, next);
            return 1;
        }
        changed = setting_step(&k_categories[category].rows[index], step);
        if (changed && row.arg == PORT_SETTING_MIC_DEVICE)
            xhv_voice_refresh();
    } else if (row.id == PORT_ROW_RESET) {
        changed = port_config_apply_kbm_preset(port_config_kbm_preset());
        const port_settings_category *c = &k_categories[category];
        for (int i = 0; i < c->row_count; ++i) {
            int setting = c->rows[i].setting;
            if (setting != PORT_SETTING_KBM_PRESET && !port_config_locked(setting))
                changed |= port_config_set(setting, port_config_default(setting)) > 0;
        }
    }
    if (changed) port_config_save();
    return changed;
}

PORT_MS_ABI void port_settings_reset_defaults(void)
{
    int changed = 0;
    // Moving these options out of the PC pages doesn't change reset coverage.
    for (int i = 0; i < PORT_CONTEXT_COUNT; ++i) {
        const int setting = k_context_rows[i].setting;
        if (!port_config_locked(setting))
            changed |= port_config_set(setting, port_config_default(setting)) > 0;
    }
    for (int c = 0; c < ROW_COUNT(k_categories); ++c) {
        if (k_categories[c].has_bindings) continue;
        for (int i = 0; i < k_categories[c].row_count; ++i) {
            const int setting = k_categories[c].rows[i].setting;
            if (setting < 0) continue; // game preferences have their own defaults
            if (setting == PORT_SETTING_DIAGNOSTICS)
                continue;
            if (setting == PORT_SETTING_BOT_TELEMETRY && !port_config_bot_telemetry())
                continue; // Resetting gameplay preferences must preserve a privacy opt-out.
            if (!port_config_locked(setting) && port_config_set(setting, port_config_default(setting)) > 0) {
                changed = 1;
                if (setting == PORT_SETTING_MIC_DEVICE) xhv_voice_refresh();
            }
        }
    }
    refresh_resolutions();
    if (changed) port_config_save();
}

// ---- Game Controls' Keyboard & Mouse view (port/probe/extra/start_menu_pc_settings.cpp: its keyboard map) ----

typedef char settings_actions_match[PORT_SETTINGS_ACTIONS == PORT_KBM_ACTION_COUNT ? 1 : -1];

PORT_MS_ABI int port_settings_kbm_category(void)
{
    for (int c = 0; c < ROW_COUNT(k_categories); ++c)
        if (k_categories[c].has_bindings)
            return c;
    return -1;
}

PORT_MS_ABI int port_settings_listed_count(void)
{
    int count = 0;
    while (count < ROW_COUNT(k_categories) && !k_categories[count].has_bindings)
        count++;
    return count;
}

PORT_MS_ABI void port_settings_binding_codes(unsigned char *out)
{
    port_kbm_bindings bindings;
    port_config_kbm_bindings(&bindings);
    __builtin_memcpy(out, bindings.codes, sizeof(bindings.codes));
}

PORT_MS_ABI const char *port_settings_code_label(int code) { return port_kbm_code_label(code); }
PORT_MS_ABI const char *port_settings_action_label(int action) { return port_kbm_action_label(action); }
PORT_MS_ABI int port_settings_action_fixed(int action) { return port_kbm_action_fixed(action); }
PORT_MS_ABI int port_settings_codes_overlap(int a, int b) { return port_kbm_codes_overlap(a, b); }

PORT_MS_ABI int port_settings_plan_binding(port_binding_edit *edit, int from, int action, int slot, int to)
{
    if ((unsigned)from >= PORT_KBM_CODE_COUNT || (unsigned)to >= PORT_KBM_CODE_COUNT ||
        to == k_port_key_escape || from == k_port_key_escape ||
        (!from && ((unsigned)action >= PORT_KBM_ACTION_COUNT || (unsigned)slot >= PORT_KBM_BINDS)))
        return PORT_BIND_RESERVED;
    port_config_kbm_bindings(&edit->before);
    edit->after = edit->before;
    if (from && to && port_kbm_codes_overlap(from, to))
        return PORT_BIND_UNCHANGED;

    // Find the requested slots in the original snapshot. One input can be
    // shared across contexts, and an exchange can affect several actions.
    unsigned char requested[PORT_KBM_ACTION_COUNT][PORT_KBM_BINDS] = {0};
    int review = to == PORT_KBM_NONE;
    for (int a = 0; a < PORT_KBM_ACTION_COUNT; ++a) {
        for (int i = 0; i < PORT_KBM_BINDS; ++i) {
            const int old = edit->before.codes[a][i];
            if (from ? (!old || !port_kbm_codes_overlap(old, from)) : (a != action || i != slot))
                continue;
            requested[a][i] = 1;
            port_kbm_assign_result result;
            if (!port_kbm_assign(&edit->after, a, i, to, &result))
                return PORT_BIND_RESERVED;
            if (!from && old && old != to)
                review = 1;
        }
    }
    int changed = 0;
    for (int a = 0; a < PORT_KBM_ACTION_COUNT; ++a) {
        for (int i = 0; i < PORT_KBM_BINDS; ++i) {
            if (edit->after.codes[a][i] == edit->before.codes[a][i]) continue;
            changed = 1;
            if (!requested[a][i]) review = 1;
        }
    }
    return !changed ? PORT_BIND_UNCHANGED : review ? PORT_BIND_REVIEW : PORT_BIND_READY;
}

PORT_MS_ABI int port_settings_apply_binding(const port_binding_edit *edit)
{
    port_kbm_bindings current;
    port_config_kbm_bindings(&current);
    if (__builtin_memcmp(&current, &edit->before, sizeof(current)) || !port_config_set_kbm_bindings(&edit->after))
        return 0;
    const char *trace = port_config_host_getenv("HALO3_KBM_TRACE");
    if (trace && same_text(trace, "1")) {
        for (int a = 0; a < PORT_KBM_ACTION_COUNT; ++a) {
            for (int i = 0; i < PORT_KBM_BINDS; ++i) {
                if (edit->before.codes[a][i] == edit->after.codes[a][i]) continue;
                port_write_error("settings: capture ");
                port_write_error(port_kbm_code_name(edit->after.codes[a][i]));
                port_write_error(" for ");
                port_write_error(port_kbm_action_key(a));
                port_write_error("\n");
            }
        }
    }
    return port_config_save() == 0 ? 1 : -1;
}
