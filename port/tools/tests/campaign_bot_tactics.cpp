// clang++ port/tools/tests/campaign_bot_tactics.cpp -o campaign_bot_tactics.exe
#include "../../sdk/online/campaign_bot_tactics.h"
#include <assert.h>

int main()
{
    // Two- and three-bot groups always retain a covering shooter and
    // every member gets a window to move. A lone bot never waits for support.
    bool advanced[3] = {};
    for (long tick = 0; tick < 360; ++tick) {
        bool lead = campaign_cover_turn(0, tick, true);
        bool right = campaign_cover_turn(1, tick, true);
        bool left = campaign_cover_turn(-1, tick, true);
        assert(lead || right);
        assert(!campaign_cover_turn(0, tick, false));
        advanced[0] |= !lead;
        advanced[1] |= !right;
        advanced[2] |= !left;
    }
    assert(advanced[0] && advanced[1] && advanced[2]);

    // Prefer a seat with the leader. Only take a second vehicle for a convoy.
    assert(campaign_seat_role(false, true, true, true, true, false, false));
    assert(campaign_seat_role(false, false, true, true, true, false, false));
    assert(!campaign_seat_role(true, false, false, true, true, false, false));
    assert(!campaign_seat_role(true, false, false, false, false, false, false));
    assert(campaign_seat_role(true, false, false, false, true, false, false));
    assert(campaign_seat_role(true, true, false, false, false, true, true));
    assert(!campaign_seat_role(false, true, false, false, false, false, true));
    for (int type = 0; type <= 10; ++type)
        assert(campaign_enter_prompt(type, 42, 1, 42, 1) == (type == 4 || type == 5));
    assert(!campaign_enter_prompt(4, 42, 2, 42, 1));
    assert(!campaign_enter_prompt(5, 42, 1, 99, 1));

    // Losing the objective prompt resets the wait. A persistent control
    // should never be toggled twice while the squad waits beside it.
    s_campaign_device_use device = {-1, 0, -1};
    assert(!device.update(37, 20));
    assert(!device.update(-1, 34));
    assert(!device.update(37, 35));
    assert(!device.update(37, 49));
    assert(device.update(37, 50));
    assert(!device.update(37, 80));
    assert(!device.update(38, 81));
    assert(device.update(38, 96));
    return 0;
}
