// Shared by the two setup workers. Only an explicit repair reads entire maps.
// Never write to a selected disc folder or treat a custom shader pack as managed.
enum { REPAIR_NONE, REPAIR_SCAN, REPAIR_DISC, REPAIR_DLC };
static int repair_request;
static int repair_program_restored;

static void begin_repair(int mode) {
    repair_mode = mode;
    if (mode == REPAIR_NONE) repair_program_restored = 0;
    repair_request = REPAIR_NONE;
    g_cfg.iso_path[0] = g_cfg.odst_dlc_src[0] = 0;
    g_cfg.reextract = g_ui.odst_only_job = 0;
}

static void repair_complete(int changed) {
    if (changed || repair_program_restored)
        ui_set_status(100, 0, SETUP_TEXT("Repair complete"), SETUP_TEXT("Game files repaired. Ready to play."));
    else
        ui_set_status(100, 0, SETUP_TEXT("Check complete"), SETUP_TEXT("Game files verified. No repairs needed."));
}

// Recover an interrupted directory swap while holding the setup lock.
static int repair_recover_disc(const setup_char *disc) {
    setup_char backup[PATH_CAP];
    if (setup_len(disc) + 4 >= PATH_CAP) return 0;
    setup_copy(backup, disc);
    setup_copy(backup + setup_len(disc), SETUP_TEXT(".bak"));
    return dir_exists(disc) || !dir_exists(backup) || move_setup_path(backup, disc);
}

static int repair_has_data(const setup_char *path, const char *signature) {
    unsigned char bytes[4];
    FILE *f = setup_open(path, SETUP_TEXT("rb"));
    if (!f) return 0;
    int ok = fread(bytes, 1, sizeof(bytes), f) == sizeof(bytes) &&
             (!signature || memcmp(bytes, signature, sizeof(bytes)) == 0);
    fclose(f);
    return ok;
}

// Same checksum as cache_files_windows_realtime_checksum. The cached checksum at
// 0x2c4 and payload words are both big endian, so compare them in file order.
static int repair_map_valid(const setup_char *path) {
    FILE *f = setup_open(path, SETUP_TEXT("rb"));
    if (!f) return 0;
    unsigned char header[0x3000];
    int ok = 0;
    if (fread(header, 1, sizeof(header), f) != sizeof(header) ||
        memcmp(header, "head\0\0\0\x0b", 8) || memcmp(header + 0x2ffc, "foot", 4)) goto done;
    uint32_t length = ((uint32_t)header[8] << 24) | (header[9] << 16) | (header[10] << 8) | header[11];
    if (length <= sizeof(header) || length % 4) goto done;
    uint32_t expected, sum = 0, words[16384];
    memcpy(&expected, header + 0x2c4, sizeof(expected));
    for (size_t left = length - sizeof(header); left;) {
        size_t n = left < sizeof(words) ? left : sizeof(words);
        if (setup_cancelled() || fread(words, 1, n, f) != n) goto done;
        for (size_t i = 0; i < n / sizeof(*words); ++i) sum ^= words[i];
        left -= n;
    }
    ok = sum == expected && fgetc(f) == EOF && !ferror(f);
done:
    fclose(f);
    return ok;
}

static int repair_maps(const setup_char *root, int dlc, int start, int end) {
    static const char *const base_maps[] = {
        "mainmenu", "shared", "campaign", "005_intro", "010_jungle", "020_base", "030_outskirts",
        "040_voi", "050_floodvoi", "070_waste", "100_citadel", "110_hc", "120_halo", "130_epilogue",
        "chill", "construct", "cyberdyne", "deadlock", "guardian", "isolation", "riverworld",
        "salvation", "shrine", "snowbound", "zanzibar"
    };
    static const char *const extra_maps[] = {
        "armory", "bunkerworld", "chillout", "descent", "docks", "fortress", "ghosttown",
        "lockout", "midship", "sandbox", "sidewinder", "spacecamp", "warehouse"
    };
    const char *const *names = dlc ? extra_maps : base_maps;
    int count = dlc ? sizeof(extra_maps) / sizeof(*extra_maps) : sizeof(base_maps) / sizeof(*base_maps);
    setup_char path[PATH_CAP], name[64];
    if (!dlc && (!join_path(path, PATH_CAP, root, SETUP_TEXT("maps/info/halo3.campaign")) ||
                 !repair_has_data(path, NULL))) return 0;
    for (int i = 0; i < count; ++i) {
#ifdef _WIN32
        format_wide(name, 64, dlc ? L"%hs.map" : L"maps/%hs.map", names[i]);
#else
        snprintf(name, 64, dlc ? "%s.map" : "maps/%s.map", names[i]);
#endif
        ui_set_status(start + (end - start) * i / count, 0,
                      dlc ? SETUP_TEXT("Checking extra maps") : SETUP_TEXT("Checking game files"), name);
        if (!join_path(path, PATH_CAP, root, name) || !repair_map_valid(path)) return 0;
        if (!strcmp(names[i], "shared") || !strcmp(names[i], "campaign")) continue;
#ifdef _WIN32
        format_wide(name, 64, dlc ? L"%hs.mapinfo" : L"maps/info/%hs.mapinfo", names[i]);
#else
        snprintf(name, 64, dlc ? "%s.mapinfo" : "maps/info/%s.mapinfo", names[i]);
#endif
        if (!join_path(path, PATH_CAP, root, name) || !repair_has_data(path, NULL)) return 0;
    }
    return 1;
}

