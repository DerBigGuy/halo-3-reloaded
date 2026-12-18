// Halo 3 Reloaded - Windows GUI Launcher & First-Run Setup (Halo3.exe)
//
// Zero-dependency Win32 GUI (/subsystem:windows, x86_64):
//   - Zero black console window when double-clicked or launched from Start Menu / Desktop
//   - Its own window (launcher_windows_ui.h): add the Halo 3 disc image and the DLC by button or by
//     drag-and-drop, a live progress bar reading `PROGRESS <pct> <msg>` from xiso.exe and shaderpack.exe,
//     then Play, with the gamertag and "Check for update" along the top
//   - New installs extract the disc into data\disc beside Halo3.exe. Installed user data stays in
//     %LOCALAPPDATA%\halo3 and config in %APPDATA%\Halo3\halo3.ini.
//   - Keeps a player's profile, sign-in and settings when they reinstall or move between the installed and the
//     portable game: carried over by itself, or brought in with "Import saves" (launcher_saves_windows.h)
//   - Hold Shift while launching (or pass --setup) to open Setup / Maintenance anytime
//   - The public beta: the Version box under the version number chooses "Release" or "Beta" (the repository's
//     pre-releases). Anyone can follow the beta.
//   - Full CLI compatibility (--iso, --disc, --res, --scale, --fps, --raw-mouse, --lan, --live, etc.)

#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS

#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "../sdk/kernel/storage.h"

#define IDI_HALO3 101

__declspec(dllexport) DWORD NvOptimusEnablement = 0x00000001u;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;

#define IDC_BTN_ISO     1001
#define IDC_BTN_PLAY    1003
#define IDC_BTN_REBUILD 1004
#define IDC_BTN_DATA      1005
#define IDC_BTN_CANCEL    1006
#define IDC_BTN_ODST      1007
#define IDC_EDIT_PROFILE  1008
#define IDC_LNK_PROFILE   1009
#define IDC_CHK_SKIP      1010
#define IDC_LNK_UPDATE    1011
#define IDC_BTN_RELOADED  1024
#define IDC_STATUS_GAME   1012
#define IDC_BTN_UPDATE    1013
#define IDC_LNK_NOTES     1014
#define IDC_SEL_VERSION   1015
#define IDC_LNK_IMPORT    1021
#define IDC_BTN_REPAIR    1022
#define IDC_LNK_REPORT    1023
#define IDC_SEL_RENDERER  1025
#define IDC_BTN_IMPORT_360 1026
#define IDM_PROF_BASE     2000
#define IDM_PROF_NEW      2100
#define IDM_CHAN_RELEASE  2200  // the Version box's list: "Release", then "Beta"
#define IDM_CHAN_BETA     2201
#define IDM_RENDERER_BASE 2210  // the Renderer box's list, in RENDERER_* order

// The renderer the game is asked for (HALO3_RENDERER): auto lets the game choose (Vulkan, then what else can start).
enum { RENDERER_AUTO, RENDERER_VULKAN, RENDERER_D3D12, RENDERER_D3D11, RENDERER_COUNT };
static const wchar_t *const k_renderer_values[RENDERER_COUNT] = { L"auto", L"vulkan", L"d3d12", L"d3d11" };
static const wchar_t *const k_renderer_labels[RENDERER_COUNT] = { L"Auto", L"Vulkan", L"Direct3D 12", L"Direct3D 11" };

#define WM_APP_PROGRESS (WM_APP + 1)
#define WM_APP_DONE     (WM_APP + 2)
#define WM_APP_UPDATED  (WM_APP + 3)
#define WM_APP_LAYOUT   (WM_APP + 4)
#define WM_APP_CHECKED  (WM_APP + 5)
#define WM_APP_IMPORT_360_DONE (WM_APP + 6)

// How far an update has got. Only a download can be cancelled.
enum { UPDATE_IDLE, UPDATE_STARTING, UPDATE_DOWNLOADING, UPDATE_INSTALLING };

#include "../shaders/shader_pack.h"
#include "../shaders/managed_shader_abi.h"
#include "../sdk/d3d/renderer_exit.h"
#include "launcher_log_output.h"
#include "../shaders/xenos_spirv_abi.h"
#include "launcher_vulkan_probe.h"

#define PATH_CAP 2048
#define CMD_CAP 12288
#define GAMERTAG_MAX 15
#define PROFILE_LIST_MAX 32

// The versions a copy can follow: the releases, or the public beta (the repository's pre-releases). A copy
// whose choice was never made follows the beta when it runs a beta build, and the releases otherwise.
enum { CHANNEL_UNSET, CHANNEL_RELEASE, CHANNEL_BETA };

typedef struct {
    wchar_t here_dir[PATH_CAP];
    wchar_t bin_dir[PATH_CAP];
    wchar_t data_dir[PATH_CAP];
    wchar_t install_data[PATH_CAP];  // optional disc-only location for default installed copies
    wchar_t iso_path[PATH_CAP];
    wchar_t disc_path[PATH_CAP];
    wchar_t saved_disc_path[PATH_CAP];
    wchar_t odst_dlc_src[PATH_CAP];
    wchar_t shader_pack[PATH_CAP];
    wchar_t local_version[128];
    wchar_t shader_abi[64];
    char    profile_name[GAMERTAG_MAX + 1];
    char    profiles[PROFILE_LIST_MAX][GAMERTAG_MAX + 1];
    int     profile_count;
    int     profile_from_cli;
    int     channel;      // the version this copy follows, as chosen: one of CHANNEL_*
    int     skip_launcher;
    int     renderer;     // RENDERER_*, as chosen in the Renderer box
    int     renderer_from_env; // HALO3_RENDERER was set before the launcher ran (--renderer, the environment)
    int     custom_shader_pack;
    int requested_abi;
    int     custom_dxil_pack; // HALO3_SHADER_PACK_DXIL was set before the launcher ran: setup leaves D3D12 alone
    int     custom_dxbc_pack; // HALO3_SHADER_PACK_DXBC was set before the launcher ran: setup leaves D3D11 alone
    int     portable_mode;
    int     data_chosen;   // the data folder was named by HALO3_DATA or --data (tests, developers)
    int     reextract;
    int     rebuild_shaders;
    int     force_setup;
    int     headless;
    int     do_update; // 0 = auto, 1 = force, -1 = no
    int     just_updated; // this launcher was started by the update that installed it
    int     offer_update; // look for a newer version once the window is open, and offer it there
    int     jobs;
} LauncherConfig;

typedef struct {
    HWND     hwnd;
    HWND     edit_profile;
    HFONT    font_title;
    HFONT    font_version;
    HFONT    font_heading;
    HFONT    font_card;
    HFONT    font_text;
    HFONT    font_small;
    HFONT    font_name;
    HFONT    font_play;
    HFONT    font_avatar;
    HICON    icon_big;
    HICON    icon_small;
    HBRUSH   brush_input;
    HCURSOR  cursor_arrow;
    HCURSOR  cursor_hand;

    // The window is drawn into back_dc on top of a copy of bg_dc, which holds everything that never changes.
    HDC      bg_dc;
    HDC      back_dc;
    HBITMAP  bg_bmp;
    HBITMAP  back_bmp;
    uint32_t *back_bits;
    int      width;
    int      height;
    double   scale;       // window pixels per layout unit: the display scale, less if the screen is small

    // Ids of the targets under the pointer, held down, and chosen with the keyboard. 0 is none.
    int      hover;
    int      pressed;
    int      focus;
    int      focus_keys;  // the focus was moved with the keyboard, so it is drawn
    int      can_finish;  // a Halo 3 disc is here but the game is not prepared from it yet
    int      editing_name; // the gamertag is being typed
    int      can_update;  // this copy of the game can look for a newer version of itself
    int      update_check; // it is looking now: 1 by itself, 2 because the person asked
    wchar_t  update_version[64]; // the newer version that was found, "" for none
    wchar_t *update_notes; // what is new in it, or NULL
    int      notes_open;  // those notes are on screen
    int      notes_scroll; // how far down they are scrolled, in pixels
    volatile int updating; // it is being installed now: one of UPDATE_*
    int upgrade_reloaded;  // explicit handoff, never an automatic game update
    int importing_360;
    HANDLE   update_cancel; // set to ask the updater to stop
    int      switching;    // another version was chosen: what the look for it finds is installed at once
    int      look_again;   // a version was chosen while a look was under way: look again when it is over
    int      repair_waiting;

    int      busy;
    int      publishing;
    int      odst_only_job;
    int      ready_to_play;
    int      dlc_loaded;
    int      launch_after_ui;
    int      has_error;
    int      progress_pct;
    wchar_t  stage_text[256];
    wchar_t  detail_text[512];
    wchar_t  profile_err[128];
    wchar_t  renderer_label[64]; // the Renderer box's text

    CRITICAL_SECTION lock;
    HANDLE   worker_thread;
    HANDLE   active_child;
    volatile LONG cancel_requested;
} UiState;

static LauncherConfig g_cfg;
static int prepare_only, direct_play, repair_mode, reloaded_play, explicit_dlc;
static UiState        g_ui;

static void trim_ws(wchar_t *s) {
    size_t n = wcslen(s);
    while (n > 0 && (s[n - 1] == L'\r' || s[n - 1] == L'\n' || s[n - 1] == L' ' || s[n - 1] == L'\t')) {
        s[--n] = 0;
    }
}

static int file_exists(const wchar_t *path) {
    DWORD a = GetFileAttributesW(path);
    return (a != INVALID_FILE_ATTRIBUTES) && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static int dir_exists(const wchar_t *path) {
    DWORD a = GetFileAttributesW(path);
    return (a != INVALID_FILE_ATTRIBUTES) && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static int join_path(wchar_t *out, size_t cap, const wchar_t *a, const wchar_t *b) {
    size_t la = wcslen(a), lb = wcslen(b);
    size_t sep = la > 0 && a[la - 1] != L'\\' && a[la - 1] != L'/';
    if (la + sep + lb >= cap) {
        out[0] = 0;
        return 0;
    }
    wmemcpy(out, a, la);
    if (sep) out[la++] = L'\\';
    wmemcpy(out + la, b, lb + 1);
    return 1;
}

// Keep the output terminated with CRTs that return -1 on truncation.
static int format_wide(wchar_t *out, size_t cap, const wchar_t *fmt, ...) {
    if (!out || !cap) return 0;
    out[0] = 0;
    va_list ap;
    va_start(ap, fmt);
    int n = _vsnwprintf(out, cap, fmt, ap);
    va_end(ap);
    out[cap - 1] = 0;
    return n >= 0 && (size_t)n < cap;
}

static int absolute_path(wchar_t out[PATH_CAP], const wchar_t *path) {
    wchar_t full[PATH_CAP];
    DWORD n = GetFullPathNameW(path, PATH_CAP, full, NULL);
    if (!n || n >= PATH_CAP) return 0;
    wcscpy(out, full);
    return 1;
}

// The game uses narrow Win32 storage APIs. Check the handoff before staging files.
static int game_path_supported(const wchar_t *path, size_t suffix_length) {
    char narrow[PORT_STORAGE_PATH];
    wchar_t wide[PORT_STORAGE_PATH];
    int n = WideCharToMultiByte(CP_ACP, 0, path, -1, narrow, sizeof(narrow), NULL, NULL);
    return n > 0 && (size_t)n + suffix_length <= sizeof(narrow) &&
           MultiByteToWideChar(CP_ACP, 0, narrow, n, wide, PORT_STORAGE_PATH) &&
           wcscmp(path, wide) == 0;
}

static void ensure_dir_recursive(const wchar_t *path) {
    wchar_t tmp[PATH_CAP];
    wcsncpy(tmp, path, PATH_CAP - 1);
    tmp[PATH_CAP - 1] = 0;
    for (wchar_t *p = tmp; *p; ++p) {
        if (*p == L'/') *p = L'\\';
    }
    size_t len = wcslen(tmp);
    while (len > 3 && tmp[len - 1] == L'\\') tmp[--len] = 0;
    for (wchar_t *p = tmp + 1; *p; ++p) {
        if (*p == L'\\') {
            if (p > tmp && *(p - 1) == L':') continue;
            *p = 0;
            CreateDirectoryW(tmp, NULL);
            *p = L'\\';
        }
    }
    CreateDirectoryW(tmp, NULL);
}

static void read_small_text_file(const wchar_t *path, wchar_t *out, size_t cap) {
    out[0] = 0;
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    char buf[256];
    DWORD n = 0;
    if (ReadFile(h, buf, sizeof(buf) - 1, &n, NULL) && n > 0) {
        buf[n] = 0;
        if (n < sizeof(buf) - 1 && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, buf, -1, out, (int)cap))
            trim_ws(out);
        else
            out[0] = 0;
    }
    CloseHandle(h);
}

static int write_small_text_file(const wchar_t *path, const wchar_t *text) {
    char utf8[256];
    int n = WideCharToMultiByte(CP_UTF8, 0, text, -1, utf8, sizeof(utf8), NULL, NULL);
    if (!n) return 0;
    utf8[n - 1] = '\n';
    FILE *f = _wfopen(path, L"wb");
    if (!f) return 0;
    int ok = fwrite(utf8, 1, (size_t)n, f) == (size_t)n;
    return fclose(f) == 0 && ok;
}

static int is_valid_disc_dir(const wchar_t *dir) {
    if (!dir || !dir[0] || !dir_exists(dir)) return 0;
    wchar_t xex[PATH_CAP], mm[PATH_CAP];
    join_path(xex, PATH_CAP, dir, L"default.xex");
    join_path(mm, PATH_CAP, dir, L"maps\\mainmenu.map");
    return file_exists(xex) && file_exists(mm);
}

static int is_odst_dlc_dir(const wchar_t *dir) {
    if (!dir || !dir[0] || !dir_exists(dir)) return 0;
    wchar_t m1[PATH_CAP], m2[PATH_CAP], m3[PATH_CAP], intro[PATH_CAP];
    join_path(m1, PATH_CAP, dir, L"maps\\midship.map");
    join_path(m2, PATH_CAP, dir, L"maps\\armory.map");
    join_path(m3, PATH_CAP, dir, L"maps\\sandbox.map");
    join_path(intro, PATH_CAP, dir, L"maps\\005_intro.map");
    return file_exists(m1) && file_exists(m2) && file_exists(m3) && !file_exists(intro);
}

static int xdvdfs_find_entry(FILE *fp, uint64_t part_base, uint32_t dir_sector, uint32_t dir_size,
                             const char *target, uint32_t *out_sec, uint32_t *out_sz, uint8_t *out_attr) {
    if (dir_size == 0 || dir_size > (16u << 20)) return 0;
    uint8_t *buf = (uint8_t *)malloc(dir_size);
    if (!buf) return 0;
    if (_fseeki64(fp, (int64_t)(part_base + (uint64_t)dir_sector * 2048ull), SEEK_SET) != 0 ||
        fread(buf, 1, dir_size, fp) != dir_size) {
        free(buf);
        return 0;
    }
    // This is the binary search tree within one directory. The caller only reads the root and maps/.
    uint16_t stack[4097] = {0};
    uint8_t visited[8192] = {0};
    size_t sp = 1;
    int found = 0;
    for (unsigned steps = 0; sp > 0 && steps < 4096; ++steps) {
        uint16_t node = stack[--sp];
        uint32_t off = (uint32_t)node * 4u;
        if (off + 14u > dir_size || (visited[node / 8] & (1u << (node % 8)))) continue;
        visited[node / 8] |= (uint8_t)(1u << (node % 8));
        uint16_t left  = (uint16_t)(buf[off] | ((uint16_t)buf[off + 1] << 8));
        uint16_t right = (uint16_t)(buf[off + 2] | ((uint16_t)buf[off + 3] << 8));
        uint32_t esec  = (uint32_t)buf[off + 4] | ((uint32_t)buf[off + 5] << 8) |
                         ((uint32_t)buf[off + 6] << 16) | ((uint32_t)buf[off + 7] << 24);
        uint32_t esz   = (uint32_t)buf[off + 8] | ((uint32_t)buf[off + 9] << 8) |
                         ((uint32_t)buf[off + 10] << 16) | ((uint32_t)buf[off + 11] << 24);
        uint8_t attr = buf[off + 12];
        uint8_t nlen = buf[off + 13];
        if (off + 14u + nlen > dir_size) continue;
        char ename[256];
        memcpy(ename, buf + off + 14, nlen);
        ename[nlen] = 0;
        if (_stricmp(ename, target) == 0) {
            if (out_sec) *out_sec = esec;
            if (out_sz) *out_sz = esz;
            if (out_attr) *out_attr = attr;
            found = 1;
            break;
        }
        if (left != 0 && left != 0xFFFF) stack[sp++] = left;
        if (right != 0 && right != 0xFFFF) stack[sp++] = right;
    }
    free(buf);
    return found;
}

// Fast (<1ms) check whether an Xbox 360 ISO is Halo 3: ODST Disc 2 ("Halo 3: Mythic").
static int is_odst_dlc_iso(const wchar_t *iso_path) {
    if (!iso_path || !iso_path[0] || !file_exists(iso_path)) return 0;
    FILE *fp = _wfopen(iso_path, L"rb");
    if (!fp) return 0;
    static const uint64_t bases[] = { 0x00000000ull, 0x0FD90000ull, 0x02080000ull, 0x18300000ull };
    uint64_t part_base = 0;
    uint32_t root_sec = 0, root_sz = 0;
    int valid_xiso = 0;
    uint8_t hdr[32];
    for (size_t i = 0; i < sizeof(bases) / sizeof(bases[0]); ++i) {
        if (_fseeki64(fp, (int64_t)(bases[i] + 32ull * 2048ull), SEEK_SET) != 0) continue;
        if (fread(hdr, 1, sizeof(hdr), fp) != sizeof(hdr)) continue;
        if (memcmp(hdr, "MICROSOFT*XBOX*MEDIA", 20) == 0) {
            part_base = bases[i];
            root_sec = (uint32_t)hdr[20] | ((uint32_t)hdr[21] << 8) | ((uint32_t)hdr[22] << 16) | ((uint32_t)hdr[23] << 24);
            root_sz  = (uint32_t)hdr[24] | ((uint32_t)hdr[25] << 8) | ((uint32_t)hdr[26] << 16) | ((uint32_t)hdr[27] << 24);
            valid_xiso = 1;
            break;
        }
    }
    int is_odst = 0;
    if (valid_xiso) {
        uint32_t maps_sec = 0, maps_sz = 0;
        uint8_t maps_attr = 0;
        if (xdvdfs_find_entry(fp, part_base, root_sec, root_sz, "maps", &maps_sec, &maps_sz, &maps_attr) &&
            (maps_attr & 0x10u)) {
            int has_midship = xdvdfs_find_entry(fp, part_base, maps_sec, maps_sz, "midship.map", NULL, NULL, NULL);
            int has_armory  = xdvdfs_find_entry(fp, part_base, maps_sec, maps_sz, "armory.map",  NULL, NULL, NULL);
            int has_intro   = xdvdfs_find_entry(fp, part_base, maps_sec, maps_sz, "005_intro.map", NULL, NULL, NULL);
            is_odst = (has_midship && has_armory && !has_intro);
        }
    }
    fclose(fp);
    return is_odst;
}

// Package drop-in, ODST setup and repair must all use the runtime's active DLC folder.
static int resolve_dlc_root(wchar_t root[PATH_CAP]) {
    DWORD n = GetEnvironmentVariableW(L"HALO3_DLC", root, PATH_CAP);
    return n ? n < PATH_CAP : join_path(root, PATH_CAP, g_cfg.data_dir, L"dlc");
}

static int check_odst_dlc_installed(void) {
    wchar_t root[PATH_CAP], base[PATH_CAP];
    if (!resolve_dlc_root(root) || !join_path(base, PATH_CAP, root, L"odst_mythic")) return 0;
    wchar_t m1[PATH_CAP], m2[PATH_CAP], m3[PATH_CAP];
    return join_path(m1, PATH_CAP, base, L"midship.map") && join_path(m2, PATH_CAP, base, L"armory.map") &&
           join_path(m3, PATH_CAP, base, L"sandbox.map") && file_exists(m1) && file_exists(m2) && file_exists(m3);
}

static uint64_t gamertag_xuid(const char *tag) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (const char *p = tag; *p; ++p) h = (h ^ (unsigned char)*p) * 0x100000001b3ull;
    return 0xE000000000000000ull | (h & 0x0000ffffffffffffull) | 2ull;
}

