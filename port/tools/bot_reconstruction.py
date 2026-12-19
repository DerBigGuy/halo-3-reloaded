"""Replay the directed graph and the actual scored choices in a Full BREC. Offline only."""
import argparse
from collections import deque
import gzip
import json
import math
from pathlib import Path
import struct

HEADER = struct.Struct("<BBBBiii")
META = struct.Struct("<12i")
NODE = struct.Struct("<3f14hhBBf")
CROSSING = struct.Struct("<hhi6f")
CHOICE = struct.Struct("<16h12f12h" + "BBhhh"*13)
FIELDS = ("nodes specials changes choices discarded missed_changes cause slot first_choice last_choice "
          "end_nodes end_specials").split()
CHOICE_FIELDS = "selected best count reason mode task plan subject from step goal cursor source place age known".split()
REASONS = ["refresh", "changed", "kept commitment", "resumed", "stalled"]


def _finite(nums):
    if not all(map(math.isfinite, nums)):
        raise ValueError("non-finite bot evidence")


def parse_graph(data):
    view = memoryview(data)
    if len(view) < HEADER.size + META.size:
        raise ValueError("short graph")
    meta = dict(zip(FIELDS, META.unpack_from(view, HEADER.size)))
    if not (0 < meta["nodes"] <= 4096 and 0 <= meta["specials"] <= 3000 and
            0 <= meta["changes"] <= 192 and 0 <= meta["choices"] <= 1280 and
            0 <= meta["discarded"] and 0 <= meta["missed_changes"]):
        raise ValueError("invalid graph counts")
    offset = 0

    def records(code, payload, count):
        nonlocal offset
        for index in range(count):
            if len(view)-offset < HEADER.size + payload.size:
                raise ValueError("truncated graph")
            kind, size, version, event, tick, item, sentinel = HEADER.unpack_from(view, offset)
            if ((kind, size, version, event, sentinel) != (6, HEADER.size + payload.size, 1, code, -1)
                    or (code in (15, 16) and item != index)):
                raise ValueError("bad graph record or sequence")
            row = payload.unpack_from(view, offset + HEADER.size)
            offset += size
            yield tick, item, row

    def node(row):
        _finite(row[:3]+row[-1:])
        if row[19] > 14 or any(dest < 0 or dest >= 4096 for dest in row[3:3+row[19]]):
            raise ValueError("invalid neighbor list")
        return {"position": row[:3], "neighbors": row[3:3+row[19]],
                "sight": row[17], "kind": row[18], "vantage": row[20]}

    base_tick, _, _ = next(records(14, META, 1))
    nodes = [node(row) for _, _, row in records(15, NODE, meta["nodes"])]
    jumps = []
    for _, _, row in records(16, CROSSING, meta["specials"]):
        _finite(row[3:])
        jumps.append(dict(start=row[0], end=row[1], kind=row[2], takeoff=row[3:6], landing=row[6:9],
                          distance=math.dist(row[3:5], row[6:8]), rise=row[8] - row[5]))
    changes = []
    for tick, index, row in records(18, NODE, meta["changes"]):
        if not 0 <= index < 4096:
            raise ValueError("bad node revision")
        changes.append((tick, index, node(row)))
    choices = []
    for tick, slot, row in records(17, CHOICE, meta["choices"]):
        choice = dict(zip(CHOICE_FIELDS, row[:16]), tick=tick, slot=slot)
        if not (0 <= slot < 16 and 0 <= choice["selected"] < choice["count"] <= 13
                and 0 <= choice["best"] < choice["count"] and 0 <= choice["reason"] < len(REASONS)):
            raise ValueError("bad choice index")
        _finite(row[16:28])
        choice.update(origin=row[16:19], destination=row[19:22], last_seen=row[22:25] if choice["age"] >= 0 else None,
                      velocity=row[25:28], path=[n for n in row[28:40] if n >= 0],
                      reason_name=REASONS[choice["reason"]])
        options = []
        for i in range(choice["count"]):
            k, flags, original, personality, total = row[40+i*5:45+i*5]
            options.append(dict(kind=k, emergency=bool(flags & 1), resume=bool(flags & 2),
                                original=original/100, personality=personality/100, score=total/100,
                                other_adjustment=(total-personality-original)/100))
        choice["options"] = options
        # Scores are quantised to 0.01. Ties cannot be independently ordered.
        choice["winner_consistent"] = max(o["score"] for o in options) <= options[choice["best"]]["score"] + .011
        choices.append(choice)
    if offset != len(view):
        raise ValueError("unaccounted graph bytes")
    return dict(tick=base_tick, meta=meta, nodes=nodes, crossings=jumps, changes=changes, choices=choices)


