"""Replay role allocation on recorded positions, never the outcome of a match.

    python team_replay.py --policy /path/to/bot_team.exe play_*.log

Only local play logs are used. A side receives its DP roster and the dated
DC reports explicitly shared by that side, plus public objectives. Two-team
CTF uses the last observed home locations. Older single-bomb Assault logs
use the nearest S sample within half a second and require --bomb-defence
with the defending side, since these logs do not identify the goal owner.

Missing attributes are kept neutral (on foot, equal fitness and temperament,
10 ticks per world unit, no orders, ordinary touch return, 0.45 touch radius,
no inferred deadlines). This is a counterfactual assignment test on frozen
positions. Movement, player response, line of sight and scoring are not simulated.
"""
import argparse
from collections import Counter
from dataclasses import dataclass, field
from pathlib import Path
import re
import subprocess


QUIET, DROP, RUNNER, MISSING, ARMED = 0, 1, 3, 4, 5
STAND, ESCORT = 3, 5
SUPPORT = 4
NUMBER = re.compile(rb"([a-z]+)=(-?\d+)")


def fields(line):
    return {k.decode("ascii"): int(v) for k, v in NUMBER.findall(line)}


def xyz(record):
    return record["x"], record["y"], record["z"]


@dataclass
class Frame:
    players: dict = field(default_factory=dict)
    flags: dict = field(default_factory=dict)
    contacts: dict = field(default_factory=dict)
    plans: dict = field(default_factory=dict)
    jobs: dict = field(default_factory=dict)
    accepted: dict = field(default_factory=dict)
    targets: dict = field(default_factory=dict)
    search: dict = field(default_factory=dict)
    round_id: int = -1
    left: int = -1
    scores: dict = field(default_factory=dict)


