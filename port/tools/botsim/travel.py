"""Summarise local botsim recovery episodes. Run with one game.log per argument."""

import argparse
from collections import Counter
import re
from pathlib import Path


EVENT = re.compile(r"botsim E t=(-?\d+) p=(\d+) ev=(\w+) a=(-?\d+) b=(-?\d+)")
OUTCOMES = {"travelgain": "progress", "traveldeath": "death",
            "travelcut": "interrupted", "traveltime": "timeout"}
DROP = {1: "expired", 2: "unavailable", 3: "objective changed", 4: "too late",
        5: "blocked", 6: "unsafe", 7: "better choice"}
OPENING = {1: "flank", 2: "intercept", 3: "ambush", 4: "contain"}


def analyse(lines):
    # Keep only the most recent episode for each of the 16 players. Never join
    # across files, respawns or tick resets, including truncated captures.
    pending = {}
    crossings = {}
    counts, layers, legs = Counter(), Counter(), Counter()
    last_tick = None
    for line in lines:
        if "botsim FRAMES " in line:
            counts["recorder "+line.split("botsim FRAMES ",1)[1].strip()]+=1
            continue
        if "botsim MS map=" in line:
            crossings.clear()
            counts["incomplete"] += len(pending)
            pending.clear()
        match = EVENT.search(line)
        if not match:
            continue
        tick, player, kind, a, b = match.groups()
        tick, player, a, b = map(int, (tick, player, a, b))
        if player >= 16:
            continue
        if last_tick is not None and tick < last_tick:
            counts["incomplete"] += len(pending)
            pending.clear()
            crossings.clear()
        last_tick = tick
        if kind in ("spawn", "death"):
            crossings.pop(player, None)
        if kind == "crossstart":
            old = crossings.get(player)
            run = old[3] + 1 if old and old[:3] == (tick - 1, a, b) else 1
            crossings[player] = tick, a, b, run
            if run == 2:
                counts["restart runs"] += 1
            if run > 1 and run > counts["longest restart run"]:
                counts["longest restart run"] = run
                counts["restart from"] = a
                counts["restart to"] = b
                counts["restart player"] = player
                counts["restart tick"] = tick - run + 1
        if kind=="crossfail":
            counts["failure: "+{1:"fell below",2:"deadline",3:"grounded stall",4:"retry exhausted"}.get(b,"unknown")]+=1
        if kind=="crossentry":
            counts["failure: alignment"]+=1
        if kind in ("intpause", "intresume", "coachpass", "crossstart", "crossland", "crossfail", "crossadv", "crossblock", "crossfalse", "navstall", "pressure", "approach", "legopen", "legmiss", "legavoid", "press", "pursuit"):
            counts[kind] += 1
        elif kind == "intdrop":
            counts["dropped: " + DROP.get(b, "unknown")] += 1
        elif kind == "opening":
            counts["opening: " + OPENING.get(a, "unknown")] += 1
        elif kind == "layers":
            layers[a] += 1
        if kind in ("spawn", "death", "travelstart") and player in pending:
            counts["incomplete"] += 1
            del pending[player]
        if kind == "travelstart":
            pending[player] = (tick, a, b)
            counts["episodes"] += 1
        elif kind == "travelwhy" and player in pending:
            counts["pacing" if b else "low displacement"] += 1
        elif kind in OUTCOMES and player in pending:
            start, source, step = pending.pop(player)
            if tick - start != a or b < 0:
                counts["incomplete"] += 1
                continue
            counts[OUTCOMES[kind]] += 1
            counts["retries"] += b
            counts["observed ticks"] += a
            if b and source >= 0 and step >= 0:
                legs[source, step] += b
    counts["incomplete"] += len(pending)
    return counts, layers, legs


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="+")
    for path in parser.parse_args().logs:
        with open(path, encoding="utf-8", errors="replace") as stream:
            counts, layers, legs = analyse(stream)
        print(path)
        for key in counts:
            if key.startswith("recorder "):
                print(" ",key)
        capture=Path(path).with_suffix(".frames")
        if capture.is_file():
            with capture.open("rb") as binary:
                magic=binary.read(8)
            from recorder import FORMATS
            if magic not in FORMATS:
                print("  Unrecognised frame file header")
            else:
                n,tail=divmod(capture.stat().st_size-8,FORMATS[magic].size)
                print(f"  Local movement frames: {n}, incomplete bytes: {tail}")
        elif any(key.startswith("recorder ready=") for key in counts):
            print("  WARNING: recorder opened but no companion frame file found")
        if not layers and not any(counts.values()):
            print("  No travel diagnostics in this capture")
            continue
        print("  Observed layer masks (1 surface, 2 rooms):", sorted(layers))
        for key in ("episodes", "pacing", "low displacement", "progress", "timeout",
                    "interrupted", "death", "incomplete", "retries"):
            print(f"  {key}: {counts[key]}")
        print(f"  Observed closed episode seconds: {counts['observed ticks'] / 30:.1f}")
        if counts["restart runs"]:
            print(f"  Consecutive crossing starts: {counts['restart runs']} runs, longest "
                  f"{counts['longest restart run']} ticks on {counts['restart from']} -> "
                  f"{counts['restart to']} by player {counts['restart player']} at tick {counts['restart tick']}")
        for key in ("intpause", "intresume", "coachpass", "crossstart", "crossland", "crossfail", "crossadv", "crossblock", "crossfalse", "navstall", "pressure", "approach", "legopen", "legmiss", "legavoid", "press", "pursuit"):
            print(f"  {key}: {counts[key]}")
        for key in sorted(k for k in counts if k.startswith(("dropped: ", "opening: ", "failure: "))):
            print(f"  {key}: {counts[key]}")
        for (source, step), retries in legs.most_common(5):
            print(f"  {source} -> {step}: {retries} retries")


if __name__ == "__main__":
    main()
