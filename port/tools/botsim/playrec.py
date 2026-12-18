#!/usr/bin/env python3
"""How the trainer fights: reads the play recordings and says what they show.

    python port/tools/botsim/playrec.py                  the game's own data folder (%LOCALAPPDATA%/halo3/bot_training)
    python port/tools/botsim/playrec.py sim              the simulation's folder (paths.py)
    python port/tools/botsim/playrec.py <folder> [<folder>]

With two folders the reports are printed side by side: the player's play against a bot's (a simulation run with
HALO3_BOT_SIM_TRAINER=1 records the bot that plays for the host), which is how a change to the bots' fighting is
judged against the way the player fights.

The files are written by the play recorder in port/sdk/online/mp_bots.cpp (s_rec_header and the records after it):
the player's input and state every tick, every other player ten times a second, and deaths, spawns and hits taken.
"""
import glob
import math
import os
import bisect
import struct
import sys

import paths

HEADER = struct.Struct("<IHHiIiiHBBiIB5BBx")
SELF = struct.Struct("<BBHi3f3f2fbbBBIbb2bBBHHhhBB4bHbBh")
WORLD = struct.Struct("<BBhi")
OTHER = struct.Struct("<BB3hbbBBHh")
EVENT = struct.Struct("<BBbBi3f")
WEAPON = struct.Struct("<BBBBHhhh7f")
SHOT = struct.Struct("<BBBbiHBbHBBBB")  # type 5 (mp_bots_shots.inl): one shot of any player, on the host's machine
TICKS = 30.0

# action flags (player_action.flags), checked against a person's recordings: jump presses match leaving the ground,
# grenade presses match the grenade count dropping, bit 6 is set exactly while the trigger is held.
F_CROUCH, F_JUMP, F_EQUIPMENT, F_MELEE, F_FIRE, F_GRENADE = 1 << 0, 1 << 1, 1 << 4, 1 << 5, 1 << 6, 1 << 28
# self state
S_GROUND, S_VEHICLE, S_CROUCHED, S_ZOOMED, S_DUAL, S_EQUIPMENT, S_PICKUP = 1, 2, 4, 8, 16, 32, 64
# other state
O_ENEMY, O_SIGHT, O_VEHICLE, O_CROUCHED, O_FIRING, O_ZOOMED, O_BOT = 1, 2, 4, 8, 16, 32, 64
# shot state
H_LANDED, H_ENEMY, H_BOT, H_ZOOMED, H_VEHICLE, H_SIGHT, H_CROUCHED = 1, 2, 4, 8, 16, 32, 64


def weapon_name(w):
    """A weapon from what its tag says (numbers differ from map to map, the tag's values do not)."""
    zooms, melee, rounds, total, mp_type, rps, zoom_max, aa_angle, aa_range, aa_fall, mag_range, deviation = w
    key = "%s%d rounds, %.0f a second, aim %.1f/%.1f%s" % ("melee, " if melee else "", rounds, rps, aa_range, aa_fall,
                                                         ", scope x%.0f" % zoom_max if zooms else "")
    return KNOWN.get(key, key)


# Filled in from recordings as weapons are met (the key is what weapon_name builds).
KNOWN = {
    "32 rounds, 10 a second, aim 15.0/7.5": "assault rifle",
    "36 rounds, 15 a second, aim 17.0/10.5, scope x2": "battle rifle",
    "6 rounds, 0 a second, aim 15.0/7.5": "brute shot",
    "6 rounds, 0 a second, aim 5.5/2.8": "shotgun",
    "5 rounds, 0 a second, aim 7.0/3.5": "mauler",
    "4 rounds, 0 a second, aim 10.0/5.0, scope x9": "sniper rifle",
    "60 rounds, 15 a second, aim 12.0/6.0": "smg",
    "40 rounds, 8 a second, aim 12.0/6.0": "spiker",
    "0 rounds, 9 a second, aim 12.0/6.0": "plasma rifle",
    "19 rounds, 10 a second, aim 14.0/12.0": "needler",
    "2 rounds, 0 a second, aim 25.0/12.5, scope x2": "rocket launcher",
    "8 rounds, 0 a second, aim 60.0/50.0": "missile pod",
    "0 rounds, 20 a second, aim 25.0/12.5, scope x2": "spartan laser",
    "400 rounds, 10 a second, aim 30.0/15.0": "machine gun turret",
}


