// PC only (no retail counterpart): how a networked game went, written to the log while it is played, so a tester's log
// says why a game felt wrong. See include/networking/simulation_netstats.h. It only reads the game's state.
#if !defined(_XBOX) || defined(__clang__)
#include <string.h>
#include "networking/simulation_netstats.h"
#include "items/hit_evidence.h"
#include "main/port_diagnostics.h"
extern "C" unsigned __cdecl port_audio_underruns(void);
#include "networking/network_trace.h"
#include "cseries/crt_xdk.h"
#include "networking/delivery/network_observer_globals.h"
#include "networking/session/network_session_parameter_observer.h"
#include "networking/session/network_session.h"
#include "networking/session/network_session_membership.h"
#include "networking/logic/network_life_cycle_session_helpers.h"
#include "simulation/simulation.h"
#include "simulation/simulation_globals.h"
#include "simulation/simulation_world_types.h"
#include "simulation/simulation_view.h"
#include "simulation/simulation_game_position_update_types.h"
#include "game/game_globals_storage.h"
#include "game/game_options.h"
#include "game/game_time_access.h"
#include "game/game_time.h"
#include "memory/tls_globals.h"
#include "math/real_math.h"
#include "objects/objects.h"
#include "objects/object_type_access.h"

namespace {

enum
{
    k_report_msec = 10000,     // a report every 10 seconds
    k_sample_msec = 500,       // connections are looked at twice a second
    k_hitch_msec = s_netstats_tick_gap::threshold_ms,
    k_hitch_lines = 6,         // cap detail during sustained stalls, still count every hitch
    k_snap_lines = 6,          // snaps written one by one in a report period; the rest are counted
    k_peer_count = 16,
};

// What happened to updates from other machines, by what they did.
struct s_corrections
{
    long snaps;            // this machine's own predicted character or vehicle put back where the host has it
    float snap_worst;
    long pops;             // another player, an enemy or an object jumped to where its owner has it
    float pop_worst;
    long nudges;           // its velocity was adjusted towards where its owner has it
    long rejected;         // host: a predicted player said where they were, too far from where the host has them
    float rejected_worst;
    long jumps;            // host: a predicted player's position was taken, a little away from where the host had them
};

struct s_period
{
    unsigned long start_msec;
    long start_ticks;
    long frames;
    long hitches;
    long frame_worst_msec;
    long stalled_msec;     // lockstep: frozen waiting for another machine
    long gaps;
    long input_peak;
    s_corrections corrections;
};

// One other machine in the game.
struct s_peer
{
    bool used;
    bool seen;             // still in the game at the last sample
    long observer_index;
    char name[20];
    // this report period
    long ping_last, ping_worst, jitter_worst;
    float loss_sum, loss_worst;
    long loss_samples;
    unsigned __int64 in_bytes, out_bytes, in_packets;  // the connection's totals when the period began
    bool counted;
    bool saturated;
    long backoff;
    long throttles;
    // the whole game
    long ping_total, ping_samples, game_ping_worst;
    float loss_total, game_loss_worst;
    float loss_last;
    long jitter_last, game_jitter_worst, high_loss_samples;
};

struct s_game
{
    bool active;
    bool predicted;
    bool authority;
    unsigned long start_msec;
    long start_ticks;
    long last_ticks;
    unsigned long last_frame_msec;
    unsigned long last_sample_msec;
    long snap_lines;
    s_netstats_frame_time timing;
    s_netstats_tick_gap gap;
    bool input_pending;
    unsigned long input_start, input_total, input_samples;
    long input_peak;
    long hitch_msec, stalled_hitches, severe_hitches;
    long worst_hitch_msec;
    char worst_hitch[400];
    float tick_length;
    s_period period;
    s_corrections total;
    long frames, hitches, frame_worst_msec, stalled_msec;
    long worst_speed;      // the slowest report period, in percent of full speed
    long reports;
    s_peer peers[k_peer_count];
};

s_game g_netstats;

// Multiplayer only. Independent of the campaign log and never exports peer names.
// Sample cumulative counters on the simulation thread. Frame gaps here are CPU
// simulation update intervals, not GPU presentation times.
struct s_record_window {
    int epoch, mode, map;
    bool active;
    unsigned long start, previous, poll;
    unsigned audio;
    bool pending;
    hit_evidence::runtime sample;
};
s_record_window g_window;

void record_runtime()
{
    auto &w = g_window;
    const int recording = hit_evidence::port_diagnostic_epoch();
    const auto *world = (const c_simulation_world *)g_simulation_globals.world;
    if ((!recording && !port_diag_enabled()) || !g_simulation_globals.initialized || !world ||
        g_simulation_globals.aborted || !world->is_active() || !tls_game_globals() || !game_time_globals) {
        w.active = false;
        return;
    }
    const auto &options = tls_game_globals()->options;
    const int epoch = options.game_mode == 2 ? recording : 0;
    if (!epoch && !port_diag_enabled()) {
        w.active = false;
        return;
    }
    if (port_diag_enabled()) port_diag_tick(game_time_get(), options.game_mode, options.map_id);
    const unsigned long now = GetTickCount();
    if (!w.active || epoch != w.epoch || w.mode != options.game_mode || w.map != options.map_id) {
        w = {};
        w.epoch = epoch;
        w.mode = options.game_mode;
        w.map = options.map_id;
        w.active = true;
        PD_EVENT(PD_SESSION, 0, world->m_world_type, world->is_authority(), world->is_local());
        w.previous = w.start = now;
        w.audio = port_audio_underruns();
        return;
    }
    auto &r = w.sample;
    const int gap = (int)(now - w.previous);
    w.previous = now;
    ++r.frames;
    if (gap > 0) PD_MAX(PM_SIM_MAX_MS, gap);
    if (gap > 250) {
        PD_ADD(PM_STALLS, 1);
        PD_EVENT(PD_TICK, gap, -1, (int)world->m_world_type, (int)world->m_world_state);
    }
    if (gap > r.worst_ms) r.worst_ms = gap;
    r.over50 += gap > 50;
    r.over100 += gap > 100;
    r.over250 += gap > 250;
    if (now - w.start < 5000) return;
    r.elapsed_ms = now - w.start;
    const unsigned audio = port_audio_underruns();
    r.audio_underruns = audio >= w.audio ? (int)(audio - w.audio) : -1;
    w.audio = audio;
    r.ping_ms = r.jitter_ms = r.loss_permille = -1;
    if (world->is_active() && !world->is_local() && g_network_observer) {
        s_simulation_world_view_iterator it;
        world->iterator_begin(&it, 0xffffffffUL);
        c_simulation_view *view = 0;
        while (world->iterator_next(&it, &view)) {
            long i = view->get_observer_channel();
            if (i < 0 || i >= 32) continue;
            auto *ch = g_network_observer->get_observer((e_network_observer_owner)0, i);
            if (!ch || !ch->is_established()) continue;
            ++r.peers;
            if (r.ping_ms < ch->latency_average) r.ping_ms = ch->latency_average;
            if (r.jitter_ms < ch->latency_deviation) r.jitter_ms = ch->latency_deviation;
            if (ch->receive_window.window_size()) {
                int loss = (int)(ch->receive_window.average_values_in_window() * 1000.0f + 0.5f);
                if (loss > r.loss_permille) r.loss_permille = loss;
            }
            r.saturated += ch->stream_saturated ? 1 : 0;
            if (ch->backoff_level > r.backoff) r.backoff = ch->backoff_level;
            r.throttles += ch->throttle_count;
        }
    }
    if (r.peers) {
        PD_ADD(PM_NETWORK_SAMPLES, 1);
        if (r.ping_ms >= 0) PD_MAX(PM_PING_MAX, r.ping_ms);
        if (r.jitter_ms >= 0) PD_MAX(PM_JITTER_MAX, r.jitter_ms);
        if (r.loss_permille >= 0) PD_MAX(PM_LOSS_MAX, r.loss_permille);
        PD_EVENT(PD_PEER, r.peers, r.ping_ms, r.jitter_ms, r.loss_permille);
        PD_EVENT(PD_SYNC, r.saturated, r.backoff, r.throttles, r.warps);
    }
    PD_EVENT(PD_TICK, r.worst_ms, r.frames, r.over50, r.elapsed_ms);
    PD_EVENT(PD_CLOCK, game_time_get(), world->next_update_number, w.mode, w.map);
    if (epoch) hit_evidence::record(11, game_time_get(), -1, -1, r);
    w.start = now;
    r = {};
}

float point_distance(const real_point3d *a, const real_point3d *b)
{
    float i = a->x - b->x, j = a->y - b->y, k = a->z - b->z;
    return sqrtf(i * i + j * j + k * k);
}

// The world of a networked game that is being played, or nothing.
const c_simulation_world *netstats_world()
{
    if (!g_simulation_globals.initialized || g_simulation_globals.aborted || !g_simulation_globals.world)
        return 0;
    const c_simulation_world *world = (const c_simulation_world *)g_simulation_globals.world;
    if (world->m_world_type == 0 || world->is_local() || !world->is_active())
        return 0;
    if (tls_game_globals()->options.game_mode != 1) // campaign co-op only
        return 0;
    return world;
}

const char *object_kind(long object_index)
{
    long type = object_get_type(object_index);
    return type == 0 ? "biped" : type == 1 ? "vehicle" : "object";
}

void add_corrections(s_corrections *to, const s_corrections *from)
{
    to->snaps += from->snaps;
    to->pops += from->pops;
    to->nudges += from->nudges;
    to->rejected += from->rejected;
    to->jumps += from->jumps;
    if (from->snap_worst > to->snap_worst) to->snap_worst = from->snap_worst;
    if (from->pop_worst > to->pop_worst) to->pop_worst = from->pop_worst;
    if (from->rejected_worst > to->rejected_worst) to->rejected_worst = from->rejected_worst;
}

// "m:ss" of game time since the game started.
void clock_text(char *text, long size)
{
    long seconds = (long)((g_netstats.last_ticks - g_netstats.start_ticks) * g_netstats.tick_length);
    if (seconds < 0)
        seconds = 0;
    csnzprintf(text, size, "%ld:%02ld", seconds / 60, seconds % 60);
}

// The name a machine plays under, from the session, or what it is to this one.
void peer_name(long observer_index, char *name, long size)
{
    c_network_session *session = 0;
    if (network_life_cycle_in_squad_session(&session) && session) {
        const c_network_session_membership *membership = session->get_session_membership();
        long peer_index = membership->get_peer_from_observer_channel(observer_index);
        if (peer_index != -1) {
            const wchar_t *wide = membership->get_peer(peer_index)->properties.name;
            long n = 0;
            for (; n < size - 1 && n < 16 && wide[n]; ++n)
                name[n] = wide[n] >= 0x20 && wide[n] < 0x7f && wide[n] != ' ' ? (char)wide[n] : '_';
            name[n] = 0;
            if (n)
                return;
        }
    }
    csnzprintf(name, size, "machine%ld", observer_index);
}

s_peer *peer_for(long observer_index)
{
    s_peer *free_peer = 0;
    for (long i = 0; i < k_peer_count; ++i) {
        s_peer *peer = &g_netstats.peers[i];
        if (peer->used && peer->observer_index == observer_index)
            return peer;
        if (!peer->used && !free_peer)
            free_peer = peer;
    }
    if (free_peer) {
        memset(free_peer, 0, sizeof(*free_peer));
        free_peer->used = true;
        free_peer->observer_index = observer_index;
        peer_name(observer_index, free_peer->name, sizeof(free_peer->name));
    }
    return free_peer;
}

// Every other machine's connection, as the game's own connection monitor has it.
void sample_peers(const c_simulation_world *world)
{
    if (!g_network_observer)
        return;
    for (long i = 0; i < k_peer_count; ++i)
        g_netstats.peers[i].seen = false;
    s_simulation_world_view_iterator iterator;
    world->iterator_begin(&iterator, 0xffffffffUL);
    c_simulation_view *view = 0;
    while (world->iterator_next(&iterator, &view)) {
        long observer_index = view->get_observer_channel();
        if (observer_index < 0 || observer_index >= 32)
            continue;
        c_network_observer::s_channel_observer *channel =
            g_network_observer->get_observer((e_network_observer_owner)0, observer_index);
        if (!channel->is_established())
            continue;
        s_peer *peer = peer_for(observer_index);
        if (!peer)
            continue;
        peer->seen = true;
        long ping = channel->latency_average;
        float loss = channel->receive_window.window_size() ? channel->receive_window.average_values_in_window() * 100.0f : 0.0f;
        if (!peer->counted) {
            peer->counted = true;
            peer->in_bytes = channel->packet_statistics.total_values();
            peer->in_packets = channel->packet_statistics.total_events();
            peer->out_bytes = channel->acknowledged_statistics.total_values();
        }
        peer->ping_last = ping;
        peer->loss_last = loss;
        peer->jitter_last = channel->latency_deviation;
        if (peer->jitter_last > peer->game_jitter_worst) peer->game_jitter_worst = peer->jitter_last;
        if (loss >= 5.0f) peer->high_loss_samples++;
        peer->loss_sum += loss;
        peer->loss_samples++;
        if (ping > peer->ping_worst) peer->ping_worst = ping;
        if (channel->latency_deviation > peer->jitter_worst) peer->jitter_worst = channel->latency_deviation;
        if (loss > peer->loss_worst) peer->loss_worst = loss;
        if (ping > peer->game_ping_worst) peer->game_ping_worst = ping;
        if (loss > peer->game_loss_worst) peer->game_loss_worst = loss;
        peer->ping_total += ping;
        peer->loss_total += loss;
        peer->ping_samples++;
        peer->saturated = peer->saturated || channel->stream_saturated;
        peer->backoff = channel->backoff_level;
        peer->throttles = channel->throttle_count;
    }
}

void netstats_start(const c_simulation_world *world, unsigned long now)
{
    memset(&g_netstats, 0, sizeof(g_netstats));
    const game_options &options = tls_game_globals()->options;
    g_netstats.active = true;
    g_netstats.predicted = world->is_distributed();
    g_netstats.authority = world->is_authority();
    PD_EVENT(PD_COOP, 1, g_netstats.predicted, g_netstats.authority, options.map_id);
    g_netstats.start_msec = now;
    g_netstats.start_ticks = game_time_get();
    g_netstats.tick_length = game_time_globals->tick_length;
    g_netstats.timing.reset(now);
    g_netstats.last_ticks = g_netstats.start_ticks;
    g_netstats.last_frame_msec = now;
    g_netstats.last_sample_msec = now;
    g_netstats.period.start_msec = now;
    g_netstats.period.start_ticks = g_netstats.start_ticks;
    g_netstats.worst_speed = 100;
    sample_peers(world);

    const char *map = options.scenario_path;
    for (const char *c = options.scenario_path; *c; ++c)
        if (*c == '\\' || *c == '/')
            map = c + 1;
    char text[400];
    csnzprintf(text, sizeof(text), "net game: Campaign %s, %s netcode, this machine is the %s, difficulty %d, %ld ticks/s; with",
        map, g_netstats.predicted ? "predicted" : "lockstep",
        g_netstats.authority ? "host" : "client", (int)options.campaign_difficulty, (long)game_time_globals->ticks_per_second);
    long others = 0;
    for (long i = 0; i < k_peer_count; ++i) {
        if (!g_netstats.peers[i].used)
            continue;
        csnzappendf(text, sizeof(text), " %s (ping %ld)", g_netstats.peers[i].name, g_netstats.peers[i].ping_last);
        others++;
    }
    if (!others)
        csnzappendf(text, sizeof(text), " nobody yet");
    port_net_note(text);
}

void accumulate_period()
{
    const s_period &period = g_netstats.period;
    add_corrections(&g_netstats.total, &period.corrections);
    g_netstats.frames += period.frames;
    g_netstats.hitches += period.hitches;
    g_netstats.stalled_msec += period.stalled_msec;
    if (period.frame_worst_msec > g_netstats.frame_worst_msec) g_netstats.frame_worst_msec = period.frame_worst_msec;
}

void report(unsigned long now)
{
    s_period &period = g_netstats.period;
    long elapsed_msec = (long)(now - period.start_msec);
    long ticks = g_netstats.last_ticks - period.start_ticks;
    long expected = (long)(elapsed_msec * 0.001f / g_netstats.tick_length + 0.5f);
    long speed = expected > 0 ? ticks * 100 / expected : 100;
    if (speed > 100) speed = 100;  // a client catching up after a stall runs ahead for a moment
    if (speed < g_netstats.worst_speed) g_netstats.worst_speed = speed;

    char clock[16];
    clock_text(clock, sizeof(clock));
    char text[480];
    csnzprintf(text, sizeof(text), "net %s: speed %ld%%, frames worst %ld ms, %ld hitch%s", clock, speed, period.frame_worst_msec,
        period.hitches, period.hitches == 1 ? "" : "es");
    if (period.stalled_msec)
        csnzappendf(text, sizeof(text), ", stalled %ld ms", period.stalled_msec);
    if (period.gaps)
        csnzappendf(text, sizeof(text), ", tick gaps %ld", period.gaps);
    if (period.input_peak)
        csnzappendf(text, sizeof(text), ", local input poll-to-submit peak %ld ms", period.input_peak);
    if (period.hitches > k_hitch_lines)
        csnzappendf(text, sizeof(text), ", %ld hitch details suppressed", period.hitches - k_hitch_lines);
    const s_corrections &c = period.corrections;
    if (g_netstats.predicted) {
        if (g_netstats.authority) {
            csnzappendf(text, sizeof(text), "; players' moves rejected %ld", c.rejected);
            if (c.rejected) csnzappendf(text, sizeof(text), " (worst %.1f m)", c.rejected_worst);
            csnzappendf(text, sizeof(text), ", taken with a jump %ld", c.jumps);
        } else {
            csnzappendf(text, sizeof(text), "; own snaps %ld", c.snaps);
            if (c.snaps) csnzappendf(text, sizeof(text), " (worst %.1f m)", c.snap_worst);
            csnzappendf(text, sizeof(text), ", others popped %ld", c.pops);
            if (c.pops) csnzappendf(text, sizeof(text), " (worst %.1f m)", c.pop_worst);
            csnzappendf(text, sizeof(text), ", velocity corrections %ld", c.nudges);
        }
    }
    port_net_note(text);

    for (long i = 0; i < k_peer_count; ++i) {
        s_peer &peer = g_netstats.peers[i];
        if (!peer.used)
            continue;
        if (!peer.seen) {
            csnzprintf(text, sizeof(text), "net %s:   %s: gone", clock, peer.name);
            port_net_note(text);
            peer.used = false;
            continue;
        }
        // What went each way this period, from the connection's own totals: received, and sent and acknowledged.
        long in_kbps = 0, out_kbps = 0, in_packets = 0;
        c_network_observer::s_channel_observer *channel =
            g_network_observer ? g_network_observer->get_observer((e_network_observer_owner)0, peer.observer_index) : 0;
        if (channel && channel->is_established() && peer.counted && elapsed_msec > 0) {
            unsigned __int64 in_bytes = channel->packet_statistics.total_values();
            unsigned __int64 packets = channel->packet_statistics.total_events();
            unsigned __int64 out_bytes = channel->acknowledged_statistics.total_values();
            if (in_bytes >= peer.in_bytes && out_bytes >= peer.out_bytes && packets >= peer.in_packets) {
                in_kbps = (long)((in_bytes - peer.in_bytes) * 8 / (unsigned __int64)elapsed_msec);
                out_kbps = (long)((out_bytes - peer.out_bytes) * 8 / (unsigned __int64)elapsed_msec);
                in_packets = (long)((packets - peer.in_packets) * 1000 / (unsigned __int64)elapsed_msec);
            }
            peer.in_bytes = in_bytes;
            peer.in_packets = packets;
            peer.out_bytes = out_bytes;
        }
        float loss = peer.loss_samples ? peer.loss_sum / (float)peer.loss_samples : 0.0f;
        csnzprintf(text, sizeof(text),
            "net %s:   %s: ping %ld ms (worst %ld, jitter %ld), loss %.1f%% (worst %.1f%%), in %ld kbps (%ld packets/s), out %ld kbps",
            clock, peer.name, peer.ping_last, peer.ping_worst, peer.jitter_worst, loss, peer.loss_worst, in_kbps, in_packets, out_kbps);
        if (peer.saturated) csnzappendf(text, sizeof(text), ", saturated");
        if (peer.backoff) csnzappendf(text, sizeof(text), ", backed off %ld", peer.backoff);
        if (peer.throttles) csnzappendf(text, sizeof(text), ", throttled %ld", peer.throttles);
        port_net_note(text);
        peer.ping_worst = peer.jitter_worst = 0;
        peer.loss_worst = peer.loss_sum = 0.0f;
        peer.loss_samples = 0;
        peer.saturated = false;
    }

    accumulate_period();
    g_netstats.reports++;
    memset(&period, 0, sizeof(period));
    period.start_msec = now;
    period.start_ticks = g_netstats.last_ticks;
    g_netstats.snap_lines = 0;
}

void netstats_end(const char *why)
{
    if (!g_netstats.active)
        return;
    PD_EVENT(PD_COOP, 2, g_netstats.severe_hitches, g_netstats.stalled_hitches, g_netstats.worst_hitch_msec);
    // Include the partial interval's counters, never rate teardown time as a ten-second gameplay window.
    accumulate_period();
    char clock[16];
    clock_text(clock, sizeof(clock));
    const s_corrections &t = g_netstats.total;
    char text[480];
    csnzprintf(text, sizeof(text), "net end (%s) after %s: %s %s; %ld frames, %ld hitches, worst frame %ld ms",
        why, clock, g_netstats.predicted ? "predicted" : "lockstep", g_netstats.authority ? "host" : "client",
        g_netstats.frames, g_netstats.hitches, g_netstats.frame_worst_msec);
    if (g_netstats.reports)
        csnzappendf(text, sizeof(text), ", slowest 10 s at %ld%% speed", g_netstats.worst_speed);
    if (g_netstats.hitches)
        csnzappendf(text, sizeof(text), ", %ld ms in hitches (%ld >=250 ms, %ld with lockstep stall)",
            g_netstats.hitch_msec, g_netstats.severe_hitches, g_netstats.stalled_hitches);
    if (g_netstats.stalled_msec)
        csnzappendf(text, sizeof(text), ", stalled %ld ms in all", g_netstats.stalled_msec);
    if (g_netstats.gap.count)
        csnzappendf(text, sizeof(text), ", tick gaps %ld (longest %ld ms)", g_netstats.gap.count, g_netstats.gap.longest);
    if (g_netstats.predicted) {
        if (g_netstats.authority)
            csnzappendf(text, sizeof(text), "; players' moves rejected %ld (worst %.1f m), taken with a jump %ld", t.rejected,
                t.rejected_worst, t.jumps);
        else
            csnzappendf(text, sizeof(text), "; own snaps %ld (worst %.1f m), others popped %ld (worst %.1f m), velocity corrections %ld",
                t.snaps, t.snap_worst, t.pops, t.pop_worst, t.nudges);
    }
    port_net_note(text);
    if (g_netstats.input_samples) {
        csnzprintf(text, sizeof(text), "net end: local input poll-to-submit average %.1f ms, peak %ld ms (%lu samples)",
            (float)g_netstats.input_total / g_netstats.input_samples, g_netstats.input_peak, g_netstats.input_samples);
        port_net_note(text);
    }
    if (g_netstats.worst_hitch_msec) {
        csnzprintf(text, sizeof(text), "net end: worst hitch %s", g_netstats.worst_hitch);
        port_net_note(text);
    }
    for (long i = 0; i < k_peer_count; ++i) {
        const s_peer &peer = g_netstats.peers[i];
        if (!peer.used || !peer.ping_samples)
            continue;
        csnzprintf(text, sizeof(text), "net end:   %s: ping average %ld ms (worst %ld), loss average %.1f%% (worst %.1f%%)", peer.name,
            peer.ping_total / peer.ping_samples, peer.game_ping_worst, peer.loss_total / (float)peer.ping_samples,
            peer.game_loss_worst);
        csnzappendf(text, sizeof(text), ", worst jitter %ld ms, loss >=5%% in %ld/%ld samples",
            peer.game_jitter_worst, peer.high_loss_samples, peer.ping_samples);
        port_net_note(text);
    }
    g_netstats.active = false;
}

void record_hitch(long elapsed, long ticks, bool stalled, unsigned long now)
{
    PD_EVENT(PD_COOP, 3, elapsed, ticks, stalled);
    ++g_netstats.period.hitches;
    g_netstats.hitch_msec += elapsed;
    if (elapsed >= 250) ++g_netstats.severe_hitches;
    if (stalled) ++g_netstats.stalled_hitches;
    const bool detail = g_netstats.period.hitches <= k_hitch_lines;
    if (!detail && elapsed <= g_netstats.worst_hitch_msec)
        return;

    char clock[16], text[400];
    clock_text(clock, sizeof(clock));
    const unsigned long *ms = g_netstats.timing.ms;
    csnzprintf(text, sizeof(text), "%s %s %ld ms, ticks +%ld, stall=%d, ms: ticks-other=%lu AI=%lu objects/physics=%lu "
        "send=%lu publish=%lu render-wait=%lu resources=%lu receive/update=%lu other=%lu",
        clock, g_netstats.authority ? "host" : "client", elapsed, ticks, (int)stalled,
        ms[_net_ticks], ms[_net_ai], ms[_net_objects], ms[_net_send], ms[_net_publish], ms[_net_render_wait],
        ms[_net_resources], ms[_net_receive], ms[_net_other]);
    if (elapsed > g_netstats.worst_hitch_msec) {
        g_netstats.worst_hitch_msec = elapsed;
        csnzprintf(g_netstats.worst_hitch, sizeof(g_netstats.worst_hitch), "%s", text);
    }
    if (!detail) return;
    char line[448];
    csnzprintf(line, sizeof(line), "net hitch %s", text);
    port_net_note(line);
    for (long i = 0; i < k_peer_count; ++i) {
        const s_peer &peer = g_netstats.peers[i];
        if (!peer.used || !peer.seen) continue;
        csnzprintf(line, sizeof(line), "net hitch peer %s %s: sample %lu ms ago, ping %ld ms, jitter %ld ms, loss %.1f%%",
            clock, peer.name, now - g_netstats.last_sample_msec, peer.ping_last, peer.jitter_last, peer.loss_last);
        port_net_note(line);
    }
}

} // namespace