static int gamertag_ieq(const char *a, const char *b) {
    while (*a && *b) {
        char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
        char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
        if (ca != cb) return 0;
        a++; b++;
    }
    return *a == *b;
}

static int gamertag_valid(const char *tag) {
    if (!tag || !((tag[0] >= 'a' && tag[0] <= 'z') || (tag[0] >= 'A' && tag[0] <= 'Z'))) return 0;
    size_t n = 0;
    for (; tag[n]; ++n) {
        char c = tag[n];
        int alnum = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        if (n >= GAMERTAG_MAX || !(alnum || (c == ' ' && tag[n - 1] != ' '))) return 0;
    }
    return n > 0 && tag[n - 1] != ' ';
}

static void trim_ascii(char *s) {
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\r' || s[n - 1] == '\n' || s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = 0;
}

static void add_profile_unique(const char *tag) {
    if (!tag || !tag[0] || g_cfg.profile_count >= PROFILE_LIST_MAX) return;
    for (int i = 0; i < g_cfg.profile_count; ++i) {
        if (gamertag_ieq(g_cfg.profiles[i], tag)) return;
    }
    snprintf(g_cfg.profiles[g_cfg.profile_count], GAMERTAG_MAX + 1, "%s", tag);
    g_cfg.profile_count++;
}

// Halo Reloaded selects the renderer in [display] before invoking --play.
static int config_renderer(void) {
    wchar_t path[PATH_CAP];
    DWORD n = GetEnvironmentVariableW(L"HALO3_CONFIG", path, PATH_CAP);
    if (n >= PATH_CAP || (n && !wcscmp(path, L"0"))) return -1;
    if (!n) {
        wchar_t roaming[PATH_CAP];
        n = GetEnvironmentVariableW(L"APPDATA", roaming, PATH_CAP);
        if (!n || n >= PATH_CAP || !join_path(path, PATH_CAP, roaming, L"Halo3\\halo3.ini")) return -1;
    }
    FILE *file = _wfopen(path, L"rb");
    if (!file) return -1;
    char line[1024];
    int display = 0, result = -1;
    while (fgets(line, sizeof(line), file)) {
        char *key = line + (strncmp(line, "\xef\xbb\xbf", 3) == 0 ? 3 : 0);
        key += strspn(key, " \t");
        key[strcspn(key, ";#")] = 0;
        trim_ascii(key);
        if (*key == '[') display = !_stricmp(key, "[display]");
        char *eq = strchr(key, '=');
        if (!display || !eq) continue;
        *eq++ = 0;
        trim_ascii(key);
        if (_stricmp(key, "renderer")) continue;
        eq += strspn(eq, " \t");
        wchar_t value[16];
        if (MultiByteToWideChar(CP_UTF8, 0, eq, -1, value, 16))
            for (int r = 0; r < RENDERER_COUNT; r++)
                if (!_wcsicmp(value, k_renderer_values[r])) result = r;
    }
    fclose(file);
    return result;
}

static void load_launcher_prefs(void) {
    g_cfg.renderer_from_env = GetEnvironmentVariableW(L"HALO3_RENDERER", NULL, 0) != 0;
    g_cfg.custom_dxil_pack = GetEnvironmentVariableW(L"HALO3_SHADER_PACK_DXIL", NULL, 0) != 0;
    g_cfg.custom_dxbc_pack = GetEnvironmentVariableW(L"HALO3_SHADER_PACK_DXBC", NULL, 0) != 0;
    g_cfg.profile_count = 0;
    char saved_profile[GAMERTAG_MAX + 1] = {0};

    wchar_t ini_path[PATH_CAP];
    join_path(ini_path, PATH_CAP, g_cfg.data_dir, L"launcher.ini");
    FILE *f = _wfopen(ini_path, L"rb");
    if (f) {
        char line[PATH_CAP * 4 + 16];
        while (fgets(line, sizeof(line), f)) {
            // Strip only the record terminator. The disc path may end in spaces.
            line[strcspn(line, "\r\n")] = 0;
            if (strncmp(line, "profile=", 8) == 0) {
                snprintf(saved_profile, sizeof(saved_profile), "%s", line + 8);
                trim_ascii(saved_profile);
            } else if (strncmp(line, "skip_launcher=", 14) == 0) {
                g_cfg.skip_launcher = (atoi(line + 14) != 0);
            } else if (strncmp(line, "renderer=", 9) == 0) {
                for (int r = 0; r < RENDERER_COUNT; ++r) {
                    char value[16];
                    WideCharToMultiByte(CP_UTF8, 0, k_renderer_values[r], -1, value, sizeof(value), NULL, NULL);
                    if (strcmp(line + 9, value) == 0) g_cfg.renderer = r;
                }
            } else if (strncmp(line, "disc_path=", 10) == 0) {
                wchar_t path[PATH_CAP];
                if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, line + 10, -1, path, PATH_CAP))
                    wcscpy(g_cfg.saved_disc_path, path);
            } else if (strncmp(line, "channel=", 8) == 0) {
                // "beta" or "release". Launchers that took access codes wrote "" when nothing was chosen, and the
                // beta's own line ("beta") when it was.
                g_cfg.channel = strcmp(line + 8, "beta") == 0      ? CHANNEL_BETA :
                                strcmp(line + 8, "release") == 0   ? CHANNEL_RELEASE : CHANNEL_UNSET;
            }
        }
        fclose(f);
    }
    if (direct_play || prepare_only || g_cfg.renderer == RENDERER_AUTO) {
        int selected = config_renderer();
        if (selected >= 0) g_cfg.renderer = selected;
    }


    wchar_t cat_path[PATH_CAP];
    join_path(cat_path, PATH_CAP, g_cfg.data_dir, L"profiles\\catalog.txt");
    char catalog_tmp[PROFILE_LIST_MAX][GAMERTAG_MAX + 1];
    int catalog_n = 0;
    FILE *cf = _wfopen(cat_path, L"rb");
    if (cf) {
        char line[128];
        if (fgets(line, sizeof(line), cf) && strncmp(line, "H3PROFILES 1", 12) == 0) {
            while (fgets(line, sizeof(line), cf) && catalog_n < PROFILE_LIST_MAX) {
                trim_ascii(line);
                if (strlen(line) >= 18 && line[16] == ' ') {
                    const char *gt = line + 17;
                    if (gamertag_valid(gt)) {
                        snprintf(catalog_tmp[catalog_n++], GAMERTAG_MAX + 1, "%s", gt);
                    }
                }
            }
        }
        fclose(cf);
    }

    if (!g_cfg.profile_from_cli) {
        wchar_t env_w[64] = {0};
        char env_a[64] = {0};
        DWORD length = GetEnvironmentVariableW(L"HALO3_PROFILE_NAME", env_w, 64);
        if (!length) length = GetEnvironmentVariableW(L"HALO3_GAMERTAG", env_w, 64);
        if (length && length < 64 &&
            WideCharToMultiByte(CP_UTF8, 0, env_w, -1, env_a, sizeof(env_a), NULL, NULL) &&
            gamertag_valid(env_a)) {
            snprintf(g_cfg.profile_name, sizeof(g_cfg.profile_name), "%.*s", GAMERTAG_MAX, env_a);
        } else if (saved_profile[0] && gamertag_valid(saved_profile)) {
            snprintf(g_cfg.profile_name, sizeof(g_cfg.profile_name), "%s", saved_profile);
        } else {
            snprintf(g_cfg.profile_name, sizeof(g_cfg.profile_name), "Player 1");
        }
    }

    add_profile_unique(g_cfg.profile_name);
    add_profile_unique("Player 1");
    for (int i = 0; i < catalog_n; ++i) add_profile_unique(catalog_tmp[i]);
}

static int write_launcher_prefs(const wchar_t *path, const wchar_t *disc) {
    FILE *f = _wfopen(path, L"wb");
    if (!f) return 0;
    int ok = fprintf(f, "profile=%s\nskip_launcher=%d\n",
            g_cfg.profile_name[0] ? g_cfg.profile_name : "Player 1",
            g_cfg.skip_launcher ? 1 : 0) >= 0;
    if (disc[0]) {
        char utf8[PATH_CAP * 4];
        ok = ok && WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, disc, -1,
                                       utf8, sizeof(utf8), NULL, NULL) &&
             fprintf(f, "disc_path=%s\n", utf8) >= 0;
    }
    if (g_cfg.channel != CHANNEL_UNSET)
        ok = ok && fprintf(f, "channel=%s\n", g_cfg.channel == CHANNEL_BETA ? "beta" : "release") >= 0;
    if (g_cfg.renderer != RENDERER_AUTO)
        ok = ok && fprintf(f, "renderer=%ls\n", k_renderer_values[g_cfg.renderer]) >= 0;
    return fclose(f) == 0 && ok;
}

static int save_launcher_prefs(void) {
    ensure_dir_recursive(g_cfg.data_dir);
    wchar_t ini_path[PATH_CAP], tmp[PATH_CAP];
    if (!join_path(ini_path, PATH_CAP, g_cfg.data_dir, L"launcher.ini") ||
        !format_wide(tmp, PATH_CAP, L"%ls.%lu.tmp", ini_path, GetCurrentProcessId()))
        return 0;
    if (!write_launcher_prefs(tmp, g_cfg.saved_disc_path) ||
        !MoveFileExW(tmp, ini_path, MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmp);
        return 0;
    }
    return 1;
}

static void saved_gamertag_spelling(char *tag);

static int commit_selected_profile(wchar_t *err_out, size_t err_cap) {
    // What was typed only replaces the saved gamertag once it is known to be a good one.
    char typed[64] = {0};
    snprintf(typed, sizeof(typed), "%s", g_cfg.profile_name);
    if (g_ui.edit_profile) {
        wchar_t wbuf[64] = {0};
        GetWindowTextW(g_ui.edit_profile, wbuf, 63);
        typed[0] = 0;
        WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, typed, sizeof(typed), NULL, NULL);
    }

    char cleaned[GAMERTAG_MAX + 1];
    const char *p = typed;
    while (*p == ' ') p++;
    trim_ascii(typed);
    if (strlen(p) > GAMERTAG_MAX) p = "?";
    snprintf(cleaned, sizeof(cleaned), "%.*s", GAMERTAG_MAX, *p ? p : "Player 1");

    if (!gamertag_valid(cleaned)) {
        if (err_out) format_wide(err_out, err_cap, L"A gamertag starts with a letter and has up to 15 letters, numbers and single spaces.");
        return 0;
    }
    saved_gamertag_spelling(cleaned);
    snprintf(g_cfg.profile_name, sizeof(g_cfg.profile_name), "%s", cleaned);
    add_profile_unique(cleaned);
    save_launcher_prefs();

    if (!gamertag_ieq(cleaned, "Player 1") && !gamertag_ieq(cleaned, "Player 2") &&
        !gamertag_ieq(cleaned, "Player 3") && !gamertag_ieq(cleaned, "Player 4")) {
        wchar_t prof_dir[PATH_CAP], cat_path[PATH_CAP];
        join_path(prof_dir, PATH_CAP, g_cfg.data_dir, L"profiles");
        ensure_dir_recursive(prof_dir);
        join_path(cat_path, PATH_CAP, prof_dir, L"catalog.txt");

        int exists = 0, has_header = 0, entry_count = 0;
        char xuid_hex[17];
        snprintf(xuid_hex, sizeof(xuid_hex), "%016llX", (unsigned long long)gamertag_xuid(cleaned));
        FILE *rf = _wfopen(cat_path, L"rb");
        if (rf) {
            char line[128];
            if (fgets(line, sizeof(line), rf) && strncmp(line, "H3PROFILES 1", 12) == 0) {
                has_header = 1;
                while (fgets(line, sizeof(line), rf)) {
                    trim_ascii(line);
                    if (strlen(line) >= 18 && line[16] == ' ') {
                        entry_count++;
                        if (gamertag_ieq(line + 17, cleaned) || _strnicmp(line, xuid_hex, 16) == 0) {
                            exists = 1;
                        }
                    }
                }
            }
            fclose(rf);
        }
        // Engine catalog_parse() allows at most PROFILE_CREATED_MAX (12) created entries
        if (!exists && entry_count < 12) {
            FILE *wf = _wfopen(cat_path, has_header ? L"ab" : L"wb");
            if (wf) {
                if (!has_header) fprintf(wf, "H3PROFILES 1\n");
                fprintf(wf, "%s %s\n", xuid_hex, cleaned);
                fclose(wf);
            }
        }
    }
    return 1;
}

static int file_is_newer(const wchar_t *a, const wchar_t *b) {
    WIN32_FILE_ATTRIBUTE_DATA fa, fb;
    if (!GetFileAttributesExW(a, GetFileExInfoStandard, &fa)) return 0;
    if (!GetFileAttributesExW(b, GetFileExInfoStandard, &fb)) return 1;
    return CompareFileTime(&fa.ftLastWriteTime, &fb.ftLastWriteTime) > 0;
}

static void parent_dir(const wchar_t *path, wchar_t *out, size_t cap) {
    wcsncpy(out, path, cap - 1);
    out[cap - 1] = 0;
    wchar_t *slash = wcsrchr(out, L'\\');
    wchar_t *fslash = wcsrchr(out, L'/');
    if (fslash && (!slash || fslash > slash)) slash = fslash;
    if (slash == out || (slash == out + 2 && out[1] == L':')) slash[1] = 0;
    else if (slash) *slash = 0;
    else out[0] = 0;
}

#include "launcher_saves_windows.h"

static int normalize_disc_dir(wchar_t out[PATH_CAP], const wchar_t *path) {
    wchar_t candidate[PATH_CAP];
    if (!absolute_path(candidate, path)) return 0;
    size_t len = wcslen(candidate);
    while (len > 3 && (candidate[len - 1] == L'\\' || candidate[len - 1] == L'/')) candidate[--len] = 0;
    if (!is_valid_disc_dir(candidate)) {
        const wchar_t *name = wcsrchr(candidate, L'\\');
        if (!name || _wcsicmp(name + 1, L"maps") != 0) return 0;
        wchar_t parent[PATH_CAP];
        parent_dir(candidate, parent, PATH_CAP);
        if (!is_valid_disc_dir(parent)) return 0;
        wcscpy(candidate, parent);
    }
    wcscpy(out, candidate);
    return 1;
}

static void write_console_or_stdout(const char *utf8) {
    DWORD len = (DWORD)strlen(utf8);
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    if (h && h != INVALID_HANDLE_VALUE) {
        DWORD mode = 0, written = 0;
        if (GetConsoleMode(h, &mode)) {
            WriteConsoleA(h, utf8, len, &written, NULL);
            return;
        }
        if (WriteFile(h, utf8, len, &written, NULL) && written > 0) {
            return;
        }
    }
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        h = GetStdHandle(STD_OUTPUT_HANDLE);
        if (h && h != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(h, utf8, len, &written, NULL);
        }
    }
}

static void launcher_error(const wchar_t *message, const wchar_t *title) {
    if (prepare_only || (direct_play && !reloaded_play)) {
        char text[4096];
        if (WideCharToMultiByte(CP_UTF8, 0, message, -1, text, sizeof(text), NULL, NULL))
            write_console_or_stdout(text);
        write_console_or_stdout("\r\n");
    } else {
        MessageBoxW(NULL, message, title, MB_ICONERROR);
    }
}

static void print_version(void) {
    char ver[128], abi[64], buf[512];
    WideCharToMultiByte(CP_UTF8, 0, g_cfg.local_version, -1, ver, sizeof(ver), NULL, NULL);
    WideCharToMultiByte(CP_UTF8, 0, g_cfg.shader_abi, -1, abi, sizeof(abi), NULL, NULL);
    snprintf(buf, sizeof(buf), "Halo 3 Reloaded %s (Windows, shader ABI %s)\r\n",
             ver[0] ? ver : "unknown", abi[0] ? abi : "unknown");
    write_console_or_stdout(buf);
}