class Match:
    def __init__(self, key):
        self.key = key
        self.header = None
        self.selfs = []    # (tick, state, action_flags, pos, vel, yaw, pitch, mx, my, primary, secondary, flags, zoom,
                           #  grenade, shield, body, weapon, weapon2, loaded, reserve, grenades, vehicle, kills)
        self.worlds = {}   # tick -> [(abs, state, pos, yaw, pitch, shield, body, weapon, kills)]
        self.events = []   # (tick, kind, a, amount, pos)
        self.weapons = {}  # def -> tuple
        self.shots = []    # every player's shots (files from December 2026 on, host's machine only)


def load(folder):
    matches = {}
    for path in sorted(glob.glob(os.path.join(folder, "*.rec"))):
        data = open(path, "rb").read()
        if len(data) < HEADER.size or data[:4] != b"BREC":
            continue
        h = HEADER.unpack_from(data, 0)
        (magic, version, header_size, map_id, layout, engine, started, chunk, team_game, authority, first_tick, size,
         self_abs) = h[:13]
        sizes = h[13:18]
        shot_size = h[18]
        if version != 1 or list(sizes) != [SELF.size, WORLD.size, OTHER.size, EVENT.size, WEAPON.size]:
            print("skipped (another version):", path)
            continue
        m = matches.setdefault((map_id, started), Match((map_id, started)))
        m.header = dict(map_id=map_id, layout=layout, engine=engine, started=started, team_game=team_game,
                        authority=authority, self_abs=self_abs)
        at, end = header_size, min(len(data), header_size + size)
        while at < end:
            kind = data[at]
            if kind == 1:
                r = SELF.unpack_from(data, at)
                at += SELF.size
                m.selfs.append(dict(tick=r[3], state=r[1], action_flags=r[2], pos=r[4:7], vel=r[7:10], yaw=r[10],
                                    pitch=r[11], mx=r[12] / 127.0, my=r[13] / 127.0, primary=r[14] / 255.0,
                                    secondary=r[15] / 255.0, flags=r[16], zoom=r[17], grenade=r[18],
                                    shield=r[21] / 255.0, body=r[22] / 255.0, weapon=r[23], weapon2=r[24],
                                    loaded=r[25], reserve=r[26], grenades=r[29:33], vehicle=r[33], seat=r[34],
                                    kills=r[36]))
            elif kind == 2:
                _, count, _, tick = WORLD.unpack_from(data, at)
                at += WORLD.size
                others = []
                for _ in range(count):
                    o = OTHER.unpack_from(data, at)
                    at += OTHER.size
                    others.append(dict(abs=o[0], state=o[1], pos=(o[2] / 50.0, o[3] / 50.0, o[4] / 50.0),
                                       yaw=o[5] * math.pi / 127.0, pitch=o[6] * math.pi / 127.0, shield=o[7] / 255.0,
                                       body=o[8] / 255.0, weapon=o[9], kills=o[10]))
                m.worlds[tick] = others
            elif kind == 3:
                r = EVENT.unpack_from(data, at)
                at += EVENT.size
                m.events.append(dict(tick=r[4], kind=r[1], a=r[2], amount=r[3] / 255.0 * 2.0, pos=r[5:8], raw=r[3]))
            elif kind == 4:
                r = WEAPON.unpack_from(data, at)
                at += WEAPON.size
                m.weapons[r[4]] = (r[1], r[2]) + r[5:15]
            elif kind == 6 and at + 2 <= end and 16 <= data[at + 1] <= end - at:
                at += data[at + 1]  # optional hit diagnostics, decoded in hit_evidence.py
            elif kind == 5 and shot_size:
                if shot_size == SHOT.size:
                    m.shots.append(shot_of(SHOT.unpack_from(data, at)))
                at += shot_size
            else:
                print("unreadable record in", path)
                break
    return [m for m in matches.values() if m.selfs]