void simulation_netstats_phase(e_netstats_phase next)
{
    if (g_netstats.active)
        g_netstats.timing.mark(next, GetTickCount());
}

void simulation_netstats_input_poll()
{
    PD_ADD(PM_INPUT_POLLS, 1);
    port_diag_input(0);
    if (g_window.active) {
        g_window.pending = true;
        g_window.poll = GetTickCount();
    }
    if (g_netstats.active) {
        g_netstats.input_start = GetTickCount();
        g_netstats.input_pending = true;
    }
}

void simulation_netstats_input_submit()
{
    PD_ADD(PM_INPUT_SUBMITS, 1);
    port_diag_input(1);
    if (g_window.active && g_window.pending) {
        g_window.pending = false;
        int elapsed = (int)(GetTickCount() - g_window.poll);
        ++g_window.sample.poll_count;
        if (elapsed >= 0) PD_MAX(PM_INPUT_MAX_MS, elapsed);
        if (elapsed > g_window.sample.poll_max_ms) g_window.sample.poll_max_ms = elapsed;
        PD_EVENT(PD_INPUT, elapsed, g_window.sample.poll_count, g_window.sample.poll_max_ms, 0);
    }
    if (!g_netstats.active || !g_netstats.input_pending) return;
    g_netstats.input_pending = false;
    const long elapsed = (long)(GetTickCount() - g_netstats.input_start);
    g_netstats.input_total += elapsed;
    ++g_netstats.input_samples;
    if (elapsed > g_netstats.input_peak) g_netstats.input_peak = elapsed;
    if (elapsed > g_netstats.period.input_peak) g_netstats.period.input_peak = elapsed;
}

