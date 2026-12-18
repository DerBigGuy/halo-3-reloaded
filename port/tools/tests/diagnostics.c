// CPU-only fixture for the real mapping, capture policy and bounded retry logic.
// The harness runs in a new temporary directory. No network, launcher or real crash.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define PORT_GAME_DIAGNOSTICS 1
#include "../../sdk/runtime/diagnostics.c"

static int consent;
int port_host_random(void *p, unsigned long size) { memset(p, 11, size); return 0; }
int PORT_MS_ABI port_config_resolution(unsigned *w, unsigned *h) { *w = 1920; *h = 1080; return 1; }
int port_config_window_mode(void) { return 1; }
unsigned long port_config_fps_cap(void) { return 120; }
int port_config_vsync(void) { return -1; }
static unsigned long long clock_us = 9876543210ull;
unsigned long long lan_host_microseconds(void) { return clock_us; }
int PORT_MS_ABI port_config_diagnostics(void) { return consent; }
const char *PORT_MS_ABI port_config_release_version(void) { return "v1.0.0-beta.11"; }
unsigned long port_host_lock_file(const char *p) { (void)p; return 0; }
int port_host_entry_kind(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return PORT_HOST_MISSING;
    fclose(f);
    return PORT_HOST_FILE;
}
int PORT_MS_ABI port_storage_data_file(const char *name, char path[PORT_STORAGE_PATH])
{
    assert(strlen(name) < PORT_STORAGE_PATH);
    strcpy(path, name);
    return 1;
}
unsigned PORT_MS_ABI port_storage_data_read(const char *name, void *data, unsigned capacity, unsigned *size)
{
    FILE *f = fopen(name, "rb");
    if (!f) return 2;
    *size = (unsigned)fread(data, 1, capacity, f);
    fclose(f);
    return 0;
}
unsigned PORT_MS_ABI port_storage_data_write(const char *name, const void *data, unsigned size)
{
    FILE *f = fopen(name, "wb");
    assert(f && fwrite(data, 1, size, f) == size);
    return (unsigned)fclose(f);
}
static int locked;
unsigned PORT_MS_ABI port_storage_data_remove(const char *name)
{
    if (locked && !strcmp(name, k_queue[0])) return 32;
    return (unsigned)remove(name);
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    consent = atoi(argv[1]);
    locked = !strcmp(argv[2], "locked-revoke") || !strcmp(argv[2], "locked-enable");
    port_diag_boot();
    if (!strcmp(argv[2], "locked-enable")) {
        assert(!port_diag_enabled() && port_host_entry_kind(k_queue[0]) == PORT_HOST_FILE);
        return 0;
    }
    if (!consent) {
        assert(!port_diag_enabled());
        return 0;
    }
    assert(port_diag_enabled());
    assert(g_page->header[DH_MAJOR] == 1 && g_page->header[DH_BETA] == 11);
    pd_page report;
    int slot = -1;
    if (!strcmp(argv[2], "locked-revoke")) {
        assert(port_host_entry_kind(k_queue[0]) == PORT_HOST_FILE);
        port_diag_revoke();
        assert(!port_diag_enabled() && port_host_entry_kind(k_queue[0]) == PORT_HOST_FILE);
        return 0;
    }
    if (!strcmp(argv[2], "enabled-clean")) {
        assert(!port_diag_prepare(&report, 5, &slot));
        assert(port_host_entry_kind(k_queue[0]) == PORT_HOST_MISSING);
        return 0;
    }
    if (!strcmp(argv[2], "matrix")) {
        for (int i = 1; i < PD_COUNT; ++i) {
            clock_us += 2100000;
            port_diag_event(i, i * 113, -i, i * 7, -i * 29);
        }
        // Force a genuine history suffix through the production gzip and HTTP path.
        for (int i = 0; i < 950; ++i) PD_EVENT(PD_MAIN, i, 0, 0, 0);
        port_diag_tick(101, 2, 380);
        unsigned key[2] = {0};
        assert(port_diag_recording(key, consent == 2, 1));
        PD_EVENT(PD_CAPTURE, 1, 380, 1, 1);
        PD_EVENT(PD_ROUTE, 4, 1, 3, 3);
        for (int i = 0; i < PM_COUNT; ++i) g_page->metric[i] = 0;
        for (int i = 0; i < PM_COUNT; ++i) {
            PD_ADD(i, i + 11);
            PD_MAX(i, i + 10);
        }
        assert(g_page->header[DH_VERSION_CODES] == PD_COUNT - 1);
        assert(g_page->header[DH_VERSION_METRICS] == PM_COUNT);
        assert(port_diag_prepare(&report, 240000, &slot) == (consent == 2));
        if (consent == 2) {
            assert(slot == -1);
            assert(!port_storage_data_write("shared.h3d", &report, sizeof(report)));
        }
        return 0;
    }
    if (!strcmp(argv[2], "timers")) {
        clock_us = (3ull << 32) - 16667;
        port_diag_tick(1800, 2, 310);
        port_diag_present();
        clock_us += 16667; // low word is exactly zero
        port_diag_present();
        port_diag_input(0);
        clock_us += 4011;
        port_diag_input(1);
        clock_us += 33334 - 4011;
        port_diag_present();
        assert(g_page->latest[PD_INPUT_TIME].a == 33334 - 4011 && g_page->latest[PD_INPUT_TIME].b == 4011);
        const unsigned gaps[] = {50000,100000,250000,250001};
        for (unsigned i = 0; i < 4; ++i) {
            clock_us += gaps[i];
            port_diag_present();
        }
        port_diag_input(0);
        port_diag_input(1);
        clock_us += (1ull << 32) + 1024; // synthetic suspend, never wait for wall time
        port_diag_present();
        assert(g_page->metric[PM_FRAME_WORST_US] == 0x7fffffffu);
        assert(g_page->metric[PM_INPUT_PRESENT_MAX_US] == 33334 - 4011);
        assert(g_page->metric[PM_FRAME_16] == 1 && g_page->metric[PM_FRAME_33] == 1);
        assert(g_page->metric[PM_FRAME_50] == 1 && g_page->metric[PM_FRAME_100] == 1);
        assert(g_page->metric[PM_FRAME_250] == 1 && g_page->metric[PM_FRAME_OVER250] == 2);
        assert(g_page->metric[PM_PRESENT] == 8 && g_page->metric[PM_FRAME_GAPS] == 4);
        assert(g_page->latest[PD_FRAME].a == 0x7fffffff);
        return 0;
    }
    if (!strcmp(argv[2], "publication")) {
        static pd_store packet;
        clock_us += 40000000;
        for (int i = 0; i < 760; ++i) PD_EVENT(PD_MAIN, i, 0, 0, 0);
        const unsigned pending = g_page->header[DH_NEXT] - 3;
        pd_event *writer = &g_page->events[(pending - 1) % PD_CAPACITY];
        assert(writer->sequence == pending);
        writer->sequence = 0; // a reservation still being filled by another thread
        assert(port_diag_prepare(&packet.page, 40000, &slot) && slot < 0);
        port_diag_history(&packet.page, slot, packet.history);
        port_diag_result(slot, 200);
        assert(g_page->header[DH_LAST_ACK] == pending - 1);
        writer->sequence = pending;
        for (int i = 0; i < 800; ++i) PD_EVENT(PD_MAIN, i, 0, 0, 0);
        assert(port_diag_prepare(&packet.page, 105000, &slot) && slot < 0);
        // The missing row is now historical. A second history row is being recycled.
        pd_event *older = &g_store->history[(pending + 3) % PD_HISTORY];
        assert(older->sequence == pending + 4);
        older->sequence = 0;
        assert(port_diag_history(&packet.page, slot, packet.history) > 5);
        assert(packet.history[0].sequence == pending && packet.history[4].sequence == pending + 5);
        port_diag_result(slot, 200);
        assert(g_page->header[DH_LAST_ACK] == pending + 3);
        older->sequence = pending + 4;
        assert(port_diag_prepare(&packet.page, 170000, &slot) && slot < 0);
        assert(port_diag_history(&packet.page, slot, packet.history) > 0);
        assert(packet.history[0].sequence == pending + 4);
        port_diag_result(slot, 200);
        assert(g_page->header[DH_LAST_ACK] == packet.page.header[DH_NEXT]);
        return 0;
    }
    if (!strcmp(argv[2], "history")) {
        static pd_store outgoing;
        clock_us += 40000000;
        for (unsigned i = 0; i < 1500; ++i) PD_EVENT(PD_MAIN, i, 0, 0, 0);
        assert(port_diag_prepare(&outgoing.page, 40000, &slot) && slot < 0);
        unsigned n = port_diag_history(&outgoing.page, slot, outgoing.history);
        assert(n + PD_CAPACITY == outgoing.page.header[DH_NEXT]);
        for (unsigned i = 0; i < n; ++i) assert(outgoing.history[i].sequence == i + 1);
        unsigned first_end = outgoing.page.header[DH_NEXT];
        port_diag_result(slot, 503);
        assert(port_diag_prepare(&outgoing.page, 41000, &slot));
        assert(port_diag_history(&outgoing.page, slot, outgoing.history) >= n);
        assert(outgoing.history[0].sequence == 1);
        port_diag_result(slot, 200);
        unsigned ack = g_page->header[DH_LAST_ACK];
        assert(ack >= first_end);
        for (unsigned i = 0; i < 900; ++i) PD_EVENT(PD_MAIN, i, 0, 0, 0);
        assert(port_diag_prepare(&outgoing.page, 43000, &slot));
        n = port_diag_history(&outgoing.page, slot, outgoing.history);
        assert(n > 0 && outgoing.history[0].sequence == ack + 1);
        assert(n + ack + PD_CAPACITY == outgoing.page.header[DH_NEXT]);
        // Reach both sides of the bounded wrap without clock or memory pressure.
        for (unsigned i = 0; i < PD_CAPACITY + PD_HISTORY + 4; ++i) PD_EVENT(PD_MAIN, i, 0, 0, 0);
        assert(port_diag_prepare(&outgoing.page, 44000, &slot));
        n = port_diag_history(&outgoing.page, slot, outgoing.history);
        assert(n == PD_HISTORY && outgoing.history[n-1].sequence == outgoing.page.header[DH_NEXT] - PD_CAPACITY);
        for (unsigned i = 1; i < n; ++i) assert(outgoing.history[i].sequence == outgoing.history[i-1].sequence + 1);
        return 0;
    }
    if (!strcmp(argv[2], "fairness")) {
        assert(!port_storage_data_write(k_queue[0], g_store, sizeof(*g_store)));
        assert(!port_storage_data_write(k_queue[1], g_store, sizeof(*g_store)));
        assert(!port_storage_data_write(k_queue[2], g_store, sizeof(*g_store)));
        clock_us += 35000000;
        assert(port_diag_prepare(&report, 35000, &slot) && slot == 0);
        port_diag_result(slot, 400);
        assert(port_diag_prepare(&report, 100000, &slot) && slot == -1);
        port_diag_result(slot, 200);
        assert(port_diag_prepare(&report, 165000, &slot) && slot == 1);
        port_diag_result(slot, 503);
        assert(port_diag_prepare(&report, 230000, &slot) && slot == 2);
        port_diag_result(slot, 200);
        assert(port_diag_prepare(&report, 295000, &slot) && slot == 1);
        port_diag_result(slot, 200);
        assert(!port_diag_prepare(&report, 360000, &slot));
        assert(port_host_entry_kind(k_queue[0]) == PORT_HOST_FILE);
        assert(port_host_entry_kind(k_queue[1]) == PORT_HOST_MISSING);
        assert(port_host_entry_kind(k_queue[2]) == PORT_HOST_MISSING);
        assert(g_page->header[DH_PENDING_CORRUPT] == 1);
        return 0;
    }
    if (!strcmp(argv[2], "overlap")) {
        port_diag_tick(10, 2, 320);
        const int human = (1 << 24) | (410 << 8) | 32 | 1;
        const int second = (1 << 24) | (411 << 8) | 1;
        int bot = (1 << 24) | (410 << 8) | 16 | 5;
        PD_EVENT(PD_WEAPON, bot, 11, 1, 10);
        PD_EVENT(PD_WEAPON, human, 11, 5, 7);
        PD_EVENT(PD_WEAPON, second, 11, 5, 14);
        PD_EVENT(PD_DAMAGE, bot, 1, 11, 0);
        PD_EVENT(PD_DAMAGE, second, 5, 11, 1);
        PD_EVENT(PD_RESOLUTION, bot, 11, 7, 1);
        PD_EVENT(PD_RESOLUTION, second, 11, 35, 5);
        PD_EVENT(PD_RESOLUTION, human, 11, 32, -1);
        PD_EVENT(PD_MOVEMENT, 1, 100, 1, 1);
        PD_EVENT(PD_MOVEMENT, 2, 100, 2, 0);
        for (int i = 0; i < 30; ++i) {
            PD_EVENT(PD_VOLUME, 1, 1, 0, 0);
            PD_EVENT(PD_VOLUME, 1, 1, 1, 0);
        }
        PD_EVENT(PD_VOLUME, 1, 0, 0, 0);
        PD_EVENT(PD_VOLUME, 1, 1, 0, 0);
        assert(g_page->observed[PD_VOLUME] == 62);
        port_diag_finish(0, 1);
        return 0;
    }
    if (!strcmp(argv[2], "journey")) {
        // Numeric examples from an invented launch, not a game or a fault injection.
        PD_EVENT(PD_MAIN, 0, 0, 0, 0);
        PD_EVENT(PD_UI, 1, 12345, 4, 1);
        PD_EVENT(PD_SETTINGS, 3, 0, 0, 0);
        PD_EVENT(PD_RENDERER, 1, 1920, 1080, 100);
        PD_EVENT(PD_GPU, 4098, 2020, 41, 1);
        PD_EVENT(PD_AUDIO, 0, 1, 2, 2);
        PD_EVENT(PD_SESSION, 1, 200, 0, 1);
        port_diag_tick(13, 3, -1);
        port_diag_present();
        clock_us += 349149;
        port_diag_present();
        assert(g_page->header[DH_CLIP_LEVEL] == 1);
        PD_EVENT(PD_MAP, 320, 2, 1, 30);
        port_diag_game(1234, 320, 1);
        port_diag_tick(1, 2, 320);
        clock_us += 634257;
        port_diag_present();
        PD_EVENT(PD_SPAWN, 0, 1, 0, 0);
        PD_EVENT(PD_MODE, 2, 0, 1, 0);
        PD_EVENT(PD_OBJECTIVE, 1, 0, 1, 0);
        port_diag_tick(53, 2, 320);
        PD_EVENT(PD_BOT, 0, 2, 3, 5);
        PD_EVENT(PD_COMBAT, 0, 4, 1, 0);
        PD_EVENT(PD_TEAM, 0, 3, 1, 1);
        PD_EVENT(PD_TEMPER, 0, 42, 71, 83);
        PD_EVENT(PD_CHOICE, 0, 1, 1, 1);
        PD_EVENT(PD_BOT_VIEW, 0, 1, 1, 2);
        PD_EVENT(PD_CANDIDATE, 5 << 16, 440, -30, 410);
        PD_EVENT(PD_CANDIDATE, (3 << 16) | (1 << 8), 430, 20, 470);
        PD_EVENT(PD_TRAVERSAL, 1, 0, 82, 102);
        PD_EVENT(PD_LOCAL_MOTION, 0, 40, -55, 60);
        PD_EVENT(PD_SPEED, 0, 70, 100, -145);
        PD_EVENT(PD_CONTROL, 0, 1000, -80, 0x10001);
        PD_EVENT(PD_TRAIT, 0, 1000, 1000, -1);
        PD_EVENT(PD_INPUT_TIME, 3000, 201, 3, 0);
        PD_EVENT(PD_CONTACT, 1, 0, 0, 1000);
        PD_EVENT(PD_SURFACE, 1, 500, 1, 0);
        PD_EVENT(PD_PEER, 2, 120, 7, 75);
        clock_us += 1333333;
        port_diag_tick(93, 2, 320);
        PD_EVENT(PD_TRAVERSAL, 2, 0, 4, 40);
        PD_EVENT(PD_TRIGGER, 11, 0, 1, 0);
        const int aimed = (1 << 24) | (9 << 8) | 32;
        PD_EVENT(PD_WEAPON, aimed, 11, 1, 9);
        PD_EVENT(PD_PROJECTILE, 11, 0, 1, 9);
        PD_EVENT(PD_RESOLUTION, aimed, 11, 32, -1);
        clock_us += 250000;
        port_diag_tick(101, 2, 320);
        PD_EVENT(PD_WEAPON, 0, 11, 1, 9);
        PD_EVENT(PD_DAMAGE, 0, 1, 11, 1);
        PD_EVENT(PD_RESOLUTION, 0, 11, 33, 1);
        PD_EVENT(PD_VEHICLE, 1, 202, 0, 1);
        PD_EVENT(PD_DRIVE, 202, 4, 0, 0);
        PD_EVENT(PD_WHEEL, 202, 2, 13, 0);
        PD_EVENT(PD_GPU_PASS, 3, 2468, 84, 8123);
        PD_EVENT(PD_AUDIO, 2, 1, 0, 2);
        PD_EVENT(PD_AUDIO, 3, 1, 0, 2);
        PD_EVENT(PD_SCORE, 0, 0, 25, 0);
        PD_EVENT(PD_MATCH, 2, 0, 1, 0);
        PD_EVENT(PD_QUALITY, 456, 0, 2400, 132);
        PD_EVENT(PD_UPLOAD, 2, 1, 503, 5400);
        clock_us += 1250000;
        PD_EVENT(PD_UPLOAD, 2, 2, 200, 5400);
        PD_EVENT(PD_MAP, 10, 1, 2, 30);
        port_diag_game(4321, 10, 2);
        port_diag_tick(60, 1, 10);
        PD_EVENT(PD_MISSION, 10, 0, 2, 3);
        PD_EVENT(PD_CHECKPOINT, 1, 3, 0, 0);
        PD_EVENT(PD_VERIFY, 60, 60, 111, 8);
        PD_EVENT(PD_SAVE, 2, 1, 3072, 4096);
        assert(g_page->header[DH_CLIP_LEVEL] == 4 && g_page->header[DH_CLIP_CODE] == PD_SAVE);
        port_diag_finish(0, 1);
        return 0;
    }
    if (!strcmp(argv[2], "motion") || !strcmp(argv[2], "share-motion")) {
        assert(port_diag_group(0, 175));
        assert(!port_diag_group(0, 175));
        assert(port_diag_group(1, 175) && port_diag_group(2, 500));
        clock_us += 175000;
        assert(port_diag_group(0, 175));
        assert(!port_diag_group(2, 500));
        assert(pd_scaled(0.5f, 1000) == 500 && pd_scaled(1.0e28f, 100) == (-2147483647 - 1));
        unsigned join[2] = {0};
        assert(!port_diag_recording(join, consent == 1, 1));
        assert(!port_diag_recording(join, 0, 0));
        assert(port_diag_recording(join, consent == 2, 1) && join[0] && join[1]);
        port_diag_tick(75, 2, 310);
        port_diag_game(123456789012ull, 310, 2);
        PD_EVENT(PD_CAPTURE, 8, join[0], join[1], 1);
        PD_EVENT(PD_LOCAL_MOTION, 3, 125, 200, -85);
        PD_EVENT(PD_SPEED, 3, 75, 0, -9);
        PD_EVENT(PD_CONTROL, 3, 500, -10, 100);
        PD_EVENT(PD_TRAIT, 3, 1000, 1000, -1);
        PD_EVENT(PD_VERIFY, 60, 75, 111, 8);
        port_diag_input(0);
        clock_us += 4100;
        port_diag_input(1);
        clock_us += 270;
        port_diag_input(0);
        clock_us += 1730;
        port_diag_present();
        assert(g_page->metric[PM_INPUT_PRESENT_MAX_US] == 2000);
        assert(g_page->latest[PD_INPUT_TIME].b == 4100);
        clock_us += 8000;
        port_diag_present();
        clock_us += 330000;
        port_diag_present();
        assert(g_page->header[DH_CLIP_CODE] == PD_FRAME);
        clock_us += 16000000;
        port_diag_watch();
        assert(g_page->latest[PD_THREAD].a == 1);
        port_diag_tick(78, 2, 310);
        assert(g_page->latest[PD_THREAD].a == 2);
        port_diag_finish(0, 1);
        return 0;
    }
    if (!strcmp(argv[2], "incident")) {
        unsigned join[2] = {0};
        assert(!port_diag_recording(join, 0, 1));
        assert(port_diag_recording(join, 1, 0) && join[0] && join[1]);
        port_diag_tick(133, 2, 310);
        for (int i = 0; i < 100; ++i) PD_EVENT(PD_MAIN, i, 0, 0, 0);
        PD_EVENT(PD_ROUTE, 4, 709, 31, 50);
        PD_EVENT(PD_TRAVERSAL, 1, 4, 709, 31);
        PD_EVENT(PD_TRAVERSAL, 3, 4, 2, 3);
        unsigned seq = g_page->header[DH_CLIP_SEQ];
        PD_EVENT(PD_FAILURE, 2, 4, 2, 3);
        for (int i = 0; i < 900; ++i) {
            clock_us += 1000;
            PD_EVENT(PD_MAIN, i, 0, -1, 0);
        }
        assert(g_page->header[DH_CLIP_SEQ] == seq && g_page->incident[PD_PRE].sequence == seq);
        assert(!port_diag_prepare(&report, 900, &slot));
        clock_us += 3100000;
        if (consent == 2) {
            assert(port_diag_prepare(&report, 4000, &slot));
            assert(!port_storage_data_write("early.h3d", &report, sizeof(report)));
            port_diag_result(slot, 503);
            assert(port_diag_prepare(&report, 5000, &slot));
            port_diag_result(slot, 200);
            assert(!port_diag_prepare(&report, 6000, &slot));
            assert(g_page->metric[PM_UPLOAD_RETRIED] == 1);
        }
        PD_EVENT(PD_CHECKSUM, 88, 133, 1200, 1);
        PD_EVENT(PD_VERIFY, 88, 134, 1234, 6);
        assert(g_page->header[DH_CLIP_LEVEL] == 4);
        assert(g_page->header[DH_CLIP_CODE] == PD_CHECKSUM);
        assert(g_page->metric[PM_INCIDENTS_SUPPRESSED] >= 1);
        port_diag_finish(0, 1);
        return 0;
    }
    if (!strcmp(argv[2], "interrupted")) {
        // Mimic abrupt termination in the middle of replacing an incident.
        g_page->header[DH_CAPTURE_EPOCH] = 3;
        g_page->incident[5].sequence = 2;
        return 0;
    }
    if (!strcmp(argv[2], "recovered")) {
        assert(port_diag_prepare(&report, 10, &slot) && slot >= 0);
        assert(report.header[DH_STATE] == PD_STATE_INTERRUPTED && report.header[DH_TORN_CLIP] == 1);
        assert(report.incident[5].sequence == 0);
        assert(g_page->header[DH_PREV_STATE] == PD_STATE_INTERRUPTED);
        port_diag_result(slot, 200);
        port_diag_finish(11, 0);
        return 0;
    }
    if (!strcmp(argv[2], "queue")) {
        port_diag_finish(0, 1);
        return 0;
    }
    if (!strcmp(argv[2], "previous")) {
        assert(port_diag_prepare(&report, 100, &slot) && slot >= 0);
        assert(report.header[DH_STATE] == PD_STATE_FAULT);
        assert(report.header[DH_FAULT] == 123 && report.header[DH_RVA] == 900);
        assert(report.header[DH_FRAMES] == 1000);
        port_diag_result(slot, 503);
        assert(port_diag_prepare(&report, 200, &slot) && slot >= 0);
        port_diag_result(slot, 200);
        assert(!port_diag_prepare(&report, 300, &slot));
    } else if (!strcmp(argv[2], "local")) {
        assert(!port_diag_prepare(&report, 100, &slot));
    } else if (!strcmp(argv[2], "revoke")) {
        unsigned before = g_page->header[DH_NEXT];
        port_diag_revoke();
        assert(!port_diag_enabled() && !port_diag_prepare(&report, 100, &slot));
        PD_EVENT(PD_MAIN, 1, 2, 3, 4);
        assert(g_page->header[DH_NEXT] == before);
        return 0;
    }
    for (int i = 0; i < 2000; ++i) {
        clock_us += 20000;
        PD_EVENT(PD_MAIN, i, 0, 0, 0);
        port_diag_present();
        port_diag_tick(i, 2, 310);
        PD_MAX(PM_PING_MAX, i % 100);
    }
    assert(g_page->header[DH_NEXT] > PD_CAPACITY);
    assert(g_page->metric[PM_PRESENT] == 2000 && g_page->metric[PM_FRAME_33] == 1999);
    assert(g_page->metric[PM_PING_MAX] == 99);
    assert(g_page->events[(g_page->header[DH_NEXT]-1)%PD_CAPACITY].sequence == g_page->header[DH_NEXT]);
    if (consent == 2) {
        assert(port_diag_prepare(&report, 40000, &slot) && slot == -1);
        port_diag_result(slot, 200);
        assert(!port_diag_prepare(&report, 41000, &slot));
        assert(port_diag_prepare(&report, 340001, &slot));
    } else assert(!port_diag_prepare(&report, 40000, &slot));
    if (!strcmp(argv[2], "fault")) {
        port_diag_fault(PD_STATE_FAULT, 123, 900, 1);
        port_diag_stack(1000);
    }
    port_diag_finish(0, 1);
    return 0;
}
