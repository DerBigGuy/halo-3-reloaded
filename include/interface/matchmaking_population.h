#ifndef INTERFACE_MATCHMAKING_POPULATION_H
#define INTERFACE_MATCHMAKING_POPULATION_H

extern "C" int __cdecl port_live_halo3_population(void);

// Older title storage serves this exact, zero-padded example instead of live statistics.
// Compare decoded entries so a legitimate 32-player server keeps its own counts.
template<class Entry>
inline bool matchmaking_sample_population(long total, const Entry (&entries)[32])
{
    static const long sample[32][2] = {{108,19}, {109,3}, {106,2}, {125,2}, {127,2}, {114,1}};
    if (total != 32)
        return false;
    for (int i = 0; i < 32; ++i)
        if (entries[i].hopper_id != sample[i][0] || entries[i].hopper_population != sample[i][1])
            return false;
    return true;
}

#endif