static void print_help(void) {
    static const char *help =
        "Halo 3 Reloaded - native 64-bit PC port of Halo 3 (Windows)\r\n"
        "\r\n"
        "Usage:\r\n"
        "  Halo3.exe [C:\\path\\to\\Halo3.iso | C:\\path\\to\\halo3-disc] [options]\r\n"
        "\r\n"
        "Double-click Halo3.exe for guided first-time setup (select your retail Halo 3\r\n"
        "Xbox 360 .iso and play). Hold Shift while launching or pass --setup to reopen Setup.\r\n"
        "\r\n"
        "Disc & Setup:\r\n"
        "  --prepare               Prepare --disc DIR and optional --odst-dlc=ISO without a window, then exit\r\n"
        "  --play                  Start the prepared game directly\r\n"
        "  --setup                 Open the Setup & Maintenance window\r\n"
        "  --iso PATH              Retail Halo 3 Xbox 360 .iso (XGD2/Redump/raw XISO)\r\n"
        "  --disc PATH             Extracted Halo 3 disc directory\r\n"
        "  --dlc PATH              DLC map packs directory (STFS LIVE/PIRS/CON)\r\n"
        "  --data PATH             Override user data and extract the disc into PATH\\disc\r\n"
        "  --config PATH           Path to halo3.ini config file\r\n"
#ifndef HALO3_RELEASE_BUILD
        "  --shader-pack PATH      Override Pack v3 shader pack path\r\n"
#endif
        "  --reextract             Re-extract ISO even if cached disc exists\r\n"
        "  --rebuild-shaders       Re-translate Pack v3 shaders\r\n"
        "  -j, --jobs N            Shader translation threads\r\n"
        "\r\n"
        "Graphics, Input & Multiplayer:\r\n"
        "  --res WxH               Window resolution (e.g. 1920x1080, 3840x2160)\r\n"
        "  --window-mode MODE      windowed, borderless, fullscreen\r\n"
        "  --renderer NAME         auto, vulkan, d3d12, d3d11\r\n"
#ifndef HALO3_RELEASE_BUILD
        "  --scale 1|2|3           Internal render scale (1=720p, 2=1440p, 3=4K)\r\n"
#endif
        "  --fps N                 Target frame rate (30, 60, 120, 240, or 0 uncapped)\r\n"
#ifndef HALO3_RELEASE_BUILD
        "  --interpolate 0|1       Toggle high-Hz frame interpolation\r\n"
        "  --no-interpolate        Shorthand for --interpolate 0\r\n"
#endif
        "  --vsync 0|1             Toggle VSync\r\n"
#ifndef HALO3_RELEASE_BUILD
        "  --gamma N               Display gamma curve (0..3)\r\n"
        "  --gpu N                 Select Vulkan GPU index\r\n"
        "  --raw-mouse             Enable raw mouse-look\r\n"
        "  --mouse-capture         Capture cursor to window\r\n"
#endif
        "  --mouse-sens FLOAT      Mouse sensitivity multiplier\r\n"
#ifndef HALO3_RELEASE_BUILD
        "  --players 1..4          Local split-screen players\r\n"
        "  --guests 0..3           Local guest players\r\n"
        "  --coop-4p               Allow 4-player local Campaign co-op\r\n"
#endif
        "  --gamertag NAME         Local profile / Halo 3 Online gamertag\r\n"
#ifndef HALO3_RELEASE_BUILD
        "  --audio-backend NAME    Audio backend\r\n"
        "  --audio-channels 2|6    Audio channels\r\n"
        "  --no-audio              Disable audio output\r\n"
#endif
        "  --voice / --no-voice    Enable or disable microphone voice chat\r\n"
#ifndef HALO3_RELEASE_BUILD
        "  --lan                   Enable System Link LAN over UDP\r\n"
        "  --lan-port PORT         System Link UDP port\r\n"
        "  --lan-addr IP           System Link bind address\r\n"
        "  --lan-slots N           Multi-instance LAN slot count\r\n"
        "  --lan-peer IP[:PORT]    Additional LAN peer\r\n"
#endif
        "  --live URL              Halo 3 Online server URL\r\n"
#ifndef HALO3_RELEASE_BUILD
        "  --live-account PATH     Xbox Live account token JSON path\r\n"
        "  --map NAME              Quick-boot directly into a map\r\n"
        "  --frame-stats N         Print frame timing stats every N frames\r\n"
#endif
        "  --update / --no-update  Force or skip automatic update check\r\n"
        "  --version               Print bundled version and exit\r\n";
    write_console_or_stdout(help);
}

static int valid_pe(const wchar_t *path) {
    if (!file_exists(path)) return 0;
    FILE *f = _wfopen(path, L"rb");
    if (!f) return 0;
    uint8_t header[64], signature[4];
    int valid = 0;
    if (fread(header, 1, sizeof(header), f) == sizeof(header) && header[0] == 'M' && header[1] == 'Z') {
        uint32_t offset = (uint32_t)header[60] | ((uint32_t)header[61] << 8) |
                          ((uint32_t)header[62] << 16) | ((uint32_t)header[63] << 24);
        valid = _fseeki64(f, offset, SEEK_SET) == 0 &&
                fread(signature, 1, sizeof(signature), f) == sizeof(signature) &&
                memcmp(signature, "PE\0\0", sizeof(signature)) == 0;
    }
    fclose(f);
    return valid;
}

// Check the pack header, file length and table checksum before offering Play.
static int shader_pack_abi(const wchar_t *path) {
    if (!file_exists(path)) return 0;
    FILE *f = _wfopen(path, L"rb");
    if (!f) return 0;

    union {
        struct s_shader_pack_file_header v2;
        struct s_shader_pack_file_header_v3 v3;
    } header;
    int abi = 0;
    if (fread(&header, 1, sizeof(header), f) != sizeof(header) ||
        header.v3.magic != SHADER_PACK_MAGIC ||
        _fseeki64(f, 0, SEEK_END) != 0 ||
        _ftelli64(f) != (int64_t)header.v3.file_size)
        goto done;

    uint32_t header_size, blob_offset, table_crc;
    int version_abi;
    if (header.v3.version == SHADER_PACK_VERSION_XENOS && header.v3.module_count && header.v3.xenos_count) {
        version_abi = (int)header.v3.abi_version;
        if (version_abi != XE_ABI_VERSION && version_abi != XE_ABI_VERSION_BINDLESS &&
            version_abi != XE_ABI_VERSION_VIEWS) goto done;
        header_size = version_abi == XE_ABI_VERSION_BINDLESS ? sizeof(struct s_shader_pack_file_header_v3_abi6)
                                                            : sizeof(header.v3);
        blob_offset = header.v3.blob_offset;
        table_crc = header.v3.table_crc32;
        if (header.v3.blob_size != header.v3.file_size - blob_offset) goto done;
    } else if (header.v2.version == SHADER_PACK_VERSION && header.v2.module_count && header.v2.microcode_count) {
        version_abi = SHADER_PACK_VERSION;
        header_size = sizeof(header.v2);
        blob_offset = header.v2.blob_offset;
        table_crc = header.v2.table_crc32;
        if (header.v2.blob_size != header.v2.file_size - blob_offset) goto done;
    } else {
        goto done;
    }
    if (header.v3.header_size != header_size || blob_offset <= header_size || blob_offset >= header.v3.file_size ||
        _fseeki64(f, header_size, SEEK_SET) != 0)
        goto done;

    uint32_t crc_table[256];
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t entry = i;
        for (int bit = 0; bit < 8; ++bit)
            entry = (entry >> 1) ^ ((entry & 1u) ? 0xedb88320u : 0);
        crc_table[i] = entry;
    }
    uint32_t crc = 0xffffffffu;
    uint8_t bytes[8192];
    for (uint32_t remaining = blob_offset - header_size; remaining > 0;) {
        size_t n = remaining < sizeof(bytes) ? remaining : sizeof(bytes);
        if (fread(bytes, 1, n, f) != n) goto done;
        for (size_t i = 0; i < n; ++i)
            crc = (crc >> 8) ^ crc_table[(crc ^ bytes[i]) & 0xffu];
        remaining -= (uint32_t)n;
    }
    if ((crc ^ 0xffffffffu) == table_crc) abi = version_abi;

done:
    fclose(f);
    return abi;
}

// Only choose between launcher-owned destinations. A selected folder or a
// saved disc_path is a source, never a path to rename or delete.
static const wchar_t *managed_disc_root(void) {
    if (!g_cfg.install_data[0] || g_cfg.data_chosen) return g_cfg.data_dir;
    wchar_t path[PATH_CAP];
    if (join_path(path, PATH_CAP, g_cfg.install_data, L"disc") &&
        !_wcsicmp(path, g_cfg.saved_disc_path)) return g_cfg.install_data;
    // A missing mainmenu.map can mean damage. Repair the existing extraction
    // in place, including a swap interrupted after the backup rename.
    if ((join_path(path, PATH_CAP, g_cfg.data_dir, L"disc") && dir_exists(path)) ||
        (join_path(path, PATH_CAP, g_cfg.data_dir, L"disc.bak") && dir_exists(path)))
        return g_cfg.data_dir;
    return g_cfg.install_data;
}

static int select_setup_disc(void) {
    if (g_cfg.disc_path[0])
        return normalize_disc_dir(g_cfg.disc_path, g_cfg.disc_path);
    if (g_cfg.saved_disc_path[0] && normalize_disc_dir(g_cfg.disc_path, g_cfg.saved_disc_path))
        return 1;
    wchar_t cached[PATH_CAP];
    if (join_path(cached, PATH_CAP, managed_disc_root(), L"disc") && normalize_disc_dir(g_cfg.disc_path, cached))
        return 1;
    if (join_path(cached, PATH_CAP, g_cfg.here_dir, L"disc") && normalize_disc_dir(g_cfg.disc_path, cached))
        return 1;
    return 0;
}

// An empty preference has always meant data_dir\disc. Record the installed
// path explicitly so a later AppData extraction cannot silently take priority.
static const wchar_t *disc_preference(const wchar_t *disc) {
    wchar_t cached[PATH_CAP];
    join_path(cached, PATH_CAP, g_cfg.data_dir, L"disc");
    return _wcsicmp(disc, cached) == 0 ? L"" : disc;
}

// The ABI of the managed pack for this PC (launcher_vulkan_probe.h): HALO3_XENOS_ABI=5 / 7, else the probe; once.
static int managed_pack_abi(void) {
    static int abi;
    if (abi) return abi;
    wchar_t text[16];
    DWORD len = GetEnvironmentVariableW(L"HALO3_XENOS_ABI", text, 16);
    if (len == 1 && (text[0] == L'5' || text[0] == L'7')) {
        abi = text[0] == L'7' ? XE_ABI_VERSION_VIEWS : XE_ABI_VERSION;
        return abi;
    }
    int device = -1;
    len = GetEnvironmentVariableW(L"HALO3_VULKAN_DEVICE", text, 16);
    if (len > 0 && len < 16) device = _wtoi(text);
    abi = XE_ABI_VERSION;
    HMODULE loader = LoadLibraryW(L"vulkan-1.dll");
    if (loader) {
        PFN_vkGetInstanceProcAddr get_proc = NULL;
        FARPROC proc = GetProcAddress(loader, "vkGetInstanceProcAddr");
        memcpy(&get_proc, &proc, sizeof(proc));
        abi = launcher_vulkan_probe_abi(get_proc, device);
        FreeLibrary(loader);
    }
    return abi;
}

static int managed_pack_current(void) {
    int abi = shader_pack_abi(g_cfg.shader_pack);
    if (abi != managed_pack_abi() &&
        !(abi == XE_ABI_VERSION_BINDLESS && managed_pack_abi() == XE_ABI_VERSION)) return 0;
    wchar_t pack_dir[PATH_CAP], sidecar[PATH_CAP], text[64];
    parent_dir(g_cfg.shader_pack, pack_dir, PATH_CAP);
    if (g_cfg.shader_abi[0]) {
        join_path(sidecar, PATH_CAP, pack_dir, L"abi.txt");
        read_small_text_file(sidecar, text, 64);
        if (wcscmp(text, g_cfg.shader_abi) != 0) return 0;
    }
    if (check_odst_dlc_installed()) {
        join_path(sidecar, PATH_CAP, pack_dir, L"dlc.txt");
        read_small_text_file(sidecar, text, 64);
        if (wcscmp(text, L"1") != 0) return 0;
    }
    return 1;
}

// Normal setup builds just the selected pack. Auto asks for Direct3D packs
// only if the runtime exhausted the available backends during startup.
static int prepare_fallback, preparing_direct;
// The desktop launcher publishes only the base pack from its staging directory.
// Build optional packs on first Play in the final data directory.
static int staging_base_only(void) {
    return prepare_only && GetEnvironmentVariableW(L"RECOMPLAUNCHER", NULL, 0) != 0;
}

static int selected_renderer(void) {
    if (!g_cfg.renderer_from_env) return g_cfg.renderer;
    wchar_t value[16];
    DWORD n = GetEnvironmentVariableW(L"HALO3_RENDERER", value, 16);
    if (n && n < 16)
        for (int r = 0; r < RENDERER_COUNT; r++)
            if (!_wcsicmp(value, k_renderer_values[r])) return r;
    return RENDERER_AUTO;
}

// Whether the game can find Direct3D 12 (stock Vista, 7 and 8.1 lack it): d3d12.dll beside bin\halo3.exe, or where
// Windows looks for it, as a data file so none of its code runs.
static int d3d12_installed(void) {
    static int known = -1;
    if (known < 0) {
        wchar_t local[PATH_CAP];
        HMODULE dll = LoadLibraryExW(L"d3d12.dll", NULL, LOAD_LIBRARY_AS_DATAFILE);
        known = dll != NULL || (join_path(local, PATH_CAP, g_cfg.bin_dir, L"d3d12.dll") && file_exists(local));
        if (dll) FreeLibrary(dll);
    }
    return known;
}

static int dxil_pack_wanted(void) {
    if (staging_base_only() || g_cfg.custom_shader_pack || g_cfg.custom_dxil_pack || !d3d12_installed()) return 0;
    if (!prepare_fallback && selected_renderer() != RENDERER_D3D12) return 0;
    wchar_t dxc[PATH_CAP];
    return join_path(dxc, PATH_CAP, g_cfg.bin_dir, L"dxc\\dxc.exe") && file_exists(dxc);
}

static int direct_pack_path(wchar_t *out, size_t cap, const wchar_t *name) {
    wchar_t pack_dir[PATH_CAP];
    parent_dir(g_cfg.shader_pack, pack_dir, PATH_CAP);
    return join_path(out, cap, pack_dir, name);
}

static int direct_pack_valid(const wchar_t *path, uint32_t format) {
    FILE *f = _wfopen(path, L"rb");
    if (!f) return 0;
    struct s_shader_pack_file_header_v4 header;
    int ok = fread(&header, 1, sizeof(header), f) == sizeof(header) && header.v3.magic == SHADER_PACK_MAGIC &&
             header.v3.version == SHADER_PACK_VERSION_XENOS_DXIL && header.v3.module_count && header.v3.xenos_count &&
             header.module_format == format &&
             _fseeki64(f, 0, SEEK_END) == 0 && _ftelli64(f) == (int64_t)header.v3.file_size;
    fclose(f);
    return ok;
}

// Match optional packs to the base pack published by Halo Reloaded, even
// when two disc installations have the same version and DLC selection.
static void direct_pack_stamp(wchar_t *out, size_t cap, int built, const wchar_t *staged_hashes) {
    wchar_t path[PATH_CAP];
    uint64_t hashes[2] = {0};
    if (staged_hashes || join_path(path, PATH_CAP, g_cfg.data_dir, L"setup.hashes")) {
        FILE *f = _wfopen(staged_hashes ? staged_hashes : path, L"rb");
        if (f) {
            if (fread(hashes, sizeof(hashes), 1, f) != 1) hashes[0] = hashes[1] = 0;
            fclose(f);
        }
    }
    format_wide(out, cap, L"%ls|%ls|dlc%d|%016llx%016llx", built ? L"ok" : L"failed",
                g_cfg.shader_abi[0] ? g_cfg.shader_abi : L"-", check_odst_dlc_installed(),
                (unsigned long long)hashes[0], (unsigned long long)hashes[1]);
}

static int dxbc_pack_wanted(void) {
    return !staging_base_only() && !g_cfg.custom_shader_pack && !g_cfg.custom_dxbc_pack &&
           (prepare_fallback || selected_renderer() == RENDERER_D3D11);
}

// A failed build settles setup but must never expose a stale pack to the game.
static int direct_pack_current(int dxil, int allow_failed, wchar_t *pack) {
    wchar_t stamp[PATH_CAP], text[128], want[128];
    if (!direct_pack_path(stamp, PATH_CAP, dxil ? L"dxil.txt" : L"dxbc.txt") ||
        !direct_pack_path(pack, PATH_CAP, dxil ? L"halo3_shaders_dxil.pack" : L"halo3_shaders_dxbc.pack"))
        return 0;
    read_small_text_file(stamp, text, 128);
    direct_pack_stamp(want, 128, 0, NULL);
    if (allow_failed && !wcscmp(text, want)) return 1;
    direct_pack_stamp(want, 128, 1, NULL);
    return !wcscmp(text, want) && direct_pack_valid(pack, dxil ? SHADER_PACK_MODULE_FORMAT_DXIL : SHADER_PACK_MODULE_FORMAT_DXBC);
}

static int dxil_pack_current(void) {
    wchar_t pack[PATH_CAP];
    return !dxil_pack_wanted() || direct_pack_current(1, 1, pack);
}

static int dxbc_pack_current(void) {
    wchar_t pack[PATH_CAP];
    return !dxbc_pack_wanted() || direct_pack_current(0, 1, pack);
}

