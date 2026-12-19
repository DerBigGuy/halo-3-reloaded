#pragma once

// PC simulation thread only. All identifiers are ephemeral game handles or player slots.
// Little endian wire format, decoded by port/tools/hit_evidence.py. No object memory dumps.
namespace hit_evidence {
#pragma pack(push, 1)
struct header { unsigned char type, size, version, event; int tick, shot, projectile; };
struct fire { int weapon, owner, user, slot, barrel, kind, create, forced, predicted; float error; };
struct launch { int weapon, owner, user, slot, kind, zoom, current_motion, skip_cone, assist;
    float origin[3], aim[3], ray[3], velocity[3], cone, distribution, scale; };
struct step { int kind, continuing, type, target, node, biped, region;
    float fraction, start[3], end[3]; };
struct damage { int target, node, region, material, removed; float shield, shield_after, body, body_after; };
struct finish { int predicted; };
struct context { int slot, kind, target, target_unit, flags;
    float eye[3], aim[3], velocity[3], chest[3], target_velocity[3]; };
struct queue { int weapon, slot, kind, barrel, host_live, simulation, accepted, predicted_count,
    projectile_count, impact_count, assist_target, primary, prediction_type, skip_error; float aim[3]; };
struct candidate { int target, slot, contact, recovered, node, region, parent;
    float limit, fraction, start[3], delta[3], position[3], velocity[3], radius, crouch, shield, body; };
struct resolution { int slot, kind, victim, flags, delay; };
// Independent bounded match diagnostics, events 11 and above.
struct runtime { int elapsed_ms, frames, worst_ms, over50, over100, over250, poll_count, poll_max_ms,
    corrections, warps, peers, ping_ms, jitter_ms, loss_permille, saturated, backoff, throttles, audio_underruns; };
struct decision { short slot, mode, task, weight, target, goal, from, step, index, length, skill, riding;
    float destination[3], velocity[3]; };
struct incident { int slot, code, a, b; };
struct recording_key { unsigned int lo, hi; };
struct totals { unsigned int written, dropped; };
#pragma pack(pop)
static_assert(sizeof(header) == 16 && sizeof(float) == 4, "hit evidence wire ABI");
extern "C" int __cdecl port_diagnostic_epoch();
extern "C" bool __cdecl port_hit_player(int player);
extern "C" bool __cdecl port_hit_active(int projectile);
extern "C" void __cdecl port_hit_write(const header *, const void *);
extern "C" void __cdecl port_hit_candidate(int projectile, const candidate *test);

template<class T> inline void record(int event, int tick, int shot, int projectile, const T &payload)
{
    static_assert(sizeof(header) + sizeof(T) < 256, "event too large");
    const header h = {6, sizeof(header) + sizeof(T), 1, (unsigned char)event, tick, shot, projectile};
    port_hit_write(&h, &payload);
}
}
