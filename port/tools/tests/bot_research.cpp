#include <cassert>
#include <string.h>
#include "../../sdk/online/bot_research.h"

int main()
{
    s_bot_research m = {};
    m.note("crossstart", 10, 15);
    m.note("crossland", 3, 29);
    for (int reason = 1; reason <= 4; ++reason)
        m.note("crossfail", 4, reason);
    m.note("crossentry", 4, 20);
    m.note("travelstart", 17, 19);
    m.note("travelwhy", 3, 1);
    m.note("travelgain", 42, 2);
    m.note("travelcut", 3, 1);
    m.note("traveldeath", 10, 0);
    m.note("traveltime", 150, 1);
    m.note("crossfloor", 33, 88);
    assert(m.crossStarts == 1 && m.crossLanded == 1 && m.landingTicks == 29);
    assert(m.crossMissed == 1 && m.crossTimeout == 1 && m.crossGroundStall == 1 && m.crossExhausted == 1);
    assert(m.entryStalls == 1 && m.travelStarts == 1 && m.travelRetries == 4 && m.pacingEpisodes == 1);
    assert(m.travelGains == 1 && m.gainTicks == 42 && m.travelInterrupted == 1);
    assert(m.travelDeaths == 1 && m.travelTimeouts == 1);
}
