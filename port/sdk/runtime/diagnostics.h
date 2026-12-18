#ifndef PORT_RUNTIME_DIAGNOSTICS_H
#define PORT_RUNTIME_DIAGNOSTICS_H
#include "port_abi.h"
#include "../../../include/main/port_diagnostics.h"

#define PD_BYTES 32768u
#define PD_HEADER_WORDS 96u
#define PD_METRICS 128u
#define PD_CAPACITY 708u
#define PD_TYPES 128u
#define PD_KINDS 64u
#define PD_CLIP 128u
#define PD_PRE 80u
#define PD_BUCKETS 32u
#define PD_MAGIC 0x58443348u /* H3DX */
#define PD_VERSION 1u
#define PD_PENDING 4
// Keep sixteen windows of retained events locally. Older entries are transmitted only if
// the previous acknowledgement did not cover them. The original 32 KiB page stays intact.
#define PD_HISTORY (PD_CAPACITY * 15u)
#define PD_DISK_BYTES (PD_BYTES + PD_HISTORY * 32u)
#define PD_GZIP_LIMIT (416u * 1024u)
enum { PD_STATE_ACTIVE = 1, PD_STATE_NORMAL, PD_STATE_EXIT, PD_STATE_FAULT, PD_STATE_WATCHDOG, PD_STATE_REVOKED, PD_STATE_INTERRUPTED };
enum { DH_MAGIC, DH_VERSION, DH_SIZE, DH_MODE, DH_STATE, DH_SESSION, DH_SALT, DH_PLATFORM,
       DH_MAJOR, DH_MINOR, DH_PATCH, DH_BETA, DH_ELAPSED, DH_TICK, DH_GAME_MODE, DH_MAP,
       DH_NEXT, DH_BUSY, DH_ERRORS, DH_EXIT_CODE, DH_FAULT, DH_RVA, DH_ACCESS, DH_LOST,
       DH_COALESCED, DH_CPU, DH_BUILD_HASH, DH_TOTAL_MEMORY_MB, DH_MIN_FREE_MB, DH_RECORD_LO,
       DH_FRAME_COUNT, DH_RECORD_HI, DH_FRAMES = 32, DH_CLIP_SEQ = 64, DH_CLIP_MS, DH_CLIP_LEVEL,
       DH_CLIP_CODE, DH_GAME_KEY_LO, DH_GAME_KEY_HI, DH_LAST_ACK, DH_LAST_SEND,
       DH_CAPTURE_EPOCH, DH_CAPTURED, DH_VIEWPORT_WIDTH, DH_VIEWPORT_HEIGHT,
       DH_GPU_VENDOR, DH_GPU_PART, DH_DRIVER, DH_RENDERER, DH_PREV_STATE, DH_PREV_EXIT,
       DH_PREV_FAULT, DH_PREV_BUILD, DH_VERSION_CODES, DH_VERSION_METRICS,
       DH_GROUP_SKIPS, DH_GROUP_SKIPS_REMOTE, DH_GROUP_SKIPS_DECISION, DH_CLIP_BUSY, DH_TORN_CLIP,
       DH_GROUP_COUNT, DH_BAD_SAMPLES, DH_PENDING_CORRUPT, DH_QUEUE_ATTEMPTS, DH_RECOVERY_READS };
typedef struct { unsigned sequence, ms, tick, code, a, b, c, d; } pd_event;
typedef struct {
    unsigned header[PD_HEADER_WORDS];
    unsigned metric[PD_METRICS];
    pd_event events[PD_CAPACITY];
    pd_event latest[PD_TYPES]; // last retained example of each category, even after the ring wraps
    pd_event incident[PD_CLIP];
    unsigned observed[PD_TYPES], fired[PD_KINDS], landed[PD_KINDS];
} pd_page;
typedef struct { pd_page page; pd_event history[PD_HISTORY]; } pd_store;
typedef char pd_check_store[sizeof(pd_store) == PD_DISK_BYTES ? 1 : -1];
typedef char pd_check_size[sizeof(pd_page) == PD_BYTES && PM_COUNT <= PD_METRICS - PD_BUCKETS && PD_COUNT <= PD_TYPES ? 1 : -1];

#if defined(PORT_GAME_DIAGNOSTICS)
void port_diag_boot(void);
void port_diag_watch(void);
void port_diag_finish(int code, int normal);
void port_diag_fault(unsigned kind, unsigned code, unsigned rva, unsigned access);
void port_diag_stack(unsigned rva);
int port_diag_prepare(pd_page *out, unsigned now, int *slot);
unsigned port_diag_history(const pd_page *snapshot, int slot, pd_event *out);
void port_diag_result(int slot, int status);
#else
#define port_diag_boot() ((void)0)
#define port_diag_watch() ((void)0)
#define port_diag_finish(code,normal) ((void)0)
#define port_diag_fault(kind,code,rva,access) ((void)0)
#define port_diag_stack(rva) ((void)0)
#endif
#endif
