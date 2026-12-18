#ifndef MAIN_PORT_WORLD_DIAGNOSTICS_H
#define MAIN_PORT_WORLD_DIAGNOSTICS_H
#include "main/port_diagnostics.h"

// Order-independent observations for a single synchronous update. Do not hash process-specific
// addresses, padding, datum salts or controller assignments. The engine never consumes this result.
// Separate motion from vitality so a mismatch has a smaller first place to investigate.
struct s_port_diag_world {
    unsigned count = 0;
    unsigned motion = 0;
    unsigned vitality = 0;

    static unsigned mix(unsigned h, int value) {
        h = (h ^ (unsigned)value) * 16777619u;
        return h ^ (h >> 16);
    }

    template<class T>
    void observe(const T &obj) {
        unsigned h = mix(2166136261u, (int)obj.definition_index);
        h = mix(h, pd_scaled(obj.position.x, 1024));
        h = mix(h, pd_scaled(obj.position.y, 1024));
        h = mix(h, pd_scaled(obj.position.z, 1024));
        unsigned health = mix(h, pd_scaled(obj.body_vitality, 4096));
        health = mix(health, pd_scaled(obj.shield_vitality, 4096));
        vitality += health;
        h = mix(h, pd_scaled(obj.linear_velocity.i, 1024));
        h = mix(h, pd_scaled(obj.linear_velocity.j, 1024));
        h = mix(h, pd_scaled(obj.linear_velocity.k, 1024));
        h = mix(h, pd_scaled(obj.forward.i, 4096));
        h = mix(h, pd_scaled(obj.forward.j, 4096));
        motion += mix(h, pd_scaled(obj.forward.k, 4096));
        ++count;
    }
};

#endif