def matches(path, bomb_defence=None):
    """Hold one match of one-second snapshots, never the entire log."""
    engine = map_id = 0
    frames, roster, nearest = {}, {}, {}
    current = None
    with Path(path).open("rb") as stream:
        for line in stream:
            if not line.startswith(b"botsim "):
                continue
            if line.startswith(b"botsim MS "):
                if frames:
                    yield map_id, engine, frames
                header = fields(line)
                map_id, engine = header["map"], header["engine"]
                frames, roster, nearest = {}, {}, {}
                current = None
                continue
            if engine not in (1, 9):
                continue
            if line.startswith(b"botsim M ") and b"ev=end" in line:
                # The host still ticks the scoreboard after the last action.
                # Also discard a snapshot taken just before the end marker.
                end = fields(line)["t"]
                active = {t:f for t,f in frames.items() if t < end}
                if active:
                    yield map_id, engine, active
                engine, frames, current = 0, {}, None
                continue
            if line.startswith(b"botsim GS "):
                r = fields(line)
                if r["engine"] == engine:
                    snapshot = frames.setdefault(r["t"], Frame())
                    snapshot.left = r["tl"] * 30 if r["tl"] >= 0 else -1
                    raw_scores = line.partition(b" sc=")[2]
                    snapshot.scores = {int(side):int(score) for side,score in
                                       re.findall(rb"(?:^|,)(\d+):(-?\d+):",raw_scores)}
            elif line.startswith(b"botsim IT "):
                r = fields(line)
                if r["id"] in (0, 1, 8):
                    frames.setdefault(r["t"], Frame()).flags[r["id"]] = r
            elif engine == 1 or bomb_defence is None:
                if line.startswith(b"botsim DF "):
                    tick, round_id, mode = map(int, line.split()[2:])
                    current = frames.setdefault(tick, Frame()) if mode == engine else None
                    if current:
                        current.round_id = round_id
                elif current and line.startswith(b"botsim DP "):
                    p, side, bot, x, y, z, role, tx, ty, tz, used, task = map(int, line.split()[2:])
                    current.accepted[p] = used
                    current.targets[p] = tx, ty, tz
                    current.players[p] = side, bot, (x, y, z), role, task
                elif current and line.startswith(b"botsim DT "):
                    side, *plan = map(int, line.split()[2:])
                    if len(plan) == 12:
                        current.plans[side] = plan
                elif current and line.startswith(b"botsim DQ "):
                    side, *search = map(int, line.split()[2:])
                    if len(search) == 7:
                        current.search[side] = search
                elif current and line.startswith(b"botsim DJ "):
                    p, *job = map(int, line.split()[2:])
                    if len(job) == 8:
                        current.jobs[p] = job
                elif current and line.startswith(b"botsim DC "):
                    scope, p, source, age, x, y, z = map(int, line.split()[2:])
                    # Never promote private vision, tracker or sound to a team report.
                    if scope in (16, 17) and source not in (3, 4) and 0 <= age <= tick and age <= 90:
                        current.contacts[scope - 16, p] = age, (x, y, z)
            elif line.startswith(b"botsim K "):
                r = fields(line)
                roster[r["p"]] = r["team"], 1 - r.get("human", 0)
            elif line.startswith(b"botsim S "):
                r = fields(line)
                p = r["p"]
                if p not in roster or "tk" not in r:
                    continue
                tick = ((r["t"] + 15) // 30) * 30
                dt = abs(r["t"] - tick)
                if dt < nearest.get((tick, p), 16):
                    nearest[tick, p] = dt
                    frames.setdefault(tick, Frame()).players[p] = *roster[p], xyz(r), 0, r["tk"] // 10
    if frames:
        yield map_id, engine, frames


def stable(frames, tick, item, carrier_only=False):
    now = frames[tick]
    flag = now.flags[item]
    for dt in (30, 60):
        prior = frames.get(tick - dt)
        if prior is None or prior.round_id != now.round_id or item not in prior.flags:
            return False
        prev = prior.flags[item]
        if flag["c"] != prev["c"] or (not carrier_only and flag["st"] != prev["st"]):
            return False
    return True


def cases(frames, engine, bomb_defence=None):
    """Transmit only the side's own observations, with no names or player IDs."""
    home, last, lives, old_round = {}, {}, {}, None
    for tick, frame in sorted(frames.items()):
        if not frame.players or not frame.flags:
            continue
        ctf = engine == 1
        if ctf and (frame.round_id < 0 or set(frame.flags) != {0, 1}):
            continue
        if old_round != frame.round_id:
            home, last, lives, old_round = {}, {}, {}, frame.round_id
        if ctf:
            for i, obj in frame.flags.items():
                if obj["st"] == 0 and obj["c"] < 0:
                    home[i] = xyz(obj)
        else:
            if bomb_defence is None or len(frame.flags) != 1:
                continue
            bomb = next(iter(frame.flags.values()))
            if not bomb["armed"]:
                continue

        for side in ((0, 1) if ctf else (bomb_defence,)):
            players = {p: row for p, row in frame.players.items() if row[0] == side}
            if not players:
                continue
            reports = {p: rec for (s, p), rec in frame.contacts.items() if s == side and p not in players}
            enemy = runner = -1
            if ctf:
                own, away = frame.flags[side], frame.flags[1 - side]
                # Carriers must be present in the friendly snapshot. Exclude
                # stale frames instead of inventing a friendly carrier.
                runner = away["c"]
                if runner >= 0 and (runner not in players or away["cs"] != side):
                    continue
                own_home = home.get(side, xyz(own) if own["c"] < 0 else None)
                if own_home is None:
                    continue
                phase, site = QUIET, own_home
                if own["c"] >= 0:
                    phase = MISSING
                    if own["c"] in reports:
                        enemy = own["c"]
                        phase, site = RUNNER, reports[enemy][1]
                elif own["st"] == 1:
                    phase, site = DROP, xyz(own)
                escape = home.get(1 - side, own_home)
                item = players[runner][2] if runner >= 0 else xyz(away)
            else:
                phase = ARMED
                site = own_home = escape = item = xyz(bomb)

            # Only advance the policy clock for a frame we actually transmit.
            reset = tick != last.get(side, -100) + 30
            last[side] = tick
            packet = [side, int(reset), tick, frame.left, phase, int(ctf), runner, enemy,
                      len(players), len(reports), *own_home, *site, *escape, *item]
            bots = {}
            for p, (_, bot, pos, role, task) in sorted(players.items()):
                previous, life = lives.get((side, p), (-100, p + 1))
                if reset or previous != tick - 30:
                    life += 16
                lives[side, p] = tick, life
                packet.extend((p, bot, life, *pos))
                if bot and p != runner:
                    bots[p] = role, task
            for p, (age, pos) in sorted(reports.items()):
                packet.extend((p, age, *pos))
            group = None
            if len(bots) >= 3:
                if not ctf:
                    group = "plant"
                elif own["st"] == away["st"] == 0 and own["c"] < 0 and runner < 0:
                    group = "both_home"
                elif stable(frames, tick, side):
                    if phase == DROP:
                        group = "drop"
                    if runner >= 0 and stable(frames, tick, 1-side, carrier_only=True):
                        group = (group or "") + ("+away" if own["st"] else "+home")
            yield tick, side, group, bots, " ".join(map(str, packet))


def compare(policy, rows, focus=None):
    stats = Counter()
    if not rows:
        return stats
    run = subprocess.run([str(Path(policy).resolve()), "--replay"], text=True, capture_output=True,
                         input="".join(row[-1] + "\n" for row in rows), check=True)
    output = run.stdout.splitlines()
    if len(rows) != len(output):
        raise ValueError("Truncated policy output")
    previous = {}
    for (tick, side, group, bots, packet), line in zip(rows, output):
        values = list(map(int, line.split()))
        if len(values) != 32:
            raise ValueError("Expected 16 role and task pairs")
        # This excludes mandatory changes when an item moves, a bot dies,
        # or a match/round resets. Combat and tactical rotations still count.
        prior = previous.pop(side, None)
        if group == "both_home":
            roles = {p: (r[0], values[p*2]) for p, r in bots.items()}
            if prior and roles.keys() == prior.keys() and packet.split()[1] == "0":
                stats["home_pairs"] += len(roles)
                for i, key in enumerate(("recorded", "replay")):
                    stats[key + "_home_changes"] += sum(roles[p][i] != prior[p][i] for p in roles)
            previous[side] = roles
            continue
        if not group:
            continue
        before = [task for role, task in bots.values()]
        after = [values[p*2 + 1] for p in bots]
        if focus == tick:
            print(f"  tick {tick} side {side}, {len(bots)} eligible bots, stand {before.count(STAND)}"
                  f" -> {after.count(STAND)}, assigned roles {dict(Counter(values[p*2] for p in bots))}")
        if group.startswith(("drop", "plant")):
            stats["states"] += 1
            stats["eligible"] += len(bots)
            stats["formation"] += sum(3 <= role <= 6 for role, task in bots.values())
            stats["overridden"] += sum(3 <= role <= 6 and task == STAND for role, task in bots.values())
            for key, tasks in (("recorded", before), ("replay", after)):
                n = tasks.count(STAND)
                stats[key + "_all"] += n == len(bots)
                stats[key + "_three"] += n >= 3
                stats[key + "_multiple"] += n >= 2
                stats[key + "_one"] += n == 1
                stats[key + "_zero"] += n == 0
        if "+" in group:
            case = group.split("+")[1]
            stats[case] += 1
            stats[case + "_recorded_no_escort"] += ESCORT not in before
            stats[case + "_replay_no_escort"] += ESCORT not in after
            # Flanks and screens also use the escort task. A dedicated
            # carrier partner requires the matching role and task together.
            stats[case + "_recorded_support"] += (SUPPORT, ESCORT) in bots.values()
            stats[case + "_replay_support"] += any(
                values[p*2] == SUPPORT and values[p*2+1] == ESCORT for p in bots)
    return stats


def observed(frames):
    """Account for assigned, applied and spatially close states independently.

    The director samples before the current tick's action. A new job needs
    a subsequent snapshot before we can count a missed task handoff.
    """
    stats, roles = Counter(), Counter()
    last = {}
    for tick, frame in sorted(frames.items()):
        for side, plan in frame.plans.items():
            stats["team_seconds"] += 1
            phase = plan[0]
            members = {p: r for p, r in frame.players.items() if r[0] == side}
            primary = Counter(r[3] for r in members.values())
            stats["duplicate_primaries"] += sum(max(primary[k]-1, 0) for k in (1, 12, 13, 14))
            if phase in (DROP, ARMED):
                stats["interactions"] += 1
                stats["duplicate_stand"] += sum(r[1] and r[4] == STAND for r in members.values()) > 1
            carriers = [p for p, r in members.items() if r[3] == 2]
            if carriers:
                stats["carrier_seconds"] += 1
                stats["support_assigned"] += primary[SUPPORT] > 0
                origin = members[carriers[0]][2]
                nearby = [m for p, m in members.items() if p != carriers[0] and
                          distance_sq(m[2], origin) < 1000**2 and abs(m[2][2]-origin[2]) <= 250]
                stats["nearby_ally"] += bool(nearby)
                stats["nearby_support"] += any(m[3] == SUPPORT for m in nearby)
                stats["support_in_cover"] += any(
                    m[3] == SUPPORT and p in frame.jobs and frame.jobs[p][-1] == 1
                    for p, m in members.items())
            for p, (_, bot, pos, role, _) in members.items():
                if not bot or not role or p not in frame.jobs:
                    continue
                job = frame.jobs[p]
                slot, subject, age, eta, strength, stall, relief, intent = job
                roles[role] += 1
                key = (side, p)
                if key in last and last[key][0] == tick - 30 and last[key][1] == frame.round_id:
                    stats["continuous"] += 1
                    stats["role_changes"] += role != last[key][2]
                last[key] = tick, frame.round_id, role
                if age < 6 or role == 2:
                    continue
                stats["settled"] += 1
                stats["accepted"] += frame.accepted[p]
                stats["goal_intent"] += intent == 4
                stats["fighting"] += intent == 3
                stats["near_post"] += distance_sq(pos, frame.targets[p]) < 300**2
                stats["no_progress"] += stall > 135
    return stats, roles


def distance_sq(a, b):
    return sum((x-y)**2 for x, y in zip(a, b))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--policy", type=Path)
    action.add_argument("--observed", action="store_true", help="summarise applied jobs in actual DT/DJ snapshots")
    parser.add_argument("--bomb-defence", type=int, choices=(0, 1))
    parser.add_argument("--focus", type=int, help="show the task split at a particular game tick")
    parser.add_argument("logs", nargs="+", type=Path)
    args = parser.parse_args()
    if args.observed:
        found = False
        for path in args.logs:
            for map_id, engine, frames in matches(path):
                observed_stats, roles = observed(frames)
                if observed_stats:
                    print(f"Observed map {map_id} mode {engine}", dict(observed_stats))
                    print("Assigned bot-seconds by role", dict(roles))
                    found = True
        if not found:
            parser.error("No team plans recorded")
        return
    total = {1: Counter(), 9: Counter()}
    for path in args.logs:
        for map_id, engine, frames in matches(path, args.bomb_defence):
            rows = list(cases(frames, engine, args.bomb_defence))
            result = compare(args.policy, rows, args.focus)
            if result:
                print(f"Map {map_id} mode {engine}  {result['states']} stable drops or planted snapshots")
                total[engine].update(result)
    if not any(total.values()):
        parser.error("No eligible team states in the selected logs")
    print("On recorded positions only. Neutral traits and straight-line travel. No simulated match outcomes.")
    for mode in (1, 9):
        if total[mode]:
            print("CTF" if mode == 1 else "Assault", dict(total[mode]))


if __name__ == "__main__":
    main()
