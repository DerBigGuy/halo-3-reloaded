// One bounded optional BREC chunk per recording. No allocation or I/O while firing.
#include "../../../include/main/port_diagnostics.h"
static_assert(BOT_REC_FLUSH_BYTES + 112 * 1024 <= BOT_REC_BUFFER, "evidence chunk must fit");
static struct {
    unsigned char data[BOT_REC_FLUSH_BYTES];
    unsigned int used;
    unsigned char timeline[112 * 1024];
    unsigned int timeline_used;
    int incident_tick[16];
    hit_evidence::totals counts;
    int projectiles[256]; // salted handle + separate occupancy
    bool tracked[256];
    int shot[256];
} g_evidence;
} // namespace

static unsigned int g_diagnostic_epoch;
namespace hit_evidence {
extern "C" int __cdecl port_diagnostic_epoch()
{
    return g_rec.active ? (int)g_diagnostic_epoch : 0;
}
extern "C" bool __cdecl port_hit_player(int player)
{
    if (!g_rec.active || player == -1 || (!g_rec.header.authority && (player & 65535) != g_rec.header.self_abs))
        return false;
    s_data_array *players = tls_player_data();
    auto *pl = players ? (player_datum *)datum_try_and_get(players, player) : nullptr;
    return pl && !port_is_virtual_bot_player_id(&pl->player_identifier);
}

extern "C" bool __cdecl port_hit_active(int projectile)
{
    const unsigned i = projectile & 255;
    return g_rec.active && g_evidence.tracked[i] && g_evidence.projectiles[i] == projectile;
}

extern "C" void __cdecl port_hit_candidate(int projectile, const candidate *test)
{
    record(9, game_time_get(), g_evidence.shot[projectile & 255], projectile, *test);
}

extern "C" void __cdecl port_hit_write(const header *h, const void *payload)
{
    if (!g_rec.active) return;
    auto &e = g_evidence;
    if (h->event >= 11) {
        if (e.timeline_used + h->size > sizeof(e.timeline)) {
            ++e.counts.dropped;
            PD_ADD(PM_RECORD_DROPS, 1);
            return;
        }
        unsigned char *dst = e.timeline + e.timeline_used;
        memcpy(dst, h, sizeof(*h));
        memcpy(dst + sizeof(*h), payload, h->size - sizeof(*h));
        e.timeline_used += h->size;
        ++e.counts.written;
        return;
    }
    const unsigned i = h->projectile & 255;
    if (h->event == 5 && port_hit_active(h->projectile)) e.tracked[i] = false;
    if (e.used + h->size + sizeof(header) + sizeof(totals) > sizeof(e.data)) {
        ++e.counts.dropped;
        PD_ADD(PM_RECORD_DROPS, 1);
        return;
    }
    if (h->event == 2 && h->projectile != -1) {
        if (e.tracked[i]) { ++e.counts.dropped; PD_ADD(PM_RECORD_DROPS, 1); }
        e.tracked[i] = true;
        e.shot[i] = h->shot;
        e.projectiles[i] = h->projectile;
    }
    memcpy(e.data + e.used, h, sizeof(*h));
    memcpy(e.data + e.used + sizeof(*h), payload, h->size - sizeof(*h));
    e.used += h->size;
    ++e.counts.written;
}
}

namespace {
static bool rec_evidence_flush()
{
    if ((!g_evidence.used && !g_evidence.timeline_used) || !g_rec.files || g_rec.failed || g_rec.files >= 64) return false;
    const hit_evidence::header footer = {6, 24, 1, 7, (int)g_rec.last_tick, -1, -1};
    rec_put(g_evidence.data, g_evidence.used);
    rec_put(g_evidence.timeline, g_evidence.timeline_used);
    rec_put(&footer, sizeof(footer));
    rec_put(&g_evidence.counts, sizeof(g_evidence.counts));
    const long files = g_rec.files;
    rec_flush();
    return g_rec.files > files;
}
