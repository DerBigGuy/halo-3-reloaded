"""Review one private archive. Only print aggregate counts, short evidence hashes and numeric reasons."""
import argparse
from collections import Counter, defaultdict
import gzip
import hashlib
import json
from pathlib import Path
import re
import sqlite3
import struct
import sys
import zlib

from game_diagnostics import (decode as page_decode, read_raw as page_read, review as page_review,
                              recording_keys, recording_rows, replay)
from diagnostic_schema import EVENTS
from hit_evidence import BREC, decode, report
from recording_trace import legacy_totals
from telemetry_collect import checksum, NAMES


def build_of(row):
    name = (row.get("client") or {}).get("version")
    return name if isinstance(name, str) and re.fullmatch(r"[a-zA-Z0-9.+_-]{1,64}", name) else "unknown"


def recording_data(path):
    with gzip.open(path, "rb") as stream:
        raw = stream.read((8 << 20)+1)
    if len(raw) > 8 << 20 or len(raw) < BREC.size:
        raise ValueError("invalid recording size")
    return raw


def inspect(raw):
    header = BREC.unpack_from(raw)
    result = legacy_totals(raw)
    detail = report(raw)
    result["raw_digest"] = hashlib.sha256(raw).hexdigest()
    result["identity"] = list(header[3:7]) + list(header[8:10]) + [len(raw)]
    result["writer"] = raw[43]
    result["detail"] = detail["coverage"]
    result["events"] = detail.get("events", {})
    result["link"] = detail.get("recording_key")
    result["drops"] = detail.get("dropped", 0)
    result["launches"] = detail.get("launches", {})
    result["checks"] = detail.get("credit_checks", {})
    result["queue_rejections"] = detail.get("rejected_queues", 0)
    result["incidents"] = detail.get("incidents", {})
    if result["events"]:
        for event in decode(raw):
            if event["event"] == "incident" and event["reason"] in ("navstall", "crossfalse", "stuck", "noroute", "crossfail"):
                result.setdefault("case", [event["reason"], event["tick"]])
            if event["event"] == "queue" and not event["accepted"]:
                result.setdefault("case", ["queue_rejected", event["tick"]])
            if event["event"] == "resolution" and event["flags"] & 32 and not event["flags"] & (5 | 128):
                result.setdefault("case", ["in_sight_without_credit", event["tick"]])
    at = 0
    while at < len(raw):
        h = BREC.unpack_from(raw, at)
        start = at + h[2]
        at = start + h[11]
        if at-start >= 16 and raw[start] == 6 and raw[start+3] == 14:
            from bot_reconstruction import parse_graph
            graph = parse_graph(memoryview(raw)[start:at])
            meta = graph["meta"]
            result["graph"] = {"choices": meta["choices"], "discarded": meta["discarded"],
                               "missed_changes": meta["missed_changes"],
                               "inconsistent_ranking": sum(not d["winner_consistent"] for d in graph["choices"])}
            if meta["cause"] >= 0:
                result["case"] = ["graph_incident", graph["tick"]]
            break
    if result["first_near_aim_tick"] is not None and not result["events"]:
        result["case"] = ["legacy_near_aim_no_credit", result["first_near_aim_tick"]]
    return result


def receipts(root):
    """Receipts are the content index. An interrupted transfer can only become visible after commit."""
    found = {}
    for path in sorted((root/"receipts").glob("*.json")):
        if path.is_symlink():
            raise ValueError("link in receipts")
        raw = path.read_bytes()
        if hashlib.sha256(raw).hexdigest() != path.stem:
            raise ValueError("corrupt receipt")
        for folder, name, length, digest in json.loads(raw):
            if (folder not in NAMES or not re.fullmatch(NAMES[folder], name) or
                    type(length) is not int or not 0 <= length <= 64 << 20 or
                    not re.fullmatch(r"[0-9a-f]{64}", digest)):
                raise ValueError("invalid receipt")
            key = (folder, name)
            if found.setdefault(key, (length, digest)) != (length, digest):
                raise ValueError("conflicting receipts")
    return found