static int check_base_ready(wchar_t *reason_out, size_t reason_cap) {
    if (reason_out && reason_cap) reason_out[0] = 0;
    if (g_cfg.iso_path[0]) {
        if (reason_out) format_wide(reason_out, reason_cap, g_cfg.reextract ?
                                   L"Re-extracting the selected Halo 3 ISO..." : L"Preparing the selected Halo 3 ISO...");
        return 0;
    }
    if (!select_setup_disc()) {
        if (reason_out) format_wide(reason_out, reason_cap, L"Select your retail Halo 3 ISO or extracted disc folder.");
        return 0;
    }
    if (!game_path_supported(g_cfg.disc_path, sizeof("\\maps\\mainmenu.map") - 1)) {
        if (reason_out) format_wide(reason_out, reason_cap, L"The disc path is too long or uses characters the game cannot open.");
        return 0;
    }
    if (g_cfg.custom_shader_pack && !shader_pack_abi(g_cfg.shader_pack)) {
        if (reason_out) format_wide(reason_out, reason_cap, L"The specified Vulkan shader pack is missing, corrupt, or incompatible.");
        return 0;
    }

    wchar_t pe[PATH_CAP], xex[PATH_CAP];
    join_path(pe, PATH_CAP, g_cfg.data_dir, L"default.pe");
    join_path(xex, PATH_CAP, g_cfg.disc_path, L"default.xex");
    if (!valid_pe(pe) || file_is_newer(xex, pe) ||
        _wcsicmp(disc_preference(g_cfg.disc_path), disc_preference(g_cfg.saved_disc_path)) != 0) {
        if (reason_out) format_wide(reason_out, reason_cap, L"Updating retail executable data...");
        return 0;
    }
    if (!g_cfg.custom_shader_pack && (g_cfg.rebuild_shaders || !managed_pack_current())) {
        if (reason_out) format_wide(reason_out, reason_cap, L"The managed Vulkan shader pack needs rebuilding.");
        return 0;
    }
    return 1;
}

static int check_setup_ready(wchar_t *reason_out, size_t reason_cap) {
    if (!check_base_ready(reason_out, reason_cap)) return 0;
    if (!dxil_pack_current()) {
        if (reason_out) format_wide(reason_out, reason_cap, L"The Direct3D 12 shaders need building.");
        return 0;
    }
    if (!dxbc_pack_current()) {
        if (reason_out) format_wide(reason_out, reason_cap, L"The Direct3D 11 shaders need building.");
        return 0;
    }
    return 1;
}

static void ui_set_status(int pct, int err, const wchar_t *stage, const wchar_t *detail) {
    EnterCriticalSection(&g_ui.lock);
    if (pct >= 0) g_ui.progress_pct = pct;
    g_ui.has_error = err;
    if (stage) {
        wcsncpy(g_ui.stage_text, stage, 255);
        g_ui.stage_text[255] = 0;
    }
    if (detail) {
        wcsncpy(g_ui.detail_text, detail, 511);
        g_ui.detail_text[511] = 0;
    }
    LeaveCriticalSection(&g_ui.lock);
    if ((g_cfg.requested_abi || preparing_direct) && !err && pct >= 0) {
        char line[96];
        snprintf(line, sizeof(line), "PROGRESS %d HALO3_SHADER_REPAIR\r\n", pct);
        write_console_or_stdout(line);
    } else if (prepare_only && stage && !err && pct >= 0) {
        char label[1024], line[1100];
        if (WideCharToMultiByte(CP_UTF8, 0, stage, -1, label, sizeof(label), NULL, NULL)) {
            snprintf(line, sizeof(line), "progress %.2g %s\r\n", pct / 100.0, label);
            write_console_or_stdout(line);
        }
    }
    if (g_ui.hwnd) {
        PostMessageW(g_ui.hwnd, WM_APP_PROGRESS, 0, 0);
    }
}

// Encode arguments using the Windows CRT backslash and quote rules.
static int build_command_line(wchar_t *out, size_t cap, const wchar_t *const argv[]) {
    if (!cap) return 0;
    out[0] = 0;
    size_t used = 0;
    for (size_t arg = 0; argv[arg]; ++arg) {
        if (cap - used < (arg ? 4u : 3u)) return 0;
        if (arg) out[used++] = L' ';
        out[used++] = L'"';
        const wchar_t *p = argv[arg];
        for (;;) {
            size_t slashes = 0;
            while (*p == L'\\') {
                ++slashes;
                ++p;
            }
            if (*p == L'"' || !*p) slashes *= 2;
            if (*p == L'"') ++slashes;
            if (slashes + (*p ? 3u : 2u) > cap - used) return 0;
            while (slashes > 0) {
                out[used++] = L'\\';
                --slashes;
            }
            if (!*p) break;
            out[used++] = *p++;
        }
        out[used++] = L'"';
    }
    out[used] = 0;
    return 1;
}

// Run a child tool with CREATE_NO_WINDOW, piping stdout/stderr to setup.log and parsing
// `PROGRESS <0..100> <message>` lines into [pct_start .. pct_end].
static int run_tool_with_progress(const wchar_t *const argv[], HANDLE log_file,
                                  int pct_start, int pct_end, const wchar_t *stage_label,
                                  wchar_t *last_err, size_t last_err_cap) {
    if (InterlockedCompareExchange(&g_ui.cancel_requested, 0, 0)) return -2;

    wchar_t cmd[CMD_CAP];
    if (!build_command_line(cmd, CMD_CAP, argv)) {
        format_wide(last_err, last_err_cap, L"The helper command line is too long.");
        return -1;
    }

    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE read_pipe = NULL, write_pipe = NULL;
    if (!CreatePipe(&read_pipe, &write_pipe, &sa, 0)) return -1;
    SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = write_pipe;
    si.hStdError = write_pipe;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(pi));
    DWORD flags = CREATE_NO_WINDOW;
    if (!CreateProcessW(argv[0], cmd, NULL, NULL, TRUE, flags, NULL, g_cfg.data_dir, &si, &pi)) {
        DWORD error = GetLastError();
        CloseHandle(read_pipe);
        CloseHandle(write_pipe);
        format_wide(last_err, last_err_cap, L"Failed to launch helper tool (error %lu).", error);
        return -1;
    }
    CloseHandle(write_pipe);
    CloseHandle(pi.hThread);

    EnterCriticalSection(&g_ui.lock);
    g_ui.active_child = pi.hProcess;
    if (InterlockedCompareExchange(&g_ui.cancel_requested, 0, 0)) TerminateProcess(pi.hProcess, 1);
    LeaveCriticalSection(&g_ui.lock);

    char chunk[1024];
    char line[1024];
    size_t line_len = 0;
    DWORD nread = 0;
    for (;;) {
        int eof = !ReadFile(read_pipe, chunk, sizeof(chunk), &nread, NULL) || !nread;
        if (eof) nread = 0;
        if (log_file && log_file != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(log_file, chunk, nread, &written, NULL);
        }
        if (g_cfg.headless) {
            HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
            if (hOut && hOut != INVALID_HANDLE_VALUE) {
                DWORD w = 0;
                WriteFile(hOut, chunk, nread, &w, NULL);
            }
        }
        // Flush a final diagnostic even if the helper died before writing a newline.
        // The synthetic delimiter never enters setup.log or stdout.
        if (eof) {
            if (!line_len) break;
            chunk[0] = '\n';
            nread = 1;
        }
        for (DWORD i = 0; i < nread; ++i) {
            char c = chunk[i];
            if (c == '\r') continue;
            if (c == '\n') {
                line[line_len] = 0;
                if (strncmp(line, "PROGRESS ", 9) == 0) {
                    char *endp = NULL;
                    long p = strtol(line + 9, &endp, 10);
                    if (p < 0) p = 0;
                    if (p > 100) p = 100;
                    const char *msg = (endp && *endp == ' ') ? (endp + 1) : "";
                    int mapped = pct_start + (int)((p * (pct_end - pct_start)) / 100);
                    wchar_t wmsg[512] = {0};
                    MultiByteToWideChar(CP_UTF8, 0, msg, -1, wmsg, 511);
                    ui_set_status(mapped, 0, stage_label, wmsg);
                } else if (line[0] == '[') {
                    int cur = 0, tot = 0;
                    if (sscanf(line, "[%d/%d]", &cur, &tot) == 2 && tot > 0) {
                        int p = (cur * 92) / tot;
                        int mapped = pct_start + (p * (pct_end - pct_start)) / 100;
                        wchar_t wline[512] = {0};
                        MultiByteToWideChar(CP_UTF8, 0, line, -1, wline, 511);
                        ui_set_status(mapped, 0, stage_label, wline);
                    } else if (strncmp(line, "[ SPA ]", 7) == 0) {
                        int mapped = pct_start + (96 * (pct_end - pct_start)) / 100;
                        ui_set_status(mapped, 0, stage_label, L"Extracting 79 Halo 3 achievements & icons (1,750 G)...");
                    }
                } else if (line_len > 0) {
                    wchar_t wline[sizeof(line)] = {0};
                    MultiByteToWideChar(CP_UTF8, 0, line, -1, wline, sizeof(line));
                    wcsncpy(last_err, wline, last_err_cap - 1);
                    last_err[last_err_cap - 1] = 0;
                }
                line_len = 0;
            } else if (line_len < sizeof(line) - 1) {
                line[line_len++] = c;
            }
        }
        if (eof) break;
    }
    CloseHandle(read_pipe);

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exit_code = 1;
    GetExitCodeProcess(pi.hProcess, &exit_code);

    EnterCriticalSection(&g_ui.lock);
    g_ui.active_child = NULL;
    LeaveCriticalSection(&g_ui.lock);
    CloseHandle(pi.hProcess);

    if (InterlockedCompareExchange(&g_ui.cancel_requested, 0, 0)) return -2;
    return (int)exit_code;
}

typedef struct {
    wchar_t path[PATH_CAP];
    wchar_t tmp[PATH_CAP];
    wchar_t backup[PATH_CAP];
    int had_previous;
} SetupFile;

static int remove_setup_file(const wchar_t *path) {
    if (DeleteFileW(path)) return 1;
    DWORD error = GetLastError();
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

static int prepare_setup_file(SetupFile *file, const wchar_t *dir, const wchar_t *name) {
    if (!join_path(file->path, PATH_CAP, dir, name)) return 0;
    if (!format_wide(file->tmp, PATH_CAP, L"%ls.tmp", file->path) ||
        !format_wide(file->backup, PATH_CAP, L"%ls.bak", file->path)) {
        file->tmp[0] = 0;
        return 0;
    }
    // A killed publisher can leave a backup of a generated file it kept in place.
    if ((prepare_only || (repair_mode && wcscmp(name, L"launcher.ini"))) &&
        file_exists(file->path) && !remove_setup_file(file->backup)) return 0;
    return remove_setup_file(file->tmp);
}

static int move_setup_path(const wchar_t *from, const wchar_t *to) {
    return MoveFileExW(from, to, MOVEFILE_REPLACE_EXISTING);
}

static int sync_setup_file(const wchar_t *path) {
    HANDLE file = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    BOOL ok = FlushFileBuffers(file);
    return CloseHandle(file) && ok;
}

// Only used on extracted staging trees and retired caches. Never traverse links.
static void remove_disc_tree(const wchar_t *path, unsigned depth) {
    if (depth == 0) return;
    DWORD attr = GetFileAttributesW(path);
    if (attr == INVALID_FILE_ATTRIBUTES) return;
    if (!(attr & FILE_ATTRIBUTE_DIRECTORY)) {
        DeleteFileW(path);
        return;
    }
    if (!(attr & FILE_ATTRIBUTE_REPARSE_POINT)) {
        wchar_t child[PATH_CAP];
        WIN32_FIND_DATAW entry;
        if (!join_path(child, PATH_CAP, path, L"*")) return;
        HANDLE find = FindFirstFileW(child, &entry);
        if (find != INVALID_HANDLE_VALUE) {
            do {
                if (wcscmp(entry.cFileName, L".") == 0 || wcscmp(entry.cFileName, L"..") == 0) continue;
                if (join_path(child, PATH_CAP, path, entry.cFileName)) remove_disc_tree(child, depth - 1);
            } while (FindNextFileW(find, &entry));
            FindClose(find);
        }
    }
    RemoveDirectoryW(path);
}

static int setup_cancelled(void) {
    return InterlockedCompareExchange(&g_ui.cancel_requested, 0, 0) != 0;
}

static int start_publishing(void) {
    EnterCriticalSection(&g_ui.lock);
    int publish = !setup_cancelled();
    g_ui.publishing = publish;
    LeaveCriticalSection(&g_ui.lock);
    return publish;
}

// Keep backups until every replacement has been published.
static int publish_setup(SetupFile files[], size_t count, const wchar_t *disc, const wchar_t *staged_disc,
                         const wchar_t *disc_backup) {
    size_t published = 0;
    int saved_disc = 0, moved_disc = 0, ok = 0;
    for (size_t i = 0; i < count; ++i) {
        SetupFile *file = &files[i];
        if (!sync_setup_file(file->tmp)) goto finish;
        DWORD attr = GetFileAttributesW(file->path);
        if (attr == INVALID_FILE_ATTRIBUTES) {
            DWORD error = GetLastError();
            if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) goto finish;
            continue;
        }
        if (!CreateHardLinkW(file->backup, file->path, NULL) && !CopyFileW(file->path, file->backup, TRUE)) {
            DWORD error = GetLastError();
            if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS) remove_setup_file(file->backup);
            goto finish;
        }
        file->had_previous = 1;
    }
    if (!start_publishing()) goto finish;
    if (staged_disc[0]) {
        if (GetFileAttributesW(disc_backup) != INVALID_FILE_ATTRIBUTES) goto finish;
        if (GetFileAttributesW(disc) != INVALID_FILE_ATTRIBUTES) {
            if (!MoveFileW(disc, disc_backup)) goto finish;
            saved_disc = 1;
        }
        if (!MoveFileW(staged_disc, disc)) goto finish;
        moved_disc = 1;
    }
    for (; published < count; ++published) {
        if (!move_setup_path(files[published].tmp, files[published].path)) goto finish;
    }
    ok = 1;

finish:
    if (!ok) {
        for (size_t i = 0; i < published; ++i) {
            if (files[i].had_previous) {
                move_setup_path(files[i].backup, files[i].path);
                files[i].had_previous = 0;
            } else {
                remove_setup_file(files[i].path);
            }
        }
        if (moved_disc) move_setup_path(disc, staged_disc);
        if (saved_disc) move_setup_path(disc_backup, disc);
    } else if (saved_disc) {
        remove_disc_tree(disc_backup, 32);
    }
    for (size_t i = 0; i < count; ++i) {
        if (files[i].had_previous) remove_setup_file(files[i].backup);
    }
    return ok;
}

#include "launcher_prepare.h"
#include "launcher_repair.h"

