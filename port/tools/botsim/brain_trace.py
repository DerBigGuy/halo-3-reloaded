"""Read local play logs without retaining the match in memory."""
import argparse
import re
from recorder import INTENTS, horizons

EVENT = re.compile(r"botsim E t=(\d+) p=(\d+) ev=(\w+) a=(-?\d+) b=(-?\d+)")
MESSAGE = ("idle", "request help", "accept", "decline", "moving to help",
           "arrived nearby", "cancel", "close request", "suggest another teammate")
FACTS = ("needs help", "protected duty", "in combat", "route blocked",
         "escaping", "low vitality", "weapon unavailable", "support closing")
TASK = "none take carry stand guard escort hunt board".split()


def name(labels, index):
    return labels[index] if 0 <= index < len(labels) else f"#{index}"


def describe(event, a, b):
    if event == "horizon":
        h = horizons(a)
        paused = " (paused)" if h["paused"] else ""
        return f"{h['strategy']} / {h['method']}{paused} / {name(INTENTS,b)} · {h['revision']}"
    if event in ("brain", "shadow"):
        return f"{event} · {name(MESSAGE, a)}" + (f" → bot {b}" if b >= 0 else "")
    if event == "reason":
        facts = ", ".join(label for i, label in enumerate(FACTS) if a & (1 << i))
        return (facts or "no flags") + (f" · support bid {b/100:.2f}" if b else "")
    if event == "priority":
        return f"priority {name(INTENTS,a)} · task {name(TASK,b)}"
    if event == "compare":
        return f"live {name(INTENTS,a)} · shadow bid {name(INTENTS,b)}"
    if event == "advice":
        parts = [label for bit, label in ((1, "accepted"), (2, "wide route"),
                 (4, "converge"), (8, "priority")) if b & bit]
        return f"director role {a} · " + (" + ".join(parts) or "declined")
    if event == "refer":
        return f"refer bot {a} to bot {b}"
    if event == "handoff":
        return f"bot {a} covers duty while helping bot {b}" if a >= 0 else "handoff ended"
    if event == "exposure":
        eta = "no known route" if a < 0 else f"{a/30:.2f}s"
        return f"cover estimate {eta} · proposed adjustment {b/100:+.2f}"
    if event == "splitlane":
        return f"prefer less crowded route · same destination as bot {a}"
    return None


def trace(lines, players=()):
    for line in lines:
        m = EVENT.search(line)
        if not m:
            continue
        tick, slot, event, a, b = m.groups()
        if players and int(slot) not in players:
            continue
        text = describe(event, int(a), int(b))
        if text:
            yield f"{int(tick):7d}  Bot {int(slot):2d}  {text}"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log")
    parser.add_argument("--bots", nargs="+", type=int)
    args = parser.parse_args()
    with open(args.log, encoding="utf-8", errors="replace") as log:
        for entry in trace(log, args.bots):
            print(entry)