def verify(root, index, folder, name, full=True):
    path = root / folder / name
    length, digest = index[folder, name]
    if path.is_symlink() or path.parent.resolve() != root / folder or path.stat().st_size != length:
        raise ValueError("missing, redirected or resized file")
    if full and checksum(path) != digest:
        raise ValueError("checksum mismatch")
    return path, digest


def cached(db, path, digest):
    # A cache hit is only used for the same verified compressed bytes. No profile or file names.
    if db is None:
        return json.loads(json.dumps(inspect(recording_data(path)), allow_nan=False)), 0
    digest = "v4:" + digest
    row = db.execute("SELECT info FROM records WHERE digest=?", (digest,)).fetchone()
    if row:
        return json.loads(row[0]), 1
    info = inspect(recording_data(path))
    packed = json.dumps(info, separators=(",", ":"), allow_nan=False)
    db.execute("INSERT INTO records VALUES (?, ?)", (digest, packed))
    return json.loads(packed), 0


def initial():
    return dict(summaries=0, host_summaries=0, host_movement_summaries=0, movement=Counter(),
                recordings=0, host_recordings=0, client_recordings=0, host_with_shot_records=0,
                sample_counts=Counter(), host_weapon_counts=defaultdict(Counter),
                detailed_coverage=Counter(), writer_support=Counter(), recording_events=Counter(),
                reported_drops=0, graph_recordings=0, graph=Counter(), recording_links=0,
                matched_pages=0, matched_recordings=0, missing_joins=0,
                host_projectiles=Counter(), host_credit_checks=Counter(), client_projectiles=Counter(),
                queue_rejections=0, incidents=Counter())


def summary_row(group, data):
    group["summaries"] += 1
    if not data.get("authority"):
        return
    group["host_summaries"] += 1
    motion = data.get("combat", {}).get("botMovement") or {}
    if motion:
        group["host_movement_summaries"] += 1
        for key in ("liveSeconds", "crossStarts", "crossLanded", "crossTimeout", "crossMissed",
                    "crossExhausted", "crossGroundStall", "noRoute", "entryStalls", "recoveries",
                    "travelStarts", "travelDeaths", "travelGains", "travelRetries", "travelTimeouts"):
            if type(motion.get(key)) is int and 0 <= motion[key] <= 2**31 - 1:
                group["movement"][key] += motion[key]


def recording_row(group, meta, info):
    identity = [meta[k] for k in ("mapId", "layoutHash", "engine", "started", "teamGame", "authority", "uncompressedBytes")]
    if identity != info["identity"] or (
            "uncompressedSha256" in meta and meta["uncompressedSha256"] != info.get("raw_digest")):
        raise ValueError("recording and metadata disagree")
    group["recordings"] += 1
    group["sample_counts"].update(info["samples"])
    group["writer_support"][str(info["writer"])] += 1
    group["detailed_coverage"][info["detail"]] += 1
    group["recording_events"].update(info["events"])
    group["queue_rejections"] += info["queue_rejections"]
    group["reported_drops"] += info["drops"]
    group["incidents"].update(info["incidents"])
    group["recording_links"] += bool(info["link"])
    if "graph" in info:
        group["graph_recordings"] += 1
        group["graph"].update(info["graph"])
    if info["authority"]:
        group["host_recordings"] += 1
        group["host_with_shot_records"] += bool(info["samples"].get("shot_records"))
        for weapon, counts in info["host_weapon_counts"].items():
            group["host_weapon_counts"][weapon].update(counts)
        group["host_projectiles"].update(info["launches"])
        group["host_credit_checks"].update(info["checks"])
    else:
        group["client_recordings"] += 1
        group["client_projectiles"].update(info["launches"])