void simulation_netstats_update()
{
    record_runtime();
    const c_simulation_world *world = netstats_world();
    if (!world) {
        // A game that stops without its map being disposed of (the connection was lost) still gets its summary.
        if (g_netstats.active && (!g_simulation_globals.initialized || g_simulation_globals.aborted)) {
            long reason = g_simulation_globals.aborted ? g_simulation_globals.abort_reason : -1;
            netstats_end(reason == -1 ? "stopped" : reason == 0 ? "game ended" : reason == 1 ? "left the game" :
                reason == 5 ? "error" : reason == 6 ? "connection lost" : "stopped");
        }
        return;
    }
    // Stop at the gameplay boundary even if the world stays active through the results screen.
    if (tls_game_globals()->game_finished) {
        netstats_end("finished");
        return;
    }
    unsigned long now = GetTickCount();
    long ticks = game_time_get();
    if (g_netstats.active && (ticks < g_netstats.last_ticks || world->is_distributed() != g_netstats.predicted))
        netstats_end("restarted");
    if (!g_netstats.active) {
        netstats_start(world, now);
        return;
    }

    s_period &period = g_netstats.period;
    g_netstats.timing.mark(_net_other, now);
    long frame_msec = (long)(now - g_netstats.last_frame_msec);
    long tick_delta = ticks - g_netstats.last_ticks;
    g_netstats.last_frame_msec = now;
    g_netstats.last_ticks = ticks;
    period.frames++;
    if (frame_msec > period.frame_worst_msec) period.frame_worst_msec = frame_msec;
    // Lockstep: the game is frozen until another machine's input or update arrives.
    const bool stalled = !g_netstats.predicted && tick_delta == 0 && g_netstats.gap.duration >= k_hitch_msec;
    if (stalled)
        period.stalled_msec += frame_msec;

    if ((long)(now - g_netstats.last_sample_msec) >= k_sample_msec) {
        g_netstats.last_sample_msec = now;
        sample_peers(world);
    }
    if (frame_msec >= k_hitch_msec)
        record_hitch(frame_msec, tick_delta, stalled, now);
    if (g_netstats.gap.update(frame_msec, tick_delta, !world->m_time_running || game_time_is_paused()) &&
        ++period.gaps <= k_hitch_lines) {
        char clock[16], text[192];
        clock_text(clock, sizeof(clock));
        csnzprintf(text, sizeof(text), "net tick gap %s: %s, no progress for %ld ms, next update %ld",
            clock, g_netstats.authority ? "host" : "client", g_netstats.gap.duration, world->next_update_number);
        if (!g_netstats.predicted && !g_netstats.authority)
            csnzappendf(text, sizeof(text), ", queued updates %d", world->update_queue_length);
        if (!g_netstats.predicted && g_netstats.authority)
            csnzappendf(text, sizeof(text), ", handoff state %ld, maximum updates %ld", world->m_handoff_state, world->m_maximum_updates);
        port_net_note(text);
    }
    g_netstats.timing.reset(now);
    if ((long)(now - period.start_msec) >= k_report_msec)
        report(now);
}