def recording_graph(raw):
    from hit_evidence import BREC, decode
    decode(raw)
    offset = 0
    while offset < len(raw):
        header = BREC.unpack_from(raw, offset)
        start = offset + header[2]
        offset = start + header[11]
        if header[11] >= HEADER.size and raw[start] == 6 and raw[start+3] == 14:
            return parse_graph(raw[start:offset])
    raise ValueError("no graph snapshot in this recording")


def route(graph, start, goal, at=None, exclude=()):
    """Independent directed reachability check. No path costs, traits or physical clearance inferred."""
    nodes = dict(enumerate(graph["nodes"]))
    if at is not None:
        if at < graph["tick"]:
            raise ValueError("requested time precedes graph snapshot")
        for tick, index, n in graph["changes"]:
            if tick <= at:
                nodes[index] = n
    if start not in nodes or goal not in nodes or nodes[start]["kind"] == 5 or nodes[goal]["kind"] == 5:
        return None
    pending = deque([start])
    via = {start: None}
    while pending:
        u = pending.popleft()
        if u == goal:
            path = []
            while u is not None:
                path.append(u)
                u = via[u]
            return path[::-1]
        for v in nodes[u]["neighbors"]:
            if v in nodes and nodes[v]["kind"] != 5 and v not in via and (u, v) not in exclude:
                pending.append(v)
                via[v] = u
    return []


def reconstruct(graph, slot=None, tick=None):
    meta = graph["meta"]
    tick = graph["tick"] if tick is None else tick
    if slot is None and meta["slot"] >= 0:
        slot = meta["slot"]
    report = dict(snapshot_tick=graph["tick"], metadata=meta, tick=tick, slot=slot,
                  invalid_scores=sum(not d["winner_consistent"] for d in graph["choices"]))
    options = [d for d in graph["choices"] if d["tick"] <= tick and (slot is None or d["slot"] == slot)]
    if not options:
        report["choice"] = None
        return report
    d = report["choice"] = max(options, key=lambda r: r["tick"])
    report["decision_age_ticks"] = tick - d["tick"]
    if tick > graph["tick"] and meta["missed_changes"]:
        report["reachability"] = "unknown after missing graph revisions"
    elif tick < graph["tick"]:
        report["reachability"] = "unknown before graph snapshot"
    else:
        u, v, goal = d["from"], d["step"], d["goal"]
        path = route(graph, u, goal, tick)
        report["reachability"] = "unknown endpoint" if path is None else "linked" if path else "disconnected"
        report["shortest_by_edges"] = path
        report["without_planned_edge"] = route(graph, u, goal, tick, {(u, v)})
        report["planned_crossings"] = [c for c in graph["crossings"] if (c["start"], c["end"]) == (u, v)]
        report["basis"] = "captured topology" if tick == graph["tick"] else "snapshot plus retained link edits"
    return report


def read_raw(path):
    with (gzip.open(path, "rb") if path.name.endswith(".gz") else path.open("rb")) as f:
        raw = f.read((8 << 20)+1)
    if len(raw) > 8 << 20:
        raise ValueError("oversize recording")
    return raw


def read(path):
    return recording_graph(read_raw(path))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recording", type=Path)
    parser.add_argument("--tick", type=int)
    parser.add_argument("--slot", type=int)
    parser.add_argument("--export", type=Path, help="Create a standalone JSON fixture with anonymous graph and decisions")
    parser.add_argument("--trajectory", action="store_true",
                        help="Compare a decision against subsequent recorded positions up to the next decision")
    args = parser.parse_args()
    raw = read_raw(args.recording)
    g = recording_graph(raw)
    if args.export:
        with args.export.open("x", encoding="utf8") as file:
            json.dump(g, file, allow_nan=False, separators=(",", ":"))
    result = reconstruct(g, args.slot, args.tick)
    if args.trajectory and result["choice"]:
        from recording_trace import compare_path
        d = result["choice"]
        end = min([d["tick"] + 150] + [e["tick"] for e in g["choices"]
                                     if e["slot"] == d["slot"] and e["tick"] > d["tick"]])
        result["actual_motion"] = compare_path(raw, d, end, g)
    print(json.dumps(result, indent=2, allow_nan=False))
