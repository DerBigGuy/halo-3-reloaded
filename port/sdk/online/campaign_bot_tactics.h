#ifndef PORT_ONLINE_CAMPAIGN_BOT_TACTICS_H
#define PORT_ONLINE_CAMPAIGN_BOT_TACTICS_H

// Alternate bounds. Keep at least one shooter covering. The first
// flank advances, the second follows, then both cover the lead shooter.
static inline bool campaign_cover_turn(int flank, long now, bool support)
{
    if (!support)
        return false;
    long phase = (now / 60) % 3;
    return flank == 0 ? phase != 2 : (flank > 0 ? phase == 2 : phase != 1);
}

static inline bool campaign_seat_role(bool driver, bool gunner, bool driven, bool human_aboard,
    bool convoy, bool fighting, bool turret)
{
    if (turret)
        return fighting && (driver || gunner);
    if (driver)
        return convoy && !human_aboard;
    if (human_aboard)
        return true;
    return gunner && (driven || fighting);
}

// Only act on the exact prompt. A changed interaction can mean a different
// seat, an unrelated control, or swapping out the player's current weapon.
static inline bool campaign_enter_prompt(int type, long object, short seat, long wanted, short wanted_seat)
{
    return (type == 4 || type == 5) && object == wanted && seat == wanted_seat;
}

struct s_campaign_device_use {
    long current, since, used;

    bool update(long object, long now)
    {
        if (object == -1 || used == object) {
            current = -1;
            return false;
        }
        if (object != current) {
            current = object;
            since = now;
        }
        if (now - since < 15)
            return false;
        used = object;
        return true;
    }
};
#endif
