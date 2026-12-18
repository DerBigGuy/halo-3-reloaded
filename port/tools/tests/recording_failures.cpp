// CPU-only storage and permission failure injection around the production BREC writer.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
#include <string>

struct s_rec_header {
    long map_id, started, first_tick;
    unsigned short chunk;
    unsigned layout, engine, bytes;
};
struct { struct { int written, dropped; } counts; unsigned used, timeline_used; } g_evidence;

enum { PM_RECORD_DROPS, PM_RECORD_COMPLETE, PM_RECORD_OMISSIONS };
static int counters[3], failed_chunk, calls, uploaded, tails, mode;
static bool trainer;
static unsigned epoch;
static std::vector<std::string> written, removed;
#define PD_ADD(metric, value) (counters[metric] += (value))
#define PD_EVENT(...) ((void)0)
#define csnzprintf snprintf
static bool bot_trainer_enabled() { return trainer; }
static bool bot_log_enabled() { return false; }
static void bot_log(const char *) {}
static int bot_telemetry_min_seconds() { return 90; }
static int port_config_bot_telemetry() { return mode; }
static unsigned port_config_bot_telemetry_epoch() { return epoch; }
static void port_write_error(const char *) {}
static void bot_shots_close_all() {}
static unsigned port_storage_data_write(const char *path, const void *, unsigned)
{
    if (calls++ == failed_chunk) return 112;
    written.emplace_back(path);
    return 0;
}
static void port_storage_data_remove(const char *path) { removed.emplace_back(path); }
static void port_live_bot_recording_upload(long, unsigned, unsigned, long, int count, int, int, int flags)
{
    assert(count == int(written.size()));
    uploaded = count;
    tails = flags;
}

#include "writer.inc"

static bool append_optional()
{
    if (g_rec.failed || !g_rec.files || g_rec.files >= 64) return false;
    rec_put("x", 1);
    rec_flush();
    return !g_rec.failed;
}
static bool rec_evidence_flush() { return append_optional(); }
static bool diag_graph_flush() { return append_optional(); }
#include "finish.inc"

static void start(int fault)
{
    g_rec = {};
    g_rec.active = g_rec.can_share = true;
    g_rec.header.map_id = 320;
    g_rec.last_tick = 3600;
    memset(counters, 0, sizeof(counters));
    calls = uploaded = tails = 0;
    failed_chunk = fault;
    written.clear();
    removed.clear();
    mode = 2;
    epoch = 0;
    trainer = false;
}
static void record(int count)
{
    for (int i = 0; i < count; ++i) {
        rec_put("x", 1);
        rec_flush();
    }
    rec_end();
}
int main()
{
    for (int fault = 0; fault < 3; ++fault) {
        start(fault);
        record(3);
        assert(!uploaded && !counters[PM_RECORD_COMPLETE] && counters[PM_RECORD_DROPS] == 1);
        assert(calls == fault + 1 && removed == written);
    }
    for (int fault = 3; fault <= 5; ++fault) {
        start(fault);
        record(3);
        assert(uploaded == fault && tails == (fault == 3 ? 0 : fault == 4 ? 1 : 3));
        assert(counters[PM_RECORD_COMPLETE] == 1 && removed.empty());
    }
    start(-1);
    rec_put("x", 1);
    rec_put("x", BOT_REC_BUFFER);
    record(1);
    assert(!calls && !uploaded && counters[PM_RECORD_DROPS] == 1);
    start(-1);
    record(65);
    assert(!uploaded && calls == 64 && removed == written);
    start(-1);
    epoch = 2; // switched off and on while recording
    record(1);
    assert(!uploaded && removed == written);
    start(-1);
    trainer = true;
    mode = 0;
    record(1);
    assert(!uploaded && removed.empty() && written.size() == 3);
    start(-1);
    g_rec.last_tick = 2699;
    record(1);
    assert(!uploaded && removed == written);
}
