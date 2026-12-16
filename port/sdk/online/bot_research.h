#pragma once

// Match totals only. Event payloads that represent slots, nodes or coordinates
// never enter the summary. Durations use simulation ticks (30 per second).
struct s_bot_research {
    long crossStarts, crossLanded, landingTicks, crossMissed, crossTimeout, crossGroundStall, crossExhausted;
    long entryStalls, travelStarts, travelGains, travelTimeouts, travelInterrupted, travelDeaths;
    long travelRetries, gainTicks, pacingEpisodes;

    void note(const char *name, long a, long b)
    {
        if (name[0] == 'c') {
            if (!strcmp(name, "crossstart")) ++crossStarts;
            else if (!strcmp(name, "crossentry")) ++entryStalls;
            else if (!strcmp(name, "crossland")) {
                ++crossLanded;
                if (b > 0 && b <= 432000) landingTicks += b;
            } else if (!strcmp(name, "crossfail")) {
                if (b == 1) ++crossMissed;
                if (b == 2) ++crossTimeout;
                if (b == 3) ++crossGroundStall;
                if (b == 4) ++crossExhausted;
            }
        } else if (name[0] == 't') {
            if (!strcmp(name, "travelstart")) { ++travelStarts; return; }
            if (!strcmp(name, "travelwhy")) { pacingEpisodes += b == 1; return; }
            if (!strcmp(name, "travelgain")) {
                ++travelGains;
                if (a > 0 && a <= 150) gainTicks += a;
            } else if (!strcmp(name, "traveltime")) ++travelTimeouts;
            else if (!strcmp(name, "travelcut")) ++travelInterrupted;
            else if (!strcmp(name, "traveldeath")) ++travelDeaths;
            else return;
            if (b > 0 && b <= 150) travelRetries += b;
        }
    }
};
