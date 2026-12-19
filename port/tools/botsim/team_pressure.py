"""Measure simultaneous CTF flag absences. A new order never counts as an arrival."""
import argparse
from collections import Counter
from pathlib import Path
import subprocess

from team_replay import cases, distance_sq, matches, xyz


def planned(policy, frames):
    """Only the allied replay packet crosses the process boundary."""
    rows = list(cases(frames, 1))
    output = subprocess.run([str(Path(policy).resolve()), "--goals"],
                            input="".join(r[-1]+"\n" for r in rows), text=True,
                            capture_output=True, check=True).stdout.splitlines()
    if len(output) != len(rows):
        raise ValueError("Truncated goal replay")
    result = {}
    for (tick, side, _, bots, _), raw in zip(rows, output):
        values = list(map(int, raw.split()))
        if len(values) != 80:
            raise ValueError("Expected 16 role/task pairs followed by 16 destinations")
        result[tick,side] = {p: (values[p*2],tuple(values[32+p*3:35+p*3])) for p in bots}
    return result


def forward(pos, home, away):
    # Perpendicular bisector of the public stands, independent of orientation.
    return distance_sq(pos[:2],away[:2]) < distance_sq(pos[:2],home[:2])


def close(a, b, radius):
    return abs(a[2]-b[2]) <= 250 and distance_sq(a,b) <= radius*radius


RETURN, INTERCEPT, SEARCH = 12, 14, 19


def returners(frame, side):
    return {p for p,r in frame.players.items() if r[0] == side and r[1] and
            p != frame.flags[1-side]["c"] and r[3] == RETURN}


def finish(frames, episode):
    """Score only continuous recordings. A nearby bot alone cannot prove who returned a flag."""
    end = episode["end"]
    last, after = frames[end], frames.get(end+30)
    if not after or after.round_id != last.round_id or set(after.flags) != {0,1}:
        return episode
    for side, counts in enumerate(episode["sides"]):
        if after.flags[side]["st"] or after.flags[side]["c"] >= 0:
            continue
        counts["home_next"] = 1
        if last.flags[side]["st"] == 1:
            counts["returner_in_range_before_home"] = int(any(
                distance_sq(last.players[p][2],xyz(last.flags[side])) <= 45**2
                for p in returners(last,side)))
        if side not in last.scores:
            continue
        for sec in range(1,11):
            frame = frames.get(end+sec*30)
            if (not frame or frame.round_id != last.round_id or side not in frame.scores or
                    set(frame.flags) != {0,1} or frame.flags[side]["st"]):
                break
            if frame.scores[side] > last.scores[side]:
                counts["scored_after_home"] = 1
                counts["seconds_to_score"] = sec-1
                break
            # A subsequent steal belongs to another play.
            if not frame.flags[1-side]["st"]:
                break
    return episode


