// Match only the unmodified graph and floor bytes used in training. Skip the
// mutable player training record and match header, as in live_profiles.py.
struct s_bot_steering_profile {
    int map;
    unsigned long long survey;
    short from, to;
    unsigned char kind, policy;
};
static const s_bot_steering_profile k_bot_steering_profiles[] = {
#include "mp_bots_trained_edges.inl"
};
static const s_bot_steering_profile *g_bot_profiles;
static int g_bot_profile_count;

static unsigned long long bot_profile_hash(unsigned long long h, const unsigned char *data, unsigned int size)
{
    for (unsigned int i = 0; i < size; ++i)
        h = (h ^ data[i]) * 1099511628211ULL;
    return h;
}

static unsigned long long bot_profile_bind(int map, const unsigned char *nodes, unsigned int bytes,
                             const unsigned char *tail, unsigned int tail_bytes)
{
    unsigned long long h = bot_profile_hash(14695981039346656037ULL, nodes, bytes);
    h = bot_profile_hash(h, tail, tail_bytes);
    g_bot_profiles = nullptr;
    g_bot_profile_count = 0;
    for (const auto &row : k_bot_steering_profiles) {
        if (row.map == map && row.survey == h) {
            if (!g_bot_profiles) g_bot_profiles = &row;
            ++g_bot_profile_count;
        }
    }
    return h;
}

static int bot_profile_mode(int from, int to, int kind)
{
    for (int i = 0; i < g_bot_profile_count; ++i) {
        const auto &row = g_bot_profiles[i];
        if (row.from == from && row.to == to && row.kind == kind)
            return row.policy;
    }
    return 0;
}
