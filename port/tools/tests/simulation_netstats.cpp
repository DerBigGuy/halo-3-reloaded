// Standalone checks for diagnostic accounting. The exit code is the first failing line.
#include "networking/simulation_netstats.h"

#define CHECK(condition) do { if (!(condition)) return __LINE__; } while (0)

int main()
{
    s_netstats_frame_time frame = {};
    frame.reset(100);
    frame.mark(_net_ticks, 105);
    frame.mark(_net_ai, 110);
    frame.mark(_net_ticks, 190);
    frame.mark(_net_objects, 195);
    frame.mark(_net_ticks, 215);
    frame.mark(_net_render_wait, 217);
    frame.mark(_net_receive, 228);
    frame.mark(_net_other, 231);
    CHECK(frame.ms[_net_ticks] == 12);
    CHECK(frame.ms[_net_ai] == 80);
    CHECK(frame.ms[_net_objects] == 20);
    CHECK(frame.ms[_net_render_wait] == 11);
    CHECK(frame.ms[_net_receive] == 3);
    unsigned long total = 0;
    for (int i = 0; i < k_netstats_phase_count; ++i) total += frame.ms[i];
    CHECK(total == 131);
    frame.reset(~0UL - 4);
    frame.mark(_net_ticks, 5);
    CHECK(frame.ms[_net_other] == 10 && frame.ms[_net_ai] == 0);

    s_netstats_tick_gap gap = {};
    CHECK(!gap.update(60, 0, false));
    CHECK(!gap.update(39, 0, false));
    CHECK(gap.update(1, 0, false));
    CHECK(!gap.update(17, 0, false));
    CHECK(gap.count == 1 && gap.longest == 117);
    CHECK(!gap.update(5, 1, false) && !gap.duration);
    CHECK(!gap.update(99, 0, false));
    CHECK(!gap.update(100, 0, false) && !gap.duration);
    CHECK(!gap.update(99, 0, false));
    CHECK(!gap.update(5, 0, true) && !gap.duration);
    CHECK(!gap.update(50, 0, false));
    CHECK(gap.update(50, 0, false));
    CHECK(gap.count == 2 && gap.longest == 117);
    return 0;
}