// The per-user setup lock does not protect an installation shared between
// accounts. Use the same lock name as a portable copy in this directory.
static HANDLE lock_install_disc(void) {
    wchar_t path[PATH_CAP];
    if (!join_path(path, PATH_CAP, g_cfg.install_data, L".setup.lock")) return INVALID_HANDLE_VALUE;
    return CreateFileW(path, GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
}

// Test the directory operations needed for publication before extracting several
// GB. Reuse a fixed staging name so an interrupted extraction can be cleaned up
// on retry under the setup lock.
static int stage_disc_at(const wchar_t *root, wchar_t *dest, wchar_t *stage, wchar_t *backup) {
    wchar_t probe[PATH_CAP], tmp[PATH_CAP];
    if (!join_path(dest, PATH_CAP, root, L"disc") ||
        file_exists(dest) ||
        !game_path_supported(dest, sizeof("\\maps\\mainmenu.map") - 1) ||
        !join_path(backup, PATH_CAP, root, L"disc.bak") ||
        !format_wide(probe, PATH_CAP, L"%ls\\.disc-%lu-%lu", root, GetCurrentProcessId(), GetTickCount()) ||
        !join_path(tmp, PATH_CAP, root, root == g_cfg.install_data ? L".halo3-disc.tmp" : L"disc.tmp") ||
        !CreateDirectoryW(probe, NULL)) return 0;
    remove_disc_tree(tmp, 32);
    if (!MoveFileW(probe, tmp)) {
        RemoveDirectoryW(probe);
        return 0;
    }
    wcscpy(stage, tmp);
    return 1;
}

static int stage_base_disc(const wchar_t *root, wchar_t *dest, wchar_t *stage, wchar_t *backup,
                           HANDLE *disc_lock, int *fallback) {
    if (root == g_cfg.install_data) {
        if (!join_path(dest, PATH_CAP, root, L"disc") || !join_path(backup, PATH_CAP, root, L"disc.bak")) return 0;
        int recorded = !_wcsicmp(dest, g_cfg.saved_disc_path);
        int existing = dir_exists(dest) || dir_exists(backup) || recorded;
        // The new default may overlap an unrelated folder. Only replace a
        // recognizable disc or an extraction already recorded by setup.
        if (!recorded && dir_exists(dest) && !is_valid_disc_dir(dest)) return 0;
        if (CreateDirectoryW(root, NULL) || dir_exists(root)) {
            *disc_lock = lock_install_disc();
            if (*disc_lock != INVALID_HANDLE_VALUE) {
                if (stage_disc_at(root, dest, stage, backup)) return 1;
                CloseHandle(*disc_lock);
                *disc_lock = INVALID_HANDLE_VALUE;
            } else if (GetLastError() == ERROR_SHARING_VIOLATION) return 0;
        }
        // Never fork an existing installation into two copies on a failed repair.
        if (existing) return 0;
        *fallback = 1;
    }
    return stage_disc_at(g_cfg.data_dir, dest, stage, backup);
}

static DWORD WINAPI setup_worker_proc(LPVOID param) {
    (void)param;
    // Seven base files plus two Direct3D packs with their stamps.
    SetupFile files[11] = {0};
    size_t count = 0;
    wchar_t publish_dir[PATH_CAP], staged_dir[PATH_CAP] = {0}, backup_dir[PATH_CAP] = {0};
    wchar_t pack_manifest[PATH_CAP] = {0}, last_err[512] = {0};
    int ok = 0, rc = 0, dxil_build_failed = 0, dxbc_build_failed = 0;
    HANDLE lock = INVALID_HANDLE_VALUE, log_file = INVALID_HANDLE_VALUE;
    HANDLE disc_lock = INVALID_HANDLE_VALUE;
    int fallback = 0;

    ensure_dir_recursive(g_cfg.data_dir);
    wchar_t lock_path[PATH_CAP], log_path[PATH_CAP];
    if (!join_path(lock_path, PATH_CAP, g_cfg.data_dir, L".setup.lock") ||
        !join_path(log_path, PATH_CAP, g_cfg.data_dir, L"setup.log"))
        goto staging_failed;
    lock = CreateFileW(lock_path, GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (lock == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        if (error != ERROR_SHARING_VIOLATION) goto staging_failed;
        ui_set_status(0, 1, L"Setup is already running", L"Another Halo 3 window is preparing the game. Close this one.");
        goto finish;
    }
    log_file = CreateFileW(log_path, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);

    if (g_cfg.custom_shader_pack && !shader_pack_abi(g_cfg.shader_pack)) {
        ui_set_status(0, 1, L"Invalid Vulkan Shader Pack",
                      L"The specified pack is missing, corrupt, or incompatible. Provide a valid pack or remove the override.");
        goto finish;
    }

    const wchar_t *disc_root = managed_disc_root();
    if (!join_path(publish_dir, PATH_CAP, disc_root, L"disc")) goto staging_failed;
    if (repair_mode == REPAIR_SCAN && !dir_exists(publish_dir) &&
        !is_valid_disc_dir(g_cfg.disc_path) && !is_valid_disc_dir(g_cfg.saved_disc_path)) {
        if (!join_path(backup_dir, PATH_CAP, disc_root, L"disc.bak")) goto staging_failed;
        if (dir_exists(backup_dir)) {
            if (disc_root == g_cfg.install_data && (disc_lock = lock_install_disc()) == INVALID_HANDLE_VALUE)
                goto staging_failed;
            if (!repair_recover_disc(publish_dir)) goto staging_failed;
        }
    }
    int has_base = select_setup_disc();
    int need_extract = g_cfg.iso_path[0] != 0;
    if (has_base && !need_extract && !game_path_supported(g_cfg.disc_path, sizeof("\\maps\\mainmenu.map") - 1)) {
        ui_set_status(0, 1, L"Halo 3 Disc Path Error",
                      L"Choose a shorter disc path with characters supported by the Windows system code page.");
        goto finish;
    }
    int did_odst = 0;
    wchar_t dlc_root[PATH_CAP] = {0};
    if (!resolve_dlc_root(dlc_root)) goto staging_failed;

    if (repair_mode == REPAIR_SCAN && !repair_check_dlc(dlc_root)) {
        if (setup_cancelled()) goto cancelled;
        repair_media_error(1);
        goto finish;
    }
    if (repair_mode == REPAIR_DLC &&
        !repair_stage_dlc(dlc_root, publish_dir, staged_dir, backup_dir)) goto staging_failed;

    if (prepare_only) {
        wchar_t intro[PATH_CAP];
        if (need_extract || !has_base || !join_path(intro, PATH_CAP, g_cfg.disc_path, L"maps/005_intro.map") ||
            !file_exists(intro)) {
            ui_set_status(0, 1, L"Invalid Halo 3 Disc",
                          L"Choose the extracted retail Halo 3 game disc with maps/005_intro.map.");
            goto finish;
        }
        // --prepare --dlc reads an existing map pack in place. Never stage,
        // rename or remove the user's DLC folder during shader preparation.
        if (explicit_dlc && !g_cfg.odst_dlc_src[0]) {
            if (!check_odst_dlc_installed()) goto staging_failed;
        } else if (!prepare_dlc_selection(dlc_root, publish_dir, staged_dir, backup_dir)) goto staging_failed;
        if (prepared_version_current() && !g_cfg.odst_dlc_src[0] && check_setup_ready(NULL, 0)) {
            ui_set_status(100, 0, L"Already built", NULL);
            ok = 1;
            goto finish;
        }
        wchar_t marker[PATH_CAP];
        if (!join_path(marker, PATH_CAP, g_cfg.data_dir, L"setup.ready") || !remove_setup_file(marker))
            goto staging_failed;
        g_cfg.rebuild_shaders = 1;
    }

    if (g_cfg.odst_dlc_src[0]) {
        wchar_t dlc_out[PATH_CAP], odst_tool[PATH_CAP];
        if (!join_path(dlc_out, PATH_CAP, dlc_root, L"odst_mythic") ||
            !join_path(odst_tool, PATH_CAP, g_cfg.bin_dir, L"extract-odst-dlc.exe"))
            goto staging_failed;
        if (repair_mode == REPAIR_DLC) setup_copy(dlc_out, staged_dir);
        ensure_dir_recursive(dlc_out);
        int odst_hi = (has_base || need_extract || repair_mode) ? 38 : 99;
        const wchar_t *label = L"Adding the extra maps";
        ui_set_status(2, 0, label, L"Reading the Halo 3: ODST Disc 2 disc image...");
        const wchar_t *argv[] = { odst_tool, g_cfg.odst_dlc_src, dlc_out, NULL };
        rc = run_tool_with_progress(argv, log_file, 2, odst_hi, label, last_err, 512);
        if (setup_cancelled()) goto cancelled;
        if (rc != 0) {
            ui_set_status(0, 1, L"The extra maps could not be added",
                          last_err[0] ? last_err : L"Choose the disc image of Halo 3: ODST Disc 2 (Halo 3: Mythic).");
            goto finish;
        }
        if (repair_mode == REPAIR_DLC) {
            if (!repair_maps(staged_dir, 1, 38, 45)) {
                if (setup_cancelled()) goto cancelled;
                repair_media_error(1);
                goto finish;
            }
            if (!repair_publish_dlc(publish_dir, staged_dir, backup_dir)) goto staging_failed;
            ok = 1;
            goto finish;
        }
        g_cfg.odst_dlc_src[0] = 0;
        did_odst = 1;
        if (!need_extract && !has_base && g_ui.odst_only_job) {
            ui_set_status(0, 0, L"", L"The extra maps are added. Now add your Halo 3 disc image.");
            ok = 1;
            goto finish;
        }
    }

    const wchar_t *disc = g_cfg.disc_path;
    if (need_extract) {
        if (!file_exists(g_cfg.iso_path)) {
            ui_set_status(0, 1, L"That disc image could not be opened", L"Choose an .iso file the launcher can read.");
            goto finish;
        }
        wchar_t xiso[PATH_CAP];
        if (!join_path(xiso, PATH_CAP, g_cfg.bin_dir, L"xiso.exe") ||
            !stage_base_disc(disc_root, publish_dir, staged_dir, backup_dir, &disc_lock, &fallback))
            goto staging_failed;
        disc = staged_dir;
        const wchar_t *label = fallback ? L"Install folder unavailable. Extracting to AppData" :
                                          L"Copying Halo 3 from your disc image";
        ui_set_status(did_odst ? 38 : 1, 0, label, L"Reading the disc image...");
        const wchar_t *argv[] = { xiso, L"extract", L"--progress", g_cfg.iso_path, disc, NULL };
        last_err[0] = 0;
        rc = run_tool_with_progress(argv, log_file, did_odst ? 38 : 0, 55, label, last_err, 512);
        if (setup_cancelled()) goto cancelled;
        if (rc != 0 || !is_valid_disc_dir(disc)) {
            ui_set_status(0, 1, L"That disc image could not be used",
                          rc != 0 && last_err[0] ? last_err : L"Choose the .iso of a retail Halo 3 disc for Xbox 360.");
            goto finish;
        }
    } else if (!has_base && !repair_mode) {
        ui_set_status(0, 1, L"There is no Halo 3 disc yet", L"Add your Halo 3 disc image first.");
        goto finish;
    }

    if (repair_mode && ((!need_extract && !has_base) || !repair_check_disc(disc, need_extract))) {
        if (setup_cancelled()) goto cancelled;
        repair_media_error(0);
        goto finish;
    }

    const wchar_t *preference = disc_preference(need_extract ? publish_dir : disc);
    int disc_changed = _wcsicmp(preference, g_cfg.saved_disc_path) != 0;
    wchar_t xex[PATH_CAP], active_pe[PATH_CAP];
    if (!join_path(xex, PATH_CAP, disc, L"default.xex") ||
        !join_path(active_pe, PATH_CAP, g_cfg.data_dir, L"default.pe"))
        goto staging_failed;
    const wchar_t *pe = active_pe;
    int need_pe = need_extract || disc_changed || !valid_pe(pe) || file_is_newer(xex, pe);
    if (repair_mode && !need_pe) {
        ui_set_status(60, 0, L"Checking game files", L"Checking the game program and shaders...");
        need_pe = g_cfg.custom_shader_pack || !repair_fingerprints(pe, g_cfg.shader_pack, NULL);
        if (setup_cancelled()) goto cancelled;
    }
    if (need_pe) {
        wchar_t xex2pe[PATH_CAP];
        SetupFile *output = &files[count++];
        if (!join_path(xex2pe, PATH_CAP, g_cfg.bin_dir, L"xex2pe.exe") ||
            !prepare_setup_file(output, g_cfg.data_dir, L"default.pe"))
            goto staging_failed;
        pe = output->tmp;
        const wchar_t *label = L"Preparing the game";
        int unpack_start = repair_mode ? 61 : need_extract ? 56 : (did_odst ? 38 : 2);
        ui_set_status(unpack_start, 0, label, L"Unpacking the game's program...");
        const wchar_t *argv[] = { xex2pe, xex, pe, NULL };
        last_err[0] = 0;
        rc = run_tool_with_progress(argv, log_file, unpack_start, unpack_start + 2, label, last_err, 512);
        if (setup_cancelled()) goto cancelled;
        if (rc != 0 || !valid_pe(pe)) {
            if (repair_mode && file_exists(xex2pe) && rc >= 0) {
                repair_media_error(0);
                goto finish;
            }
            ui_set_status(0, 1, L"The game could not be prepared",
                          rc != 0 && last_err[0] ? last_err : L"The game's program could not be unpacked. setup.log in the data folder has the details.");
            goto finish;
        }
    }

    const wchar_t *staged_hashes = NULL;
    int want_dxil = dxil_pack_wanted();
    int want_dxbc = dxbc_pack_wanted();
    if (!g_cfg.custom_shader_pack && (need_pe || did_odst || g_cfg.rebuild_shaders || !managed_pack_current())) {
        int target_abi = g_cfg.requested_abi;
        if (!target_abi)
            target_abi = managed_pack_abi() == XE_ABI_VERSION && shader_pack_abi(g_cfg.shader_pack) == XE_ABI_VERSION_BINDLESS ?
                         XE_ABI_VERSION_BINDLESS : managed_pack_abi();
        wchar_t pack_dir[PATH_CAP], maps[PATH_CAP], shaderpack[PATH_CAP], jobs[32], abi[8];
        parent_dir(g_cfg.shader_pack, pack_dir, PATH_CAP);
        ensure_dir_recursive(pack_dir);
        SetupFile *output = &files[count++];
        if (!join_path(maps, PATH_CAP, disc, L"maps") ||
            !join_path(shaderpack, PATH_CAP, g_cfg.bin_dir, L"shaderpack.exe") ||
            !prepare_setup_file(output, pack_dir, L"halo3_shaders.pack") ||
            !format_wide(jobs, 32, L"%d", g_cfg.jobs) ||
            !format_wide(abi, 8, L"%d", target_abi))
            goto staging_failed;
        if (!format_wide(pack_manifest, PATH_CAP, L"%ls.tsv", output->tmp)) {
            pack_manifest[0] = 0;
            goto staging_failed;
        }
        if (!remove_setup_file(pack_manifest)) goto staging_failed;
        // Setup must work independently of any spirv-opt installed on PATH.
        const wchar_t *argv[18] = { shaderpack, L"--xenos", L"--xenos-abi", abi, L"--all", L"--progress",
                                 L"--maps-dir", maps, L"--executable", pe, L"--out", output->tmp, L"-j", jobs, L"--no-opt" };
        if (dir_exists(dlc_root)) {
            argv[15] = L"--dlc-dir";
            argv[16] = dlc_root;
        }
        const wchar_t *label = L"Building shaders";
        int shader_start = repair_mode ? 64 : need_extract ? 58 : (did_odst ? 40 : 5);
        ui_set_status(shader_start, 0, label, L"Reading the game's maps...");
        last_err[0] = 0;
        rc = run_tool_with_progress(argv, log_file, shader_start,
                                    want_dxil || want_dxbc ? shader_start + (99 - shader_start) / 3 : 99,
                                    label, last_err, 512);
        if (setup_cancelled()) goto cancelled;
        if (rc != 0 || shader_pack_abi(output->tmp) != target_abi) {
            if (rc != 0 && (!last_err[0] || wcsstr(last_err, L"shaderpack --xenos: read ") == last_err))
                format_wide(last_err, 512, L"Shader compiler exited with code 0x%08X. See setup.log for details.", (unsigned)rc);
            ui_set_status(0, 1, L"The shaders could not be built",
                          rc != 0 && last_err[0] ? last_err : L"setup.log in the data folder has the details.");
            goto finish;
        }
        if (!repair_fingerprints(pe, output->tmp, &files[count++])) goto staging_failed;
        staged_hashes = files[count - 1].tmp;
        if (g_cfg.shader_abi[0]) {
            SetupFile *stamp = &files[count++];
            if (!prepare_setup_file(stamp, pack_dir, L"abi.txt") ||
                !write_small_text_file(stamp->tmp, g_cfg.shader_abi))
                goto staging_failed;
        }
        SetupFile *dlc = &files[count++];
        if (!prepare_setup_file(dlc, pack_dir, L"dlc.txt") ||
            !write_small_text_file(dlc->tmp, check_odst_dlc_installed() ? L"1" : L"0"))
            goto staging_failed;
        // Invalidate both Direct3D stamps in the same transaction as the new Vulkan pack.
        for (int i = 0; i < 2; ++i) {
            if (i ? want_dxbc : want_dxil) continue;
            SetupFile *invalid = &files[count++];
            if (!prepare_setup_file(invalid, pack_dir, i ? L"dxbc.txt" : L"dxil.txt") ||
                !write_small_text_file(invalid->tmp, L"stale")) goto staging_failed;
        }
    }

    // Build requested packs serially and publish them with the base files.
    int build_dxil = want_dxil && (staged_hashes || !dxil_pack_current());
    int build_dxbc = want_dxbc && (staged_hashes || !dxbc_pack_current());
    int start = repair_mode ? 64 : need_extract ? 58 : (did_odst ? 40 : 5);
    if (staged_hashes) start += (99 - start) / 3;
    for (int dxil = 1; dxil >= 0; --dxil) {
        if (!(dxil ? build_dxil : build_dxbc)) continue;
        wchar_t pack_dir[PATH_CAP], maps[PATH_CAP], shaderpack[PATH_CAP], dxc[PATH_CAP], work[PATH_CAP], jobs[32];
        wchar_t stamp_text[128];
        parent_dir(g_cfg.shader_pack, pack_dir, PATH_CAP);
        ensure_dir_recursive(pack_dir);
        SetupFile *output = &files[count++];
        SetupFile *stamp = &files[count++];
        if (!join_path(maps, PATH_CAP, disc, L"maps") ||
            !join_path(shaderpack, PATH_CAP, g_cfg.bin_dir, L"shaderpack.exe") ||
            !join_path(dxc, PATH_CAP, g_cfg.bin_dir, L"dxc\\dxc.exe") ||
            !join_path(work, PATH_CAP, pack_dir, dxil ? L"dxil.work" : L"dxbc.work") ||
            !prepare_setup_file(output, pack_dir, dxil ? L"halo3_shaders_dxil.pack" : L"halo3_shaders_dxbc.pack") ||
            !prepare_setup_file(stamp, pack_dir, dxil ? L"dxil.txt" : L"dxbc.txt") ||
            !format_wide(jobs, 32, L"%d", g_cfg.jobs))
            goto staging_failed;
        remove_disc_tree(work, 4);
        const wchar_t *argv[19] = { shaderpack, dxil ? L"--dxil" : L"--dxbc", L"--all", L"--progress", L"--maps-dir", maps,
                                    L"--executable", pe, L"--out", output->tmp, L"--dxil-work", work, L"-j", jobs };
        if (dir_exists(dlc_root)) {
            argv[14] = L"--dlc-dir";
            argv[15] = dlc_root;
        }
        const wchar_t *label = dxil ? L"Building Direct3D 12 shaders" : L"Building Direct3D 11 shaders";
        int end = dxil && build_dxbc ? start + (99 - start) / 2 : 99;
        ui_set_status(start, 0, label, L"Reading the game's maps...");
        wchar_t previous[PATH_CAP];
        DWORD len = GetEnvironmentVariableW(L"DXC", previous, PATH_CAP);
        if (dxil && (len >= PATH_CAP || !SetEnvironmentVariableW(L"DXC", dxc))) goto staging_failed;
        last_err[0] = 0;
        rc = run_tool_with_progress(argv, log_file, start, end, label, last_err, 512);
        if (dxil) SetEnvironmentVariableW(L"DXC", len ? previous : NULL);
        start = end;
        remove_disc_tree(work, 4);
        // the build's readable manifests beside its output: nothing reads them for this pack
        wchar_t manifest_tmp[PATH_CAP];
        if (format_wide(manifest_tmp, PATH_CAP, L"%ls.tsv", output->tmp)) remove_setup_file(manifest_tmp);
        if (format_wide(manifest_tmp, PATH_CAP, L"%ls.modules.tsv", output->tmp)) remove_setup_file(manifest_tmp);
        if (setup_cancelled()) goto cancelled;
        int built = rc == 0 && direct_pack_valid(output->tmp, dxil ? SHADER_PACK_MODULE_FORMAT_DXIL : SHADER_PACK_MODULE_FORMAT_DXBC);
        if (!built) {
            // keep the earlier pack, if any, out of the way: an old pack with the new Vulkan pack would not match
            remove_setup_file(output->tmp);
            if (!write_small_text_file(output->tmp, L"")) goto staging_failed;
            if (dxil) dxil_build_failed = 1;
            else dxbc_build_failed = 1;
        }
        direct_pack_stamp(stamp_text, 128, built, staged_hashes);
        if (!write_small_text_file(stamp->tmp, stamp_text)) goto staging_failed;
    }

    if (disc_changed) {
        SetupFile *prefs = &files[count++];
        if (!prepare_setup_file(prefs, g_cfg.data_dir, L"launcher.ini") ||
            !write_launcher_prefs(prefs->tmp, preference))
            goto staging_failed;
    }
    if (prepare_only) {
        SetupFile *marker = &files[count++];
        if (!prepare_setup_file(marker, g_cfg.data_dir, L"setup.ready") ||
            !write_small_text_file(marker->tmp, SETUP_VERSION)) goto staging_failed;
    }
    if (repair_mode && !count && !staged_dir[0]) {
        if (setup_cancelled()) goto cancelled;
        repair_complete(0);
        ok = 1;
        goto finish;
    }
    if (!publish_setup(files, count, publish_dir, staged_dir, backup_dir)) goto staging_failed;
    if (pack_manifest[0]) {
        wchar_t manifest[PATH_CAP];
        if (format_wide(manifest, PATH_CAP, L"%ls.tsv", g_cfg.shader_pack))
            move_setup_path(pack_manifest, manifest);
    }
    if (need_extract) {
        wcscpy(g_cfg.disc_path, publish_dir);
        g_cfg.iso_path[0] = 0;
        g_cfg.reextract = 0;
    }
    if (disc_changed) wcscpy(g_cfg.saved_disc_path, preference);
    g_cfg.rebuild_shaders = 0;
    if (repair_mode) repair_complete(1);
    else ui_set_status(prepare_only || g_cfg.requested_abi || preparing_direct ? 100 : 0, 0, L"Ready to Play",
                  dxil_build_failed ? L"The Direct3D 12 shaders could not be built (setup.log has why): the game uses Vulkan."
                  : dxbc_build_failed ? L"The Direct3D 11 shaders could not be built (setup.log has why): the game uses Vulkan."
                  : fallback ? L"The install folder was unavailable. Disc files were saved in AppData." :
                  did_odst ? L"The extra maps are added." : L"");
    ok = 1;
    goto finish;

staging_failed:
    if (!setup_cancelled()) {
        ui_set_status(0, 1, L"Setup could not save its files",
                      L"Check there is free disk space and that the data folder can be written to, then try again.");
        goto finish;
    }
cancelled:
    ui_set_status(0, 0, L"", L"Cancelled.");

finish:
    g_ui.odst_only_job = 0;
    for (size_t i = 0; i < count; ++i) {
        if (files[i].tmp[0]) remove_setup_file(files[i].tmp);
    }
    if (pack_manifest[0]) remove_setup_file(pack_manifest);
    if (staged_dir[0]) remove_disc_tree(staged_dir, 32);
    if (prepare_only && !ok) launcher_error(g_ui.detail_text, g_ui.stage_text);
    else if (g_cfg.headless && !ok) fwprintf(stderr, L"%ls: %ls\n", g_ui.stage_text, g_ui.detail_text);
    if (log_file != INVALID_HANDLE_VALUE) CloseHandle(log_file);
    if (disc_lock != INVALID_HANDLE_VALUE) CloseHandle(disc_lock);
    if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
    if (g_ui.hwnd) PostMessageW(g_ui.hwnd, WM_APP_DONE, (WPARAM)ok, 0);
    return ok ? 0 : 1;
}

static void ui_refresh(void);

static void start_setup_worker(void) {
    if (g_ui.busy) return;
    InterlockedExchange(&g_ui.cancel_requested, 0);
    g_ui.publishing = 0;
    g_ui.ready_to_play = 0;
    g_ui.busy = 1;
    g_ui.profile_err[0] = 0;
    ui_set_status(0, 0, L"Getting ready", L"");
    ui_refresh();
    g_ui.worker_thread = CreateThread(NULL, 0, setup_worker_proc, NULL, 0, NULL);
    if (!g_ui.worker_thread) {
        g_ui.busy = repair_mode = 0;
        ui_set_status(0, 1, L"Setup could not start", L"Try adding your Halo 3 disc image again.");
        ui_refresh();
    }
}

static int pick_iso(HWND hwnd, const wchar_t *title, wchar_t path[PATH_CAP]) {
    OPENFILENAMEW ofn;
    ZeroMemory(&ofn, sizeof(ofn));
    path[0] = 0;
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"Xbox 360 disc images (*.iso)\0*.iso\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = PATH_CAP;
    ofn.lpstrTitle = title;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&ofn) != 0;
}

static void pick_iso_file(HWND hwnd) {
    wchar_t path[PATH_CAP];
    if (!pick_iso(hwnd, L"Choose your Halo 3 disc image (.iso)", path)) return;
    if (is_odst_dlc_iso(path)) {
        wcsncpy(g_cfg.odst_dlc_src, path, PATH_CAP - 1);
        g_ui.odst_only_job = 1;
    } else {
        wcsncpy(g_cfg.iso_path, path, PATH_CAP - 1);
        g_cfg.disc_path[0] = 0;
        g_cfg.reextract = 1;
        g_ui.odst_only_job = 0;
    }
    start_setup_worker();
}

// Recognise the container only to route a selection. The game checks the title,
// content type and package hashes before installing Marketplace content.
static int is_stfs_file(const wchar_t *path) {
    FILE *f = _wfopen(path, L"rb");
    if (!f) return 0;
    char magic[4];
    int ok = fread(magic, 1, sizeof(magic), f) == sizeof(magic);
    fclose(f);
    return ok && (!memcmp(magic, "LIVE", 4) || !memcmp(magic, "PIRS", 4) || !memcmp(magic, "CON ", 4));
}

static void open_marketplace_dlc(HWND hwnd) {
    wchar_t root[PATH_CAP];
    if (!resolve_dlc_root(root)) {
        MessageBoxW(hwnd, L"The DLC folder path is too long.", L"Halo 3 Marketplace DLC", MB_ICONERROR);
        return;
    }
    if (MessageBoxW(hwnd, L"Copy your original Halo 3 Marketplace map pack files directly into the folder that opens. "
                    L"Keep the files intact and outside subfolders.\n\n"
                    L"Start Halo 3 to load them. The Disc 2 indicator only tracks the ODST disc installation.",
                    L"Halo 3 Marketplace DLC", MB_OKCANCEL | MB_ICONINFORMATION) != IDOK) return;
    ensure_dir_recursive(root);
    if (!dir_exists(root) || (INT_PTR)ShellExecuteW(hwnd, L"open", root, NULL, NULL, SW_SHOWNORMAL) <= 32)
        MessageBoxW(hwnd, root, L"Cannot open the DLC folder", MB_ICONERROR);
}

static void pick_odst_dlc_file(HWND hwnd) {
    wchar_t path[PATH_CAP];
    if (!pick_iso(hwnd, L"Choose your Halo 3: ODST Disc 2 disc image (.iso)", path)) return;
    if (is_stfs_file(path)) {
        open_marketplace_dlc(hwnd);
        return;
    }
    wcsncpy(g_cfg.odst_dlc_src, path, PATH_CAP - 1);
    g_ui.odst_only_job = 1;
    start_setup_worker();
}

// The updater is a script beside the game. It is absent from copies that something else keeps up to date.
static int externally_managed(void) {
    wchar_t managed[2];
    return GetEnvironmentVariableW(L"RECOMPLAUNCHER", managed, 2) == 1 && managed[0] == L'1';
}

static int game_binary_present(void) {
    wchar_t path[PATH_CAP];
    return join_path(path, PATH_CAP, g_cfg.bin_dir, L"halo3.exe") && file_exists(path);
}

static int updater_path(wchar_t ps1[PATH_CAP]) {
    return !externally_managed() && join_path(ps1, PATH_CAP, g_cfg.bin_dir, L"update.ps1") && file_exists(ps1);
}

// Release launchers carry their own repair script and tag. Even a missing bin
// directory or VERSION can be repaired without trusting the damaged copy.
static const void *repair_resource(int id, DWORD *size) {
    HRSRC resource = FindResourceW(NULL, MAKEINTRESOURCEW(id), RT_RCDATA);
    if (!resource || !(*size = SizeofResource(NULL, resource))) return NULL;
    HGLOBAL data = LoadResource(NULL, resource);
    return data ? LockResource(data) : NULL;
}

static int embedded_version(wchar_t version[128]) {
    DWORD size;
    const char *tag = repair_resource(103, &size);
    int n = tag && size < 128 ? MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, tag, (int)size, version, 127) : 0;
    version[n] = 0;
    return n != 0;
}