def run(root, *, build=None, cache=False, cases=8):
    root = Path(root).resolve()
    if not (root/"receipts").is_dir():
        raise ValueError("no archive ledger found")
    index = receipts(root)
    groups, errors, examples = defaultdict(initial), Counter(), []
    pages, keys = [], defaultdict(set)
    # Relate a recording only to the random key actually written in its corresponding page.
    for folder, name in index:
        if folder != "diagnostics":
            continue
        try:
            path, digest = verify(root, index, folder, name)
            r = page_decode(page_read(path))
            if r["mode"] != "share":
                raise ValueError("unexpected local page")
            if build and build != r["version"]:
                continue
            pages.append(path)
            for key in recording_keys(r):
                keys[key].add(path)
        except (OSError, ValueError, EOFError, KeyError, zlib.error, struct.error):
            errors["diagnostic"] += 1
    reused = 0
    if cache and (root/"review.sqlite3").is_symlink():
        raise ValueError("redirected cache")
    db = sqlite3.connect(root/"review.sqlite3") if cache else None
    try:
        if db is not None:
            db.execute("PRAGMA cache_size=-2048")
            db.execute("CREATE TABLE IF NOT EXISTS records (digest TEXT PRIMARY KEY, info TEXT NOT NULL)")
            # Version the cache key when the shape or interpretation of the derived results changes.
        for folder, name in sorted(index):
            if folder not in ("recordings", "summaries") or name.endswith(".rec.gz"):
                continue
            try:
                path, _ = verify(root, index, folder, name)
                if folder == "summaries":
                    with path.open("rb") as f:
                        for line in f:
                            try:
                                data = json.loads(line)
                                version = build_of(data)
                                if not build or version == build:
                                    summary_row(groups[version], data)
                            except (ValueError, KeyError, TypeError, AttributeError):
                                errors["summary_row"] += 1
                    continue
                meta = json.loads(path.read_bytes())
                version = build_of(meta)
                if build and version != build:
                    continue
                rec, digest = verify(root, index, folder, name[:-10]+".rec.gz")
                if meta["compressedBytes"] != rec.stat().st_size:
                    raise ValueError("incorrect compressed size")
                info, hit = cached(db, rec, digest)
                reused += hit
                group = groups[version]
                recording_row(group, meta, info)
                if info["link"]:
                    matches = keys.get(info["link"], ())
                    group["matched_pages"] += len(matches)
                    group["matched_recordings"] += bool(matches)
                    group["missing_joins"] += not matches
                if info.get("case") and len(examples) < cases:
                    why, tick = info["case"]
                    examples.append(dict(recording=digest[:20], build=version, map=meta["mapId"],
                                         reason=why, tick=tick))
                if db is not None and group["recordings"] % 32 == 0:
                    db.commit()
            except (OSError, EOFError, ValueError, KeyError, AttributeError, TypeError, struct.error, zlib.error):
                errors[folder] += 1
        if db is not None:
            db.commit()
    finally:
        if db is not None:
            db.close()
    return dict(builds=groups, invalid=errors, case_examples=examples, reused=reused,
                diagnostics=page_review(pages) if pages else None,
                interpretation=("Verified files received. Summary and recording eligibility differ. "
                                "No hit credit alone does not establish a registration fault. "
                                "Missing detailed evidence is unknown. Counts are not unique players."))

def explain(raw, tick):
    """The same deterministic questions are rerun by --check-case on extracted clips."""
    from bot_reconstruction import recording_graph, reconstruct
    from recording_trace import compare_path
    info = inspect(raw)
    result = {k: v for k, v in info.items() if k not in ("identity", "link", "raw_digest")}
    if "graph" in info:
        graph = recording_graph(raw)
        found = reconstruct(graph, tick=tick)
        result["decision"] = found
        if found["choice"]:
            choice = found["choice"]
            end = min([choice["tick"] + 150] + [e["tick"] for e in graph["choices"]
                      if e["slot"] == choice["slot"] and e["tick"] > choice["tick"]])
            path = compare_path(raw, choice, end=end, graph=graph)
            path.pop("observed")
            result["motion"] = path
    return result


# Retain ordered, independently verifiable diagnostic rows in a bounded extracted case.
# Each file is a sequence of the existing 32-byte numeric events, without account metadata.
CASE_ROW = struct.Struct("<IIiIiiii")
CASE_MAX_ROWS = 16384
CASE_CODES = {name: i for i, name in enumerate(EVENTS) if name}


