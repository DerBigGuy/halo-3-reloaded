"""Compare complete N5 playback traces in lockstep, using bounded memory."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import re
import struct

from film import inspect_film, require

WORLD = "applied number flags mask verify_time verify_seed before seed_before after seed_after map round active state desired start seconds timer".split()
PLAYER = "team score pending respawn death lives present attached".split()
FLOATS = [f"{vec}.{axis}" for vec in ("position", "velocity", "forward", "up") for axis in "xyz"] + ["body", "shield"]
FIELDS = WORLD + [f"p{i}.{key}" for i in range(2) for key in PLAYER + FLOATS]
TICK = re.compile(rb"\[n5\] tick" + rb" [0-9a-f]{8}" * len(FIELDS))
SCHEMA = "n5-snowbound-1"


def describe(name, word):
    if name.startswith("p") and name.split(".", 1)[1] in FLOATS:
        value, = struct.unpack(">f", word.to_bytes(4, "big"))
        return f"{value:.9g} (0x{word:08x})"
    return str(word if word < 2**31 or "seed" in name else word - 2**32)


def mismatch(tick, field, expected, actual):
    if expected != actual:
        raise ValueError(f"tick {tick} (update {tick - 1}), {field} expected {describe(field, expected)}, "
                         f"got {describe(field, actual)}")


def decode(line, film, index):
    n = index + 1
    require(TICK.fullmatch(line), f"missing or malformed row at tick {n}")
    words = [int(x, 16) for x in line.split()[2:]]
    values = dict(zip(FIELDS, words))
    for key, expected in (("applied", index), ("number", index), ("flags", film.flags[index]), ("mask", 3), ("map", 360)):
        mismatch(n, key, expected, values[key])
    require(values["active"] <= 1, f"tick {n} invalid round flag")
    for slot in ("p0.", "p1."):
        present = values[slot + "present"]
        require(present <= 1 and values[slot + "attached"] <= present, f"tick {n} invalid {slot}unit")
        for key in FLOATS:
            word = values[slot + key]
            require((word & 0x7f800000) != 0x7f800000 and (present or not word),
                    f"tick {n} invalid {slot}{key}")
    return values


def read_trace(path, film):
    # No sorting or deduplication. Rewinding or dropping a row invalidates a run.
    with path.open("rb") as source:
        meta = json.loads(source.readline(2048))
        require(isinstance(meta, dict) and meta.get("schema") == SCHEMA, f"{path.name} wrong trace format")
        require(meta.get("film") == film.digest and meta.get("count") == film.count, f"{path.name} different film")
        require(meta.get("exit") == 0, f"{path.name} failed exit")
        for name in ("build", "host", "binary", "run"):
            require(isinstance(meta.get(name), str) and meta[name].strip(), f"{path.name} missing {name}")
        require(re.fullmatch("[0-9a-f]{64}", meta["binary"]), f"{path.name} invalid binary digest")
        yield meta
        digest = sha256()
        seen = [False, False]
        for i in range(film.count):
            line = source.readline(1024)
            require(line.endswith(b"\n"), f"{path.name} missing tick {i + 1}")
            values = decode(line[:-1], film, i)
            digest.update(line)
            for p in range(2):
                seen[p] |= bool(values[f"p{p}.present"])
            yield values
        require(all(seen), f"{path.name} no active unit observed for one or both players")
        require(source.readline(128) == b"end " + digest.hexdigest().encode() + b"\n" and not source.read(1),
                f"{path.name} bad trace digest, incomplete or extra data")


def recording_rows(path):
    # Optional evidence from the existing M5 recorder. Its completed ticks are
    # one-based. Its process exit is a separate result from playback.
    with path.open(encoding="utf-8", errors="replace") as src:
        for line in src:
            if line.startswith("[tick] "):
                yield {k: int(v) for k, v in (field.split("=") for field in line.split()[1:])}


def compare(film, reference, candidate, recording=None):
    require(not reference.samefile(candidate), "supply two independent captures")
    traces = [read_trace(p, film) for p in (reference, candidate)]
    evidence = recording_rows(recording) if recording else None
    try:
        labels = [next(t) for t in traces]
        require(labels[0]["run"] != labels[1]["run"], "duplicate capture, supply two independent runs")
        digest = sha256()
        previous = None
        transitions = []
        for n in range(1, film.count + 1):
            a, b = (next(t) for t in traces)
            for field in FIELDS:
                mismatch(n, field, a[field], b[field])
            # Even identical runs can be wrong. Check each embedded pre-state
            # against the observed start and the preceding completed tick.
            mismatch(n, "before", previous["after"] if previous else 0, a["before"])
            if previous:
                mismatch(n, "seed_before", previous["seed_after"], a["seed_before"])
            mismatch(n, "verify_time", a["verify_time"], a["before"])
            mismatch(n, "verify_seed", a["verify_seed"], a["seed_before"])
            mismatch(n, "after", a["before"] + (a["flags"] & 1), a["after"])
            if evidence is not None:
                row = next(evidence, None)
                require(row is not None and all(row.get(k) == n for k in ("n", "tick", "used"))
                        and row.get("players") == 2, f"missing recorder boundary {n}")
                for key, field in (("game", "after"), ("rng", "seed_after"), ("map", "map"),
                                   ("round", "round"), ("active", "active")):
                    require(key in row, f"tick {n} missing recorder field {key}")
                    mismatch(n, field, row[key], a[field])
            if not previous or (previous["round"], previous["active"]) != (a["round"], a["active"]):
                transitions.append((n, a["round"], a["active"]))
            digest.update(struct.pack(f">{len(FIELDS)}I", *a.values()))
            previous = a
        # Advance both generators through the footer validation before success.
        for t in traces:
            require(next(t, None) is None, "unexpected extra tick")
        if evidence is not None:
            require(next(evidence, None) is None, "extra recorder ticks")
        return {"ticks": film.count, "fields": len(FIELDS), "state_sha256": digest.hexdigest(),
                "transitions": transitions, "runs": labels, "checked_recorder": evidence is not None}
    finally:
        for t in traces:
            t.close()
        if evidence is not None:
            evidence.close()


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("film", type=Path)
    cli.add_argument("reference", type=Path)
    cli.add_argument("candidate", type=Path)
    cli.add_argument("--recording-log", type=Path)
    args = cli.parse_args()
    try:
        print(json.dumps(compare(inspect_film(args.film), args.reference, args.candidate, args.recording_log), indent=2))
    except (ValueError, OSError) as exc:
        cli.exit(1, f"N5 comparison failed at {exc}\n")
