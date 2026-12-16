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
    if (exe && !wcscmp(exe, L"\\halo3.exe")) {
        if (getenv("TEST_GAME_EXIT")) {
            fprintf(stderr, "fixture graphics result %s", getenv("TEST_GAME_EXIT"));
            return atoi(getenv("TEST_GAME_EXIT"));
        }
        if (getenv("TEST_RENDERER")) {
            const char *renderer = getenv("HALO3_RENDERER");
            assert(renderer && !strcmp(renderer, getenv("TEST_RENDERER")));
            if (!strcmp(renderer, "auto") && getenv("HALO3_REQUEST_DIRECT_PACKS"))
                return H3_REQUEST_DIRECT_PACKS;
            assert(!!getenv("HALO3_SHADER_PACK_DXBC") == !!getenv("TEST_DXBC"));
            assert(!!getenv("HALO3_SHADER_PACK_DXIL") == !!getenv("TEST_DXIL"));
            return 0;
        }
        assert(getenv("TEST_ABI"));
        const char *abi = getenv("HALO3_MANAGED_SHADER_ABI");
        if (abi && strcmp(abi, getenv("TEST_ABI"))) return *abi == '5' ? H3_REQUEST_ABI6 : H3_REQUEST_ABI5;
        assert((getenv("HALO3_SHADER_PACK") != NULL) == (*getenv("TEST_ABI") != '5'));
        return 0;
    }
    if (exe && !wcscmp(exe, L"\\shaderpack.exe")) {
        if (argc > 1 && (!wcscmp(argv[1], L"--dxil") || !wcscmp(argv[1], L"--dxbc"))) {
            int dxil = !wcscmp(argv[1], L"--dxil");
            assert(argc >= 14 && !wcscmp(argv[8], L"--out") && !wcscmp(argv[13], L"1"));
            assert(!dxil || getenv("DXC"));
            if (getenv("TEST_DX_FAIL")) return 1;
            struct s_shader_pack_file_header_v4 h = {0};
            h.v3.magic = SHADER_PACK_MAGIC;
            h.v3.version = SHADER_PACK_VERSION_XENOS_DXIL;
            h.v3.module_count = h.v3.xenos_count = 1;
            h.v3.file_size = sizeof(h);
            h.module_format = dxil ? SHADER_PACK_MODULE_FORMAT_DXIL : SHADER_PACK_MODULE_FORMAT_DXBC;
            fixture(argv[9], &h, sizeof(h));
            return 0;
        }
        if (getenv("TEST_PARTIAL")) {
            fputs("PROGRESS 50 reading maps\ncompiler stopped before newline", stderr);
            return 4;
        }
        struct s_shader_pack_file_header_v3 h = {
            .magic = SHADER_PACK_MAGIC, .version = SHADER_PACK_VERSION_XENOS,
            .header_size = sizeof(h), .file_size = sizeof(h) + 2, .abi_version = XE_ABI_VERSION,
            .module_count = 1, .xenos_count = 1, .blob_size = 1, .blob_offset = sizeof(h) + 1,
            .table_crc32 = 0xd202ef8d // CRC of one zero byte
        };
        assert((argc == 15 || argc == 17) && !wcscmp(argv[2], L"--xenos-abi"));
        assert(!wcscmp(argv[14], L"--no-opt"));
        if (argc == 17) assert(!wcscmp(argv[15], L"--dlc-dir") && dir_exists(argv[16]));
        if (getenv("TEST_BAD_SHADER")) return 1;
        if (!wcscmp(argv[3], L"6")) {
            h.abi_version = XE_ABI_VERSION_BINDLESS;
            h.header_size = sizeof(struct s_shader_pack_file_header_v3_abi6);
            h.blob_offset = h.header_size + 1;
            h.file_size = h.header_size + 2;
        } else if (!wcscmp(argv[3], L"7")) h.abi_version = XE_ABI_VERSION_VIEWS;
        else assert(!wcscmp(argv[3], L"5"));
        unsigned char bytes[sizeof(struct s_shader_pack_file_header_v3_abi6) + 2] = {0};
        memcpy(bytes, &h, sizeof(h));
        assert(argc >= 12 && dir_exists(argv[7]) && valid_pe(argv[9]));
        fixture(argv[11], bytes, h.file_size);
        return 0;
    }
    assert(init_defaults() && parse_args(argc, argv) == 0);
    load_launcher_prefs();
    if (getenv("TEST_DLC_ROOT")) {
        wchar_t expected[PATH_CAP], actual[PATH_CAP];
        assert(GetEnvironmentVariableW(L"TEST_DLC_ROOT", expected, PATH_CAP));
        assert(resolve_dlc_root(actual) && !_wcsicmp(actual, expected));
        assert(is_stfs_file(L"live") && is_stfs_file(L"pirs") && is_stfs_file(L"con-package"));
        assert(!is_stfs_file(L"source") && !is_stfs_file(L"unknown") && !is_stfs_file(L"missing"));
        assert(check_odst_dlc_installed() == (getenv("TEST_DISC_TWO") != NULL));
        return 0;
    }
    if (getenv("TEST_GAME_EXIT")) {
        direct_play = 1;
        g_cfg.headless = 0;
        assert(check_setup_ready(NULL, 0));
        assert(launch_game() == atoi(getenv("TEST_GAME_EXIT")));
        return 0;
    }
    if (getenv("TEST_RENDERER")) {
        g_cfg.headless = 1;
        assert(check_base_ready(NULL, 0));
        return launch_game();
    }
    if (getenv("TEST_ABI")) {
        assert(h3_legacy_layout_fits(192, 128, 6, 6, 2));
        assert(!h3_legacy_layout_fits(64, 200, 6, 6, 2));
        assert(!h3_shader_retry(1, 5, 0) && !h3_shader_retry(86, 0, 0) && !h3_shader_retry(86, 5, 1));
        g_cfg.headless = 1;
        assert(check_setup_ready(NULL, 0));
        int rc = launch_game();
        if (getenv("TEST_BAD_SHADER")) {
            assert(rc != 0 && shader_pack_abi(g_cfg.shader_pack) == XE_ABI_VERSION);
            return 0;
        }
        assert(!rc && shader_pack_abi(g_cfg.shader_pack) == atoi(getenv("TEST_ABI")));
        assert(check_setup_ready(NULL, 0));
        return rc;
    }
    InitializeCriticalSection(&g_ui.lock);
    if (getenv("TEST_RECOVER")) {
        begin_repair(REPAIR_SCAN);
        // Our placeholder map must fail full verification after recovery.
        assert(setup_worker_proc(NULL) && repair_request == REPAIR_DISC);
    } else if (getenv("TEST_SETUP")) {
        DWORD rc = setup_worker_proc(NULL);
        if (getenv("TEST_PARTIAL")) {
            assert(rc && wcsstr(g_ui.detail_text, L"compiler stopped before newline"));
            return 0;
        }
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
