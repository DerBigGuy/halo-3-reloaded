#ifndef PORT_ONLINE_CAMPAIGN_BOT_COUNT_H
#define PORT_ONLINE_CAMPAIGN_BOT_COUNT_H

// Membership can lag local sign-ins. Reserve one open slot on System Link and Halo 3 Online
// so another human can join even when all requested bots have signed in.
static inline long campaign_bot_count(long requested, long people, long local_people, int four_player, int networked)
{
    if (local_people < 1)
        return 0;
    if (people < local_people)
        people = local_people;
    long room = (networked ? 3 : 4) - people;
    const long local_room = (four_player ? 4 : 2) - local_people;
    if (room > local_room)
        room = local_room;
    if (room <= 0 || requested <= 0)
        return 0;
    return requested < room ? requested : room;
}

#endif
