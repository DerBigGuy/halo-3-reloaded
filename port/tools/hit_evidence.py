"""Inspect the optional hit evidence chunk of one .rec or uploaded .rec.gz at a time."""
import argparse
from collections import Counter
import gzip
import json
import math
from pathlib import Path
import struct

from hitreg import outcome, rounds

BREC = struct.Struct("<4sHHiIiiHBBiIB5BBx")
HEADER = struct.Struct("<BBBBiii")
SCHEMA = {
    11: ("runtime", "18i", "elapsed_ms frames worst_ms over50 over100 over250 poll_count poll_max_ms "
         "position_updates warps peers ping_ms jitter_ms loss_permille saturated backoff throttles audio_underruns"),
    12: ("decision", "12h6f", "slot mode task weight target goal from step index length skill riding destination velocity"),
    13: ("incident", "4i", "slot code a b"),
    19: ("recording_key", "2I", "lo hi"),
    1: ("fire", "9if", "weapon owner user slot barrel kind create forced predicted error"),
    2: ("launch", "9i15f", "weapon owner user slot kind zoom current_motion skip_cone assist "
        "origin aim ray velocity cone distribution scale"),
    10: ("resolution", "5i", "slot kind victim flags delay"),
    3: ("step", "7i7f", "kind continuing type target node biped region fraction start end"),
    4: ("damage", "5i4f", "target node region material removed shield body"),
    5: ("end", "i", "predicted"),
    6: ("context", "5i15f", "slot kind target target_unit flags eye aim velocity chest target_velocity"),
    7: ("coverage", "2I", "written dropped"),
    9: ("candidate", "7i18f", "target slot contact recovered node region parent limit fraction start delta "
        "position velocity radius crouch shield_before body_before"),
    8: ("queue", "14i3f", "weapon slot kind barrel host_live simulation accepted predicted_count "
        "projectile_count impact_count assist_target primary prediction_type skip_error aim"),
}
VECTORS = set("origin aim ray velocity start end delta position destination eye chest target_velocity".split())


def decode(data):
    at = 0
    match = previous = None
    events = []
    while at < len(data):
        if len(data) - at < BREC.size:
            raise ValueError("truncated BREC")
        h = BREC.unpack_from(data, at)
        end = at + h[2] + h[11]
        if h[:2] != (b"BREC", 1) or not BREC.size <= h[2] or end > len(data):
            raise ValueError("invalid chunk")
        if previous is not None and (previous + 1 != h[7] or match != h[3:7]):
            raise ValueError("missing or unrelated chunks")
        previous, match = h[7], h[3:7]
        pos, at = at + h[2], end
        if pos == end or data[pos] != 6:
            continue
        if end-pos >= HEADER.size and data[pos+3] == 14:
            from bot_reconstruction import parse_graph
            parse_graph(memoryview(data)[pos:end])
            continue
        while pos < end:
            if end - pos < HEADER.size:
                raise ValueError("short evidence header")
            typ, size, version, event, tick, shot, projectile = HEADER.unpack_from(data, pos)
            if typ != 6 or version != 1 or event not in SCHEMA or pos + size > end:
                raise ValueError("unsupported or truncated evidence")
            name, fmt, fields = SCHEMA[event]
            payload = struct.Struct("<" + fmt)
            if size != HEADER.size + payload.size:
                raise ValueError("incorrect event size")
            values = iter(payload.unpack_from(data, pos + HEADER.size))
            row = dict(event=name, tick=tick, shot=shot, projectile=projectile)
            for key in fields.split():
                n = 3 if key in VECTORS else 2 if key in ("shield", "body") else 1
                vals = [next(values) for _ in range(n)]
                if not all(map(math.isfinite, vals)):
                    raise ValueError("nonfinite telemetry")
                row[key] = vals if n > 1 else vals[0]
            if row["event"] == "coverage" and (pos + size != end or row["written"] != len(events)):
                raise ValueError("coverage mismatch")
            if event == 13:
                names = ("crossfail navstall crossfalse stuck intdrop planend legavoid coachpass pursuit press crossblock noroute").split()
                row["reason"] = names[row["code"]] if 0 <= row["code"] < len(names) else "unknown"
            events.append(row)
            pos += size
    if events and events[-1]["event"] != "coverage":
        raise ValueError("missing coverage footer")
    return events


