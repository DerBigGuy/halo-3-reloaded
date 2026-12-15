// Read the active selection from Halo Reloaded at launch. No disk writes, no
// cached gamertag and no commands taken from the library. Shared by both titles.
#pragma once

#include <stdlib.h>
#include <string.h>

// Only these fields of LibraryStore.library.json affect a launch. In particular,
// Previous, backups and the other game's Install are never candidates.
#ifdef RELOADED_ODST
#define RL_SLOT "Odst"
#define RL_PREFIX "ODST_"
#else
#define RL_SLOT "Halo3"
#define RL_PREFIX "HALO3_"
#endif

typedef struct {
    const char *name, *profiles;
    int odst, progress;
} rl_player;

typedef struct {
    const char *profile, *entry, *disc, *data, *config, *profiles, *dlc;
    int managed, needs_setup, linked;
    rl_player players[96]; // Library.Remember retains at most 96 locations, newest first.
    size_t count;
} reloaded_install;

static char *rl_space(char *p) {
    return p + strspn(p, " \r\n\t");
}

static int rl_hex4(char **p) {
    int value = 0;
    for (int i = 0; i < 4; ++i) {
        char c = **p;
        if (c >= '0' && c <= '9') value = value * 16 + c - '0';
        else if (c >= 'a' && c <= 'f') value = value * 16 + c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') value = value * 16 + c - 'A' + 10;
        else return -1;
        ++*p;
    }
    return value;
}

// Decode in place. System.Text.Json escapes non-ASCII filenames and '&'.
static char *rl_string(char **cursor) {
    char *p = *cursor;
    if (*p != '"') return NULL;
    char *start = ++p, *out = p;
    while (*p != '"') {
        if ((unsigned char)*p < 32) return NULL;
        if (*p != '\\') { *out++ = *p++; continue; }
        if (!*++p) return NULL;
        const char *escapes = "\"\\/bfnrt", *escape = strchr(escapes, *p);
        if (escape) {
            *out++ = "\"\\/\b\f\n\r\t"[escape - escapes];
            ++p;
            continue;
        }
        if (*p++ != 'u') return NULL;
        int ch = rl_hex4(&p);
        if (ch <= 0 || (ch >= 0xdc00 && ch <= 0xdfff)) return NULL;
        if (ch >= 0xd800 && ch <= 0xdbff) {
            if (p[0] != '\\' || p[1] != 'u') return NULL;
            p += 2;
            int low = rl_hex4(&p);
            if (low < 0xdc00 || low > 0xdfff) return NULL;
            ch = 0x10000 + (ch - 0xd800) * 1024 + low - 0xdc00;
        }
        if (ch < 128) *out++ = (char)ch;
        else {
            int rest = ch < 0x800 ? 1 : ch < 0x10000 ? 2 : 3;
            *out++ = (char)((rest == 1 ? 0xc0 : rest == 2 ? 0xe0 : 0xf0) | (ch >> (6 * rest)));
            while (rest) *out++ = (char)(0x80 | (ch >> (6 * --rest) & 63));
        }
    }
    *out = 0;
    *cursor = p + 1;
    return start;
}

enum rl_scope { RL_SKIP, RL_ROOT, RL_GAME, RL_INSTALL, RL_PATHS, RL_PLAYERS, RL_PLAYER };

