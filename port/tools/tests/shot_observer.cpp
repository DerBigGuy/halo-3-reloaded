// Feed the live shot observer with deterministic player and damage callbacks.
// Only the world query (angle and visibility), player table and clock are stand-ins.
#include <cassert>
#include <cstdio>
#include <cstring>
#ifndef _WIN32
#define __cdecl
#endif
#include "../../../include/items/hit_evidence.h"
#include "../../../include/main/port_diagnostics.h"
#undef PD_EVENT
#undef PD_ADD

struct s_player_shot_info { unsigned short identifier; long time; int flags; };
struct player_datum { int player_identifier; s_player_shot_info shots[8]; };
struct s_data_array { player_datum *data; };
static player_datum entries[16];
static s_data_array actors = {entries};
static int tick, angle, records, evidence, counts[PM_COUNT];
static s_data_array *tls_player_data() { return &actors; }
static player_datum *datum_try_and_get_absolute(s_data_array *a, long slot) { return a->data + slot; }
static bool game_engine_has_teams() { return false; }
static bool is_enemy_player(const player_datum *a, const player_datum *b, bool) { return a != b; }
static bool port_is_virtual_bot_player_id(const int *i) { return *i == 3; }
static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static long game_time_get() { return tick; }
static void emit(int code, int a, int b, int c, int d)
{
    printf("%d %d %d %d %d %d\n", tick, code, a, b, c, d);
}
#define PD_EVENT(id,a,b,c,d) emit(id,a,b,c,d)
#define PD_ADD(id,n) (counts[id] += n)

namespace hit_evidence {
extern "C" void __cdecl port_hit_write(const header *h, const void *payload)
{
    assert(h->event == 10);
    const auto &r = *static_cast<const resolution *>(payload);
    assert(r.slot == 1 && (r.kind == 11 || r.kind == 14));
    if (h->shot == 9) assert((r.flags & 128) && !(r.flags & 1));
    ++evidence;
}
}

#include "observer.inc"

static void rec_shot_write(const s_rec_shot &rec)
{
    assert(rec.type == 5);
    ++records;
}
static void bot_shot_context(s_bot_shot &shot, s_data_array *, player_datum *, bool)
{
    shot.rec.err = (unsigned char)angle;
    shot.rec.target = 2;
    shot.rec.state |= 32;
}
static void fire(int slot, unsigned short id, int kind, int tenths, bool early = false)
{
    auto &pl = entries[slot];
    auto &info = pl.shots[0];
    info = {id, tick, kind << 2};
    pl.player_identifier = slot;
    angle = tenths;
    if (early) {
        bot_shot_landed(slot, 2, id);
        bot_shot_landed(slot, 2, id);
    }
    bot_shot_fired(&actors, &pl, slot, info, false);
    g_shots.seen_time[slot] = tick;
}
int main()
{
    g_shots.active = true;
    tick = 100;
    g_shots.last_tick = tick;
    fire(1, 65532, 11, 2, true); // same-tick damage before the shot was polled
    assert(records == 1 && counts[PM_HITS] == 1);
    ++tick;
    g_shots.last_tick = tick;
    fire(1, 6, 11, 3);
    fire(1, 7, 14, 9);
    fire(3, 7, 14, 1); // overlapping number in another player's slot
    fire(1, 8, 14, 10); // rounded down, so outside the strict screening interval
    bot_shot_landed(3, 2, 7);
    bot_shot_landed(1, 1, 7); // self damage cannot qualify
    bot_shot_landed(1, 2, 999); // unrelated projectile
    tick += 2;
    g_shots.last_tick = tick;
    bot_shot_landed(1, 2, 6);
    tick += BOT_SHOT_OPEN_TICKS;
    g_shots.last_tick = tick;
    fire(1, 9, 11, 0);
    bot_shots_close_all();
    bot_shots_close_all(); // a second close must be inert
    assert(counts[PM_SHOTS] == 6 && counts[PM_HITS] == 3);
    assert(records == 6 && evidence == 5);
    assert(g_shots.landed_all[1] == 2 && g_shots.landed_all[3] == 1);
}
