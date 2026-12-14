// CPU-only. cache_ownership.py includes the real cleanup routines against
// small stand-ins for the owners they call. No worker or device is started.
#include <cassert>
#include <cstdio>
#include <cstring>

static constexpr long NONE = -1, k_number_of_map_files = 15;
struct c_synchronized_long {
    long value;
    explicit c_synchronized_long(long v) : value(v) {}
    long peek() const { return value; }
    void set(long v) { value = v; }
};
struct s_xenon_game_state_file {
    long header, io_file_index;
    void *file_handle, *overlapped_handle;
};
static struct {
    s_xenon_game_state_file files[k_number_of_map_files];
    long active_file_index, pending_file_index, cached_map_file_index, cached_map_level;
} xenon_game_state_globals;
static auto &file = xenon_game_state_globals.files[4];
static int handles[4], closed[4], drained;
static bool reenter;
extern "C" void cached_map_file_close(long index);
static struct {
    void close_file(long slot) {
        assert(slot == 7 + drained && file.io_file_index == NONE && file.header == 0);
        ++drained;
    }
} g_asynchronous_io_arena;
static constexpr int _async_category_none = 0, _async_priority_blocking_below_sound = 1;
static constexpr int simple_yield_function = 0;
static void cache_files_windows_async_close_file(void *h, int, int, c_synchronized_long *done)
{
    assert(!done->peek());
    ++closed[static_cast<int *>(h) - handles];
    done->set(1);
}
static void async_block_until_done(c_synchronized_long *done, int, int, int, int, int)
{
    assert(done->peek());
    if (reenter) {
        reenter = false;
        cached_map_file_close(4);
        file = {99, 8, handles + 2, handles + 3};
    }
}
static void asynchronous_io_arena_dispose() { assert(drained == 2); }
static void port_resource_dispose_page_history() { assert(closed[3] == 1); }

struct s_game_globals { struct { long index; } rasterizer_globals_ref; };
struct s_cache_file_tags_header {
    long instance_count, global_tag_count;
    long *global_tags;
    struct { void *definition; } instances[3];
};
static struct {
    bool tags_loaded;
    s_cache_file_tags_header *tags_header;
    void *tag_cache_base_address;
    long header;
} g_cache_file_globals;
static void *global_tag_instances, *global_scenario, *global_game_globals;
static long global_scenario_index, global_scenario_game_globals_index;
struct s_exposed_variable {
    void *data;
    long identifier;
    static s_exposed_variable *get_global_array() { static s_exposed_variable a[2]; return a; }
};
static s_exposed_variable *g_exposed_variable_list;
static auto tag_header_get_instances(const s_cache_file_tags_header *p) { return p->instances; }
static long cache_file_get_global_tag_index(unsigned group)
{
    return g_cache_file_globals.tags_header->global_tags[group == 'matg'];
}
static int releases, interops, waits;
static void cache_file_block_until_not_busy() { ++waits; }
static void cache_file_reset_security_globals() {}
static void cache_files_dispose_all_tags(s_cache_file_tags_header *p)
{
    assert(waits == 1 && p == g_cache_file_globals.tags_header && releases == 1);
    ++interops;
}
static void check_unpublished()
{
    assert(!global_tag_instances && !global_scenario && !global_game_globals);
    assert(global_scenario_index == NONE && global_scenario_game_globals_index == NONE);
    assert(!g_exposed_variable_list && !s_exposed_variable::get_global_array()[1].data);
    assert(!g_cache_file_globals.tag_cache_base_address && !g_cache_file_globals.tags_header);
}
static void release_owner(const void *owner)
{
    check_unpublished();
    if (owner) ++releases;
}
#define port_cache_release_tags release_owner

struct c_shell_font_cache_scope_lock { c_shell_font_cache_scope_lock() {} };
static struct { bool initialized; } g_font_globals;
static struct { c_synchronized_long active; } g_font_cache_channels = {c_synchronized_long(1)};
static int stage;
static void font_cache_reset_channels() { assert(!g_font_cache_channels.active.peek() && ++stage == 1); }
static void font_cache_close_file() { assert(++stage == 2); }
static void font_cache_delete() { assert(++stage == 3); }
static int g_sound_initialization_count = 2, g_sound_manager_globals, g_sound_channels;
static struct { bool valid; } *g_sound_data;
static struct { int lruv, sounds; } g_sound_cache_globals = {1, 1};
static void sound_manager_platform_sound_dispose() { assert(++stage == 4 && g_sound_cache_globals.sounds); }
static void sound_manager_sound_cache_delete() { assert(++stage == 5); }
static void sound_manager_sound_effect_manager_dispose() {}
static void sound_manager_looping_sound_dispose() {}
static void sound_manager_sound_playback_controllers_dispose() {}