static char *rl_value(char *p, enum rl_scope scope, unsigned depth, reloaded_install *r) {
    if (depth > 16) return NULL;
    if (*p == '{' || *p == '[') {
        int object = *p == '{';
        char end = object ? '}' : ']';
        if (scope != RL_SKIP && *p != (scope == RL_PLAYERS ? '[' : '{')) return NULL;
        p = rl_space(p + 1);
        if (*p == end) return p + 1;
        unsigned seen = 0;
        for (;;) {
            enum rl_scope next = RL_SKIP;
            const char **value = NULL;
            int *flag = NULL;
            if (object) {
                char *key = rl_string(&p);
                if (!key || *(p = rl_space(p)) != ':') return NULL;
                p = rl_space(p + 1);
                if (scope == RL_ROOT) {
                    if (!strcmp(key, "Profile")) value = &r->profile;
                    if (!strcmp(key, RL_SLOT)) next = RL_GAME;
                    if (!strcmp(key, "Players")) next = RL_PLAYERS;
                } else if (scope == RL_GAME && !strcmp(key, "Install")) next = RL_INSTALL;
                else if (scope == RL_INSTALL) {
                    if (!strcmp(key, "Entry")) value = &r->entry;
                    if (!strcmp(key, "Disc")) value = &r->disc;
                    if (!strcmp(key, "Managed")) flag = &r->managed;
                    if (!strcmp(key, "NeedsSetup")) flag = &r->needs_setup;
                    if (!strcmp(key, "LinkedPaths")) {
                        next = RL_PATHS;
                        r->linked = *p == '{';
                    }
                } else if (scope == RL_PATHS) {
                    if (!strcmp(key, "Data")) value = &r->data;
                    if (!strcmp(key, "Config")) value = &r->config;
                    if (!strcmp(key, "Profiles")) value = &r->profiles;
                    if (!strcmp(key, "Dlc")) value = &r->dlc;
                } else if (scope == RL_PLAYER) {
                    rl_player *player = &r->players[r->count - 1];
                    if (!strcmp(key, "Name")) value = &player->name;
                    if (!strcmp(key, "Game")) player->odst = *p == '1' && strchr(" \r\n\t,}", p[1]);
                    if (!strcmp(key, "Profiles")) value = &player->profiles;
                    if (!strcmp(key, "HadProgress")) flag = &player->progress;
                }
            } else if (scope == RL_PLAYERS) {
                if (r->count == sizeof(r->players) / sizeof(r->players[0])) return NULL;
                ++r->count;
                next = RL_PLAYER;
            }
            // Never assemble one launch from repeated or conflicting objects.
            unsigned field = object && next != RL_SKIP ? 1u << next :
                flag == &r->managed ? 128u : flag == &r->needs_setup ? 256u : 0;
            if (field & seen) return NULL;
            seen |= field;
            if (value && *p == '"') {
                if (*value || !(*value = rl_string(&p))) return NULL;
            } else {
                if (value && strncmp(p, "null", 4)) return NULL;
                // A fresh library can have no named account yet. Ignore a stale
                // standalone preference just as Play does for the built-in account.
                if (value == &r->profile) {
                    if (*value) return NULL;
                    *value = "Player 1";
                }
                if (flag) {
                    if (strncmp(p, "true", 4) && strncmp(p, "false", 5)) return NULL;
                    *flag = *p == 't';
                }
                p = rl_value(p, next, depth + 1, r);
                if (!p) return NULL;
            }
            p = rl_space(p);
            if (*p == end) return p + 1;
            if (*p != ',') return NULL;
            p = rl_space(p + 1);
        }
    }
    if (!strncmp(p, "null", 4)) return p + 4;
    if (scope != RL_SKIP) return NULL;
    if (*p == '"') return rl_string(&p) ? p : NULL;
    if (!strncmp(p, "true", 4)) return p + 4;
    if (!strncmp(p, "false", 5)) return p + 5;
    if (*p == '-') ++p;
    if (*p < '0' || *p > '9') return NULL;
    p += *p == '0' ? 1 : strspn(p, "0123456789");
    if (*p == '.') {
        size_t n = strspn(++p, "0123456789");
        if (!n) return NULL;
        p += n;
    }
    if (*p == 'e' || *p == 'E') {
        ++p;
        if (*p == '+' || *p == '-') ++p;
        size_t n = strspn(p, "0123456789");
        if (!n) return NULL;
        p += n;
    }
    return p;
}

#define RL_TEXT(s) SETUP_TEXT(s)
#define RL_ENV(s) RL_TEXT(RL_PREFIX) RL_TEXT(s)

