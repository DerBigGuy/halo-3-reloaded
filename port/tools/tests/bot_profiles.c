// Offline CPU test. Compile with the native host compiler on Linux and Windows.
#include "../../sdk/online/bot_profiles.c"

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)

PORT_MS_ABI int port_live_enabled(void) { return 1; }
PORT_MS_ABI int port_live_signed_in(void) { return 1; }
unsigned long long lan_host_microseconds(void) { return 1; }
PORT_MS_ABI int port_live_post(void (PORT_MS_ABI *run)(const void *), const void *data, unsigned int size)
{
    (void)size;
    run(data);
    return 1;
}

PORT_MS_ABI void port_live_read_stats(const unsigned long long *xuids, unsigned int count,
                                      port_live_stats_view *views, unsigned int view_count)
{
    if (count != 1 || view_count != 3)
        return;
    for (unsigned int v = 0; v < view_count; ++v) {
        port_live_stats_view *view = &views[v];
        view->row_count = 1;
        view->rows[0].xuid = xuids[0];
        view->rows[0].column_count = view->column_count;
        for (unsigned int c = 0; c < view->column_count; ++c) {
            port_live_property *field = &view->columns[c];
            field->id = view->column_ids[c];
            field->type = PORT_LIVE_PROP_INT32;
            field->int_val = 0;
            if (v == 0 && field->id == G_PENALTY)
                field->int_val = -3;
            if (v == 2) {
                switch (field->id) {
                case P_SKILL: field->int_val = 7; break;
                case P_PLAYED: field->int_val = 40; break;
                case P_COMPLETED: field->int_val = 37; break;
                case P_WON: field->int_val = 13; break;
                }
            }
        }
    }
}

int main(void)
{
    long users[] = {-1, -1, 16, -1};
    CHECK(port_bot_host_player(users, 0xffff) == -1);
    users[1] = 2;
    CHECK(port_bot_host_player(users, 0) == -1);
    CHECK(port_bot_host_player(users, 4) == 2);
    CHECK(port_custom_bot_target(15, 16, 0) == 0);
    CHECK(port_custom_bot_target(1, 16, 1) == 1);
    CHECK(port_custom_bot_target(15, 0, 2) == 14);
    CHECK(port_custom_bot_target(15, 8, 2) == 6);
    CHECK(port_custom_bot_target(15, 8, 8) == 0);
    const u64 xuid = 42;
    struct { port_bot_stats stats; unsigned int guard[20]; } result;
    __builtin_memset(&result, 0x5a, sizeof(result));
    CHECK((char *)&result.guard - (char *)&result == 76);
    CHECK(!port_bot_profiles_get(xuid, 99, &result.stats));
    CHECK(!result.stats.global_valid && !result.stats.playlist_won);
    CHECK(result.guard[0] == 0x5a5a5a5a);
    port_bot_profiles_request(&xuid, 1, 99, 0);
    CHECK(port_bot_profiles_get(xuid, 99, &result.stats));
    CHECK(result.stats.global_valid && result.stats.experience_penalty == -3);
    CHECK(result.stats.playlist_valid && result.stats.playlist_skill == 7);
    CHECK(result.stats.playlist_played == 40 && result.stats.playlist_completed == 37 && result.stats.playlist_won == 13);
    CHECK(port_bot_profiles_get(xuid, 0, &result.stats) && !result.stats.playlist_valid);
    for (unsigned int i = 0; i < COUNT(result.guard); ++i)
        CHECK(result.guard[i] == 0x5a5a5a5a);
    return 0;
}
