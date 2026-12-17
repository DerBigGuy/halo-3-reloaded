// CPU fixture for the real PC map scan, active-map selection and header read.
// The Xbox copy functions are traps. No filesystem operations are performed.
#include <cstdio>
#include <cstdlib>
#include <cstring>

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "Failed: %s\n", #test); std::exit(1); } } while (0)
#define NUMBEROF(a) (sizeof(a) / sizeof((a)[0]))
enum e_map_file_index { _map_file_index_mainmenu, k_number_of_map_files = 15, k_number_of_legacy_map_files = 16 };
enum e_cache_file_level { _cache_file_level_mainmenu, _cache_file_level_multiplayer, _cache_file_level_campaign };
enum { NONE = -1, _async_category_none, _async_priority_blocking_below_sound, simple_yield_function };
using FILETIME = int;
struct c_synchronized_long {
    long value;
    c_synchronized_long(long v = 0) : value(v) {}
    void set(long v) { value = v; }
    long peek() const { return value; }
};
struct s_file_handle { void *handle; };
struct s_cache_file_header {
    char source_path[128];
    unsigned long file_size;
    int timestamp, level_mask, level_timestamps[3], footer_signature;
    struct { int hashes[4]; } digest;
};
struct s_xenon_game_state_file {
    void *file_handle, *overlapped_handle;
    s_cache_file_header header;
    char buffer[256];
};
struct {
    s_xenon_game_state_file files[15];
    long active_file_index, pending_file_index, cached_map_file_index, cached_map_level;
} xenon_game_state_globals;
struct s_cache_files_windows_cached_map { struct { char m_string[128]; } name; long level; };
struct {
    c_synchronized_long task_done;
    long task_id, destination_file_index;
    s_cache_files_windows_cached_map m_cached_maps[2];
} g_cache_files_windows_pending_load;
struct { struct { int *handler; } entries[1]; } g_game_state_procs;
static int g_cache_files_pending_load_listener;
static bool g_cache_files_windows_stopping, CACHE_FILES_OVERRIDE, offline;
static bool CACHE_FILES_ENABLED = true, g_utility_drive_mounted = true;
static int opens, deletes, checks, waits;
static bool valid = true, reject_read;
static unsigned long source_size = 4096;

bool port_config_modded_maps() { return offline; }
void cache_file_mod_log(const char *, const char *) {}
void cache_file_header_to_host(s_cache_file_header *) {}
bool cache_file_header_verify(const s_cache_file_header *, const char *, bool) { ++checks; return valid; }
long async_read_position(void *, char *, long size, int, int, int, c_synchronized_long *bytes, c_synchronized_long *)
{
    if (reject_read) return -1;
    bytes->set(size);
    return 0;
}
long async_get_file_size(s_file_handle, unsigned long *size, int, int, c_synchronized_long *)
{
    *size = source_size;
    return 0;
}
void async_block_until_done(c_synchronized_long *, int, int, int, int, int) { ++waits; }
void XFlushUtilityDrive() {}
void SetLastError(int) {}
int DeleteFileA(const char *) { ++deletes; return 1; }
#define csnzprintf std::snprintf
void cached_map_file_get_path(e_map_file_index, char *, unsigned int) {}
unsigned long cached_map_file_get_size(e_map_file_index) { return 1; }
const char *cached_map_file_get_directory(e_map_file_index) { return "cache0:"; }
bool cached_map_file_open(s_xenon_game_state_file *, const char *)
{
    std::fputs("Tried to open a numbered Xbox map slot\n", stderr);
    std::exit(1);
}
bool async_allocate_file_space(const char *, void *, unsigned long, __int64 *) { std::exit(1); }
void game_state_xenon_write_file(long, int, int, unsigned char *, c_synchronized_long *) { std::exit(1); }
s_file_handle cache_files_windows_handle_from_slot(void *slot) { return {slot}; }
void cache_files_windows_header_construct(s_cache_file_header *) {}
bool cache_files_windows_read_header(const char *, s_cache_file_header *) { std::exit(1); }
int CompareFileTime(const FILETIME *, const FILETIME *) { return 0; }
s_xenon_game_state_file *cached_map_file_get_for_level(long i) { return &xenon_game_state_globals.files[i]; }
void cached_map_file_close(long i) { CHECK(i >= 3 && i < 15); }
struct s_failed_map { int failure_count; };
s_failed_map *find_failed_map(const char *) { return nullptr; }
long cache_files_windows_get_map_status(const char *) { return 0; }
long cached_map_files_find_free_map(long, short) { return 6; }
void cache_files_windows_update_map_copy() { std::exit(1); }
void cache_file_map_has_failed(const char *, long) { std::exit(1); }
bool cache_files_windows_is_external_map_path(const char *) { return false; }
void content_catalogue_make_ready_for_path(const char *, bool) {}
long game_state_xenon_find_file_by_path(const char *) { return NONE; }
void cached_map_files_delete(e_map_file_index, e_map_file_index);
void cache_files_windows_update_language() { cached_map_files_delete(_map_file_index_mainmenu, k_number_of_map_files); }
void cache_files_windows_update_build_number() {}
bool game_state_read_from_file(long);
bool game_state_xenon_open_file(long i, const char *path)
{
    CHECK(i >= 0 && i < 15);
    ++opens;
    auto &header = xenon_game_state_globals.files[i].header;
    std::snprintf(header.source_path, sizeof(header.source_path), "%s", path);
    header.file_size = 4096;
    return game_state_read_from_file(i);
}

#include "map_sources.inl"

int main()
{
    for (int mode = 0; mode < 2; ++mode) {
        offline = mode != 0;
        CACHE_FILES_OVERRIDE = false;
        g_cache_files_windows_stopping = true;
        opens = deletes = checks = 0;
        cache_files_windows_initialize();
        CHECK(!g_cache_files_windows_stopping && deletes == 0);
        CHECK(opens == 3 && checks == 3);
        auto &state = xenon_game_state_globals;
        CHECK(!std::strcmp(state.files[0].header.source_path, "levels\\ui\\mainmenu\\mainmenu"));
        CHECK(!std::strcmp(state.files[1].header.source_path, "levels\\shared\\shared\\shared"));
        CHECK(!std::strcmp(state.files[2].header.source_path, "levels\\shared\\shared\\campaign"));
        CHECK(cache_file_get_max_file_size(1) == (offline ? 0x7fffffffUL : 0x9600000UL));
        state.active_file_index = 3;
        state.pending_file_index = 4;
        s_cache_file_header header;
        CHECK(cache_files_windows_set_active_map("maps/test.map", &header));
        CHECK(state.active_file_index == 5 && !std::strcmp(header.source_path, "maps/test.map"));
        CHECK(opens == 4 && checks == 4);

        auto &request = g_cache_files_windows_pending_load.m_cached_maps[1];
        std::snprintf(request.name.m_string, sizeof(request.name.m_string), "maps/next.map");
        request.level = 1;
        cache_files_windows_idle();
        CHECK(!request.name.m_string[0] && state.cached_map_file_index == 6);
        CHECK(!std::strcmp(state.files[6].header.source_path, "maps/next.map"));
        CHECK(opens == 5 && checks == 5);

        // A truncated file must fail before validation, even with no mods enabled.
        source_size = 4095;
        CHECK(!game_state_read_from_file(5) && checks == 5);
        source_size = 4096;
        valid = false;
        CHECK(!game_state_read_from_file(5) && checks == 6);
        valid = true;
        reject_read = true;
        waits = 0;
        CHECK(!game_state_read_from_file(5) && !waits);
        reject_read = false;
    }
}
