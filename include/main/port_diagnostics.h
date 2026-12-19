#ifndef MAIN_PORT_DIAGNOSTICS_H
#define MAIN_PORT_DIAGNOSTICS_H

// Avoid undefined casts on NaN or extreme values coming from faulty physics.
static inline int pd_scaled(float value, float scale)
{
    const float v = value * scale;
    return v > -2147483520.0f && v < 2147483520.0f ? (int)v : (-2147483647 - 1);
}

// The wire vocabulary is numeric and append-only. No strings, user IDs, paths, packet contents,
// text input, device names, physical addresses or voice data may enter these records.
enum e_port_diag_event {
    PD_BOOT = 1, PD_MAIN, PD_RETURN, PD_EXIT, PD_SETTINGS,
    PD_BUILD, PD_MEMORY, PD_WINDOW, PD_DISPLAY, PD_GPU,
    PD_FRAME, PD_GPU_TIME, PD_PIPELINE, PD_PRESENT, PD_GPU_ERROR,
    PD_AUDIO, PD_VOICE, PD_INPUT, PD_DEVICE, PD_BIND,
    PD_SESSION, PD_SEARCH, PD_JOIN, PD_RELAY, PD_INVITE,
    PD_LIVE, PD_TRANSFER, PD_WORLD, PD_TICK, PD_PEER,
    PD_CORRECTION, PD_PREDICTION, PD_SYNC, PD_COOP, PD_CHECKPOINT,
    PD_SCRIPT, PD_STREAM, PD_MAP, PD_UI, PD_STORAGE,
    PD_SAVE, PD_PROGRESS, PD_SPAWN, PD_DEATH, PD_OBJECTIVE,
    PD_VEHICLE, PD_MOVEMENT, PD_COLLISION, PD_WEAPON, PD_DAMAGE,
    PD_BOT, PD_ROUTE, PD_TEAM, PD_COMBAT, PD_FAILURE,
    PD_TRIGGER, PD_PROJECTILE, PD_RESOLUTION, PD_TEMPER, PD_TRAVERSAL,
    PD_MATCH, PD_REPLICATION, PD_INTERACTION,
    PD_CLOCK, PD_RECOVERY, PD_INCIDENT, PD_ALLOCATION, PD_DEVICE_MEMORY,
    PD_RENDERER, PD_PASS, PD_GRAPHICS, PD_LOAD, PD_PACING,
    PD_INPUT_TIME, PD_PAD, PD_MOUSE, PD_ASSIST, PD_REJECT,
    PD_LOCAL_MOTION, PD_SPEED, PD_CONTROL, PD_CONTACT, PD_SURFACE,
    PD_TRAIT, PD_DRIVE, PD_WHEEL, PD_IMPULSE, PD_TELEPORT,
    PD_BOT_VIEW, PD_CHOICE, PD_CANDIDATE, PD_GOAL, PD_PATH,
    PD_GRAPH, PD_LINK, PD_SIGHT, PD_PLAN, PD_COMMIT,
    PD_PARTICIPANT, PD_PACKET, PD_CHANNEL, PD_POSITION, PD_ENTITY,
    PD_ARRIVAL, PD_MIGRATE, PD_DISCONNECT, PD_LINK_STATE, PD_CHECKSUM,
    PD_MISSION, PD_ENCOUNTER, PD_VOLUME, PD_SCRIPT_ERROR, PD_RESTORE,
    PD_MODE, PD_SCORE, PD_EQUIPMENT, PD_AIM, PD_BURST,
    PD_CAPTURE, PD_UPLOAD, PD_QUALITY, PD_BLOCK, PD_THREAD,
    PD_VERIFY, PD_SUPPORT, PD_ASSIST_DELTA, PD_GPU_PASS,
    PD_COUNT
};

