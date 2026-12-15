// Compile the actual bootstrap. Stop after resolving paths and preferences.
// Never call the UI, renderer, preparation worker or game executable.
#ifdef _WIN32
#undef UNICODE
#include "../launcher_windows.c"
#else
#define main original_main
#include "../launcher_linux.c"
#undef main
#endif
#include <assert.h>

static void field(const setup_char *value) {
#ifdef _WIN32
    char utf8[PATH_CAP * 4];
    assert(WideCharToMultiByte(CP_UTF8, 0, value, -1, utf8, sizeof(utf8), NULL, NULL));
    puts(utf8);
#else
    puts(value);
#endif
}

static void variable(const setup_char *key) {
#ifdef _WIN32
    wchar_t value[PATH_CAP] = {0};
    assert(GetEnvironmentVariableW(key, value, PATH_CAP) < PATH_CAP);
    field(value);
#else
    field(getenv(key) ? getenv(key) : "");
#endif
}

#ifdef _WIN32
int wmain(int argc, wchar_t **argv) {
#else
int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "--reloaded-match")) return original_main(argc, argv);
#endif
    assert(getenv("RELOADED_TEST_ROOT"));
    int result = reloaded_default_play();
    printf("%d\n", result);
    if (result != 1) return 0;
    if (getenv("RELOADED_TEST_PLAYER")) {
        variable(RL_TEXT("HALO_RELOADED_PLAYER"));
        return 0;
    }
    direct_play = 1;
    assert(init_defaults());
    assert(!parse_args(argc, argv));
    load_launcher_prefs();
#if defined(_WIN32) && !defined(RELOADED_ODST)
    if (getenv("RELOADED_TEST_DESKTOP")) {
        wchar_t local[PATH_CAP], state[PATH_CAP], folder[PATH_CAP], target[PATH_CAP];
        assert(rl_home(local, state));
        reloaded_play = result;
        field(desktop_launcher(local, folder, target) ? target : L"direct");
        return 0;
    }
#endif
    puts(g_cfg.profile_name);
    field(g_cfg.data_dir);
    field(g_cfg.disc_path);
    variable(RL_ENV("CONFIG"));
    variable(RL_ENV("DLC"));
#ifdef RELOADED_ODST
    field(g_cfg.profiles_dir);
#endif
    return 0;
}
