"""Summarise HALO3_HITREG_TRACE=1 in a captured game log. No network or game access."""
import argparse
from collections import Counter
from math import isfinite
from pathlib import Path

WEAPONS = {"11": "BR", "12": "Carbine", "14": "Sniper", "15": "Beam rifle"}


def outcome(shot):
    if shot["projectile"] == "-1":
        return "allocation failed"
    if not shot.get("end"):
        return "incomplete"
    if shot["end"]["predicted"] == "1" or shot.get("predicted") == "1":
        return "predicted only"
    if not shot["steps"]:
        return "no collision check recorded"
    if shot["damage"]:
        removed = False
        for hit in shot["damage"]:
            if hit["removed"] == "1":
                removed = True
                continue
            for key in ("shield", "body"):
                try:
                    before, after = map(float, hit[key].split(","))
                except ValueError:
                    return "incomplete"
                if not isfinite(before) or not isfinite(after):
                    return "incomplete"
                if after < before:
                    return "damage observed"
        return "target removed" if removed else "no vitality decrease"
    if any(step["biped"] == "1" for step in shot["steps"]):
        return "biped contact without damage record"
    if any(step["type"] == "4" for step in shot["steps"]):
        return "other object"
    if any(step["type"] != "0" for step in shot["steps"]):
        return "world"
    return "no contact recorded"


def rounds(lines):
    # The engine can reuse both a shot number and a projectile slot. Pair with
    # the salted handle, retire on end, and discard associations on tick rewind.
    active, firing, queued = {}, {}, {}
    previous = -1
    for line in lines:
        _, marker, data = line.partition("hitreg ")
        if not marker:
            continue
        fields = data.split()
        if not fields or fields[0] not in ("fire", "launch", "step", "damage", "end"):
            continue
        event = fields[0]
        record = dict(item.split("=", 1) for item in fields[1:] if "=" in item)
        if not {"tick", "shot"} <= record.keys() or not record["tick"].isdigit():
            continue
        tick = int(record["tick"])
        if tick < previous:
            yield from active.values()
            active.clear()
            firing.clear()
            queued.clear()
        previous = tick
        if event == "fire":
            # A hosted request (create=0) is not a second shot.
            key = (record.get("weapon"), record.get("owner"), record.get("barrel"))
            if record.get("create") == "0" and record.get("predicted") == "0":
                queued[key] = tick
            elif record.get("create") == "1" and "weapon" in record:
                if record.get("forced") == "1" and key in queued:
                    request = queued.pop(key)
                    if tick - request <= 30:
                        record["request"] = request
                firing[record["weapon"]] = record
            continue
        projectile = record.get("projectile")
        if not projectile:
            continue
        if event == "launch":
            if not {"weapon", "kind", "user", "zoom"} <= record.keys():
                continue
            if projectile in active:
                yield active.pop(projectile)
            fire = firing.pop(record["weapon"], {})
            if fire.get("shot") != record["shot"] or fire.get("tick") != record["tick"]:
                fire = {}
            shot = {**fire, **record, "steps": [], "damage": []}
            if projectile == "-1":
                yield shot
            else:
                active[projectile] = shot
            continue
        shot = active.get(projectile)
        if not shot or shot["shot"] != record["shot"]:
            continue
        if event == "step" and {"type", "biped", "node", "target"} <= record.keys():
            shot["steps"].append(record)
        elif event == "damage" and {"shield", "body", "removed"} <= record.keys():
            shot["damage"].append(record)
        elif event == "end" and record.get("predicted") in ("0", "1"):
            shot["end"] = record
            yield active.pop(projectile)
    yield from active.values()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--user", help="Local output user, e.g. 0 for the first player. Omit for all shooters.")
    parser.add_argument("--details", action="store_true", help="Print one row per projectile before the totals.")
    args = parser.parse_args()
    totals = Counter()
    with args.log.open("rb") as raw:
        encoding = "utf-16" if raw.read(2) in (b"\xff\xfe", b"\xfe\xff") else "utf-8-sig"
    with args.log.open(encoding=encoding, errors="replace") as stream:
        for shot in rounds(stream):
            if args.user is not None and shot["user"] != args.user:
                continue
            weapon = WEAPONS.get(shot["kind"], shot["kind"])
            result = outcome(shot)
            totals[weapon, result] += 1
            if args.details:
                contacts = [f"{s['target']}/{s['node']}" for s in shot["steps"] if s["type"] == "4"]
                print(f"request={shot.get('request', '-')} tick={shot['tick']} user={shot['user']} {weapon} zoom={shot['zoom']} "
                      f"shot={shot['shot']} projectile={shot['projectile']} contacts={','.join(contacts) or '-'}  {result}")
    if not totals:
        parser.error("No matching launches found. Enable HALO3_HITREG_TRACE=1 before starting the game.")
    for (weapon, result), count in sorted(totals.items()):
        print(f"{weapon:12} {count:6}  {result}")


if __name__ == "__main__":
    main()