def episodes(frames, replay=None):
    """Yield uninterrupted intervals. Missing snapshots are never imputed."""
    home, episode, last, old_round = {}, None, -100, None
    for tick, f in sorted(frames.items()):
        if f.round_id != old_round or tick != last+30:
            if episode:
                yield finish(frames,episode)
            episode = None
            if f.round_id != old_round:
                home.clear()
        old_round, last = f.round_id, tick
        for side, flag in f.flags.items():
            if flag["st"] == 0 and flag["c"] < 0:
                home[side] = xyz(flag)
        if (f.round_id < 0 or not f.players or set(f.flags) != {0,1} or
                set(home) != {0,1} or home[0][:2] == home[1][:2] or
                not all(obj["st"] for obj in f.flags.values())):
            if episode:
                yield finish(frames,episode)
            episode = None
            continue
        if not episode:
            episode = dict(start=tick, sides=[Counter(),Counter()])
        episode["end"] = tick
        for side, counts in enumerate(episode["sides"]):
            members = {p:r for p,r in f.players.items() if r[0] == side}
            runner = f.flags[1-side]["c"]
            bots = {p:r for p,r in members.items() if r[1] and p != runner}
            def across(pos):
                return forward(pos,home[side],home[1-side])
            counts["samples"] += 1
            counts["with_bot"] += bool(bots)
            counts["both_carried"] += all(flag["c"] >= 0 for flag in f.flags.values())
            counts["no_report"] += side in f.plans and f.plans[side][0] == 4
            counts["bot_across"] += any(across(r[2]) for r in bots.values())
            counts["recovery_across"] += any(across(r[2]) and r[3] in (RETURN,INTERCEPT,SEARCH)
                                             for r in bots.values())
            if tick > episode["start"]:
                prior = frames[tick-30]
                before, now = returners(prior,side), returners(f,side)
                if (prior.flags[side]["st"] == f.flags[side]["st"] == 1 and
                        len(before) == len(now) == 1 and before != now):
                    counts["return_handoffs"] += 1
                counts["forward_crossings"] += sum(
                    across(r[2]) and p in prior.players and prior.players[p][:2] == r[:2]
                    and p != prior.flags[1-side]["c"] and not across(prior.players[p][2])
                    for p,r in bots.items())
            # Full flag positions are used only for retrospective scoring.
            # Never hand the hidden coordinates to the planner.
            flag = xyz(f.flags[side])
            if across(flag):
                counts["flag_far"] += 1
                present = [p for p,r in bots.items() if close(r[2],flag,800)]
                counts["near_flag"] += bool(present)
                counts["near_flag_pair"] += len(present) >= 2
                counts["dropped_far"] += f.flags[side]["c"] < 0
                counts["touch_range"] += f.flags[side]["c"] < 0 and any(
                    distance_sq(r[2],flag) <= 45**2 for r in bots.values())
            scout = [r[2] for p,r in members.items() if not r[1] and p != runner and across(r[2])]
            if scout:
                counts["human_across"] += 1
                counts["human_without_bot"] += not any(across(r[2]) for r in bots.values())
                counts["human_near_bot"] += any(close(at,r[2],800) for at in scout for r in bots.values())
            for p,r in bots.items():
                if r[3] == SEARCH:
                    counts["search_bot_seconds"] += 1
                    counts["search_at_post"] += close(r[2],f.targets[p],350)
            recorded = {p:(r[3],f.targets[p]) for p,r in bots.items() if p in f.targets}
            choices = [("recorded",recorded)]
            if replay is not None and (tick,side) in replay:
                choices.append(("replay",replay[tick,side]))
            for key,orders in choices:
                counts[key+"_samples"] += 1
                deep = [at for role,at in orders.values() if role and across(at)]
                counts[key+"_sent"] += bool(deep)
                counts[key+"_sent_pair"] += len(deep) >= 2
                counts[key+"_sent_to_human"] += any(close(q,h,800) for h in scout for q in deep)
    if episode:
        yield finish(frames,episode)


def spawn_events(path):
    """Count physical exit outcomes separately from plans and launches."""
    counts = Counter()
    with Path(path).open("rb") as stream:
        for line in stream:
            if line.startswith(b"botsim SE "):
                for kv in line.split():
                    if kv.startswith(b"ev="):
                        counts[kv[3:].decode("ascii")] += 1
    return counts


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--policy", type=Path)
    parser.add_argument("--min-seconds", type=int, default=5)
    parser.add_argument("logs", nargs="+", type=Path)
    args = parser.parse_args()
    for path in args.logs:
        for mid,engine,frames in matches(path):
            if engine != 1:
                continue
            replay = planned(args.policy,frames) if args.policy else None
            print(f"CTF map {mid}, one sample per second")
            for row in episodes(frames,replay):
                if row["sides"][0]["samples"] < args.min_seconds:
                    continue
                print(f"  both flags away, ticks {row['start']}..{row['end']} inclusive")
                for side,counts in enumerate(row["sides"]):
                    print("  side",side,dict(counts))
        counts = spawn_events(path)
        if counts:
            print("Spawn events across this log",dict(counts))
    if args.policy:
        print("Replay counts are proposed orders on the recorded positions. Only the recording measures arrivals.")


if __name__ == "__main__":
    main()