static int repair_check_disc(const setup_char *disc, int extracted) {
    setup_char path[PATH_CAP];
    if (!join_path(path, PATH_CAP, disc, SETUP_TEXT("default.xex")) || !repair_has_data(path, "XEX2") ||
        !join_path(path, PATH_CAP, disc, SETUP_TEXT("maps/fonts/font_package.bin")) ||
        !repair_has_data(path, NULL)) return 0;
    return repair_maps(disc, 0, extracted ? 55 : 15, 60);
}

static int repair_check_dlc(const setup_char *root) {
    setup_char extra[PATH_CAP], backup[PATH_CAP], stamp[PATH_CAP], value[8];
    if (!join_path(extra, PATH_CAP, root, SETUP_TEXT("odst_mythic")) ||
        !join_path(backup, PATH_CAP, root, SETUP_TEXT("odst_mythic.bak"))) return 0;
    if (!dir_exists(extra) && dir_exists(backup) && !move_setup_path(backup, extra)) return 0;
    if (dir_exists(extra)) return repair_maps(extra, 1, 0, 15);
    // An optional DLC that was never installed does not require a second disc.
    if (g_cfg.custom_shader_pack || !join_path(stamp, PATH_CAP, g_cfg.data_dir, SETUP_TEXT("shaders/dlc.txt"))) return 1;
    read_small_text_file(stamp, value, 8);
    return setup_cmp(value, SETUP_TEXT("1")) != 0;
}

// Fingerprint the complete generated files, including the shader blobs beyond
// the table CRC. Older installs establish a baseline by rebuilding once.
static int repair_hash(const setup_char *path, uint64_t *hash) {
    FILE *f = setup_open(path, SETUP_TEXT("rb"));
    if (!f) return 0;
    uint64_t h = UINT64_C(14695981039346656037);
    unsigned char bytes[32768];
    size_t n;
    while (!setup_cancelled() && (n = fread(bytes, 1, sizeof(bytes), f)) != 0) {
        for (size_t i = 0; i < n; ++i) h = (h ^ bytes[i]) * UINT64_C(1099511628211);
    }
    int ok = feof(f) && !ferror(f);
    fclose(f);
    *hash = h;
    return ok;
}

static int repair_fingerprints(const setup_char *pe, const setup_char *pack, SetupFile *output) {
    setup_char path[PATH_CAP];
    uint64_t hashes[2], saved[2];
    if (!repair_hash(pe, &hashes[0]) || !repair_hash(pack, &hashes[1])) return 0;
    if (output) {
        if (!prepare_setup_file(output, g_cfg.data_dir, SETUP_TEXT("setup.hashes"))) return 0;
        FILE *f = setup_open(output->tmp, SETUP_TEXT("wb"));
        if (!f) return 0;
        int ok = fwrite(hashes, 1, sizeof(hashes), f) == sizeof(hashes);
        return fclose(f) == 0 && ok;
    }
    if (!join_path(path, PATH_CAP, g_cfg.data_dir, SETUP_TEXT("setup.hashes"))) return 0;
    FILE *f = setup_open(path, SETUP_TEXT("rb"));
    if (!f) return 0;
    int ok = fread(saved, 1, sizeof(saved), f) == sizeof(saved) && !memcmp(saved, hashes, sizeof(saved));
    fclose(f);
    return ok;
}

static void repair_media_error(int dlc) {
    if (repair_mode == REPAIR_SCAN) repair_request = dlc ? REPAIR_DLC : REPAIR_DISC;
    ui_set_status(0, 1, SETUP_TEXT("Missing or damaged game files"),
                  dlc ? SETUP_TEXT("Choose your Halo 3: ODST Disc 2 .iso to restore the extra maps.")
                      : SETUP_TEXT("Choose your retail Halo 3 .iso to restore the game files."));
}

// A fresh folder matters here. The normal DLC extractor skips files of the
// expected size, even when their payload has been damaged.
static int repair_stage_dlc(const setup_char *root, setup_char *dest, setup_char *stage, setup_char *backup) {
    setup_char tmp[PATH_CAP];
    if (!join_path(dest, PATH_CAP, root, SETUP_TEXT("odst_mythic")) ||
        !join_path(tmp, PATH_CAP, root, SETUP_TEXT("odst_mythic.tmp")) ||
        !join_path(backup, PATH_CAP, root, SETUP_TEXT("odst_mythic.bak"))) return 0;
    ensure_dir_recursive(root);
    // A killed extractor may have left a partial staging directory.
    remove_disc_tree(tmp, 32);
#ifdef _WIN32
    if (!CreateDirectoryW(tmp, NULL)) return 0;
#else
    if (mkdir(tmp, 0755) != 0) return 0;
#endif
    setup_copy(stage, tmp);
    return 1;
}

// Publish only the verified DLC directory. The next pass checks the base disc
// and builds shaders with all installed DLC folders, including custom ones.
static int repair_publish_dlc(const setup_char *dest, setup_char *stage, const setup_char *backup) {
    if (!publish_setup(NULL, 0, dest, stage, backup)) return 0;
    stage[0] = 0;
    g_cfg.rebuild_shaders = 1;
    repair_request = REPAIR_SCAN;
    return 1;
}
