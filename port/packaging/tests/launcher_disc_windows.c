// Used only by test_windows_disc.py inside a temporary install. The same
// executable stands in for the three setup tools. No game or media needed.
#undef UNICODE  // -municode defines it and the launcher supplies its own definition
#include "../launcher_windows.c"
#include <assert.h>

static void fixture(const wchar_t *path, const void *bytes, size_t count) {
    FILE *f = _wfopen(path, L"wb");
    assert(f && fwrite(bytes, 1, count, f) == count && fclose(f) == 0);
}

int wmain(int argc, wchar_t **argv) {
    if (!getenv("TEST_DISC_ROOT")) return 2;
    const wchar_t *exe = wcsrchr(argv[0], L'\\');
    if (exe && !wcscmp(exe, L"\\xiso.exe")) {
        assert(argc == 5 && SetCurrentDirectoryW(argv[4]));
        assert(CreateDirectoryW(L"maps", NULL));
        fixture(L"default.xex", "test", 4);
        fixture(L"maps\\mainmenu.map", "test", 4);
        return 0;
    }
    if (exe && !wcscmp(exe, L"\\xex2pe.exe")) {
        unsigned char pe[68] = {'M', 'Z', [60] = 64, [64] = 'P', 'E'};
        assert(argc == 3 && file_exists(argv[1]));
        fixture(argv[2], pe, sizeof(pe));
        return 0;
    }
    if (exe && !wcscmp(exe, L"\\shaderpack.exe")) {
        struct s_shader_pack_file_header_v3 h = {
            .magic = SHADER_PACK_MAGIC, .version = SHADER_PACK_VERSION_XENOS,
            .header_size = sizeof(h), .file_size = sizeof(h) + 2, .abi_version = XE_ABI_VERSION,
            .module_count = 1, .xenos_count = 1, .blob_size = 1, .blob_offset = sizeof(h) + 1,
            .table_crc32 = 0xd202ef8d // CRC of one zero byte
        };
        unsigned char bytes[sizeof(h) + 2] = {0};
        memcpy(bytes, &h, sizeof(h));
        assert(argc >= 12 && dir_exists(argv[7]) && valid_pe(argv[9]));
        fixture(argv[11], bytes, sizeof(bytes));
        return 0;
    }
    assert(init_defaults() && parse_args(argc, argv) == 0);
    load_launcher_prefs();
    InitializeCriticalSection(&g_ui.lock);
    if (getenv("TEST_RECOVER")) {
        begin_repair(REPAIR_SCAN);
        // Our placeholder map must fail full verification after recovery.
        assert(setup_worker_proc(NULL) && repair_request == REPAIR_DISC);
    } else if (getenv("TEST_SETUP")) {
        DWORD rc = setup_worker_proc(NULL);
        if (getenv("TEST_FAIL")) return rc ? 0 : 1;
        if (rc) { fwprintf(stderr, L"%ls\n", g_ui.detail_text); return 1; }
        if (getenv("TEST_FALLBACK")) assert(wcsstr(g_ui.detail_text, L"AppData"));
    } else if (direct_play) {
        assert(check_setup_ready(NULL, 0)); // never start the game
    }
    wchar_t expected[PATH_CAP];
    assert(GetEnvironmentVariableW(L"TEST_DISC_ROOT", expected, PATH_CAP));
    assert(select_setup_disc() && !_wcsicmp(expected, g_cfg.disc_path));
    DeleteCriticalSection(&g_ui.lock);
    return 0;
}