#ifdef _WIN32
#define rl_set(k, v) SetEnvironmentVariableW(k, v)
#define rl_has(k) (GetEnvironmentVariableW(k, NULL, 0) != 0)
static int rl_decode(wchar_t *out, const char *s) {
    return s && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, out, PATH_CAP);
}

static int rl_home(wchar_t *local, wchar_t *state) {
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", local, PATH_CAP);
    return n && n < PATH_CAP && join_path(state, PATH_CAP, local, L"Halo Reloaded");
}

static int rl_here(const wchar_t *entry) {
    wchar_t self[PATH_CAP];
    DWORD n = GetModuleFileNameW(NULL, self, PATH_CAP);
    return n && n < PATH_CAP && !_wcsicmp(self, entry);
}
#else
#define rl_set(k, v) (setenv(k, v, 1) == 0)
#define rl_has(k) (getenv(k) != NULL)
static int rl_decode(char *out, const char *s) {
    if (!s || strlen(s) >= PATH_CAP) return 0;
    strcpy(out, s);
    return 1;
}

static int rl_home(char *local, char *state) {
    const char *xdg = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
    if (xdg && *xdg == '/') {
        if (!rl_decode(local, xdg)) return 0;
    } else if (!home || *home != '/' || !join_path(local, PATH_CAP, home, ".local/share")) return 0;
    return join_path(state, PATH_CAP, local, "halo-reloaded");
}

static int rl_here(const char *entry) {
    const char *app = getenv("APPIMAGE");
    if (app && *app) return !strcmp(entry, app);
    // The extracted package's entry is AppRun, not usr/bin/<game>-launcher.
    char self[PATH_CAP], path[PATH_CAP];
    ssize_t n = readlink("/proc/self/exe", self, sizeof(self) - 1);
    if (n <= 0 || n >= (ssize_t)sizeof(self) - 1) return 0;
    self[n] = 0;
    char *bin = strrchr(self, '/');
    if (!bin || bin - self < 8 || strncmp(bin - 8, "/usr/bin", 8)) return 0;
    bin[-8] = 0;
    return join_path(path, PATH_CAP, self, "AppRun") && !strcmp(path, entry);
}
#endif

static int rl_path(setup_char *out, const char *s) {
    if (!rl_decode(out, s) || strpbrk(s, "\r\n")) return 0;
#ifdef _WIN32
    return (out[0] && out[1] == ':' && out[2] == '\\') || (out[0] == '\\' && out[1] == '\\');
#else
    return out[0] == '/';
#endif
}

