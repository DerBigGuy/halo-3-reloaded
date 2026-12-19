// Optional Windows headless test object. Substitute for mp_bots.cpp.obj only in a private probe
// link. No normal build, launcher or CI target compiles this file. It forwards every action to the
// original recorder and ends one offline fixture after twelve seconds of game time.
#ifndef PORT_DIAGNOSTIC_OFFLINE_TEST
#error "This file belongs only in a private offline probe"
#endif
#define port_bot_record_tick diagnostic_original_record_tick
#include "../../sdk/online/mp_bots.cpp"
#undef port_bot_record_tick

extern "C" void PORT_MS_ABI port_exit(int code);

extern "C" void port_bot_record_tick(const void *actions, unsigned long valid_mask, bool authority)
{
    diagnostic_original_record_tick(actions, valid_mask, authority);
    if (!authority || !bot_sim_enabled() || !bot_trainer_enabled() || !g_rec.active) return;
    if (g_rec.last_tick - g_rec.header.first_tick < 360) return;
    rec_end();
    port_write_error("diagnostic fixture: offline recording closed\n");
    port_exit(g_rec.failed || !g_rec.files ? 1 : 0);
}
