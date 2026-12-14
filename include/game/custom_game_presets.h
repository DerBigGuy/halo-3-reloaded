#ifndef GAME_CUSTOM_GAME_PRESETS_H
#define GAME_CUSTOM_GAME_PRESETS_H

#include "game/game_types.h"

namespace custom_presets
{
    // Only the picker sees this range. Game variants sent to other players
    // contain normal editable settings, never a preset ID.
    enum { first_id = 0x10000 };

    // Shield resistance, recharge, vampirism, headshots, multiplier,
    // damage, primary, secondary, grenades, ammo, recharging, pickup,
    // speed, gravity, vehicles, camo, waypoint, aura, colour, radar, range.
    typedef unsigned char player_traits[21];

    struct preset
    {
        e_game_engine_type engine;
        const wchar_t *name;
        const wchar_t *description;
        struct {
            unsigned char teams, minutes, rounds, respawn_on_kill, lives, respawn, suicide, betrayal, spawn_duration;
        } round;
        struct {
            unsigned char team_changes, friendly_fire, booting, grenades, indestructible, weapons, vehicles;
        } map;
        struct {
            unsigned char red, blue, yellow, scoring;
        } powerups;
        const unsigned char *common[5]; // respawn, base, red, blue, yellow
        unsigned short rules[16]; // engine fields in the order documented below
        const unsigned char *special[4];
    };

#include "game/custom_game_presets.inl"

    const long count = sizeof(presets) / sizeof(presets[0]);

    inline const preset *find(e_game_engine_type engine, long id)
    {
        if (id < first_id || id >= first_id + count)
            return 0;
        const preset *entry = &presets[id - first_id];
        return entry->engine == engine ? entry : 0;
    }

    // Use the game's regular variant decoder for validation, sign extension,
    // and engine-specific traits. These are field widths for the version 10
    // multiplayer rules, independent of the host's structure layout.
    struct layout
    {
        unsigned char trait_count;
        unsigned char widths[16];
    };

    static const layout layouts[] = {
        {0, {}},
        // CTF: home requirement, waypoint, flags, respawn, score, sudden death, reset, return.
        {1, {1,2,2,2,6,9,9,6}},
        // Slayer: score, kill, assist, death, suicide, betrayal, leader, elimination,
        // assassination, headshot, melee, stick, splatter, spree.
        {1, {10,5,5,5,5,5,5,5,5,5,5,5,5,5}},
        // Oddball: pickup, effect, score, carry, kill, ball kill, carrier kill, count, spawn, reset.
        {1, {1,1,11,5,5,5,5,2,7,7}},
        // King: opaque, score, movement, order, inside, outside, uncontested, kill.
        {1, {1,10,4,2,5,5,5,5}},
        {0, {}}, // Forge
        // VIP: single, zones, death ends round, score, eight point weights, selection, movement, order, radius.
        {3, {1,1,1,10,5,5,5,5,5,5,5,5,2,4,1,6}},
        // Juggernaut: allies, respawn, zones, score, first, next, movement, order, six point weights, delay.
        {1, {1,1,1,9,2,2,4,1,5,5,5,5,5,5,4}},
        // Territories: sides, lock, respawn, capture, sudden death.
        {2, {1,1,2,7,10}},
        // Assault: reset, mode, respawn, waypoint, score, sudden death, arm, disarm, fuse, reset time.
        {2, {1,2,3,3,6,9,5,5,5,6}},
        // Infection: respawn, havens, next, initial, movement, six point weights.
        {4, {1,2,2,5,7,5,5,5,5,5,5}}
    };

    template<class Writer>
    inline void write_traits(Writer &out, const unsigned char *traits)
    {
        static const unsigned char widths[] = {4,4,3,2,3,4,8,8,2,2,2,2,4,3,2,3,2,3,4,3,3};
        for (unsigned i = 0; i < sizeof(widths); ++i)
            out.write_integer("trait", traits[i], widths[i]);
    }

    template<class Writer>
    inline void write_rules(Writer &out, const preset &entry)
    {
        out.write_bool("built-in", false); // edits can be saved as a personal variant
        out.write_bool("teams", entry.round.teams);
        out.write_bool("reset-players", true);
        out.write_bool("reset-map", true);
        out.write_integer("minutes", entry.round.minutes, 8);
        out.write_integer("rounds", entry.round.rounds, 4);
        out.write_integer("early-victory", 0, 4);
        out.write_bool("inherit-time", false);
        out.write_bool("respawn-with-teammate", false);
        out.write_bool("respawn-at-location", false);
        out.write_bool("respawn-on-kill", entry.round.respawn_on_kill);
        out.write_integer("lives", entry.round.lives, 6);
        out.write_integer("team-lives", 0, 7);
        out.write_integer("respawn", entry.round.respawn, 8);
        out.write_integer("suicide", entry.round.suicide, 8);
        out.write_integer("betrayal", entry.round.betrayal, 8);
        out.write_integer("respawn-growth", 0, 4);
        out.write_integer("respawn-duration", entry.round.spawn_duration, 6);
        write_traits(out, entry.common[0]);
        out.write_bool("observers", false);
        out.write_integer("team-changing", entry.map.team_changes, 2);
        out.write_bool("friendly-fire", entry.map.friendly_fire);
        out.write_bool("booting", entry.map.booting);
        out.write_bool("enemy-voice", false);
        out.write_bool("open-channel", false);
        out.write_bool("dead-player-voice", false);
        out.write_bool("grenades", entry.map.grenades);
        out.write_bool("indestructible", entry.map.indestructible);
        write_traits(out, entry.common[1]);
        out.write_integer("weapon-set", entry.map.weapons, 8);
        out.write_integer("vehicle-set", entry.map.vehicles, 8);
        for (int i = 2; i < 5; ++i)
            write_traits(out, entry.common[i]);
        out.write_integer("red", entry.powerups.red, 7);
        out.write_integer("blue", entry.powerups.blue, 7);
        out.write_integer("yellow", entry.powerups.yellow, 7);
        out.write_integer("team-scoring", entry.powerups.scoring, 3);
        const layout &format = layouts[entry.engine];
        for (unsigned i = 0; i < sizeof(format.widths) && format.widths[i]; ++i)
            out.write_integer("game-setting", entry.rules[i], format.widths[i]);
        for (int i = 0; i < format.trait_count; ++i)
            write_traits(out, entry.special[i]);
    }
}
#endif
