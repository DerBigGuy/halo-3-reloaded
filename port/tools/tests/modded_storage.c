// Synthetic filesystem. No game or disc files are opened.
// Build with clang -Wall -Wextra -Werror modded_storage.c
#define getenv test_environment
#include "../../sdk/kernel/storage.c"

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)
static int offline, visits, dirs;
static int unexpected_writes;

unsigned long port_host_write_file_atomic(const char *p, const void *data, unsigned long n)
{
    (void)p; (void)data; (void)n;
    return ++unexpected_writes;
}
unsigned long port_host_write_file_durable(const char *p, const void *data, unsigned long n)
{
    return port_host_write_file_atomic(p, data, n);
}
unsigned long port_host_rename_file(const char *a, const char *b) { (void)a; (void)b; return ++unexpected_writes; }
unsigned long port_host_remove_file(const char *p) { (void)p; return ++unexpected_writes; }
unsigned long port_host_lock_file(const char *p) { (void)p; return ++unexpected_writes; }
unsigned long port_host_empty_directory(const char *p) { (void)p; return ++unexpected_writes; }

static int same_path(const char *a, const char *b)
{
    while (*a && *b && (*a == *b || (*a == '\\' && *b == '/'))) { ++a; ++b; }
    return !*a && !*b;
}

char *test_environment(const char *key)
{
    if (same_path(key, "HALO3_DATA")) return "data";
    if (same_path(key, "HALO3_DISC")) return "disc";
    return 0;
}
int PORT_MS_ABI port_config_modded_maps(void) { return offline; }
void PORT_MS_ABI port_write_error(const char *s) { (void)s; }
int port_host_directory_exists(const char *path) { return same_path(path, "disc") || same_path(path, "disc/maps"); }
int port_host_executable_directory(char *p, unsigned long n) { (void)p; (void)n; return 0; }
int port_host_user_data_directory(char *p, unsigned long n) { (void)p; (void)n; return 0; }
void port_host_match_case(char *p, unsigned long n) { (void)p; (void)n; }
unsigned long port_host_make_directories(const char *path)
{
    ++dirs;
    return !same_path(path, "data/mods/maps/info") && !same_path(path, "data") && !same_path(path, "data/bot_logs");
}
unsigned long port_host_open_read(const char *path, void **f, unsigned long long *size)
{
    *f = 0;
    *size = 0x5000;
    return !same_path(path, "data/mods/maps/example.map");
}
unsigned long port_host_close(void *f, int flush) { (void)f; (void)flush; return 0; }
unsigned long port_host_list_directory(const char *p, int (*visit)(void *, const char *, int), void *ctx)
{
    if (!same_path(p, "data/mods/maps/info")) return 1;
    visit(ctx, "example.mapinfo", 0);
    visit(ctx, "pack.campaign", 0);
    visit(ctx, "other.mapinfo", 1);
    visit(ctx, "junk.map", 0);
    visit(ctx, "bad.mapinfo", 0);
    return 0;
}
unsigned long port_host_read_file(const char *p, void *b, unsigned long cap, unsigned int *n)
{
    (void)b; (void)cap;
    *n = 20;
    return !same_path(p, "data/mods/maps/info/example.mapinfo") &&
        !same_path(p, "data/mods/maps/info/pack.campaign");
}
static void PORT_MS_ABI record(const char *name, const unsigned char *data, unsigned int n, int campaign)
{
    (void)data;
    if (n == 20 && same_path(name, campaign ? "pack.campaign" : "example.mapinfo"))
        ++visits;
}
int main(void)
{
    char path[PORT_STORAGE_PATH];
    unsigned long error;
    const char *map = "d:\\maps\\example.map";
    CHECK(port_storage_path(map, PORT_STORAGE_READ, path, &error) && same_path(path, "disc/maps/example.map"));
    CHECK(!port_mod_map_is_overlay(map) && !port_mod_map_exists("example"));
    port_mod_enumerate_info(record);
    CHECK(!visits && !dirs);
    offline = 1;
    CHECK(port_storage_path(map, PORT_STORAGE_READ, path, &error) && same_path(path, "data/mods/maps/example.map"));
    CHECK(port_mod_map_is_overlay(map) && port_mod_map_exists("example"));
    CHECK(!port_mod_map_is_overlay("dlc:\\maps\\example.map"));
    CHECK(!port_mod_map_is_overlay("d:\\maps\\info\\example.map"));
    CHECK(!port_storage_path(map, PORT_STORAGE_WRITE, path, &error));
    CHECK(!port_storage_path("d:\\maps\\..\\example.map", PORT_STORAGE_READ, path, &error));
    CHECK(port_storage_path("d:\\maps\\stock.map", PORT_STORAGE_READ, path, &error) && same_path(path, "disc/maps/stock.map"));
    CHECK(port_storage_path("d:\\maps\\info\\example.mapinfo", PORT_STORAGE_READ, path, &error) &&
        same_path(path, "disc/maps/info/example.mapinfo"));
    port_mod_enumerate_info(record);
    CHECK(visits == 2 && dirs == 1 && !unexpected_writes);

    // mp_bots.cpp calls this host function with the game's calling convention.
    // Keep the call indirect so the test also exercises the boundary at -O2.
    int (PORT_MS_ABI *volatile game_path)(const char *, char *) = port_storage_data_file;
    CHECK(game_path("bot_logs.on", path) && same_path(path, "data/bot_logs.on"));
    CHECK(game_path("bot_logs/play_0001.log", path) && same_path(path, "data/bot_logs/play_0001.log"));
    CHECK(!game_path("", path) && !game_path(0, path));
    CHECK(dirs == 4 && !unexpected_writes);
    return 0;
}