// A release should never ask a stale or partially written script to update itself.
static int updater_matches_launcher(const wchar_t *installed) {
    DWORD size, got;
    const unsigned char *expected = repair_resource(102, &size);
    if (!expected || externally_managed()) return 1;
    wchar_t path[PATH_CAP], version[128];
    if (!embedded_version(version) || wcscmp(version, installed) || !updater_path(path)) return 0;
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    LARGE_INTEGER length;
    int ok = GetFileSizeEx(f, &length) && length.QuadPart == size;
    unsigned char chunk[4096];
    for (DWORD at = 0; ok && at < size; at += got) {
        DWORD n = size - at > sizeof(chunk) ? sizeof(chunk) : size - at;
        if (!ReadFile(f, chunk, n, &got, NULL) || got != n || memcmp(chunk, expected + at, n)) {
            ok = 0;
            break;
        }
    }
    CloseHandle(f);
    return ok;
}

static int write_repair_script(wchar_t path[PATH_CAP], wchar_t version[128]) {
    DWORD size, written;
    if (!embedded_version(version)) return 0;
    const void *script = repair_resource(102, &size);
    if (!script || !format_wide(path, PATH_CAP, L"%ls\\.halo3-repair-%lu-%lu.ps1", g_cfg.here_dir,
                                GetCurrentProcessId(), GetTickCount()))
        return 0;
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    int ok = WriteFile(file, script, size, &written, NULL) && written == size;
    CloseHandle(file);
    if (!ok) DeleteFileW(path);
    return ok;
}

// Whether this copy follows the beta.
static int follows_beta(void) {
    if (g_cfg.channel != CHANNEL_UNSET) return g_cfg.channel == CHANNEL_BETA;
    wchar_t version[128];
    if (embedded_version(version)) return wcsstr(version, L"-beta.") != NULL;
    return wcsstr(g_cfg.local_version, L"-beta.") != NULL;
}

// What a look for a newer release found: its version and, in plain text, what its release notes say.
typedef struct {
    wchar_t version[64];
    wchar_t current[64];
    wchar_t beta[64];
    int beta_failed;
    int beta_unavailable;
    wchar_t *notes;  // from malloc, or NULL
} UpdateFound;

// One line the updater printed while only looking (see update-windows.ps1). The notes arrive as base64.
static void update_check_said(const char *line, void *ctx) {
    UpdateFound *found = ctx;
    if (strncmp(line, "LATEST ", 7) == 0) {
        MultiByteToWideChar(CP_UTF8, 0, line + 7, -1, found->version, 63);
    } else if (strncmp(line, "CURRENT ", 8) == 0) {
        MultiByteToWideChar(CP_UTF8, 0, line + 8, -1, found->current, 63);
    } else if (strncmp(line, "BETA ", 5) == 0) {
        MultiByteToWideChar(CP_UTF8, 0, line + 5, -1, found->beta, 63);
    } else if (strcmp(line, "BETA_UNAVAILABLE") == 0) {
        found->beta_unavailable = 1;
    } else if (strcmp(line, "ISSUE beta") == 0) {
        found->beta_failed = 1;
    } else if (strncmp(line, "NOTES ", 6) == 0 && !found->notes) {
        static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        const char *in = line + 6;
        char *bytes = malloc(strlen(in) * 3 / 4 + 4);
        size_t n = 0;
        unsigned acc = 0;
        int bits = 0;
        for (; bytes && *in; ++in) {
            const char *at = strchr(digits, *in);
            if (!at) continue;
            acc = (acc << 6) | (unsigned)(at - digits);
            bits += 6;
            if (bits >= 8) {
                bits -= 8;
                bytes[n++] = (char)((acc >> bits) & 0xFF);
            }
        }
        int wide = bytes && n ? MultiByteToWideChar(CP_UTF8, 0, bytes, (int)n, NULL, 0) : 0;
        if (wide > 0) found->notes = malloc(((size_t)wide + 1) * sizeof(wchar_t));
        if (found->notes) {
            MultiByteToWideChar(CP_UTF8, 0, bytes, (int)n, found->notes, wide);
            found->notes[wide] = 0;
        }
        free(bytes);
    }
}

typedef struct {
    char issue[24];
    const wchar_t *damage;
    int fixed_version, fixed_updater;
} InstallResult;

static InstallResult install_result;

// One line the updater printed while the window waits on it to download and install.
static void update_install_said(const char *line, void *ctx) {
    InstallResult *result = ctx;
    if (strncmp(line, "ISSUE ", 6) == 0) {
        snprintf(result->issue, sizeof(result->issue), "%.23s", line + 6);
    } else if (strncmp(line, "DAMAGE ", 7) == 0) {
        const char *kind = line + 7;
        result->damage = !strcmp(kind, "manifest") ? L"file manifest" :
                         !strcmp(kind, "version") ? L"version marker" :
                         !strcmp(kind, "updater") ? L"updater" :
                         !strcmp(kind, "launcher") ? L"launcher" :
                         !strcmp(kind, "game") ? L"game executable" :
                         !strcmp(kind, "write") ? L"file permissions" : L"support files";
    } else if (!strcmp(line, "FIXED version")) {
        result->fixed_version = 1;
    } else if (!strcmp(line, "FIXED updater")) {
        result->fixed_updater = 1;
    } else if (strncmp(line, "LATEST ", 7) == 0) {
        g_ui.updating = UPDATE_DOWNLOADING;
        if (g_ui.hwnd) PostMessageW(g_ui.hwnd, WM_APP_LAYOUT, 0, 0);
    } else if (strncmp(line, "PROGRESS ", 9) == 0) {
        char *end = NULL;
        long pct = strtol(line + 9, &end, 10);
        wchar_t text[256] = {0};
        MultiByteToWideChar(CP_UTF8, 0, end && *end == ' ' ? end + 1 : "", -1, text, 255);
        ui_set_status(pct < 0 ? 0 : pct > 100 ? 100 : (int)pct, 0, NULL, text);
    } else if (strcmp(line, "INSTALLING") == 0) {
        g_ui.updating = UPDATE_INSTALLING;
        if (g_ui.hwnd) PostMessageW(g_ui.hwnd, WM_APP_LAYOUT, 0, 0);
    }
}

#define UPDATE_LINE_CAP (64 * 1024)

// Halo Reloaded can inherit the progress pipe and keep it open for its entire
// session. Wait for PowerShell, then drain only the bytes queued at its exit.
static void read_update_reports(HANDLE process, HANDLE pipe, char *line,
                                void (*said)(const char *line, void *ctx), void *ctx) {
    char chunk[4096];
    size_t len = 0;
    for (;;) {
        // Check for exit before peeking so we never miss the script's final write.
        DWORD state = WaitForSingleObject(process, 0);
        DWORD available;
        if (state == WAIT_FAILED || !PeekNamedPipe(pipe, NULL, 0, NULL, &available, NULL)) return;
        if (!available && state == WAIT_TIMEOUT) {
            WaitForSingleObject(process, 25);
            continue;
        }
        while (available) {
            DWORD count = available < sizeof(chunk) ? available : (DWORD)sizeof(chunk);
            DWORD got;
            if (!ReadFile(pipe, chunk, count, &got, NULL) || !got) return;
            available -= got;
            for (DWORD i = 0; i < got; ++i) {
                if (chunk[i] == '\r') continue;
                if (chunk[i] == '\n') {
                    line[len] = 0;
                    said(line, ctx);
                    len = 0;
                } else if (len < UPDATE_LINE_CAP - 1) {
                    line[len++] = chunk[i];
                }
            }
        }
        if (state == WAIT_OBJECT_0) return;
    }
}

