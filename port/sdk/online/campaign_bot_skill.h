#ifndef PORT_ONLINE_CAMPAIGN_BOT_SKILL_H
#define PORT_ONLINE_CAMPAIGN_BOT_SKILL_H

// The mission options encode Easy through Legendary as 0..3. Fall back to Normal.
static inline int campaign_bot_tier(int difficulty)
{
    return difficulty >= 0 && difficulty < 4 ? difficulty : 1;
}

// How a person plays (Halo 3 Reloaded's measured figures; see its mp_bots.cpp k_skill_profiles and k_bot_hand)

struct s_bot_skill {
    float aim_gain;      // 1/s: how fast the crosshair closes on the aim point
    float aim_turn_rate; // rad/s cap on turning
    float lead_accuracy; // share of the shot's flight time it leads by
    float react_ms;      // usual time to notice something
};
static const struct s_bot_skill k_bot_skill[4] = {
    { 9.0f, 6.0f, 0.85f, 275.0f },
    { 10.5f, 6.8f, 0.90f, 262.0f },
    { 12.0f, 7.6f, 0.95f, 250.0f },
    { 13.5f, 8.5f, 1.00f, 238.0f },
};
struct s_bot_hand {
    float steady;     // rad the crosshair wanders by on someone standing still
    float track;      // s: wander added per rad/s the target crosses the view at
    float air;        // rad added while off the ground
    float hurt;       // rad added just after being hit
    float settle;     // share of a swing onto a new target it lands off by
    float lead_slack; // how far its lead strays either side of exact
    int track_delay;  // ticks: how old its read of a moving target is
};
static const struct s_bot_hand k_bot_hand[4] = {
    { 0.0105f, 0.075f, 0.016f, 0.016f, 0.16f, 0.35f, 6 },
    { 0.0095f, 0.068f, 0.014f, 0.014f, 0.14f, 0.30f, 5 },
    { 0.0085f, 0.061f, 0.012f, 0.012f, 0.12f, 0.26f, 5 },
    { 0.0078f, 0.055f, 0.011f, 0.010f, 0.10f, 0.22f, 4 },
};

#endif
