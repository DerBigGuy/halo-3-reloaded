// Per-bot, directed floor crossings. Keep neighbouring failures together so
// trying a second exit cannot immediately erase the first. Never ban an exit.
struct s_portal_history {
    struct entry { short from, to; long tick; int strikes; } recent[4];

    static bool active(const entry &e, long now) {
        return e.strikes && now >= e.tick && now - e.tick < 180;
    }
    bool any(long now) const {
        for (const auto &e : recent)
            if (active(e, now)) return true;
        return false;
    }
    void note(short from, short to, long now) {
        if (from < 0 || to < 0 || from == to) return;
        entry *replace = &recent[0];
        for (auto &e : recent) {
            if (active(e, now) && e.from == from && e.to == to) {
                // Several guards can report one collision on successive ticks.
                if (now - e.tick >= 20) {
                    if (e.strikes < 3) ++e.strikes;
                    e.tick = now;
                }
                return;
            }
            if (!active(e, now) || (active(*replace, now) && e.tick < replace->tick))
                replace = &e;
        }
        *replace = {from, to, now, 1};
    }
    float cost(int from, int to, long now) const {
        for (const auto &e : recent)
            if (e.from == from && e.to == to && active(e, now))
                return (4.5f + 2.0f * (e.strikes - 1)) * (180 - (now - e.tick)) / 180.0f;
        return 0;
    }
};