def trace(events):
    for row in events:
        if row["event"] not in ("fire", "launch", "step", "damage", "end"):
            continue
        def field(v):
            return ",".join(map(str, v)) if isinstance(v, list) else str(v)
        yield "hitreg " + row["event"] + " " + " ".join(
            f"{k}={field(v)}" for k, v in row.items() if k != "event")


def report(data, details=False):
    events = decode(data)
    if not events:
        return {"coverage": "no evidence chunk", "writer_version": data[43] if data else None}
    h = BREC.unpack_from(data)
    counts = Counter()
    checks = Counter()

    def identity(row):
        return tuple(int(row[k]) for k in ("slot", "shot", "tick", "kind"))

    launched = Counter(identity(r) for r in events if r["event"] == "launch")
    credits = {identity(r): r for r in events if r["event"] == "resolution"}
    for shot in rounds(trace(events)):
        result = outcome(shot) if h[9] else "client observation only"
        counts[shot["kind"] + " " + result] += 1
        if not h[9] or shot.get("predicted") == "1" or result == "predicted only":
            continue
        key = identity(shot)
        if key not in credits or launched[key] != 1 or result == "incomplete":
            checks["unresolved"] += 1
        elif credits[key]["flags"] & 128:
            checks["observation ended in flight"] += 1
        elif credits[key]["flags"] & 1:
            checks["credited with vitality decrease" if result == "damage observed"
                   else "credited without observed decrease"] += 1
        elif result == "damage observed":
            checks["decrease without player credit"] += 1
        else:
            checks["no credit or observed decrease"] += 1
    summary = dict(map=h[3], engine=h[5], authority=bool(h[9]), self_slot=h[12],
                   coverage="partial" if events[-1]["dropped"] else "no reported drops",
                   dropped=events[-1]["dropped"], events=Counter(r["event"] for r in events),
                   launches=counts, credit_checks=checks,
                   model_tests=Counter("miss" if not r["contact"] else
                                       "behind nearer or equal contact" if r["fraction"] >= r["limit"] else
                                       "contact" for r in events if r["event"] == "candidate"),
                   credited_hits=sum(r["event"] == "resolution" and bool(r["flags"] & 1) for r in events),
                   rejected_queues=sum(r["event"] == "queue" and not r["accepted"] for r in events),
                   recovered_candidates=sum(r["event"] == "candidate" and r["recovered"] == 1 for r in events))
    keys = [r for r in events if r["event"] == "recording_key"]
    if len(keys) > 1:
        raise ValueError("duplicate recording key")
    if keys:
        summary["recording_key"] = f'{keys[0]["hi"]:08x}{keys[0]["lo"]:08x}'
    windows = [r for r in events if r["event"] == "runtime"]
    if windows:
        summary["runtime"] = {
            "samples": len(windows),
            "totals": {k: sum(r[k] for r in windows if r[k] >= 0) for k in (
                "elapsed_ms", "frames", "over50", "over100", "over250", "poll_count", "position_updates",
                "warps", "audio_underruns")},
            "peaks": {k: max((r[k] for r in windows if r[k] >= 0), default=None) for k in (
                "worst_ms", "poll_max_ms", "ping_ms", "jitter_ms", "loss_permille", "saturated", "backoff")},
        }
    summary["incidents"] = Counter(r["reason"] for r in events if r["event"] == "incident")
    if details:
        summary["records"] = events
    return summary


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs="+", type=Path)
    parser.add_argument("--details", action="store_true")
    args = parser.parse_args()
    failed = False
    for path in args.files:
        try:
            with (gzip.open if path.suffix == ".gz" else open)(path, "rb") as f:
                data = f.read(8 * 1024 * 1024 + 1)
            if len(data) > 8 * 1024 * 1024:
                raise ValueError("recording too large")
            print(json.dumps(report(data, args.details)))
        except (ValueError, OSError, EOFError) as exc:
            print(json.dumps({"error": str(exc)}))
            failed = True
    raise SystemExit(int(failed))