// Runs the updater script and waits until it is over. Returns the script's answer: 10 = a newer version
// was installed, 0 = nothing to do. With `report` the script tells more apart: 11 = the release list could
// not be read, 12 = a newer version exists but could not be installed, 13 = this copy is a test build,
// which is never updated, 14 = cancelled; and with `check_only` it installs nothing and answers 20 when a
// newer version is there to install. `said` is given each line the script prints. `cancel_event` names the
// event that asks the script to stop, or is NULL. A copy that follows the beta is told so (-Channel beta).
// A successful upgrade to Halo Reloaded returns 23.
static int run_update_script(int force, int report, int check_only, const wchar_t *repair_script,
                             const wchar_t *version, const wchar_t *cancel_event,
                             void (*said)(const char *line, void *ctx), void *ctx) {
    int failed = report ? 11 : 0;
    wchar_t ps1[PATH_CAP];
    if (!repair_script && !updater_matches_launcher(version)) return report ? 15 : 0;
    if (!repair_script && !updater_path(ps1)) return failed;

    wchar_t system_dir[PATH_CAP], powershell[PATH_CAP];
    UINT system_len = GetSystemDirectoryW(system_dir, PATH_CAP);
    if (!system_len || system_len >= PATH_CAP ||
        !join_path(powershell, PATH_CAP, system_dir, L"WindowsPowerShell\\v1.0\\powershell.exe")) return failed;

    wchar_t cmd[CMD_CAP];
    const wchar_t *argv[32];
    int n = 0;
    argv[n++] = powershell;
    argv[n++] = L"-NoProfile";
    argv[n++] = L"-NonInteractive";
    argv[n++] = L"-WindowStyle";
    argv[n++] = L"Hidden";
    argv[n++] = L"-ExecutionPolicy";
    argv[n++] = L"Bypass";
    argv[n++] = L"-File";
    argv[n++] = repair_script ? repair_script : ps1;
    argv[n++] = L"-InstallDir";
    argv[n++] = g_cfg.here_dir;
    argv[n++] = L"-CurrentVersion";
    argv[n++] = version;
    if (force) argv[n++] = L"-Force";
    if (report) argv[n++] = L"-Report";
    if (check_only) argv[n++] = L"-CheckOnly";
    if (report && !check_only && !repair_script && g_ui.upgrade_reloaded) {
        argv[n++] = L"-UpgradeReloaded";
        argv[n++] = L"-GameData";
        argv[n++] = g_cfg.data_dir;
    }
    if (repair_script) argv[n++] = L"-Repair";
    if (follows_beta()) {
        argv[n++] = L"-Channel";
        argv[n++] = L"beta";
    }
    if (cancel_event) {
        argv[n++] = L"-CancelEvent";
        argv[n++] = cancel_event;
    }
    argv[n] = NULL;
    if (!build_command_line(cmd, CMD_CAP, argv)) return failed;

    // What the script prints comes back through a pipe, when someone is listening.
    HANDLE read_pipe = NULL, write_pipe = NULL;
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    char *line = said ? malloc(UPDATE_LINE_CAP) : NULL;
    if (said) {
        if (!line || !CreatePipe(&read_pipe, &write_pipe, &sa, 0)) {
            free(line);
            return failed;
        }
        SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0);
    }

    STARTUPINFOW si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW | (said ? STARTF_USESTDHANDLES : 0);
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = write_pipe;
    si.hStdError = write_pipe;
    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(pi));
    BOOL started = CreateProcessW(powershell, cmd, NULL, NULL, said ? TRUE : FALSE, CREATE_NO_WINDOW, NULL,
                                  g_cfg.here_dir, &si, &pi);
    if (!started) {
        if (said) {
            CloseHandle(read_pipe);
            CloseHandle(write_pipe);
            free(line);
        }
        return report ? 16 : failed;
    }
    if (said) {
        CloseHandle(write_pipe);
        read_update_reports(pi.hProcess, read_pipe, line, said, ctx);
        CloseHandle(read_pipe);
        free(line);
    }
    // The script bounds the release check. Wait for any file replacement to finish.
    DWORD code = (DWORD)failed;
    if (WaitForSingleObject(pi.hProcess, INFINITE) == WAIT_OBJECT_0)
        GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (int)code;
}

// Starts the launcher that an update just installed, and ends this one. `extra` is added to the options
// this launcher was started with. Returns only if the new launcher could not be started.
static void relaunch_after_update(const wchar_t *extra) {
    wchar_t self[PATH_CAP];
    if (!join_path(self, PATH_CAP, g_cfg.here_dir, L"Halo3.exe")) return;

    // Preserve quoting, relative paths, and every original CLI option.
    const wchar_t *original = GetCommandLineW();
    size_t chars = wcslen(original) + (extra ? wcslen(extra) + 1 : 0) + 1;
    wchar_t *relaunch = malloc(chars * sizeof(*relaunch));
    if (!relaunch) return;
    wcscpy(relaunch, original);
    if (extra) {
        wcscat(relaunch, L" ");
        wcscat(relaunch, extra);
    }
    STARTUPINFOW rsi;
    ZeroMemory(&rsi, sizeof(rsi));
    rsi.cb = sizeof(rsi);
    PROCESS_INFORMATION rpi;
    ZeroMemory(&rpi, sizeof(rpi));
    BOOL started = FALSE;
    if (SetEnvironmentVariableW(L"HALO3_UPDATE_RELAUNCHED", L"1")) {
        started = CreateProcessW(self, relaunch, NULL, NULL, FALSE, 0, NULL, NULL, &rsi, &rpi);
        SetEnvironmentVariableW(L"HALO3_UPDATE_RELAUNCHED", NULL);
    }
    free(relaunch);
    if (started) {
        CloseHandle(rpi.hProcess);
        CloseHandle(rpi.hThread);
        ExitProcess(0);
    }
}

// With the launcher's window about to open, a newer version is offered there ("Update available").
// Without the window it is installed quietly before the game starts, as it always was.
static void maybe_auto_update(int window_will_open) {
    wchar_t relaunched[2];
    if (GetEnvironmentVariableW(L"HALO3_UPDATE_RELAUNCHED", relaunched, 2) == 1 && relaunched[0] == L'1') {
        SetEnvironmentVariableW(L"HALO3_UPDATE_RELAUNCHED", NULL);
        g_cfg.just_updated = 1;
        return;
    }
    if (g_cfg.do_update < 0) return;
    wchar_t env_buf[32] = {0};
    if (g_cfg.do_update == 0 && GetEnvironmentVariableW(L"HALO3_NO_UPDATE", env_buf, 32) > 0 && wcscmp(env_buf, L"1") == 0) {
        return;
    }
    if (g_cfg.headless && g_cfg.do_update == 0) return;
    if (window_will_open && g_cfg.do_update == 0) {
        g_cfg.offer_update = 1;
        return;
    }
    if (run_update_script(g_cfg.do_update > 0, 0, 0, NULL, g_cfg.local_version, NULL, NULL, NULL) == 10)
        relaunch_after_update(NULL);
}

#include "launcher_health_windows.h"
#include "launcher_windows_ui.h"

static int launch_game_once(int managed_abi) {
    ensure_dir_recursive(g_cfg.data_dir);

    SetEnvironmentVariableW(L"HALO3_DATA", g_cfg.data_dir);
    SetEnvironmentVariableW(L"HALO3_DISC", g_cfg.disc_path);
    // the release version, shown on the main menu
    SetEnvironmentVariableW(L"HALO3_RELEASE_VERSION",
        (g_cfg.local_version[0] && wcscmp(g_cfg.local_version, L"unknown") != 0) ? g_cfg.local_version : NULL);
    SetEnvironmentVariableW(L"HALO3_SHADER_PACK",
        g_cfg.custom_shader_pack || managed_abi == XE_ABI_VERSION_BINDLESS || managed_abi == XE_ABI_VERSION_VIEWS ? g_cfg.shader_pack : NULL);
    SetEnvironmentVariableW(L"HALO3_MANAGED_SHADER_ABI", !managed_abi || g_cfg.requested_abi ? NULL :
        managed_abi == XE_ABI_VERSION_VIEWS ? L"7" : managed_abi == XE_ABI_VERSION_BINDLESS ? L"6" : L"5");
    if (!g_cfg.custom_dxil_pack) {
        wchar_t dxil[PATH_CAP];
        int have = !g_cfg.custom_shader_pack && direct_pack_current(1, 0, dxil);
        SetEnvironmentVariableW(L"HALO3_SHADER_PACK_DXIL", have ? dxil : NULL);
    }
    if (!g_cfg.custom_dxbc_pack) {
        wchar_t dxbc[PATH_CAP];
        int have = !g_cfg.custom_shader_pack && direct_pack_current(0, 0, dxbc);
        SetEnvironmentVariableW(L"HALO3_SHADER_PACK_DXBC", have ? dxbc : NULL);
    }
    if (g_cfg.profile_name[0] && !gamertag_ieq(g_cfg.profile_name, "Player 1")) {
        wchar_t wprof[64] = {0};
        MultiByteToWideChar(CP_UTF8, 0, g_cfg.profile_name, -1, wprof, 63);
        SetEnvironmentVariableW(L"HALO3_PROFILE_NAME", wprof);
        SetEnvironmentVariableW(L"HALO3_GAMERTAG", wprof);
    } else if (!g_cfg.profile_from_cli) {
        SetEnvironmentVariableW(L"HALO3_PROFILE_NAME", NULL);
        SetEnvironmentVariableW(L"HALO3_GAMERTAG", NULL);
    }

    if (!g_cfg.renderer_from_env)
        SetEnvironmentVariableW(L"HALO3_RENDERER", k_renderer_values[g_cfg.renderer]);
    SetEnvironmentVariableW(L"HALO3_REQUEST_DIRECT_PACKS",
        !prepare_fallback && !g_cfg.custom_shader_pack && selected_renderer() == RENDERER_AUTO ? L"1" : NULL);

    wchar_t tmp[64];
    if (GetEnvironmentVariableW(L"HALO3_VULKAN", tmp, 64) == 0)
        SetEnvironmentVariableW(L"HALO3_VULKAN", L"1");
    if (GetEnvironmentVariableW(L"PORT_STUB_CONTINUE", tmp, 64) == 0)
        SetEnvironmentVariableW(L"PORT_STUB_CONTINUE", L"1");
    SetLastError(ERROR_SUCCESS);
    if (!GetEnvironmentVariableW(L"HALO3_LIVE_ACCOUNT", NULL, 0) && GetLastError() == ERROR_ENVVAR_NOT_FOUND) {
        wchar_t acct[PATH_CAP];
        if (!join_path(acct, PATH_CAP, g_cfg.data_dir, L"live_account.json") ||
            !SetEnvironmentVariableW(L"HALO3_LIVE_ACCOUNT", acct)) {
            launcher_error(L"Could not set the Live account path in the data folder.", L"Halo 3 - Data Path Error");
            return 1;
        }
    }

    wchar_t game_exe[PATH_CAP];
    join_path(game_exe, PATH_CAP, g_cfg.bin_dir, L"halo3.exe");
    if (!file_exists(game_exe)) {
        launcher_error(L"bin\\halo3.exe was not found next to Halo3.exe.", L"Halo 3 - Missing Binary");
        return 1;
    }

    wchar_t cmd[CMD_CAP];
    const wchar_t *argv[] = { game_exe, NULL };
    if (!build_command_line(cmd, CMD_CAP, argv)) return 1;

    STARTUPINFOW si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    HANDLE log_file = INVALID_HANDLE_VALUE;
    DWORD flags = 0;
    wchar_t log_path[PATH_CAP] = {0};

    if (!g_cfg.headless) {
        join_path(log_path, PATH_CAP, g_cfg.data_dir, L"halo3.log");
        SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
        log_file = CreateFileW(log_path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (log_file != INVALID_HANDLE_VALUE) {
            // No STARTF_USESHOWWINDOW: Windows would apply its wShowWindow to the game's first ShowWindow call
            // and hide the game window. CREATE_NO_WINDOW alone keeps a console from appearing.
            si.dwFlags = STARTF_USESTDHANDLES;
            si.hStdOutput = log_file;
            si.hStdError = log_file;
            si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        }
        flags = CREATE_NO_WINDOW;
    }

    ULONGLONG t0 = GetTickCount64();
    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(pi));
    if (!CreateProcessW(game_exe, cmd, NULL, NULL, (log_file != INVALID_HANDLE_VALUE),
                        flags, NULL, g_cfg.here_dir, &si, &pi)) {
        DWORD err = GetLastError();
        if (log_file != INVALID_HANDLE_VALUE) CloseHandle(log_file);
        wchar_t msg[512];
        format_wide(msg, 512, L"Failed to start Halo 3 (Windows error %lu).", err);
        launcher_error(msg, L"Halo 3 - Launch Failed");
        return 1;
    }

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exit_code = 0;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    if (log_file != INVALID_HANDLE_VALUE) CloseHandle(log_file);

    if (exit_code == H3_REQUEST_DIRECT_PACKS && !prepare_fallback) return (int)exit_code;
    if (h3_shader_retry((int)exit_code, managed_abi, g_cfg.requested_abi)) return (int)exit_code;
    ULONGLONG elapsed = GetTickCount64() - t0;
    if (!g_cfg.headless && exit_code != 0) {
        wchar_t saved[PATH_CAP], tmp[PATH_CAP];
        if (log_file != INVALID_HANDLE_VALUE &&
            join_path(saved, PATH_CAP, g_cfg.data_dir, L"last-failed-halo3.log") &&
            wcslen(g_cfg.data_dir) < MAX_PATH - 14 && GetTempFileNameW(g_cfg.data_dir, L"h3l", 0, tmp)) {
            FILE *src = _wfopen(log_path, L"rb"), *dst = _wfopen(tmp, L"wb");
            int ok = h3_copy_failure_tail(src, dst);
            if (src) fclose(src);
            if (dst && fclose(dst)) ok = 0;
            if (!ok || !MoveFileExW(tmp, saved, MOVEFILE_REPLACE_EXISTING)) DeleteFileW(tmp);
        }
        const wchar_t *reason = exit_code == H3_EXIT_RENDERER_INIT
            ? L"Halo 3 could not start graphics. Check your display, graphics driver and shader pack."
            : exit_code == H3_EXIT_DEVICE_LOST
            ? L"The graphics device stopped responding. Close other graphics applications and check your driver before restarting."
            : elapsed < 5000 ? L"Halo 3 closed during startup." : L"Halo 3 closed unexpectedly.";
        wchar_t msg[PATH_CAP + 320];
        format_wide(msg, PATH_CAP + 320, L"%ls (exit %lu)%ls%ls", reason, exit_code,
                    log_file != INVALID_HANDLE_VALUE ? L" Log: " : L"",
                    log_file != INVALID_HANDLE_VALUE ? log_path : L"");
        launcher_error(msg, L"Halo 3 - Game Error");
    }
    return (int)exit_code;
}

static int prepare_direct_packs(void) {
    if (dxil_pack_current() && dxbc_pack_current()) return 0;
    g_cfg.jobs = 1;
    g_cfg.iso_path[0] = g_cfg.odst_dlc_src[0] = 0;
    g_ui.cancel_requested = 0;
    g_ui.hwnd = NULL;
    preparing_direct = 1;
    fprintf(stderr, "Halo 3: preparing Direct3D shaders...\n");
    InitializeCriticalSection(&g_ui.lock);
    DWORD rc = setup_worker_proc(NULL);
    DeleteCriticalSection(&g_ui.lock);
    preparing_direct = 0;
    if (rc && !g_cfg.headless) launcher_error(g_ui.detail_text, g_ui.stage_text);
    return (int)rc;
}

static int launch_game(void) {
    if (prepare_direct_packs()) return 1;
    int abi = g_cfg.custom_shader_pack ? 0 : shader_pack_abi(g_cfg.shader_pack);
    int code = launch_game_once(abi);
    int target = h3_shader_retry(code, abi, g_cfg.requested_abi);
    if (target) {
        // Keep the last known pack until all staged output and repair hashes validate.
        // Only the shaders need rebuilding. Never re-extract media or change the player.
        g_cfg.requested_abi = target;
        g_cfg.rebuild_shaders = 1;
        g_cfg.jobs = 1;
        g_cfg.iso_path[0] = g_cfg.odst_dlc_src[0] = 0;
        g_ui.cancel_requested = 0;
        fprintf(stderr, "Halo 3: preparing compatible shaders (ABI %d)...\n", target);
        g_ui.hwnd = NULL;
        InitializeCriticalSection(&g_ui.lock);
        DWORD rc = setup_worker_proc(NULL);
        DeleteCriticalSection(&g_ui.lock);
        if (rc) {
            if (!g_cfg.headless) launcher_error(g_ui.detail_text, g_ui.stage_text);
            return 1;
        }
        abi = target;
        code = launch_game_once(abi);
    }
    if (code != H3_REQUEST_DIRECT_PACKS || selected_renderer() != RENDERER_AUTO || g_cfg.custom_shader_pack)
        return code;
    prepare_fallback = 1;
    if (prepare_direct_packs()) return 1;
    return launch_game_once(abi);
}

static int init_defaults(void) {
    ZeroMemory(&g_cfg, sizeof(g_cfg));
    wchar_t self[PATH_CAP];
    DWORD len = GetModuleFileNameW(NULL, self, PATH_CAP);
    if (!len || len >= PATH_CAP) return 0;
    parent_dir(self, g_cfg.here_dir, PATH_CAP);
    if (!join_path(g_cfg.bin_dir, PATH_CAP, g_cfg.here_dir, L"bin")) return 0;

    wchar_t f[PATH_CAP];
    join_path(f, PATH_CAP, g_cfg.here_dir, L"VERSION");
    read_small_text_file(f, g_cfg.local_version, 128);
    if (!g_cfg.local_version[0]) wcscpy(g_cfg.local_version, L"unknown");

    join_path(f, PATH_CAP, g_cfg.here_dir, L"SHADER_ABI");
    read_small_text_file(f, g_cfg.shader_abi, 64);

    join_path(f, PATH_CAP, g_cfg.here_dir, L"portable.txt");
    g_cfg.portable_mode = file_exists(f);

    len = GetEnvironmentVariableW(L"RECOMPLAUNCHER_DATA", g_cfg.data_dir, PATH_CAP);
    if (!len) g_cfg.data_chosen = (len = GetEnvironmentVariableW(L"HALO3_DATA", g_cfg.data_dir, PATH_CAP)) != 0;
    if (len >= PATH_CAP) return 0;
    if (!len) {
        if (g_cfg.portable_mode) {
            if (!join_path(g_cfg.data_dir, PATH_CAP, g_cfg.here_dir, L"data"))
                return 0;
        } else {
            wchar_t local_app[PATH_CAP];
            len = GetEnvironmentVariableW(L"LOCALAPPDATA", local_app, PATH_CAP);
            if (len >= PATH_CAP ||
                !join_path(g_cfg.data_dir, PATH_CAP, len ? local_app : g_cfg.here_dir, len ? L"halo3" : L"data"))
                return 0;
            if (len) join_path(g_cfg.install_data, PATH_CAP, g_cfg.here_dir, L"data");
        }
    }

    if (GetEnvironmentVariableW(L"HALO3_DISC", g_cfg.disc_path, PATH_CAP) >= PATH_CAP) return 0;
    len = GetEnvironmentVariableW(L"HALO3_SHADER_PACK", g_cfg.shader_pack, PATH_CAP);
    if (len >= PATH_CAP) return 0;
    g_cfg.custom_shader_pack = len != 0;

    wchar_t win_env[16] = {0};
    if (GetEnvironmentVariableW(L"HALO3_WINDOW", win_env, 16) > 0 && wcscmp(win_env, L"0") == 0) {
        g_cfg.headless = 1;
    }

    SYSTEM_INFO si;
    GetSystemInfo(&si);
    g_cfg.jobs = (int)(si.dwNumberOfProcessors ? si.dwNumberOfProcessors : 8);
    return 1;
}