def matching_context(root, index, info, tick, radius):
    rows, source, truncated = {}, None, False
    key = info.get("link")
    if not key:
        return b"", False
    identity = info["identity"]
    for folder, name in index:
        if folder != "diagnostics":
            continue
        page, _ = verify(root, index, folder, name)
        r = page_decode(page_read(page))
        if r["mode"] != "share" or key not in recording_keys(r):
            continue
        launch = (r["session"], r["platform"], r["build"])
        if source and source != launch:
            raise ValueError("ambiguous recording key across launches")
        source = launch
        for seq, ms, t, kind, raw in recording_rows(r, key, identity[0], identity[2], bool(identity[5])):
            if abs(t - tick) > radius:
                continue
            row = CASE_ROW.pack(seq, ms, t, CASE_CODES[kind], *raw)
            if rows.setdefault(seq, row) != row:
                raise ValueError("overlapping diagnostics disagree")
        if len(rows) > CASE_MAX_ROWS:
            # Prefer the centre of the incident. Replay splits whenever a sequence is missing.
            nearest = sorted(rows, key=lambda n: (abs(struct.unpack_from("<i", rows[n], 8)[0] - tick), n))
            rows = {n: rows[n] for n in nearest[:CASE_MAX_ROWS]}
            truncated = True
    return b"".join(rows[n] for n in sorted(rows)), truncated


def context_analysis(raw, context, tick, radius):
    from bot_reconstruction import recording_graph
    from recording_trace import check_traversals
    if len(context) % CASE_ROW.size or len(context) > CASE_MAX_ROWS * CASE_ROW.size:
        raise ValueError("invalid context size")
    rows = []
    for seq, ms, t, code, *values in CASE_ROW.iter_unpack(context):
        if not 0 < code < len(EVENTS) or abs(t - tick) > radius:
            raise ValueError("invalid incident context")
        rows.append([seq, ms, t, EVENTS[code], values])
    analysis = replay(rows)
    graph = None
    if analysis["traversals"]:
        try:
            graph = recording_graph(raw)
        except ValueError as exc:
            if "no graph" not in str(exc).lower():
                raise
    analysis["traversal_evidence"] = check_traversals(raw, analysis["traversals"], graph)
    analysis["sequence_breaks"] = sum(row[0] != prior[0] + 1 for prior, row in zip(rows, rows[1:]))
    return analysis


def analysis_digest(analysis):
    encoded = json.dumps(analysis, sort_keys=True, allow_nan=False, separators=(",", ":"))
    return hashlib.sha256(encoded.encode()).hexdigest()


def extract(root, prefix, dest, tick=None, radius=150):
    """A bounded offline regression fixture. Refuse an ambiguous search or an existing destination."""
    from incident_clip import clip
    root, dest = Path(root).resolve(), Path(dest).resolve()
    if not re.fullmatch(r"[a-f0-9]{20,64}", prefix) or not 0 < radius <= 1800:
        raise ValueError("expected a recording ID and a positive radius up to 1800 ticks")
    if root == dest or root in dest.parents:
        raise ValueError("keep derived cases outside the archive")
    index = receipts(root)
    matches = [(f, n) for (f, n), (_, sha) in index.items()
               if f == "recordings" and n.endswith(".rec.gz") and sha.startswith(prefix)]
    if len(matches) != 1:
        raise ValueError("recording ID missing or ambiguous")
    rec, digest = verify(root, index, *matches[0])
    data = recording_data(rec)
    info = inspect(data)
    if tick is None:
        if not info.get("case"):
            raise ValueError("no representative incident, supply --tick")
        tick = info["case"][1]
    small = clip(data, tick, radius)
    expected = explain(small, tick)
    context, truncated = matching_context(root, index, info, tick, radius)
    analysis = context_analysis(small, context, tick, radius)
    compressed = gzip.compress(small, compresslevel=3, mtime=0)
    packed = gzip.compress(context, compresslevel=3, mtime=0)
    manifest = dict(format="BREC-incident-2", tick=tick, radius=radius, recording=digest[:20],
                    clip_sha256=hashlib.sha256(compressed).hexdigest(), expected=expected,
                    context_sha256=hashlib.sha256(packed).hexdigest(), context_trimmed=truncated,
                    replay_sha256=analysis_digest(analysis))
    dest.mkdir(exist_ok=False)
    with (dest/"context.bin.gz").open("xb") as f:
        f.write(packed)
    with (dest/"incident.rec.gz").open("xb") as f:
        f.write(compressed)
    with (dest/"expected.json").open("x", encoding="utf8") as f:
        json.dump(manifest, f, allow_nan=False, separators=(",", ":"))
    return check_case(dest)