// Match Command.Play and LibraryStore.Paths. LinkedPaths survive the first
// upgrade from a linked copy to a launcher-owned program.
static int rl_apply(const reloaded_install *r, const setup_char *state, const setup_char *local) {
    setup_char path[PATH_CAP], data[PATH_CAP], name[PATH_CAP];
    if (!rl_path(path, r->entry) || !rl_here(path)) return 0;
    if (r->managed < 0 || r->needs_setup || !r->profile || !gamertag_valid(r->profile)) return -1;
    // The offline ID hashes the exact spelling. Like PlayerProfiles.Discover,
    // use the last verified spelling for this account only.
    const char *selected = r->profile;
    for (size_t i = 0; i < r->count; ++i) {
        const char *known = r->players[i].name;
        if (known && gamertag_valid(known) && gamertag_ieq(known, selected)) {
            selected = known;
            break;
        }
    }
    if (!rl_decode(name, gamertag_ieq(selected, "Player 1") ? "Player 1" : selected)) return -1;
    if (r->managed) {
        if (!rl_path(path, r->disc) || !rl_set(RL_ENV("DISC"), path) ||
            !rl_set(RL_TEXT("RECOMPLAUNCHER"), RL_TEXT("1")) ||
            !rl_set(RL_TEXT("HALO_RELOADED_PLAYER"), name)) return -1;
    }
    if (r->linked) {
        if (!rl_path(data, r->data) ||
            !rl_path(path, r->config) || !rl_set(RL_ENV("CONFIG"), path) ||
            !rl_path(path, r->dlc) || !rl_set(RL_ENV("DLC"), path)) return -1;
#ifdef RELOADED_ODST
        if (!rl_path(path, r->profiles) || !rl_set(RL_TEXT("ODST_PROFILES"), path)) return -1;
#endif
    } else if (r->managed) {
        if (!join_path(path, PATH_CAP, state, RL_TEXT("data"))) return -1;
#ifdef RELOADED_ODST
        if (!join_path(data, PATH_CAP, path, RL_TEXT("odst")) ||
            !join_path(path, PATH_CAP, data, RL_TEXT("halo3_odst.ini")) || !rl_set(RL_ENV("CONFIG"), path)) return -1;
        if (!rl_has(RL_TEXT("ODST_PROFILES"))) {
            if (!join_path(path, PATH_CAP, local, RL_TEXT("halo-profiles"))) return -1;
            const setup_char *profiles = path;
            setup_char legacy[PATH_CAP], recorded[PATH_CAP];
            // Older managed ODST saves were scoped to data/odst/profiles.
            // Only reuse that exact folder for a player with recorded progress.
            for (size_t i = 0; i < r->count; ++i) {
                const rl_player *p = &r->players[i];
                if (!p->odst || !p->name || !gamertag_ieq(p->name, selected)) continue;
                if (p->progress && rl_path(recorded, p->profiles) &&
                    join_path(legacy, PATH_CAP, data, RL_TEXT("profiles")) &&
                    !setup_cmp(legacy, recorded) && dir_exists(legacy)) profiles = legacy;
                break;
            }
            if (!rl_set(RL_TEXT("ODST_PROFILES"), profiles)) return -1;
        }
#else
        (void)local;
        if (!join_path(data, PATH_CAP, path, RL_TEXT("halo3")) ||
            !join_path(path, PATH_CAP, data, RL_TEXT("halo3.ini")) || !rl_set(RL_ENV("CONFIG"), path) ||
            !join_path(path, PATH_CAP, data, RL_TEXT("launcher-dlc")) || !rl_set(RL_ENV("DLC"), path)) return -1;
#endif
    }
    if ((r->linked || r->managed) && !rl_set(RL_ENV("DATA"), data)) return -1;
    // Use the preference override, not --profile, so Player 1 keeps the built-in XUID.
    return rl_set(RL_ENV("PROFILE_NAME"), name) ? 1 : -1;
}

// 0: standalone copy, 1: play with the current library, -1: open Reloaded to repair.
static int reloaded_default_play(void) {
    setup_char local[PATH_CAP], state[PATH_CAP], path[PATH_CAP];
    if (rl_has(RL_TEXT("RECOMPLAUNCHER")) || rl_has(RL_TEXT("RECOMPLAUNCHER_DATA")) ||
        rl_has(RL_ENV("DATA")) || rl_has(RL_ENV("PROFILE_NAME")) || rl_has(RL_ENV("GAMERTAG")) ||
        rl_has(RL_ENV("CONFIG")) || rl_has(RL_ENV("DISC")) || rl_has(RL_ENV("DLC")) ||
        rl_has(RL_ENV("NO_PROFILE")) || !rl_home(local, state) ||
        !join_path(path, PATH_CAP, state, RL_TEXT("library.json"))) return 0;
#ifdef _WIN32
    FILE *file = _wfopen(path, L"rb");
#else
    FILE *file = fopen(path, "rb");
#endif
    if (!file) return 0;
    const size_t limit = 256 * 1024;
    char *json = malloc(limit + 1);
    size_t n = json ? fread(json, 1, limit + 1, file) : 0;
    int complete = n && n <= limit && feof(file) && !ferror(file);
    fclose(file);
    int result = 0;
    if (complete && !memchr(json, 0, n)) {
        json[n] = 0;
        reloaded_install install = {.managed = -1};
        char *end = rl_value(rl_space(json), RL_ROOT, 0, &install);
        if (end && !*rl_space(end)) result = rl_apply(&install, state, local);
    }
    free(json);
    return result;
}
