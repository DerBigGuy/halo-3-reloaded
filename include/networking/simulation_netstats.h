#ifndef NETWORKING_SIMULATION_NETSTATS_H
#define NETWORKING_SIMULATION_NETSTATS_H

// PC only: how a networked game went, written to the log while it is played (tu/networkinglibxbox/simulation_netstats.cpp).
// Every networked campaign game writes, on every machine:
//   "net game ...": at the start, the netcode, this machine's role and the other machines;
//   "net <time> ...": every 10 seconds, how the game kept up, frame hitches, and how this
//     machine's view of the game was corrected; then a line for each other machine: ping, jitter, packet loss,
//     bandwidth and throttling;
//   "net snap ...": a predicted player's own character or vehicle put back where the host has it (a rubber band);
//   "net hitch ...": main-thread elapsed time by phase, tick progress and sampled connection state;
//   "net tick gap ...": simulation time stopped advancing while the main loop kept running;
//   "net end ...": a summary when the game is over.
// It only reads the game's state: nothing in the simulation changes because of it.

#if !defined(_XBOX) || defined(__clang__)

union real_point3d;

// From one simulation_update to the next, on the main thread only. Times include waits and preemption.
enum e_netstats_phase {
    _net_other, _net_ticks, _net_ai, _net_objects, _net_send, _net_publish, _net_render_wait, _net_resources, _net_receive,
    k_netstats_phase_count
};
void simulation_netstats_phase(e_netstats_phase next);
// Local processing only, from the start of input polling to handing actions to the simulation.
void simulation_netstats_input_poll();
void simulation_netstats_input_submit();

struct s_netstats_frame_time {
    e_netstats_phase phase;
    unsigned long since;
    unsigned long ms[k_netstats_phase_count];

    void mark(e_netstats_phase next, unsigned long now)
    {
        ms[phase] += now - since;
        since = now;
        phase = next;
    }
    void reset(unsigned long now)
    {
        phase = _net_other;
        since = now;
        for (long i = 0; i < k_netstats_phase_count; ++i) ms[i] = 0;
    }
};

// Count a run of short, tickless frames once. A long frame has its own hitch record.
struct s_netstats_tick_gap {
    enum { threshold_ms = 100 };
    long duration, count, longest;
    bool update(long frame_ms, long ticks, bool paused)
    {
        if (ticks || paused || frame_ms >= threshold_ms) {
            duration = 0;
            return false;
        }
        const long previous = duration;
        duration += frame_ms;
        if (duration < threshold_ms) return false;
        if (duration > longest) longest = duration;
        if (previous >= threshold_ms) return false;
        ++count;
        return true;
    }
};

// Once a frame, from simulation_update.
void simulation_netstats_update();

// The game is over (simulation_dispose_from_old_map): its summary.
void simulation_netstats_game_over();

// simulation_apply_position_update is about to apply an update from another machine to an object. `context` and
// `result` are e_simulation_game_position_update_context and _result; `attached` is true when the object is inside
// another one (a passenger), whose updates are ignored.
void simulation_netstats_position_update(long object_index, long context, long result, const real_point3d *position,
    bool attached);

#endif

#endif // NETWORKING_SIMULATION_NETSTATS_H