static struct { bool stop; void set(int n) { stop = n != 0; } } g_thread_should_exit[6];
static struct { struct { void *handle; } events[6]; } g_synch_globals;
static int exit_step;
static void main_render_purge_pending_messages_inline() { assert(++exit_step == 1); }
static void rasterizer_main_wake_render_thread() { assert(g_thread_should_exit[2].stop && ++exit_step == 2); }
static void wait_for_thread_to_exit(int id, unsigned timeout)
{
    assert(timeout == 0xffffffff && g_thread_should_exit[id].stop);
    assert(++exit_step == (id == 2 ? 3 : 6));
}
static void cache_files_windows_stop_copying() { assert(++exit_step == 4); }
static void SetEvent(void *event)
{
    assert(event == handles && g_thread_should_exit[5].stop && ++exit_step == 5);
}
static void main_game_unload_and_prepare_for_next_game(void *) { assert(drained == 1 && ++exit_step == 7); }
static void main_physical_memory_resize_region_dispose() { assert(drained == 2 && ++exit_step == 8); }
static void main_game_dispose() { assert(++exit_step == 9); }
static void main_loading_dispose() { assert(++exit_step == 10); }

static int attempts, succeed_at, halts;
struct c_cache_file_tag_resource_runtime_manager {};
static struct { c_cache_file_tag_resource_runtime_manager *manager; } g_geometry_globals;
struct c_tag_resource_error_receiver {
    bool finished = false;
    bool succeeded() const { return finished && attempts == succeed_at; }
};
static void scenario_commit_resources(c_cache_file_tag_resource_runtime_manager *, bool,
                                      c_tag_resource_error_receiver *) { ++attempts; }
static void main_halt_and_display_errors() { ++halts; }

#include "cleanup.inl"

void check_teardown()
{
    long tags[] = {0, 0x12340001};
    s_game_globals game = {{2}};
    s_cache_file_tags_header header = {3, 2, tags, {{&game}, {&game}, {&game}}};
    g_cache_file_globals = {true, &header, &game, 37};
    assert(cache_files_has_scenario_globals(&header));
    header.global_tags = nullptr;
    assert(!cache_files_has_scenario_globals(&header));
    header.global_tags = tags;
    tags[0] = -1;
    assert(!cache_files_has_scenario_globals(&header));
    tags[0] = 0;
    game.rasterizer_globals_ref.index = 3;
    assert(!cache_files_has_scenario_globals(&header));
    game.rasterizer_globals_ref.index = 2;
    header.instances[1].definition = nullptr;
    assert(!cache_files_has_scenario_globals(&header));
    cache_files_release_tag_storage(); // Failed before publication.
    assert(releases == 1 && !interops);
    header.instances[1].definition = &game;
    g_cache_file_globals = {true, &header, &game, 37};
    global_tag_instances = global_scenario = global_game_globals = &game;
    g_exposed_variable_list = s_exposed_variable::get_global_array();
    g_exposed_variable_list[1] = {&game, 1};
    xenon_game_state_globals.active_file_index = 4;
    scenario_tags_unload();
    scenario_tags_unload();
    assert(releases == 2 && interops == 1 && waits == 1 && !g_cache_file_globals.header);

    file = {42, 7, handles, handles + 1};
    reenter = true;
    cached_map_file_close(4);
    assert(file.header == 99 && file.io_file_index == 8 && drained == 1);
    g_synch_globals.events[5].handle = handles;
    main_loop_exit();
    assert(exit_step == 10);
    cache_files_windows_dispose_files();
    for (int count : closed) assert(count == 1);
    assert(file.io_file_index == NONE && !file.header);

    shell_dispose_font_cache();
    assert(!stage);
    g_font_globals.initialized = true;
    shell_dispose_font_cache();
    sound_dispose();
    assert(stage == 3);
    sound_dispose();
    assert(stage == 5 && !g_sound_cache_globals.lruv && !g_sound_cache_globals.sounds);
    assert(!scenario_try_commit_zone_resources(true) && attempts == 3 && !halts);
    attempts = 0;
    succeed_at = 3;
    assert(scenario_try_commit_zone_resources(true) && attempts == 3 && !halts);
    attempts = succeed_at = 0;
    assert(!scenario_commit_zone_resources(0) && attempts == 3 && halts == 1);
    attempts = 0;
    assert(!scenario_commit_zone_resources(1) && attempts == 3 && halts == 2);
    puts("Tag and zone rollback, repeated unload, nested close and shutdown order passed");
}