static int parse_args(int argc, wchar_t **argv) {
    for (int i = 1; i < argc; ++i) {
        const wchar_t *a = argv[i];
        const wchar_t *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (_wcsicmp(a, L"--help") == 0 || _wcsicmp(a, L"-h") == 0) {
            print_help();
            return 100;
        } else if (_wcsicmp(a, L"--version") == 0) {
            print_version();
            return 100;
        } else if (_wcsicmp(a, L"--prepare") == 0) {
            prepare_only = 1;
        } else if (_wcsicmp(a, L"--play") == 0) {
            direct_play = 1;
        } else if (_wcsicmp(a, L"--setup") == 0) {
            g_cfg.force_setup = 1;
        } else if (_wcsicmp(a, L"--iso") == 0 && v) {
            if (!absolute_path(g_cfg.iso_path, v)) goto path_error;
            i++;
        } else if (_wcsicmp(a, L"--disc") == 0 && v) {
            if (!absolute_path(g_cfg.disc_path, v)) goto path_error;
            i++;
        } else if (_wcsnicmp(a, L"--odst-dlc=", 11) == 0) {
            if (!a[11] || !absolute_path(g_cfg.odst_dlc_src, a + 11)) goto path_error;
        } else if (_wcsicmp(a, L"--odst-dlc") == 0 && v) {
            if (!absolute_path(g_cfg.odst_dlc_src, v)) goto path_error;
            i++;
        } else if (_wcsicmp(a, L"--data") == 0 && v) {
            if (!absolute_path(g_cfg.data_dir, v)) goto path_error;
            g_cfg.data_chosen = 1;
            i++;
#ifndef HALO3_RELEASE_BUILD
        } else if (_wcsicmp(a, L"--shader-pack") == 0 && v) {
            if (!absolute_path(g_cfg.shader_pack, v)) goto path_error;
            g_cfg.custom_shader_pack = 1;
            i++;
#endif
        } else if (_wcsicmp(a, L"--dlc") == 0 && v) {
            if (!SetEnvironmentVariableW(L"HALO3_DLC", v)) goto path_error;
            explicit_dlc = 1;
            i++;
        } else if (_wcsicmp(a, L"--config") == 0 && v) {
            if (!SetEnvironmentVariableW(L"HALO3_CONFIG", v)) goto path_error;
            i++;
        } else if (_wcsicmp(a, L"--res") == 0 && v) { SetEnvironmentVariableW(L"HALO3_RES", v); i++;
        } else if (_wcsicmp(a, L"--window-mode") == 0 && v) { SetEnvironmentVariableW(L"HALO3_WINDOW_MODE", v); i++;
        } else if (_wcsicmp(a, L"--renderer") == 0 && v) { SetEnvironmentVariableW(L"HALO3_RENDERER", v); i++;
#ifndef HALO3_RELEASE_BUILD
        } else if (_wcsicmp(a, L"--scale") == 0 && v) { SetEnvironmentVariableW(L"HALO3_RES_SCALE", v); i++;
#endif
        } else if (_wcsicmp(a, L"--fps") == 0 && v) { SetEnvironmentVariableW(L"HALO3_FPS", v); i++;
#ifndef HALO3_RELEASE_BUILD
        } else if (_wcsicmp(a, L"--interpolate") == 0 && v) { SetEnvironmentVariableW(L"HALO3_INTERPOLATE", v); i++;
        } else if (_wcsicmp(a, L"--no-interpolate") == 0) { SetEnvironmentVariableW(L"HALO3_INTERPOLATE", L"0");
#endif
        } else if (_wcsicmp(a, L"--vsync") == 0 && v) { SetEnvironmentVariableW(L"HALO3_VSYNC", v); i++;
#ifndef HALO3_RELEASE_BUILD
        } else if (_wcsicmp(a, L"--gamma") == 0 && v) { SetEnvironmentVariableW(L"HALO3_DISPLAY_GAMMA", v); i++;
        } else if (_wcsicmp(a, L"--gpu") == 0 && v) { SetEnvironmentVariableW(L"HALO3_VULKAN_DEVICE", v); i++;
#endif
        } else if (_wcsicmp(a, L"--hd-text") == 0 && v) {
            // Consume the obsolete option so saved shortcuts keep working.
            i++;
#ifndef HALO3_RELEASE_BUILD
        } else if (_wcsicmp(a, L"--raw-mouse") == 0) { SetEnvironmentVariableW(L"HALO3_RAW_MOUSE", L"1");
        } else if (_wcsicmp(a, L"--mouse-capture") == 0) { SetEnvironmentVariableW(L"HALO3_MOUSE_CAPTURE", L"1");
#endif
        } else if (_wcsicmp(a, L"--mouse-sens") == 0 && v) { SetEnvironmentVariableW(L"HALO3_MOUSE_SENS", v); i++;
#ifndef HALO3_RELEASE_BUILD
        } else if (_wcsicmp(a, L"--players") == 0 && v) { SetEnvironmentVariableW(L"HALO3_LOCAL_PLAYERS", v); i++;
        } else if (_wcsicmp(a, L"--guests") == 0 && v) { SetEnvironmentVariableW(L"HALO3_LOCAL_GUESTS", v); i++;
        } else if (_wcsicmp(a, L"--coop-4p") == 0) { SetEnvironmentVariableW(L"HALO3_COOP_4P", L"1");
#endif
        } else if ((_wcsicmp(a, L"--gamertag") == 0 || _wcsicmp(a, L"--profile") == 0) && v) {
            SetEnvironmentVariableW(L"HALO3_PROFILE_NAME", v);
            SetEnvironmentVariableW(L"HALO3_GAMERTAG", v);
            WideCharToMultiByte(CP_UTF8, 0, v, -1, g_cfg.profile_name, sizeof(g_cfg.profile_name), NULL, NULL);
            g_cfg.profile_from_cli = 1;
            i++;
#ifndef HALO3_RELEASE_BUILD
        } else if (_wcsicmp(a, L"--guide") == 0 && v) { SetEnvironmentVariableW(L"HALO3_GUIDE", v); i++;
        } else if (_wcsicmp(a, L"--guide-render") == 0 && v) { SetEnvironmentVariableW(L"HALO3_GUIDE_RENDER", v); i++;
        } else if (_wcsicmp(a, L"--audio-backend") == 0 && v) { SetEnvironmentVariableW(L"HALO3_AUDIO_BACKEND", v); i++;
        } else if (_wcsicmp(a, L"--audio-channels") == 0 && v) { SetEnvironmentVariableW(L"HALO3_AUDIO_CHANNELS", v); i++;
        } else if (_wcsicmp(a, L"--no-audio") == 0) { SetEnvironmentVariableW(L"HALO3_NO_AUDIO", L"1");
#endif
        } else if (_wcsicmp(a, L"--voice") == 0) { SetEnvironmentVariableW(L"HALO3_VOICE", L"1");
        } else if (_wcsicmp(a, L"--no-voice") == 0) { SetEnvironmentVariableW(L"HALO3_VOICE", L"0");
#ifndef HALO3_RELEASE_BUILD
        } else if (_wcsicmp(a, L"--lan") == 0) { SetEnvironmentVariableW(L"HALO3_LAN", L"1");
        } else if (_wcsicmp(a, L"--lan-port") == 0 && v) { SetEnvironmentVariableW(L"HALO3_LAN_PORT", v); i++;
        } else if (_wcsicmp(a, L"--lan-addr") == 0 && v) { SetEnvironmentVariableW(L"HALO3_LAN_ADDRESS", v); i++;
        } else if (_wcsicmp(a, L"--lan-slots") == 0 && v) { SetEnvironmentVariableW(L"HALO3_LAN_SLOTS", v); i++;
        } else if (_wcsicmp(a, L"--lan-peer") == 0 && v) { SetEnvironmentVariableW(L"HALO3_LAN_PEER", v); i++;
#endif
        } else if (_wcsicmp(a, L"--live") == 0 && v) { SetEnvironmentVariableW(L"HALO3_LIVE_SERVER", v); i++;
#ifndef HALO3_RELEASE_BUILD
        } else if (_wcsicmp(a, L"--live-account") == 0 && v) { SetEnvironmentVariableW(L"HALO3_LIVE_ACCOUNT", v); i++;
        } else if (_wcsicmp(a, L"--map") == 0 && v) { SetEnvironmentVariableW(L"HALO3_PROBE_MAP", v); i++;
        } else if (_wcsicmp(a, L"--frame-stats") == 0 && v) { SetEnvironmentVariableW(L"HALO3_FRAME_STATS", v); i++;
#endif
        } else if (_wcsicmp(a, L"--reextract") == 0) { g_cfg.reextract = 1;
        } else if (_wcsicmp(a, L"--rebuild-shaders") == 0) { g_cfg.rebuild_shaders = 1;
        } else if (_wcsicmp(a, L"--update") == 0) { g_cfg.do_update = 1;
        } else if (_wcsicmp(a, L"--no-update") == 0) { g_cfg.do_update = -1;
        } else if ((_wcsicmp(a, L"-j") == 0 || _wcsicmp(a, L"--jobs") == 0) && v) {
            int j = _wtoi(v);
            if (j > 0) g_cfg.jobs = j;
            i++;
        } else if (a[0] != L'-') {
            if (dir_exists(a)) {
                if (!absolute_path(is_odst_dlc_dir(a) ? g_cfg.odst_dlc_src : g_cfg.disc_path, a))
                    goto path_error;
            } else if (file_exists(a)) {
                if (!absolute_path(is_odst_dlc_iso(a) ? g_cfg.odst_dlc_src : g_cfg.iso_path, a))
                    goto path_error;
            } else {
                wchar_t msg[PATH_CAP + 64];
                format_wide(msg, PATH_CAP + 64, L"Path not found:\n%ls", a);
                launcher_error(msg, L"Halo 3 - Path Not Found");
                return 1;
            }
        }
    }

    if (!absolute_path(g_cfg.data_dir, g_cfg.data_dir) ||
        (g_cfg.disc_path[0] && !absolute_path(g_cfg.disc_path, g_cfg.disc_path)))
        goto path_error;
    if (!game_path_supported(g_cfg.data_dir, sizeof("\\shaders\\halo3_shaders.abi6.pack") - 1))
        goto game_path_error;
    if (prepare_only || direct_play) g_cfg.custom_shader_pack = 0;
    if (g_cfg.custom_shader_pack) {
        if (!absolute_path(g_cfg.shader_pack, g_cfg.shader_pack)) goto path_error;
        if (!game_path_supported(g_cfg.shader_pack, 0)) goto game_path_error;
    } else if (!join_path(g_cfg.shader_pack, PATH_CAP, g_cfg.data_dir, L"shaders\\halo3_shaders.pack")) {
        goto path_error;
    }
    if ((g_cfg.portable_mode || GetEnvironmentVariableW(L"RECOMPLAUNCHER_DATA", NULL, 0)) &&
        GetEnvironmentVariableW(L"HALO3_CONFIG", NULL, 0) == 0) {
        wchar_t portable_cfg[PATH_CAP];
        if (!join_path(portable_cfg, PATH_CAP, g_cfg.data_dir, L"halo3.ini") ||
            !SetEnvironmentVariableW(L"HALO3_CONFIG", portable_cfg))
            goto path_error;
    }
    const wchar_t *relative_vars[] = { L"HALO3_DLC", L"HALO3_CONFIG" };
    for (size_t i = 0; i < sizeof(relative_vars) / sizeof(relative_vars[0]); ++i) {
        wchar_t path[PATH_CAP];
        DWORD len = GetEnvironmentVariableW(relative_vars[i], path, PATH_CAP);
        if (len >= PATH_CAP) goto path_error;
        if (len && !(i == 1 && wcscmp(path, L"0") == 0) &&
            (!absolute_path(path, path) || !SetEnvironmentVariableW(relative_vars[i], path)))
            goto path_error;
    }
    return 0;

path_error:
    launcher_error(L"A Halo 3 path could not be resolved within the launcher’s path limit.", L"Halo 3 - Path Error");
    return 1;

game_path_error:
    launcher_error(L"The game data or shader pack path is too long or uses characters outside the Windows system code page.", L"Halo 3 - Path Error");
    return 1;
}

#include "launcher_reloaded.h"

// Only the current library entry can open the installed desktop launcher.
// The library cannot supply an executable path, arguments or a working folder.
static int desktop_launcher(const wchar_t *local, wchar_t *folder, wchar_t *target) {
    wchar_t path[PATH_CAP], marker[128];
    if (!reloaded_play || g_cfg.skip_launcher ||
        !join_path(folder, PATH_CAP, local, L"Programs\\Halo Reloaded\\launcher") ||
        !join_path(path, PATH_CAP, folder, L".halo-reloaded")) return 0;
    read_small_text_file(path, marker, 128);
    return !wcscmp(marker, L"Halo Reloaded launcher 1") &&
           join_path(path, PATH_CAP, folder, L".launcher-version") && file_exists(path) &&
           join_path(target, PATH_CAP, folder, L"HaloReloaded.exe") && file_exists(target) &&
           !rl_here(target);
}

static int open_desktop_launcher(LPWCH environment) {
    wchar_t local[MAX_PATH], folder[PATH_CAP], target[PATH_CAP];
    if (!environment || !reloaded_play || IsUserAnAdmin() ||
        FAILED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, SHGFP_TYPE_CURRENT, local)) ||
        !desktop_launcher(local, folder, target)) return 0;
    STARTUPINFOW si = {0};
    PROCESS_INFORMATION pi = {0};
    si.cb = sizeof(si);
    wchar_t command[PATH_CAP + 2];
    if (!format_wide(command, PATH_CAP + 2, L"\"%ls\"", target) ||
        !CreateProcessW(target, command, NULL, NULL, FALSE, CREATE_UNICODE_ENVIRONMENT,
                        environment, folder, &si, &pi)) {
        launcher_error(L"Could not open Halo Reloaded. Hold Shift while opening Halo 3 for standalone setup.",
                       L"Halo Reloaded");
        return 1;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 100;
}

static int startup_options(int argc, LPWSTR *argv, int bare_entry, LPWCH environment) {
    // Easy Setup passes the mode first. Initialization errors must be windowless too.
    prepare_only = argc > 1 && _wcsicmp(argv[1], L"--prepare") == 0;
    int reloaded = bare_entry ? reloaded_default_play() : 0;
    if (reloaded < 0) {
        launcher_error(L"Open Halo Reloaded to select a profile and finish setting up Halo 3.", L"Halo Reloaded");
        return 78;
    }
    reloaded_play = reloaded;
    direct_play = reloaded_play || (argc > 1 && _wcsicmp(argv[1], L"--play") == 0);
    if (!init_defaults()) {
        launcher_error(L"The installation path or a Halo 3 environment path is too long.", L"Halo 3 - Path Error");
        return 1;
    }

    int pr = parse_args(argc, argv);
    if (pr != 0) return pr;
    load_launcher_prefs();
    return open_desktop_launcher(environment);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmdLine, int nCmdShow) {
    (void)hPrev; (void)lpCmdLine; (void)nCmdShow;

    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    int bare_entry = argc == 1 && !(GetAsyncKeyState(VK_SHIFT) & 0x8000);
    // Hand off the original environment, before resolving game-only paths
    // and the active player. Halo Reloaded starts the game with explicit --play.
    LPWCH environment = bare_entry ? GetEnvironmentStringsW() : NULL;
    int pr = startup_options(argc, argv, bare_entry, environment);
    if (environment) FreeEnvironmentStringsW(environment);
    if (argv) LocalFree(argv);
    if (pr == 100) return 0;
    if (pr != 0) return pr;
    saves_at_start();
    if (prepare_only) {
        InitializeCriticalSection(&g_ui.lock);
        DWORD rc = setup_worker_proc(NULL);
        DeleteCriticalSection(&g_ui.lock);
        return (int)rc;
    }
    if (direct_play) {
        wchar_t reason[256];
        if (prepared_version_stale()) wcscpy(reason, L"Run Easy Setup to prepare Halo 3.");
        else if (check_base_ready(reason, 256)) return launch_game();
        if (reloaded_play)
            wcscpy(reason, L"Open Halo Reloaded to finish setup or repair Halo 3.");
        launcher_error(reason, L"Halo 3 Setup Required");
        return 78;
    }

    // Hold Shift on launch to reopen launcher even when "Skip launcher" is checked
    if (!g_cfg.headless && ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0 || !game_binary_present() ||
                            !updater_matches_launcher(g_cfg.local_version))) {
        g_cfg.force_setup = 1;
    }

    int ready = check_setup_ready(NULL, 0);
    int window_will_open = !g_cfg.headless && (!ready || g_cfg.force_setup || g_cfg.odst_dlc_src[0] || !g_cfg.skip_launcher);

    maybe_auto_update(window_will_open);

    if (g_cfg.headless) {
        if (!ready || g_cfg.odst_dlc_src[0]) {
            InitializeCriticalSection(&g_ui.lock);
            DWORD rc = setup_worker_proc(NULL);
            DeleteCriticalSection(&g_ui.lock);
            if (rc != 0) return (int)rc;
        }
        return launch_game();
    }

    if (window_will_open) {
        // Auto-start setup if we already have an ISO, ODST DLC ISO, or valid disc
        int auto_start = 0;
        if (!ready || g_cfg.odst_dlc_src[0]) {
            if (g_cfg.odst_dlc_src[0] && !g_cfg.iso_path[0] && !ready) g_ui.odst_only_job = 1;
            auto_start = g_cfg.iso_path[0] || g_cfg.odst_dlc_src[0] || select_setup_disc();
        }
        if (!run_setup_gui(hInst, auto_start)) {
            return 0;
        }
        if (!check_setup_ready(NULL, 0)) {
            return 1;
        }
    }

    return launch_game();
}