enum e_port_diag_metric {
    PM_PRESENT, PM_FRAME_16, PM_FRAME_33, PM_FRAME_50, PM_FRAME_100, PM_FRAME_250,
    PM_FRAME_WORST_US, PM_GPU_WORST_US, PM_SHADER_BUILDS, PM_GPU_ERRORS,
    PM_AUDIO_UNDERRUNS, PM_VOICE_PACKETS, PM_VOICE_DROPS, PM_INPUT_POLLS,
    PM_INPUT_SUBMITS, PM_INPUT_MAX_MS, PM_GAME_TICKS, PM_SIM_MAX_MS,
    PM_NETWORK_SAMPLES, PM_PING_MAX, PM_JITTER_MAX, PM_LOSS_MAX,
    PM_POSITION_UPDATES, PM_WARPS, PM_STALLS, PM_JOINS, PM_SEARCHES, PM_HTTP_ERRORS,
    PM_MAP_LOADS, PM_CHECKPOINTS, PM_STREAM_FAILURES, PM_STORAGE_ERRORS, PM_SAVES,
    PM_UI_CHANGES, PM_SPAWNS, PM_DEATHS, PM_JUMPS, PM_LANDINGS, PM_VEHICLE_TICKS,
    PM_SHOTS, PM_HITS, PM_BOT_ACTIONS, PM_BOT_FAILURES, PM_TELEMETRY_ERRORS,
    PM_RECORD_DROPS, PM_DEVICE_CHANGES, PM_FRAME_OVER250, PM_GPU_ALLOC_FAILURES,
    PM_JUMP_REQUESTS, PM_QUEUE_REJECTIONS, PM_COLLISIONS, PM_ROUND_ENDS, PM_CANCELLED_SAVES,
    PM_SCRIPT_FAILURES, PM_CROSSINGS, PM_CROSS_LANDED, PM_CROSS_FAILED, PM_FRAME_GAPS,
    PM_PROJECTILE_STEPS, PM_PROJECTILE_CONTACTS, PM_TRIGGER_EVENTS, PM_INPUT_BLOCKED,
    PM_RECORD_OMISSIONS, PM_MEMORY_FAILURES, PM_STREAM_MAX_MS, PM_STREAM_READS,
    PM_INPUT_PRESENT_MAX_US, PM_PACKET_REORDERS, PM_PACKET_LATE, PM_PACKET_LOSS,
    PM_REPLICATION_MAX_MS, PM_INPUT_ARRIVAL_MAX_MS, PM_MIGRATIONS, PM_DISCONNECTS,
    PM_CHECKSUM_ERRORS, PM_TRIGGER_VOLUMES, PM_ENCOUNTERS, PM_RECORD_ATTEMPTS,
    PM_RECORD_COMPLETE, PM_UPLOAD_ATTEMPTS, PM_UPLOAD_SUCCESS, PM_UPLOAD_FAILED,
    PM_UPLOAD_RETRIED, PM_GAME_ALLOC_KIB, PM_GAME_FREE_KIB, PM_STORAGE_MAX_US,
    PM_PIPELINE_MAX_US, PM_CAPTURE_SAMPLES, PM_CAPTURE_US, PM_CAPTURE_WORST_US,
    PM_INCIDENTS, PM_INCIDENTS_SUPPRESSED, PM_INCIDENTS_REPLACED,
    PM_GPU_PASS_WORST_US, PM_ASSIST_ADJUSTMENTS, PM_VERIFICATIONS,
    PM_COUNT
};

#if defined(PORT_GAME_DIAGNOSTICS) && (!defined(_XBOX) || defined(__clang__))
#ifdef __cplusplus
extern "C" {
#endif
#ifdef PORT_MS_ABI
#define PD_CALL PORT_MS_ABI
#else
#define PD_CALL __cdecl
#endif
int PD_CALL port_diag_enabled(void);
int PD_CALL port_diag_group(unsigned group, unsigned interval_ms);
void PD_CALL port_diag_event(unsigned code, int a, int b, int c, int d);
void PD_CALL port_diag_add(unsigned metric, unsigned n);
void PD_CALL port_diag_max(unsigned metric, unsigned n);
void PD_CALL port_diag_tick(int tick, int mode, int map);
void PD_CALL port_diag_present(void);
void PD_CALL port_diag_game(unsigned long long game_instance, int map, int engine);
int PD_CALL port_diag_recording(unsigned *key, int sharing, int trainer);
void PD_CALL port_diag_input(int stage);
unsigned PD_CALL port_diag_timer(void);
void PD_CALL port_diag_revoke(void);
#undef PD_CALL
#ifdef __cplusplus
}
#endif
#define PD_EVENT(id,a,b,c,d) do { if (port_diag_enabled()) port_diag_event(id,(int)(a),(int)(b),(int)(c),(int)(d)); } while (0)
#define PD_ADD(id,n) port_diag_add(id,(unsigned)(n))
#define PD_MAX(id,n) port_diag_max(id,(unsigned)(n))
#else
#define PD_EVENT(id,a,b,c,d) ((void)0)
#define PD_ADD(id,n) ((void)0)
#define PD_MAX(id,n) ((void)0)
#define port_diag_enabled() 0
#define port_diag_group(group,interval_ms) 0
#define port_diag_tick(tick,mode,map) ((void)0)
#define port_diag_present() ((void)0)
#define port_diag_game(game,map,engine) ((void)0)
#define port_diag_recording(key,sharing,trainer) 0
#define port_diag_input(stage) ((void)0)
#define port_diag_timer() 0u
#define port_diag_revoke() ((void)0)
#endif
#endif