def shot_of(r):
    """A shot record as a dict: dist in world units, err in degrees, speeds in world units a second (None: no
    enemy within 25 degrees of the crosshair)."""
    aimed = r[7] >= 0
    return dict(abs=r[1], state=r[2], victim=r[3], tick=r[4], weapon=r[5], kind=r[6], target=r[7],
                dist=r[8] / 50.0 if aimed else None, err=r[9] / 10.0 if aimed else None,
                target_speed=r[10] / 20.0 if aimed else None, firer_speed=r[11] / 20.0, landed_after=r[12])


BOT_KINDS = ["rusher", "slayer", "anchor", "support", "tactician", "marksman", "runner"]
BOT_APPROACH = ["easing off", "as it comes", "leaning in"]


def characters_of(m):
    """Who each bot in a recorded match was (event kinds 4 and 5, written once a minute by the host's game since
    December 2026): {player number: dict(kind, approaches, bold, reach, patient, team, objective, flank, form)}.
    `approaches` lists the bot's approach each time it was written, so changes through the match show. Empty for
    recordings from before, or from a machine that was not hosting."""
    out = {}
    for e in sorted(m.events, key=lambda e: e["tick"]):
        if e["kind"] not in (4, 5):
            continue
        raw = e.get("raw", int(round(e["amount"] * 255.0 / 2.0)))
        c = out.setdefault(e["a"], dict(approaches=[]))
        if e["kind"] == 4:
            kind = raw % 16
            c["kind"] = BOT_KINDS[kind] if kind < len(BOT_KINDS) else "?"
            c["approaches"].append(BOT_APPROACH[min(raw // 16, 2)])
            c["bold"], c["reach"], c["patient"] = e["pos"]
        else:
            c["form"] = raw / 100.0 - 1.0
            c["team"], c["objective"], c["flank"] = e["pos"]
    return out


def dist(a, b):
    return math.sqrt(sum((a[i] - b[i]) ** 2 for i in range(3)))


def angle_to(s, pos):
    """Angle in degrees between where the player faces and the direction of a point (from eye height to chest)."""
    dx, dy, dz = pos[0] - s["pos"][0], pos[1] - s["pos"][1], pos[2] - s["pos"][2]
    d = math.sqrt(dx * dx + dy * dy + dz * dz) or 1e-6
    fx, fy, fz = (math.cos(s["pitch"]) * math.cos(s["yaw"]), math.cos(s["pitch"]) * math.sin(s["yaw"]),
                  math.sin(s["pitch"]))
    return math.degrees(math.acos(max(-1.0, min(1.0, (dx * fx + dy * fy + dz * fz) / d))))


def quart(values):
    if not values:
        return "-"
    v = sorted(values)
    return "%.1f / %.1f / %.1f" % (v[len(v) // 4], v[len(v) // 2], v[(len(v) * 3) // 4])


def median(values):
    v = sorted(values)
    return v[len(v) // 2] if v else None


def share(n, d):
    return "%d%%" % round(100.0 * n / d) if d else "-"


def analyse(matches):
    out = []
    ticks = sum(len(m.selfs) for m in matches)
    kills = sum(max(s["kills"] for s in m.selfs) for m in matches)
    deaths = sum(1 for m in matches for e in m.events if e["kind"] == 2)
    out.append(("matches", "%d" % len(matches)))
    out.append(("minutes alive", "%.1f" % (ticks / TICKS / 60.0)))
    out.append(("kills / deaths", "%d / %d" % (kills, deaths)))

    held, fired, wkills = {}, {}, {}
    fire_dist, fire_err, fire_dist_by = [], [], {}
    fight_ticks = strafing = strafe_flips = fight_jumps = fight_crouch = fight_air = 0
    calm_ticks = calm_jumps = moving = air = 0
    melee_dist, nade_dist, nade_blind, nades, melees = [], [], 0, 0, 0
    reactions, first_shot_dist = [], []
    low_shield, low_retreat = 0, 0
    scoped_fire = scoped_zoomed = 0
    reloads_in_fight = reloads = 0
    speeds = []
    veh_ticks = veh_kills = veh_fire = 0
    veh_speeds = []
    died_dist, died_by, died_behind, died_crowd, died_bot, died_known = [], {}, 0, 0, 0, 0
    bot_fire, bot_scoped, bot_zoomed, bot_fire_crouched, bot_fire_ticks = [], 0, 0, 0, 0
    bot_best, bot_typical = [], []
    for m in matches:
        name = {d: weapon_name(w) for d, w in m.weapons.items()}
        ticks_sorted = sorted(m.worlds)
        hurt_ticks = [e["tick"] for e in m.events if e["kind"] == 3]
        hi = 0
        wi = 0
        world = []
        last = None
        last_fire = last_hurt = -100000
        last_side = 0
        sight_since = None        # tick the nearest enemy came into view, awaiting a first shot
        unseen_since = m.selfs[0]["tick"]
        prev_kills = 0
        low_watch = []            # (tick, distance) at the moment shields went low in a fight
        was_low = False
        deaths_of(m, name, died_dist, died_by)
        died = [e for e in m.events if e["kind"] == 2 and "by" in e]
        died_known += len(died)
        died_behind += sum(e["behind"] for e in died)
        died_crowd += sum(e["crowd"] for e in died)
        died_bot += sum(e["bot"] for e in died)
        b = bots_of(m, bot_fire)
        bot_scoped += b[0]
        bot_zoomed += b[1]
        bot_fire_crouched += b[2]
        bot_fire_ticks += b[3]
        if b[4]:
            bot_best.append(max(b[4]))
            bot_typical.append(median(b[4]))
        for s in m.selfs:
            t = s["tick"]
            while wi < len(ticks_sorted) and ticks_sorted[wi] <= t:
                world = m.worlds[ticks_sorted[wi]]
                wi += 1
            while hi < len(hurt_ticks) and hurt_ticks[hi] <= t:
                last_hurt = hurt_ticks[hi]
                hi += 1
            if s["state"] & S_VEHICLE:
                # Driving, riding or on a mounted gun: counted apart, so it does not blur the figures on foot.
                veh_ticks += 1
                veh_fire += s["primary"] > 0.5
                veh_speeds.append(math.hypot(s["vel"][0], s["vel"][1]))
                if s["kills"] > prev_kills:
                    veh_kills += s["kills"] - prev_kills
                prev_kills = s["kills"]
                last, low_watch, was_low, sight_since, unseen_since, last_side = None, [], False, None, t, 0
                continue
            fresh = last is None or t - last["tick"] != 1
            w = name.get(s["weapon"], "none")
            held[w] = held.get(w, 0) + 1
            firing = s["primary"] > 0.5
            if firing:
                fired[w] = fired.get(w, 0) + 1
                last_fire = t
            if s["kills"] > prev_kills and not fresh:
                wkills[w] = wkills.get(w, 0) + s["kills"] - prev_kills
            prev_kills = s["kills"]
            seen = [o for o in world if (o["state"] & O_ENEMY) and (o["state"] & O_SIGHT)]
            enemies = [o for o in world if o["state"] & O_ENEMY]
            near = min(seen, key=lambda o: dist(o["pos"], s["pos"])) if seen else None
            near_d = dist(near["pos"], s["pos"]) if near else None
            any_d = min((dist(o["pos"], s["pos"]) for o in enemies), default=None)
            speed = math.hypot(s["vel"][0], s["vel"][1])
            speeds.append(speed)
            moving += speed > 0.5
            air += not (s["state"] & (S_GROUND | S_VEHICLE))
            pressed = (lambda bit: (s["flags"] & bit) and not (last and not fresh and (last["flags"] & bit)))
            in_fight = near is not None and near_d < 40.0 and (t - last_fire < 30 or t - last_hurt < 30)
            if in_fight:
                fight_ticks += 1
                side = 1 if s["my"] > 0.5 else (-1 if s["my"] < -0.5 else 0)
                strafing += side != 0
                if side and last_side and side != last_side:
                    strafe_flips += 1
                if side:
                    last_side = side
                fight_jumps += bool(pressed(F_JUMP))
                fight_crouch += bool(s["state"] & S_CROUCHED)
                fight_air += not (s["state"] & (S_GROUND | S_VEHICLE))
            else:
                calm_ticks += 1
                calm_jumps += bool(pressed(F_JUMP))
                last_side = 0
            if firing and near is not None:
                fire_dist.append(near_d)
                fire_dist_by.setdefault(w, []).append(near_d)
                fire_err.append(angle_to(s, (near["pos"][0], near["pos"][1], near["pos"][2] + 0.4 - 0.52)))
                zooms = m.weapons.get(s["weapon"], (0,))[0]
                if zooms and near_d > 8.0:
                    scoped_fire += 1
                    scoped_zoomed += bool(s["state"] & S_ZOOMED)
            if pressed(F_MELEE):
                melees += 1
                if any_d is not None:
                    melee_dist.append(any_d)
            if pressed(F_GRENADE):
                nades += 1
                if any_d is not None:
                    nade_dist.append(any_d)
                nade_blind += near is None
            # A reload shows in the ammunition: more in the weapon, less in reserve.
            if (not fresh and s["weapon"] == last["weapon"] and s["loaded"] > last["loaded"]
                    and s["reserve"] < last["reserve"]):
                reloads += 1
                reloads_in_fight += t - last_fire < 90 or t - last_hurt < 90
            # How long from an enemy coming into view, in front and in range, to the first shot.
            ahead = near is not None and near_d < 30.0 and angle_to(s, near["pos"]) < 60.0
            if ahead:
                if sight_since is None and unseen_since is not None and t - unseen_since >= 30 and t - last_fire > 30:
                    sight_since = t
                    first_d = near_d
                unseen_since = None
                if sight_since is not None and firing:
                    if t - sight_since <= 90:
                        reactions.append((t - sight_since) / TICKS)
                        first_shot_dist.append(first_d)
                    sight_since = None
            else:
                if unseen_since is None:
                    unseen_since = t
                sight_since = None
            # Shields gone low in a fight: two seconds later, further from the enemy or closer?
            low = s["shield"] < 0.3
            if low and not was_low and in_fight:
                low_watch.append((t, near_d))
            was_low = low
            if low_watch and t - low_watch[0][0] >= 60:
                t0, d0 = low_watch.pop(0)
                if any_d is not None and t - t0 == 60:
                    low_shield += 1
                    low_retreat += any_d > d0 + 0.5
            if fresh:
                low_watch = []
            last = s

    total = sum(held.values()) or 1
    out.append(("in a vehicle", "%s of the time, %d kills, firing %s, speed %.1f" %
                (share(veh_ticks, total + veh_ticks), veh_kills, share(veh_fire, veh_ticks),
                 median(veh_speeds) or 0.0)))
    out.append(("ON FOOT", ""))
    out.append(("moving / in the air", "%s / %s of the time" % (share(moving, total), share(air, total))))
    out.append(("speed (median)", "%.2f" % (median(speeds) or 0.0)))
    out.append(("in a fight", "%s of the time" % share(fight_ticks, total)))
    out.append(("  strafing", "%s of it, changing side %.1f times a second" %
                (share(strafing, fight_ticks), strafe_flips / (fight_ticks / TICKS) if fight_ticks else 0.0)))
    out.append(("  in the air / crouched", "%s / %s" % (share(fight_air, fight_ticks), share(fight_crouch, fight_ticks))))
    out.append(("  jumps a minute", "%.1f fighting, %.1f otherwise" %
                (fight_jumps / (fight_ticks / TICKS / 60.0) if fight_ticks else 0.0,
                 calm_jumps / (calm_ticks / TICKS / 60.0) if calm_ticks else 0.0)))
    out.append(("fires at (quartiles)", quart(fire_dist) + " world units"))
    out.append(("aim off target firing", ("%.1f degrees (median)" % median(fire_err)) if fire_err else "-"))
    out.append(("first shot after sight", ("%.2f s (median of %d), at %.1f" %
                (median(reactions), len(reactions), median(first_shot_dist))) if reactions else "-"))
    out.append(("zoomed, firing past 8", share(scoped_zoomed, scoped_fire)))
    out.append(("melee", "%d (%.1f a minute), enemy at %s" %
                (melees, melees / (total / TICKS / 60.0), quart(melee_dist))))
    out.append(("grenades", "%d (%.1f a minute), enemy at %s, %s with nobody in sight" %
                (nades, nades / (total / TICKS / 60.0), quart(nade_dist), share(nade_blind, nades))))
    out.append(("reloads", "%d, %s within 3 s of a fight" % (reloads, share(reloads_in_fight, reloads))))
    out.append(("shields low in a fight", "%d times, backed off %s" % (low_shield, share(low_retreat, low_shield))))
    for w in sorted(held, key=lambda k: -held[k])[:8]:
        out.append(("weapon: " + w, "%s held, firing %s, %d kills, fires at %s" %
                    (share(held[w], total), share(fired.get(w, 0), held[w]), wkills.get(w, 0),
                     quart(fire_dist_by.get(w, [])))))
    out.append(("DEATHS", ""))
    out.append(("killer known", "%d of %d, %s a bot" % (died_known, deaths, share(died_bot, died_known))))
    out.append(("  killer's distance", quart(died_dist)))
    out.append(("  from behind / outnumbered", "%s / %s" % (share(died_behind, died_known), share(died_crowd, died_known))))
    out.append(("  killer's weapon", ", ".join("%s %d" % kv for kv in sorted(died_by.items(), key=lambda kv: -kv[1])[:6])))
    out.append(("AT ARM'S LENGTH", ""))
    won = lost = neither = presses = short = 0
    for m in matches:
        w, l, n, p, sh = close_quarters(m)
        won, lost, neither, presses, short = won + w, lost + l, neither + n, presses + p, short + sh
    out.append(("a bot within 1.3", "you came out on top %d times, the bot %d, neither %d" % (won, lost, neither)))
    out.append(("melee near an enemy", "%d presses, %s with the enemy out of lunge reach" % (presses, share(short, presses))))
    out.append(("BOTS IN THESE MATCHES", ""))
    out.append(("bots fire at (quartiles)", quart(bot_fire) + " world units"))
    out.append(("bots zoomed, firing past 8", share(bot_zoomed, bot_scoped)))
    out.append(("crouched when firing", share(bot_fire_crouched, bot_fire_ticks)))
    out.append(("kills a match", "best bot %s, typical bot %s" %
                (", ".join("%d" % k for k in bot_best), ", ".join("%d" % k for k in bot_typical))))
    return out


def close_quarters(m):
    """Who comes out of it when a bot gets within arm's length of the player (1.3 world units, same floor):
    the player has a kill and no death two seconds on, or a death and no kill. And the player's melee presses
    with an enemy within 3: how many came with them further off than the game's lunge reaches (1.05)."""
    def flat(a, b):
        return math.hypot(a[0] - b[0], a[1] - b[1])
    stamps = sorted(m.worlds)
    def others_at(t):
        i = bisect.bisect_right(stamps, t) - 1
        return m.worlds[stamps[i]] if i >= 0 and t - stamps[i] <= 6 else []
    deaths = [e["tick"] for e in m.events if e["kind"] == 2]
    won = lost = neither = presses = short = 0
    last_meet, prev_flags = -999, 0
    kills_later = {}
    for s in m.selfs:
        kills_later[s["tick"]] = s["kills"]
    ticks = [s["tick"] for s in m.selfs]
    for s in m.selfs:
        t = s["tick"]
        on_foot = not (s["state"] & 2)
        foes = [o for o in others_at(t) if o["state"] & O_ENEMY] if on_foot else []
        if (s["flags"] & F_MELEE) and not (prev_flags & F_MELEE) and foes:
            d = min(flat(o["pos"], s["pos"]) for o in foes)
            if d < 3.0:
                presses += 1
                short += d > 1.05
        prev_flags = s["flags"]
        if not foes or t - last_meet < 90:
            continue
        if not any(flat(o["pos"], s["pos"]) < 1.3 and abs(o["pos"][2] - s["pos"][2]) < 0.8 for o in foes):
            continue
        last_meet = t
        died = any(0 <= d - t <= 60 for d in deaths)
        j = bisect.bisect_right(ticks, t + 60) - 1
        got = m.selfs[j]["kills"] > s["kills"]
        if got and not died:
            won += 1
        elif died and not got:
            lost += 1
        else:
            neither += 1
    return won, lost, neither, presses, short


def facing_angle(pos, yaw, pitch, target):
    dx, dy, dz = target[0] - pos[0], target[1] - pos[1], target[2] - pos[2]
    d = math.sqrt(dx * dx + dy * dy + dz * dz) or 1e-6
    fx, fy, fz = math.cos(pitch) * math.cos(yaw), math.cos(pitch) * math.sin(yaw), math.sin(pitch)
    return math.degrees(math.acos(max(-1.0, min(1.0, (dx * fx + dy * fy + dz * fz) / d))))


def deaths_of(m, name, died_dist, died_by):
    """Who killed the recorded player each time: the last attacker in the five seconds before, where they stood."""
    selfs = {s["tick"]: s for s in m.selfs}
    ticks = sorted(m.worlds)
    hurts = [e for e in m.events if e["kind"] == 3]
    for e in m.events:
        if e["kind"] != 2:
            continue
        t = e["tick"]
        by = [h["a"] for h in hurts if t - 150 <= h["tick"] <= t and h["a"] >= 0]
        at = max((k for k in ticks if k <= t and k > t - 30), default=None)
        me = next((selfs[k] for k in range(t, t - 30, -1) if k in selfs), None)
        if not by or at is None or me is None:
            continue
        killer = next((o for o in m.worlds[at] if o["abs"] == by[-1]), None)
        if killer is None:
            continue
        d = dist(killer["pos"], me["pos"])
        e["by"] = killer["abs"]
        e["bot"] = bool(killer["state"] & O_BOT)
        e["behind"] = angle_to(me, killer["pos"]) > 90.0
        e["crowd"] = len({a for a in by}) > 1
        died_dist.append(d)
        w = "vehicle" if killer["state"] & O_VEHICLE else name.get(killer["weapon"], "unknown")
        died_by[w] = died_by.get(w, 0) + 1


def bots_of(m, fire):
    """The bots of a recorded match, as far as the world samples show them: whom a firing bot faces and from where."""
    team = m.header["team_game"]
    selfs = {s["tick"]: s for s in m.selfs}
    scoped = zoomed = crouched = firing = 0
    kills = {}
    for t, others in m.worlds.items():
        me = selfs.get(t)
        for o in others:
            if not o["state"] & O_BOT:
                continue
            kills[o["abs"]] = max(kills.get(o["abs"], 0), o["kills"])
            if not (o["state"] & O_FIRING) or (o["state"] & O_VEHICLE):
                continue
            foes = [p["pos"] for p in others
                    if p is not o and (not team or (p["state"] & O_ENEMY) != (o["state"] & O_ENEMY))]
            if me is not None and (not team or (o["state"] & O_ENEMY)):
                foes.append(me["pos"])
            eye = (o["pos"][0], o["pos"][1], o["pos"][2] + 0.6)
            aimed = [(facing_angle(eye, o["yaw"], o["pitch"], (f[0], f[1], f[2] + 0.4)), f) for f in foes]
            aimed = [a for a in aimed if a[0] < 10.0]
            if not aimed:
                continue
            d = dist(min(aimed)[1], o["pos"])
            fire.append(d)
            firing += 1
            crouched += bool(o["state"] & O_CROUCHED)
            if d > 8.0 and m.weapons.get(o["weapon"], (0,))[0]:
                scoped += 1
                zoomed += bool(o["state"] & O_ZOOMED)
    return scoped, zoomed, crouched, firing, list(kills.values())


def folder_of(arg):
    if arg == "sim":
        return os.path.join(paths.sim_data(), "bot_training")
    if arg == "user":
        return os.path.join(os.environ.get("LOCALAPPDATA", ""), "halo3", "bot_training")
    return arg


def main():
    args = sys.argv[1:] or ["user"]
    reports = []
    for arg in args[:2]:
        folder = folder_of(arg)
        matches = load(folder)
        if not matches:
            print("no recordings in", folder)
            return 1
        reports.append((arg, analyse(matches)))
    if len(reports) == 1:
        print(reports[0][0])
        for k, v in reports[0][1]:
            print("  %-26s %s" % (k, v))
    else:
        (a, ra), (b, rb) = reports
        other = dict(rb)
        print("  %-26s %-58s %s" % ("", a, b))
        for k, v in ra:
            print("  %-26s %-58s %s" % (k, v, other.pop(k, "")))
        for k, v in rb:
            if k in other:
                print("  %-26s %-58s %s" % (k, "", v))
    return 0


if __name__ == "__main__":
    sys.exit(main())
