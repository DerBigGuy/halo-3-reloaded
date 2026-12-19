// Fixed-size, process-local recorder. Never retain formatted log strings or follow game pointers.
// The active page remains mapped until process termination. Fault handlers only store integers.
#include "diagnostics.h"
#if defined(PORT_GAME_DIAGNOSTICS)
#include "port_config.h"
#include "port_runtime.h"
#include "../kernel/storage.h"
#include "../kernel/storage_host.h"
#include "../online/lan_host.h"

#ifdef _WIN32
#include "../kernel/win32_host.h"
PORT_HOST_IMPORT(void *, CreateFileA, 28, (const char *, unsigned, unsigned, void *, unsigned, unsigned, void *));
PORT_HOST_IMPORT(void *, CreateFileMappingA, 24, (void *, void *, unsigned, unsigned, unsigned, const char *));
PORT_HOST_IMPORT(void *, MapViewOfFile, 20, (void *, unsigned, unsigned, unsigned, __SIZE_TYPE__));
PORT_HOST_IMPORT(int, CloseHandle, 4, (void *));
PORT_HOST_IMPORT(int, GlobalMemoryStatusEx, 4, (void *));
static pd_page *map_file(const char *path)
{
    void *file = host_CreateFileA(path, 0xc0000000u, 1, 0, 3, 0x80, 0);
    if (file == (void *)-1) return 0;
    void *section = host_CreateFileMappingA(file, 0, 4, 0, PD_DISK_BYTES, 0);
    host_CloseHandle(file);
    if (!section) return 0;
    pd_page *page = (pd_page *)host_MapViewOfFile(section, 2, 0, 0, PD_DISK_BYTES);
    host_CloseHandle(section);
    return page;
}
static unsigned memory_mb(unsigned *total)
{
    struct { unsigned length, load; unsigned long long physical, available, extra[5]; } m = {0};
    m.length = sizeof(m);
    if (!host_GlobalMemoryStatusEx(&m)) return 0;
    *total = (unsigned)(m.physical >> 20);
    return (unsigned)(m.available >> 20);
}
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach/mach.h>
#include <sys/sysctl.h>
#endif
static pd_page *map_file(const char *path)
{
    int fd = open(path, O_RDWR | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return 0;
    void *addr = mmap(0, PD_DISK_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    return addr == MAP_FAILED ? 0 : (pd_page *)addr;
}
static unsigned memory_mb(unsigned *total)
{
#if defined(__APPLE__)
    unsigned long long bytes = 0;
    size_t length = sizeof(bytes);
    if (sysctlbyname("hw.memsize", &bytes, &length, 0, 0) == 0) *total = (unsigned)(bytes >> 20);
    vm_statistics64_data_t vm = {0};
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    const mach_port_t host = mach_host_self();
    const kern_return_t status = host_statistics64(host, HOST_VM_INFO64, (host_info64_t)&vm, &count);
    mach_port_deallocate(mach_task_self(), host);
    if (status == KERN_SUCCESS)
        return (unsigned)(((unsigned long long)vm.free_count + vm.inactive_count) * vm_page_size >> 20);
#elif defined(_SC_PHYS_PAGES)
    long size = sysconf(_SC_PAGESIZE);
    long pages = sysconf(_SC_PHYS_PAGES);
    if (size > 0 && pages > 0) *total = (unsigned)(((unsigned long long)pages * size) >> 20);
#if defined(_SC_AVPHYS_PAGES)
    long avail = sysconf(_SC_AVPHYS_PAGES);
    if (size > 0 && avail > 0) return (unsigned)(((unsigned long long)avail * size) >> 20);
#endif
#else
    (void)total;
#endif
    return 0;
}
#endif

#define PD_LOAD(x) __atomic_load_n(&(x), __ATOMIC_RELAXED)
#define PD_STORE(x,v) __atomic_store_n(&(x),(unsigned)(v),__ATOMIC_RELAXED)
#define PD_INC(x,v) __atomic_fetch_add(&(x),(unsigned)(v),__ATOMIC_RELAXED)
static pd_page *g_page;
static unsigned g_enabled;
static unsigned long long g_start;
static unsigned g_last_ms[PD_COUNT], g_group_ms[3];
static unsigned g_latched[PD_COUNT];
// Track frequent yes/no queries by volume and object. A hash collision causes an extra
// observation, never a false state change. Successful checks still count in the metrics.
static unsigned long long g_volume_state[512];
static unsigned g_volume_epoch;
static unsigned g_memory_ms, g_diag_game_type;
// Keep the full monotonic time between callbacks. The low word alone repeats after
// about 72 minutes and can turn a suspended process into a plausible latency sample.
static unsigned long long g_last_present, g_last_poll, g_submitted;
static unsigned g_input_busy, g_input_delay;
static unsigned g_busy[PD_CAPACITY], g_latest_busy[PD_TYPES], g_clip_busy;
static unsigned g_sample_count, g_last_activity, g_blocked_since;
static unsigned g_snapshot_ack, g_snapshot_clip, g_inflight_end, g_inflight_clip, g_next_snapshot;
static unsigned g_pending_next, g_pending_last, g_pending_blocked;
static pd_store g_recovered; // reused only by the serial Live worker after launch
static pd_store *g_store;
static const char *const k_queue[PD_PENDING] = {
    "diagnostics/pending0.h3d", "diagnostics/pending1.h3d",
    "diagnostics/pending2.h3d", "diagnostics/pending3.h3d"
};
static const char k_current[] = "diagnostics/active.h3d";

static unsigned elapsed(void)
{
    return (unsigned)((lan_host_microseconds() - g_start) / 1000u);
}

int PORT_MS_ABI port_diag_enabled(void)
{
    return __atomic_load_n(&g_enabled, __ATOMIC_ACQUIRE) != 0;
}

// Keep related fields together. Per-event throttling can otherwise pair a player's requested
// movement with a different player's speed, or lose every alternative except the first one.
int PORT_MS_ABI port_diag_group(unsigned group, unsigned interval_ms)
{
    if (!port_diag_enabled() || group >= 3) return 0;
    unsigned now = elapsed() + 1u, old = PD_LOAD(g_group_ms[group]);
    if ((old && now - old < interval_ms) ||
        !__atomic_compare_exchange_n(&g_group_ms[group], &old, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
        PD_INC(g_page->header[DH_GROUP_SKIPS + group], 1);
        return 0;
    }
    PD_INC(g_page->header[DH_GROUP_COUNT], 1);
    return 1;
}

static void set_max(unsigned *p, unsigned value)
{
    unsigned old = PD_LOAD(*p);
    while (old < value && !__atomic_compare_exchange_n(p, &old, value, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
}

void PORT_MS_ABI port_diag_add(unsigned metric, unsigned n)
{
    if (port_diag_enabled() && metric < PM_COUNT && n) PD_INC(g_page->metric[metric], n);
}

void PORT_MS_ABI port_diag_max(unsigned metric, unsigned value)
{
    if (port_diag_enabled() && metric < PM_COUNT) set_max(&g_page->metric[metric], value);
}

unsigned PORT_MS_ABI port_diag_timer(void)
{
    return port_diag_enabled() ? (unsigned)lan_host_microseconds() : 0;
}

void PORT_MS_ABI port_diag_input(int stage)
{
    if (!port_diag_enabled() || (unsigned)stage > 1) return;
    const unsigned long long now = lan_host_microseconds();
    if (stage == 0) {
        const unsigned long long prev = __atomic_exchange_n(&g_last_poll, now, __ATOMIC_RELAXED);
        if (prev) port_diag_event(PD_PACING, now - prev <= 0x7fffffffu ? (int)(now - prev) : -1, 0, 0, 0);
        return;
    }
    // A render callback may consume the previous sample on another thread. Transfer
    // the poll delay and submission timestamp together, without ever waiting.
    if (__atomic_exchange_n(&g_input_busy, 1u, __ATOMIC_ACQUIRE)) {
        PD_INC(g_page->header[DH_BUSY], 1);
        return;
    }
    const unsigned long long poll = PD_LOAD(g_last_poll);
    g_input_delay = poll && now - poll <= 0x7fffffffu ? (unsigned)(now - poll) : ~0u;
    g_submitted = now;
    __atomic_store_n(&g_input_busy, 0u, __ATOMIC_RELEASE);
}

void PORT_MS_ABI port_diag_game(unsigned long long game, int map, int engine)
{
    if (!port_diag_enabled()) return;
    // Mix only the match's ephemeral nonce with the map. No account or persistent device ID.
    unsigned lo = 0, hi = 0;
    if (game) {
        game ^= (unsigned)map + 0x48334458u;
        game = (game ^ (game >> 30)) * 0xbf58476d1ce4e5b9ULL;
        game = (game ^ (game >> 27)) * 0x94d049bb133111ebULL;
        game ^= game >> 31;
        lo = (unsigned)game;
        hi = (unsigned)(game >> 32);
    }
    PD_STORE(g_diag_game_type, engine);
    PD_STORE(g_page->header[DH_GAME_KEY_LO], lo);
    PD_STORE(g_page->header[DH_GAME_KEY_HI], hi);
    port_diag_event(PD_PARTICIPANT, (int)lo, (int)hi, map, engine);
}

// A new join key for each Full Recording. Do not link a Local diagnostic to a shared recording,
// or include launch, game, device or account identifiers in the recording.
int PORT_MS_ABI port_diag_recording(unsigned *key, int sharing, int trainer)
{
    const unsigned mode = __atomic_load_n(&g_enabled, __ATOMIC_ACQUIRE);
    if (!mode || !key) return 0;
    PD_STORE(g_page->header[DH_RECORD_LO], 0);
    PD_STORE(g_page->header[DH_RECORD_HI], 0);
    if (mode != (unsigned)port_config_diagnostics() ||
        !(mode == 2 ? sharing : (trainer && !sharing))) return 0;
    port_host_random(key, 2 * sizeof(unsigned));
    if (!(key[0] || key[1])) return 0;
    PD_STORE(g_page->header[DH_RECORD_LO], key[0]);
    PD_STORE(g_page->header[DH_RECORD_HI], key[1]);
    port_diag_event(PD_CAPTURE, 8, key[0], key[1], 0);
    return 1;
}

static void copy_event(pd_event *out, const pd_event *in, unsigned seq)
{
    unsigned first = __atomic_load_n(&in->sequence, __ATOMIC_ACQUIRE);
    __atomic_store_n(&out->sequence, 0u, __ATOMIC_SEQ_CST);
    PD_STORE(out->ms, PD_LOAD(in->ms)); PD_STORE(out->tick, PD_LOAD(in->tick));
    PD_STORE(out->code, PD_LOAD(in->code)); PD_STORE(out->a, PD_LOAD(in->a));
    PD_STORE(out->b, PD_LOAD(in->b)); PD_STORE(out->c, PD_LOAD(in->c)); PD_STORE(out->d, PD_LOAD(in->d));
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (first == seq && first == PD_LOAD(in->sequence))
        __atomic_store_n(&out->sequence, first, __ATOMIC_RELEASE);
}

static unsigned incident_level(unsigned code, int a, int b, int c, int d)
{
    if (code == PD_GPU_ERROR || code == PD_SCRIPT_ERROR || code == PD_BLOCK || (code == PD_FAILURE && a == 1) ||
        (code == PD_CHECKSUM && d != 0) || (code == PD_VERIFY && (d & 7)) || (code == PD_SAVE && ((a == 2 && c != d) || (a == 3 && !c)))) return 4;
    // Keep slow startup, menus and level transitions visible without displacing play incidents.
    if (code == PD_FRAME && a >= 300000) return (b == 1 || b == 2) ? 1 : 3;
    if ((code == PD_TICK && a >= 300) || (code == PD_THREAD && a == 1) ||
        code == PD_DISCONNECT || (code == PD_ALLOCATION && !b) || (code == PD_STREAM && d)) return 3;
    if (code == PD_FAILURE || (code == PD_AUDIO && (a == 2 || a == 4)) || (code == PD_TRAVERSAL && a == 3) || (code == PD_REPLICATION && !a) ||
        (code == PD_POSITION && d == 1) || (code == PD_CHECKPOINT && a == 2)) return 2;
    if ((code == PD_AUDIO && a == 1) || (code == PD_RESOLUTION && (a & 32) && !(c & (5 | 128)) && (c & 32)) ||
        (code == PD_PEER && d >= 50) || (code == PD_UPLOAD && c >= 400)) return 1;
    return 0;
}

// Pin a real before/after window. Repeated symptoms cannot displace an unreported higher-priority
// failure. A producer never waits on another thread, even in a crashing or stalled process.
static void preserve_incident(pd_page *p, unsigned seq, unsigned ms, unsigned code, unsigned level)
{
    unsigned base = PD_LOAD(p->header[DH_CLIP_SEQ]);
    if (!level && (!base || seq < base || seq - base >= PD_CLIP - PD_PRE)) return;
    if (__atomic_exchange_n(&g_clip_busy, 1, __ATOMIC_ACQUIRE)) {
        PD_INC(p->header[DH_CLIP_BUSY], 1);
        return;
    }
    base = PD_LOAD(p->header[DH_CLIP_SEQ]);
    if (level) {
        PD_INC(p->metric[PM_INCIDENTS], 1);
        const int replace = !base || PD_LOAD(p->header[DH_CLIP_LEVEL]) < level ||
            (base <= PD_LOAD(g_snapshot_clip) && ms - PD_LOAD(p->header[DH_CLIP_MS]) >= 10000u);
        if (replace) {
            if (base && base > PD_LOAD(g_snapshot_clip)) PD_INC(p->metric[PM_INCIDENTS_REPLACED], 1);
            PD_INC(p->header[DH_CAPTURE_EPOCH], 1);
            PD_STORE(p->header[DH_CLIP_SEQ], 0);
            for (unsigned i = 0; i < PD_CLIP; ++i) {
                pd_event *dst = &p->incident[i];
                if (i < PD_PRE && seq > PD_PRE - i) {
                    unsigned prior = seq - (PD_PRE - i);
                    copy_event(dst, &p->events[(prior - 1) % PD_CAPACITY], prior);
                } else PD_STORE(dst->sequence, 0);
            }
            // Publish the triggering row inside the replacement epoch. A snapshot
            // may otherwise acknowledge the clip between its header and its centre.
            copy_event(&p->incident[PD_PRE], &p->events[(seq - 1) % PD_CAPACITY], seq);
            PD_STORE(p->header[DH_CLIP_LEVEL], level);
            PD_STORE(p->header[DH_CLIP_CODE], code);
            PD_STORE(p->header[DH_CLIP_MS], ms);
            PD_STORE(p->header[DH_CLIP_SEQ], seq);
            PD_INC(p->header[DH_CAPTURE_EPOCH], 1);
            PD_INC(p->header[DH_CAPTURED], 1);
            base = seq;
        } else PD_INC(p->metric[PM_INCIDENTS_SUPPRESSED], 1);
    }
    if (base && seq > base && seq - base < PD_CLIP - PD_PRE)
        copy_event(&p->incident[PD_PRE + seq - base], &p->events[(seq - 1) % PD_CAPACITY], seq);
    __atomic_store_n(&g_clip_busy, 0, __ATOMIC_RELEASE);
}

void PORT_MS_ABI port_diag_event(unsigned code, int a, int b, int c, int d)
{
    if (!port_diag_enabled() || code == 0 || code >= PD_COUNT) return;
    pd_page *p = g_page;
    unsigned sampled = (PD_INC(g_sample_count, 1) & 63u) == 0;
    unsigned begin = sampled ? (unsigned)lan_host_microseconds() : 0;
    PD_INC(p->observed[code], 1);
    if (code == PD_VERIFY && (PD_LOAD(p->header[DH_GAME_KEY_LO]) || PD_LOAD(p->header[DH_GAME_KEY_HI]))) {
        // Pin a fresh match marker with each verification, even after the first MAP has rotated out.
        port_diag_event(PD_PARTICIPANT, PD_LOAD(p->header[DH_GAME_KEY_LO]), PD_LOAD(p->header[DH_GAME_KEY_HI]),
                        PD_LOAD(p->header[DH_MAP]), PD_LOAD(g_diag_game_type));
    }
    if (code == PD_GPU) {
        PD_STORE(p->header[DH_GPU_VENDOR], a); PD_STORE(p->header[DH_GPU_PART], b);
        PD_STORE(p->header[DH_DRIVER], c);
    } else if (code == PD_DISPLAY) {
        PD_STORE(p->header[DH_VIEWPORT_WIDTH], a); PD_STORE(p->header[DH_VIEWPORT_HEIGHT], b);
    } else if (code == PD_RENDERER) PD_STORE(p->header[DH_RENDERER], a);
    if ((unsigned)a == 0x80000000u || (unsigned)b == 0x80000000u ||
        (unsigned)c == 0x80000000u || (unsigned)d == 0x80000000u) PD_INC(p->header[DH_BAD_SAMPLES], 1);
    if (code == PD_WEAPON && (unsigned)b < PD_KINDS) PD_INC(p->fired[b], 1);
    if (code == PD_DAMAGE && (unsigned)c < PD_KINDS) PD_INC(p->landed[c], 1);
    const unsigned ms = elapsed();
    if (code == PD_MAP) PD_INC(g_volume_epoch, 1);
    if (code == PD_VOLUME && (unsigned)a < 65536u) {
        unsigned identity = (unsigned)a | (d ? 0u : (unsigned)c << 16);
        unsigned slot = ((identity * 0x9e3779b1u) >> 24) + (d ? 256 : 0);
        unsigned period = (ms / 10000u + PD_LOAD(g_volume_epoch) * 524287u + 1u) & 0x3fffffffu;
        unsigned long long state = ((unsigned long long)period << 34) |
            ((unsigned long long)(d && c) << 33) | ((unsigned long long)(b != 0) << 32) | identity;
        unsigned long long prior = __atomic_exchange_n(&g_volume_state[slot], state, __ATOMIC_RELAXED);
        if (prior == state || (!b && !d && ((unsigned)prior != identity || !(prior & (1ull << 32))))) {
            PD_INC(p->header[DH_COALESCED], 1);
            return;
        }
    }
    unsigned level = incident_level(code, a, b, c, d);
    // Bound repetitive producers. Totals and worst values live outside the circular timeline.
    unsigned interval = 0;
    switch (code) {
    case PD_AUDIO: interval = a == 1 ? 1000 : 0; break;
    case PD_FRAME: interval = a >= 300000 ? 0 : 1000; break;
    case PD_VOLUME: case PD_MOVEMENT: interval = 0; break;
    case PD_TICK: case PD_GPU_TIME:
    case PD_INPUT: case PD_PEER: case PD_VOICE: case PD_STREAM: case PD_PRESENT:
    case PD_STORAGE: case PD_SCRIPT: case PD_PROJECTILE: case PD_PIPELINE:
    case PD_CORRECTION: case PD_REPLICATION: interval = 1000; break;
    case PD_WEAPON: case PD_DAMAGE: case PD_RESOLUTION:
        // Keep the complete human shot -> credit -> resolution chain. Sampled bot combat
        // cannot suppress a real player's event, even in an overlapping burst.
        interval = (a & (1 << 24)) && !(a & 16) ? 0 : 200;
        break;
    case PD_COLLISION: case PD_TRIGGER:
    case PD_ROUTE: case PD_BOT: case PD_TEAM: case PD_COMBAT: case PD_TEMPER: interval = 200; break;
    case PD_VEHICLE: interval = a == 3 ? 1000 : 0; break;
    case PD_PAD: case PD_MOUSE: case PD_CLOCK: case PD_INPUT_TIME: case PD_PACING:
    case PD_SUPPORT: case PD_ASSIST_DELTA: case PD_CONTACT: case PD_SURFACE: case PD_DRIVE: case PD_IMPULSE:
    case PD_PACKET: case PD_CHANNEL: case PD_ENTITY: case PD_ARRIVAL:
    case PD_POSITION: case PD_AIM: case PD_BURST: case PD_ASSIST: case PD_WHEEL:
    case PD_ALLOCATION: case PD_ENCOUNTER:
    case PD_BLOCK: case PD_LINK_STATE: case PD_LINK: case PD_LOAD: interval = 1000; break;
    case PD_LOCAL_MOTION: case PD_SPEED: case PD_CONTROL: case PD_BOT_VIEW: case PD_GOAL:
    case PD_COMMIT: case PD_PLAN: case PD_CHOICE: case PD_TRAIT: case PD_SIGHT: interval = 0; break;
    case PD_EQUIPMENT: interval = 200; break;
    case PD_GPU_PASS: case PD_VERIFY: case PD_CHECKSUM: case PD_PASS: case PD_DEVICE_MEMORY: case PD_PATH: case PD_CANDIDATE: case PD_UPLOAD: case PD_CAPTURE: case PD_PARTICIPANT:
    case PD_RECOVERY: case PD_THREAD: case PD_RESTORE: interval = 0; break;
    case PD_FAILURE: case PD_MATCH: case PD_GPU_ERROR: case PD_TRAVERSAL:
    case PD_CHECKPOINT: case PD_SAVE: case PD_PROGRESS: case PD_UI: case PD_MAP:
    case PD_SPAWN: case PD_DEATH: case PD_SESSION: case PD_DEVICE: interval = 0; break;
    default: interval = 20; break;
    }
    if (level && PD_LOAD(p->header[DH_CLIP_LEVEL]) < level) interval = 0;
    if (code > PD_SETTINGS && PD_LOAD(g_latched[code]) && ms - PD_LOAD(g_last_ms[code]) < interval) {
        PD_INC(p->header[DH_COALESCED], 1);
        return;
    }
    PD_STORE(g_last_ms[code], ms);
    PD_STORE(g_latched[code], 1);
    unsigned seq = PD_INC(p->header[DH_NEXT], 1);
    unsigned slot = seq % PD_CAPACITY;
    if (__atomic_exchange_n(&g_busy[slot], 1, __ATOMIC_ACQUIRE)) {
        PD_INC(p->header[DH_BUSY], 1);
        return;
    }
    pd_event *e = &p->events[slot];
    if (seq >= PD_CAPACITY) {
        // History slots have the same writer guard as the ring slot that feeds them.
        const unsigned old = seq - PD_CAPACITY;
        copy_event(&g_store->history[old % PD_HISTORY], e, old + 1u);
    }
    __atomic_store_n(&e->sequence, 0u, __ATOMIC_SEQ_CST);
    PD_STORE(e->ms, ms);
    PD_STORE(e->tick, PD_LOAD(p->header[DH_TICK]));
    PD_STORE(e->code, code);
    PD_STORE(e->a, a); PD_STORE(e->b, b); PD_STORE(e->c, c); PD_STORE(e->d, d);
    __atomic_store_n(&e->sequence, seq + 1u, __ATOMIC_RELEASE);
    if (!__atomic_exchange_n(&g_latest_busy[code], 1, __ATOMIC_ACQUIRE)) {
        pd_event *last = &p->latest[code];
        if (PD_LOAD(last->sequence) <= seq) {
            __atomic_store_n(&last->sequence, 0u, __ATOMIC_SEQ_CST);
            PD_STORE(last->ms, ms); PD_STORE(last->tick, PD_LOAD(e->tick)); PD_STORE(last->code, code);
            PD_STORE(last->a, a); PD_STORE(last->b, b); PD_STORE(last->c, c); PD_STORE(last->d, d);
            __atomic_store_n(&last->sequence, seq + 1u, __ATOMIC_RELEASE);
        }
        __atomic_store_n(&g_latest_busy[code], 0, __ATOMIC_RELEASE);
    }
    preserve_incident(p, seq + 1u, ms, code, level);
    __atomic_store_n(&g_busy[slot], 0, __ATOMIC_RELEASE);
    if (sampled) {
        unsigned dt = (unsigned)lan_host_microseconds() - begin;
        PD_INC(p->metric[PM_CAPTURE_SAMPLES], 1);
        PD_INC(p->metric[PM_CAPTURE_US], dt);
        set_max(&p->metric[PM_CAPTURE_WORST_US], dt);
    }
    set_max(&p->header[DH_ELAPSED], ms);
}

// Called from the existing Live heartbeat. It neither pauses the game nor creates a new thread.
// An inactive window, suspend or a long load can also cause a heartbeat gap. Never call it a crash.
void port_diag_watch(void)
{
    if (!port_diag_enabled()) return;
    unsigned last = PD_LOAD(g_last_activity), now = elapsed();
    if (last && (int)(now - last) >= 15000 && !PD_LOAD(g_blocked_since)) {
        PD_STORE(g_blocked_since, last);
        port_diag_event(PD_THREAD, 1, (int)(now - last), PD_LOAD(g_page->header[DH_TICK]),
                        PD_LOAD(g_page->metric[PM_PRESENT]));
    }
}

static void activity(unsigned now)
{
    PD_STORE(g_last_activity, now);
    if (PD_LOAD(g_blocked_since)) {
        unsigned started = __atomic_exchange_n(&g_blocked_since, 0u, __ATOMIC_ACQ_REL);
        if (started) port_diag_event(PD_THREAD, 2, (int)(now - started), PD_LOAD(g_page->header[DH_TICK]),
                                     PD_LOAD(g_page->metric[PM_PRESENT]));
    }
}

void PORT_MS_ABI port_diag_present(void)
{
    if (!port_diag_enabled()) return;
    unsigned long long timestamp = lan_host_microseconds();
    activity((unsigned)((timestamp - g_start) / 1000));
    const unsigned long long last = __atomic_exchange_n(&g_last_present, timestamp, __ATOMIC_RELAXED);
    PD_INC(g_page->metric[PM_PRESENT], 1);
    if (!__atomic_exchange_n(&g_input_busy, 1u, __ATOMIC_ACQUIRE)) {
        const unsigned long long submitted = g_submitted;
        const unsigned delay = g_input_delay;
        // A newer submission racing this callback belongs to the next presentation.
        if (submitted <= timestamp) g_submitted = 0;
        __atomic_store_n(&g_input_busy, 0u, __ATOMIC_RELEASE);
        if (submitted && timestamp - submitted <= 0x7fffffffu) {
            set_max(&g_page->metric[PM_INPUT_PRESENT_MAX_US], (unsigned)(timestamp - submitted));
            port_diag_event(PD_INPUT_TIME, (int)(timestamp - submitted), (int)delay,
                            (int)PD_LOAD(g_page->metric[PM_PRESENT]), 0);
        }
    } else PD_INC(g_page->header[DH_BUSY], 1);
    if (!last) return;
    if (timestamp < last) {
        PD_INC(g_page->header[DH_ERRORS], 1);
        return;
    }
    const unsigned long long elapsed_us = timestamp - last;
    const unsigned gap = elapsed_us <= 0x7fffffffu ? (unsigned)elapsed_us : 0x7fffffffu;
    // Approximate distribution with explicit upper bounds, retaining the worst gap up to INT32_MAX microseconds.
    static const unsigned edges[PD_BUCKETS - 1] = {
        4000, 6000, 8000, 10000, 12000, 14000, 15000, 16667, 18000, 20000, 22000,
        24000, 27000, 30000, 33334, 36000, 40000, 45000, 50000, 58000, 66667, 75000,
        83334, 100000, 116667, 133334, 166667, 200000, 250000, 500000, 1000000
    };
    unsigned bin = 0;
    while (bin < PD_BUCKETS - 1 && gap > edges[bin]) ++bin;
    PD_INC(g_page->metric[PD_METRICS - PD_BUCKETS + bin], 1);
    unsigned bucket = gap <= 16667 ? PM_FRAME_16 : gap <= 33334 ? PM_FRAME_33 :
        gap <= 50000 ? PM_FRAME_50 : gap <= 100000 ? PM_FRAME_100 : gap <= 250000 ? PM_FRAME_250 : PM_FRAME_OVER250;
    if (bucket < PM_COUNT) PD_INC(g_page->metric[bucket], 1);
    set_max(&g_page->metric[PM_FRAME_WORST_US], gap);
    if (gap >= 100000) {
        PD_INC(g_page->metric[PM_FRAME_GAPS], 1);
        int tick = (int)PD_LOAD(g_page->header[DH_TICK]);
        int map = (int)PD_LOAD(g_page->header[DH_MAP]);
        int mode = (int)PD_LOAD(g_page->header[DH_GAME_MODE]);
        // Phase 0 was unspecified in early traces. Keep it distinct from the first 30 ticks.
        int phase = map < 0 || tick < 0 ? 1 : (tick < 30 ? 2 : 3);
        port_diag_event(PD_FRAME, (int)gap, phase, mode, map);
    }
}

void PORT_MS_ABI port_diag_tick(int tick, int mode, int map)
{
    if (!port_diag_enabled()) return;
    pd_page *p = g_page;
    unsigned ms = elapsed();
    activity(ms);
    if (PD_LOAD(p->header[DH_GAME_MODE]) != (unsigned)mode || PD_LOAD(p->header[DH_MAP]) != (unsigned)map)
        port_diag_event(PD_WORLD, mode, map, tick, 0);
    PD_STORE(p->header[DH_GAME_MODE], mode);
    PD_STORE(p->header[DH_MAP], map);
    if (PD_LOAD(p->header[DH_TICK]) != (unsigned)tick) PD_INC(p->metric[PM_GAME_TICKS], 1);
    PD_STORE(p->header[DH_TICK], tick);
    set_max(&p->header[DH_ELAPSED], ms);
    if (ms - g_memory_ms >= 10000u) {
        unsigned total = 0, avail = memory_mb(&total);
        g_memory_ms = ms;
        if (avail && (!p->header[DH_MIN_FREE_MB] || avail < p->header[DH_MIN_FREE_MB]))
            PD_STORE(p->header[DH_MIN_FREE_MB], avail);
        port_diag_event(PD_MEMORY, (int)total, (int)avail, 0, 0);
    }
}

static void release_fields(pd_page *p, const char *text)
{
    unsigned hash = 2166136261u;
    unsigned n = 0;
    int digits = 0;
    for (; text && *text; ++text) {
        hash = (hash ^ (unsigned char)*text) * 16777619u;
        if (*text >= '0' && *text <= '9') {
            if (n < 4) {
                unsigned *field = &p->header[DH_MAJOR + n];
                if (*field < 1000000) *field = *field * 10 + (unsigned)(*text - '0');
            }
            digits = 1;
        } else if (digits) {
            ++n;
            digits = 0;
        }
    }
    p->header[DH_BUILD_HASH] = hash;
}

static int read_page(const char *name, pd_page *p)
{
    unsigned size = 0;
    if (port_storage_data_read(name, &g_recovered, sizeof(g_recovered), &size) ||
        (size != sizeof(*p) && size != sizeof(g_recovered))) return 0;
    if (size == sizeof(*p)) __builtin_memset(g_recovered.history, 0, sizeof(g_recovered.history));
    if (p != &g_recovered.page) __builtin_memcpy(p, &g_recovered.page, sizeof(*p));
    return p->header[DH_MAGIC] == PD_MAGIC && p->header[DH_SIZE] == PD_BYTES &&
           p->header[DH_VERSION] == PD_VERSION;
}

// A previous process may have revoked sharing while an upload file was still
// open. Keep the opt-out visible until the last such file has actually gone.
static int discard_pending(void)
{
    int clear = 1;
    char path[PORT_STORAGE_PATH];
    for (int i = 0; i < PD_PENDING; ++i) {
        if (!port_storage_data_file(k_queue[i], path)) {
            clear = 0;
            continue;
        }
        int kind = port_host_entry_kind(path);
        if (kind == PORT_HOST_MISSING) continue;
        if (kind != PORT_HOST_FILE || port_storage_data_remove(k_queue[i]) != 0) clear = 0;
    }
    return clear;
}

void port_diag_boot(void)
{
    int mode = port_config_diagnostics();
    char path[PORT_STORAGE_PATH];
    if (g_page || !port_storage_data_file("diagnostics/recorder.lock", path) ||
        port_host_lock_file(path) != 0) return; // a second game never touches the first game's files
    pd_page *p = &g_recovered.page;
    const int previous_page = read_page(k_current, p);
    if (mode != 2 || !previous_page || p->header[DH_MODE] != 2 || p->header[DH_STATE] == PD_STATE_REVOKED) {
        // Starting Share after Off or Local requires a clean queue. If cleanup is
        // blocked, leave the previous consent boundary in place and fail closed.
        const int clear = discard_pending();
        if (mode == 0) {
            if (previous_page && p->header[DH_MODE] == 2) {
                p->header[DH_MODE] = 0;
                p->header[DH_STATE] = PD_STATE_REVOKED;
                port_storage_data_write(k_current, p, sizeof(*p));
            }
            return;
        }
        if (!clear && mode == 2) return;
    }
    unsigned lost = 0, previous[4] = {0};
    if (previous_page) {
        if (p->header[DH_STATE] == PD_STATE_ACTIVE) p->header[DH_STATE] = PD_STATE_INTERRUPTED;
        // Termination during a clip replacement cannot invalidate the rest of the report.
        if (p->header[DH_CAPTURE_EPOCH] & 1u) {
            __builtin_memset(p->incident, 0, sizeof(p->incident));
            p->header[DH_CLIP_SEQ] = p->header[DH_CLIP_MS] = p->header[DH_CLIP_LEVEL] = p->header[DH_CLIP_CODE] = 0;
            ++p->header[DH_CAPTURE_EPOCH];
            ++p->header[DH_TORN_CLIP];
        }
        if (mode == 2 && p->header[DH_MODE] == 2 && p->header[DH_STATE] != PD_STATE_REVOKED) {
            previous[0] = p->header[DH_STATE];
            previous[1] = p->header[DH_EXIT_CODE];
            previous[2] = p->header[DH_FAULT];
            previous[3] = p->header[DH_BUILD_HASH];
            int i;
            for (i = 0; i < PD_PENDING; ++i) {
                if (port_storage_data_file(k_queue[i], path) && port_host_entry_kind(path) == PORT_HOST_MISSING &&
                    !port_storage_data_write(k_queue[i], &g_recovered, sizeof(g_recovered))) break;
            }
            // Give previously queued reports a chance even on repeated short launches.
            if (i < PD_PENDING) g_pending_next = ((unsigned)i + 1) % PD_PENDING;
            if (i == PD_PENDING) {
                // Preserve the most recent overflow locally, without touching unacknowledged reports.
                lost = 1;
                if (port_storage_data_write("diagnostics/overflow-local.h3d", &g_recovered, sizeof(g_recovered))) return;
            }
        } else if (port_storage_data_write("diagnostics/previous-local.h3d", &g_recovered, sizeof(g_recovered))) return;
    }
    __builtin_memset(&g_recovered, 0, sizeof(g_recovered));
    g_start = lan_host_microseconds();
    p->header[DH_MAGIC] = PD_MAGIC;
    p->header[DH_VERSION] = PD_VERSION;
    p->header[DH_SIZE] = PD_BYTES;
    p->header[DH_MODE] = (unsigned)mode;
    p->header[DH_STATE] = PD_STATE_ACTIVE;
    // Random per launch. Never reuse a Live identifier, machine uptime or the game RNG.
    port_host_random(&p->header[DH_SESSION], 2 * sizeof(unsigned));
    if (!(p->header[DH_SESSION] || p->header[DH_SALT])) return;
    p->header[DH_TICK] = ~0u;
    p->header[DH_MAP] = ~0u;
    p->header[DH_LOST] = lost;
    p->header[DH_RECOVERY_READS] = previous[0] != 0;
    p->header[DH_VERSION_CODES] = PD_COUNT - 1;
    p->header[DH_VERSION_METRICS] = PM_COUNT;
    for (unsigned i = 0; i < 4; ++i) p->header[DH_PREV_STATE + i] = previous[i];
#if defined(_WIN32)
    p->header[DH_PLATFORM] = 1;
#elif defined(__APPLE__)
    p->header[DH_PLATFORM] = 3;
#else
    p->header[DH_PLATFORM] = 2;
#endif
#if defined(__aarch64__)
    p->header[DH_CPU] = 2;
#else
    p->header[DH_CPU] = 1;
#endif
    p->header[DH_MIN_FREE_MB] = memory_mb(&p->header[DH_TOTAL_MEMORY_MB]);
    release_fields(p, port_config_release_version());
    if (port_storage_data_write(k_current, &g_recovered, sizeof(g_recovered)) || !port_storage_data_file(k_current, path)) return;
    g_store = (pd_store *)map_file(path);
    g_page = g_store ? &g_store->page : 0;
    if (!g_page) return;
    __atomic_store_n(&g_enabled, (unsigned)mode, __ATOMIC_RELEASE);
    port_diag_event(PD_BOOT, mode, (int)p->header[DH_PLATFORM], (int)p->header[DH_CPU], (int)lost);
    port_diag_event(PD_BUILD, p->header[DH_BUILD_HASH], p->header[DH_TOTAL_MEMORY_MB],
                    p->header[DH_MIN_FREE_MB], PD_VERSION);
    unsigned width = 0, height = 0;
    int custom = port_config_resolution(&width, &height);
    port_diag_event(PD_WINDOW, port_config_window_mode(), (int)port_config_fps_cap(), port_config_vsync(), custom);
    port_diag_event(PD_DISPLAY, (int)width, (int)height, 0, 0);
    if (previous[0]) port_diag_event(PD_RECOVERY, previous[0], previous[1], previous[2], lost);
}

void PORT_MS_ABI port_diag_revoke(void)
{
    if (!__atomic_exchange_n(&g_enabled, 0, __ATOMIC_ACQ_REL)) return;
    PD_STORE(g_page->header[DH_MODE], 0);
    PD_STORE(g_page->header[DH_STATE], PD_STATE_REVOKED);
    discard_pending();
}

void port_diag_fault(unsigned kind, unsigned code, unsigned rva, unsigned access)
{
    if (!port_diag_enabled()) return;
    // No allocator, locks, logging, clock or system calls from an exception handler.
    PD_STORE(g_page->header[DH_FAULT], code);
    PD_STORE(g_page->header[DH_RVA], rva);
    PD_STORE(g_page->header[DH_ACCESS], access);
    PD_STORE(g_page->header[DH_STATE], kind);
}

void port_diag_stack(unsigned rva)
{
    if (!rva || !port_diag_enabled()) return;
    unsigned i = PD_INC(g_page->header[DH_FRAME_COUNT], 1);
    if (i < DH_CLIP_SEQ - DH_FRAMES) PD_STORE(g_page->header[DH_FRAMES + i], rva);
}

void port_diag_finish(int code, int normal)
{
    if (!port_diag_enabled()) return;
    if (PD_LOAD(g_page->header[DH_STATE]) == PD_STATE_ACTIVE) {
        PD_STORE(g_page->header[DH_EXIT_CODE], code);
        PD_STORE(g_page->header[DH_STATE], normal ? PD_STATE_NORMAL : PD_STATE_EXIT);
        port_diag_event(normal ? PD_RETURN : PD_EXIT, code, 0, 0, 0);
    }
}

int port_diag_prepare(pd_page *out, unsigned now, int *slot)
{
    // Called only by the Live worker. Recording permission must still hold at send time.
    if (__atomic_load_n(&g_enabled, __ATOMIC_ACQUIRE) != 2 || port_config_diagnostics() != 2) return 0;
    pd_page *p = g_page;
    const unsigned capture_epoch = PD_LOAD(p->header[DH_CAPTURE_EPOCH]);
    const unsigned clip = PD_LOAD(p->header[DH_CLIP_SEQ]);
    unsigned dt = elapsed();
    int urgent = clip > PD_LOAD(g_snapshot_clip) && dt - PD_LOAD(p->header[DH_CLIP_MS]) >= 3000u;
    int due = urgent || (!g_snapshot_ack ? dt >= 30000u :
        !g_next_snapshot || (int)(now - g_next_snapshot) >= 0 ||
        PD_LOAD(p->header[DH_NEXT]) - g_snapshot_ack >= PD_CAPACITY * 4 / 5);
    // Alternate backlog and live snapshots when both are due. A persistently refused
    // prior launch cannot block every newer incident. Failed files stay on disk.
    for (unsigned turn = 0; turn < PD_PENDING && !(due && g_pending_last); ++turn) {
        const unsigned i = (g_pending_next + turn) % PD_PENDING;
        if (g_pending_blocked & (1u << i)) continue;
        char path[PORT_STORAGE_PATH];
        if (!port_storage_data_file(k_queue[i], path) || port_host_entry_kind(path) != PORT_HOST_FILE) continue;
        if (read_page(k_queue[i], out) && out->header[DH_MODE] == 2 &&
            out->header[DH_STATE] != PD_STATE_REVOKED && out->header[DH_STATE] &&
            out->header[DH_STATE] <= PD_STATE_INTERRUPTED && out->header[DH_VERSION_CODES] > 0 &&
            out->header[DH_VERSION_CODES] < PD_COUNT && out->header[DH_VERSION_METRICS] <= PM_COUNT) {
            PD_INC(g_page->header[DH_QUEUE_ATTEMPTS], 1);
            g_pending_next = (i + 1u) % PD_PENDING;
            g_pending_last = 1;
            *slot = (int)i;
            return 1;
        }
        g_pending_blocked |= 1u << i;
        PD_INC(g_page->header[DH_PENDING_CORRUPT], 1);
    }
    if (!due) return 0;
    g_pending_last = 0;
    if (g_inflight_end && g_snapshot_ack != g_inflight_end) PD_ADD(PM_UPLOAD_RETRIED, 1);
    if (urgent) port_diag_event(PD_INCIDENT, (int)clip, PD_LOAD(p->header[DH_CLIP_CODE]),
                                PD_LOAD(p->header[DH_CLIP_LEVEL]), dt - PD_LOAD(p->header[DH_CLIP_MS]));
    PD_STORE(p->header[DH_LAST_SEND], dt);
    for (unsigned i = 0; i < PD_HEADER_WORDS; ++i) out->header[i] = PD_LOAD(p->header[i]);
    for (unsigned i = 0; i < PD_METRICS; ++i) out->metric[i] = PD_LOAD(p->metric[i]);
    for (unsigned i = 0; i < PD_TYPES; ++i) out->observed[i] = PD_LOAD(p->observed[i]);
    for (unsigned i = 0; i < PD_KINDS; ++i) {
        out->fired[i] = PD_LOAD(p->fired[i]);
        out->landed[i] = PD_LOAD(p->landed[i]);
    }
    for (unsigned i = 0; i < PD_CAPACITY + PD_TYPES + PD_CLIP; ++i) {
        const pd_event *e = i < PD_CAPACITY ? &p->events[i] : i < PD_CAPACITY + PD_TYPES ?
            &p->latest[i - PD_CAPACITY] : &p->incident[i - PD_CAPACITY - PD_TYPES];
        unsigned seq = __atomic_load_n(&e->sequence, __ATOMIC_ACQUIRE);
        pd_event *copy = i < PD_CAPACITY ? &out->events[i] : i < PD_CAPACITY + PD_TYPES ?
            &out->latest[i - PD_CAPACITY] : &out->incident[i - PD_CAPACITY - PD_TYPES];
        copy->ms = PD_LOAD(e->ms); copy->tick = PD_LOAD(e->tick);
        copy->code = PD_LOAD(e->code); copy->a = PD_LOAD(e->a);
        copy->b = PD_LOAD(e->b); copy->c = PD_LOAD(e->c); copy->d = PD_LOAD(e->d);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        copy->sequence = seq <= out->header[DH_NEXT] && seq == PD_LOAD(e->sequence) ? seq : 0;
        if (!copy->sequence) __builtin_memset(copy, 0, sizeof(*copy));
    }
    if ((out->header[DH_CAPTURE_EPOCH] & 1) || capture_epoch != out->header[DH_CAPTURE_EPOCH] ||
        out->header[DH_CAPTURE_EPOCH] != PD_LOAD(p->header[DH_CAPTURE_EPOCH])) return 0;
    *slot = -1;
    const unsigned last = out->header[DH_NEXT];
    g_inflight_end = last;
    // Writers reserve sequence numbers before publishing the row. If this copy
    // raced a writer, retry from the first missing row even after ring rotation.
    unsigned first = last > PD_CAPACITY ? last - PD_CAPACITY : 0;
    if (first < g_snapshot_ack) first = g_snapshot_ack;
    for (unsigned i = first; i < last; ++i) {
        if (out->events[i % PD_CAPACITY].sequence != i + 1u) {
            g_inflight_end = i;
            break;
        }
    }
    g_inflight_clip = out->incident[PD_PRE].sequence == out->header[DH_CLIP_SEQ]
        ? out->header[DH_CLIP_SEQ] : PD_LOAD(g_snapshot_clip);
    g_next_snapshot = now + 300000u;
    return __atomic_load_n(&g_enabled, __ATOMIC_ACQUIRE) == 2;
}

// Appended in strict sequence order. Races with ring turnover only omit a sample. A zero or
// recycled slot cannot introduce uninitialised bytes or attach another launch to this one.
unsigned port_diag_history(const pd_page *snapshot, int slot, pd_event *out)
{
    const unsigned last = snapshot->header[DH_NEXT];
    if (last <= PD_CAPACITY || !port_diag_enabled()) return 0;
    const pd_event *source = slot < 0 ? g_store->history : g_recovered.history;
    const unsigned end = last - PD_CAPACITY;
    unsigned first = end > PD_HISTORY ? end - PD_HISTORY : 0;
    if (first < snapshot->header[DH_LAST_ACK]) first = snapshot->header[DH_LAST_ACK];
    unsigned n = 0;
    for (unsigned i = first; i < end; ++i) {
        copy_event(out + n, source + i % PD_HISTORY, i + 1u);
        if (out[n].sequence) ++n;
        else if (slot < 0 && i < g_inflight_end) g_inflight_end = i;
    }
    return n;
}

void port_diag_result(int slot, int status)
{
    if (slot >= 0 && slot < PD_PENDING) {
        if (status == 200) port_storage_data_remove(k_queue[slot]);
        else if (status == 400 || status == 413 || status == 415) {
            g_pending_blocked |= 1u << slot;
            PD_INC(g_page->header[DH_PENDING_CORRUPT], 1);
        }
    }
    if (status == 200 && slot == -1 && port_diag_enabled()) {
        g_snapshot_ack = g_inflight_end;
        PD_STORE(g_snapshot_clip, g_inflight_clip);
        PD_STORE(g_page->header[DH_LAST_ACK], g_snapshot_ack);
    }
    if (status != 200) {
        PD_ADD(PM_TELEMETRY_ERRORS, 1);
        if (slot == -1) g_next_snapshot = 0;
    }
    PD_EVENT(PD_TRANSFER, 3, slot, status, 0);
}
#endif
