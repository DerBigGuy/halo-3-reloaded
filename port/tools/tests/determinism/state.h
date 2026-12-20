#pragma once

// This header is shared with the CPU fixture. A trace consists solely of
// selected 32-bit values. No C++ padding, addresses, player names or wall time.
namespace n5
{
    static_assert(sizeof(unsigned) == 4 && sizeof(float) == 4, "trace word width");

    struct player
    {
        long team, score, pending, respawn, death, lives;
        unsigned present, attached;
        float position[3], velocity[3], forward[3], up[3], body, shield;
    };

    struct tick
    {
        long applied, number;
        unsigned flags, mask;
        long verify_time;
        unsigned verify_seed;
        long before;
        unsigned seed_before;
        long after;
        unsigned seed_after;
        long map, round, active, state, desired, start, remaining, timer;
        player slots[2];
    };

    class line
    {
        char text[640];
        unsigned used = 0;

        void word(unsigned value)
        {
            text[used++] = ' ';
            for (int shift = 28; shift >= 0; shift -= 4)
                text[used++] = "0123456789abcdef"[(value >> shift) & 15];
        }

        void bits(float value)
        {
            unsigned raw;
            __builtin_memcpy(&raw, &value, sizeof(raw));
            word(raw);
        }

        void vector(const float *v)
        {
            for (unsigned i = 0; i < 3; ++i) bits(v[i]);
        }

    public:
        const char *encode(const tick &t)
        {
            constexpr char prefix[] = "[n5] tick";
            static_assert(sizeof(prefix) + (18 + 2 * 22) * 9 + 1 <= sizeof(text), "trace row capacity");
            used = sizeof(prefix) - 1;
            __builtin_memcpy(text, prefix, used);
            word(t.applied); word(t.number); word(t.flags); word(t.mask);
            word(t.verify_time); word(t.verify_seed); word(t.before); word(t.seed_before);
            word(t.after); word(t.seed_after); word(t.map); word(t.round); word(t.active);
            word(t.state); word(t.desired); word(t.start); word(t.remaining); word(t.timer);
            for (const auto &p : t.slots) {
                word(p.team); word(p.score); word(p.pending); word(p.respawn);
                word(p.death); word(p.lives); word(p.present); word(p.attached);
                vector(p.position); vector(p.velocity); vector(p.forward); vector(p.up);
                bits(p.body); bits(p.shield);
            }
            text[used++] = '\n';
            text[used] = 0;
            return text;
        }
    };
}