void simulation_netstats_game_over()
{
    netstats_end("game over");
}

void simulation_netstats_position_update(long object_index, long context, long result, const real_point3d *position,
    bool attached)
{
    if (g_window.active && !attached) {
        ++g_window.sample.corrections;
        if (result == _simulation_game_position_update_result_warp ||
            result == _simulation_game_position_update_result_warp_position) ++g_window.sample.warps;
    }
    if (port_diag_enabled() && !attached) {
        PD_ADD(PM_POSITION_UPDATES, 1);
        if (result == _simulation_game_position_update_result_warp ||
            result == _simulation_game_position_update_result_warp_position) PD_ADD(PM_WARPS, 1);
        PD_EVENT(PD_CORRECTION, context, result, position != 0, g_netstats.predicted);
    }
    if (!g_netstats.active || !g_netstats.predicted || attached)
        return;
    float distance = 0.0f;
    if (position) {
        real_point3d origin;
        object_get_origin(object_index, &origin);
        distance = point_distance(&origin, position);
    }
    s_corrections &c = g_netstats.period.corrections;
    bool moved = result == _simulation_game_position_update_result_warp || result == _simulation_game_position_update_result_warp_position;
    switch (context) {
    case _simulation_game_position_update_context_predicted:
        if (moved && position) {
            c.snaps++;
            if (distance > c.snap_worst) c.snap_worst = distance;
            if (g_netstats.snap_lines < k_snap_lines) {
                g_netstats.snap_lines++;
                char clock[16], text[128];
                clock_text(clock, sizeof(clock));
                csnzprintf(text, sizeof(text), "net snap %s: own %s put back %.2f m", clock, object_kind(object_index), distance);
                port_net_note(text);
            }
        }
        break;
    case _simulation_game_position_update_context_authority:
        if (moved && position) {
            c.pops++;
            if (distance > c.pop_worst) c.pop_worst = distance;
        } else if (result == _simulation_game_position_update_result_adjust_velocity) {
            c.nudges++;
        }
        break;
    case _simulation_game_position_update_context_client_prediction:
        if (result == _simulation_game_position_update_result_none && position) {
            c.rejected++;
            if (distance > c.rejected_worst) c.rejected_worst = distance;
        } else if (moved) {
            c.jumps++;
        }
        break;
    }
}

#endif