def check_case(dest, details=False):
    dest = Path(dest)
    expected, recording = dest/"expected.json", dest/"incident.rec.gz"
    if expected.stat().st_size > 4 << 20 or recording.stat().st_size > 9 << 20:
        raise ValueError("excessive fixture size")
    manifest = json.loads(expected.read_bytes())
    if (manifest["format"] not in ("BREC-incident-1", "BREC-incident-2") or
            checksum(recording) != manifest["clip_sha256"]):
        raise ValueError("incident integrity failure")
    raw = recording_data(recording)
    observed = explain(raw, manifest["tick"])
    if json.loads(json.dumps(observed, allow_nan=False)) != manifest["expected"]:
        raise ValueError("incident analysis changed")
    result = dict(verified=True, tick=manifest["tick"], evidence=observed["detail"],
                  clipped_rows=observed["samples"])
    if manifest["format"] == "BREC-incident-1":
        result.update(matched_traversals=len(manifest["context_from_matching_pages"]), context_verified=False)
        return result
    context = dest/"context.bin.gz"
    if context.stat().st_size > 1 << 20 or checksum(context) != manifest["context_sha256"]:
        raise ValueError("incident context integrity failure")
    with gzip.open(context, "rb") as f:
        rows = f.read(CASE_MAX_ROWS * CASE_ROW.size + 1)
    analysis = context_analysis(raw, rows, manifest["tick"], manifest["radius"])
    if analysis_digest(analysis) != manifest["replay_sha256"]:
        raise ValueError("incident context changed on replay")
    result.update(matched_traversals=len(analysis["traversal_evidence"]),
                  context_verified=bool(rows), context_rows=len(rows) // CASE_ROW.size,
                  context_trimmed=manifest["context_trimmed"], sequence_breaks=analysis["sequence_breaks"])
    if details:
        result.update(analysis=analysis, recording=observed)
    return result


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("root", type=Path, help="Archive with receipts, or a fixture directory for --check-case")
    p.add_argument("--build", help="Exact client version, such as 1.0.0-beta.11")
    p.add_argument("--cache", action="store_true", help="Reuse locally decoded statistics after SHA-256 verification")
    p.add_argument("--extract", help="Recording digest prefix shown by case_examples")
    p.add_argument("--out", type=Path, help="New directory for extracted evidence")
    p.add_argument("--tick", type=int)
    p.add_argument("--radius", type=int, default=150)
    p.add_argument("--check-case", action="store_true")
    p.add_argument("--details", action="store_true", help="Include linked decision, shot and movement evidence with --check-case")
    args = p.parse_args()
    if args.details and not args.check_case:
        p.error("--details requires --check-case")
    if args.check_case:
        result = check_case(args.root, args.details)
    elif args.extract:
        if not args.out:
            p.error("--extract needs --out")
        result = extract(args.root, args.extract, args.out, args.tick, args.radius)
    else:
        result = run(args.root, build=args.build, cache=args.cache)
    print(json.dumps(result, sort_keys=True, allow_nan=False))
    return int(bool(result.get("invalid")))


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, KeyError, ValueError, TypeError, EOFError, struct.error, zlib.error, sqlite3.Error) as exc:
        sys.exit(f"Archive review failed ({type(exc).__name__})")
