// What the game type asks of a bot right now (see "The objective").
enum e_team_area { _team_hill, _team_territory, _team_hunter, _team_protect, _team_loose };

enum e_bot_task {
    _bot_task_none = 0,
    _bot_task_take,   // go and pick something up, or touch it: a flag, the bomb, the ball
    _bot_task_carry,  // carrying it: run it to where it scores
    _bot_task_stand,  // be inside an area: a hill, a territory, the place the bomb is armed or disarmed, a dropped flag
    _bot_task_guard,  // stay around a place and hold the ground there
    _bot_task_escort, // stay around a teammate
    _bot_task_hunt,   // go after an enemy the game marks for everyone: whoever has the flag, the ball, the VIP
    _bot_task_board,  // walk to a vehicle's seat and get in (see mp_bots_vehicles.inl)
};
struct s_bot_task {
    int kind;
    int weight;         // 1: between fights. 2: before a fight (the bot keeps going, shooting as it goes)
    real_point3d pos;
    float radius;       // stand: near enough, when there is no area. guard, escort: how far from it to range
    const c_area *area; // stand: the area to be inside
    long object_index;  // take: the thing. escort, hunt: the unit
    long player_abs;    // hunt: who (shot first when in view)
    int key;            // which of several it is about (a territory), for teammates to share them out
    bool shy;           // keeps away from the enemy rather than going to find them (it carries the ball, it is the VIP)
    bool directed;      // the team's projected post, already updated on the shared tick
    bool has_dest;      // hunt: where the one hunted is making for (the flag or bomb carrier's goal), to cut them off
    unsigned char advice; // retained route and priority hints for this task only
    real_point3d dest;
};

static void obj_task(s_bot_task *t, int kind, int weight, const real_point3d &pos)
{
    memset(t, 0, sizeof(*t));
    t->kind = kind;
    t->weight = weight;
    t->pos = pos;
    t->object_index = NONE;
    t->player_abs = NONE;
    t->key = -1;
}
