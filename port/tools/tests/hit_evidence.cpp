// CPU-only exercise of the actual writer, including player policy and saturation.
#include <cassert>
#include <cstdio>
#include <cstring>
#include "../../../include/items/hit_evidence.h"

namespace {
constexpr unsigned BOT_REC_FLUSH_BYTES = 384 * 1024;
constexpr unsigned BOT_REC_BUFFER = 512 * 1024;
struct player_datum { bool player_identifier; };
struct s_data_array { player_datum players[2]; };
s_data_array players = {{{false}, {true}}};
s_data_array *tls_player_data() { return &players; }
player_datum *datum_try_and_get(s_data_array *p, int n) { return n < 0 || n >= 2 ? nullptr : &p->players[n]; }
bool port_is_virtual_bot_player_id(bool *bot) { return *bot; }
int game_time_get() { return 10; }
struct {
    bool active;
    struct { bool authority; int self_abs; } header;
    int files, last_tick;
    bool failed;
} g_rec;
FILE *sink;
void rec_put(const void *p, unsigned n) { assert(fwrite(p, 1, n, sink) == n); }
void rec_flush() { ++g_rec.files; }
#include "../../sdk/online/mp_bots_evidence.inl"
}

int main(int argc, char **argv)
{
    using namespace hit_evidence;
    assert(argc == 2 || argc == 3);
    assert(!port_hit_player(0));
    g_rec.active = true;
    g_rec.header.self_abs = 1;
    assert(!port_hit_player(0));
    g_rec.header.authority = true;
    assert(port_hit_player(0) && !port_hit_player(1) && !port_hit_player(-1));
    g_rec.files = 1;
    g_rec.last_tick = 11;
    assert(!rec_evidence_flush());
    if (argc == 3) {
        // The native diagnostics fixture fills its random key with 0x0b.
        record(19, 9, -1, -1, recording_key{0x0b0b0b0b, 0x0b0b0b0b});
    }
    record(8, 10, -1, -1, queue{});
    record(1, 10, 5, -1, fire{8, 9, 0, 0, 0, 11, 1, 0, 0, .02f});
    launch l = {};
    l.weapon = 8;
    l.kind = 11;
    l.ray[2] = .125f;
    record(2, 10, 5, -258, l);
    assert(port_hit_active(-258) && !port_hit_active(-2));
    candidate c = {};
    c.target = 100;
    c.limit = 1.0f;
    c.recovered = c.contact = 1;
    port_hit_candidate(-258, &c);
    step s = {};
    s.kind = 11;
    s.type = 4;
    s.target = 100;
    s.biped = 1;
    record(3, 10, 5, -258, s);
    record(4, 10, 5, -258, damage{100, 0, 0, 0, 0, .5f, .25f, 1, 1});
    record(5, 10, 5, -258, finish{0});
    assert(!port_hit_active(-258));
    record(6, 10, 5, -1, context{});
    record(10, 10, 5, -1, resolution{0, 11, 2, 3, 0});
    hit_evidence::runtime window = {};
    window.frames = 300;
    window.warps = 2;
    window.ping_ms = 45;
    record(11, 150, -1, -1, window);
    decision bot = {};
    bot.goal = 709;
    bot.step = 31;
    record(12, 150, -1, -1, bot);
    record(13, 150, -1, -1, incident{2, 1, 709, 31});
    sink = fopen(argv[1], "wb");
    assert(sink && rec_evidence_flush());
    fclose(sink);
    for (int i = 0; i < 5000; ++i) record(6, i, i, -1, context{});
    assert(g_evidence.counts.dropped > 0 && g_evidence.used + 24 <= sizeof(g_evidence.data));
    unsigned prior = g_evidence.timeline_used;
    record(13, 160, -1, -1, incident{2, 1, 709, 31});
    assert(g_evidence.timeline_used > prior);
    g_rec.files = 64;
    assert(!rec_evidence_flush());
}
