"""Offline streaming inventory. Writes no player IDs or per-player details to the report."""
from collections import Counter, defaultdict
import hashlib
import json
import gzip
from pathlib import Path
import struct
import zlib
import argparse
from game_diagnostics import read_raw, decode
from telemetry_collect import checksum, NAMES
import re

HEADER = struct.Struct("<4sHHiIiiHBBiIB5BBx")


def inspect_recording(path, meta):
    count = total = 0
    evidence = graph = False
    sha = hashlib.sha256() if "uncompressedSha256" in meta else None
    first = None
    if path.is_symlink() or path.stat().st_size != meta.get("compressedBytes", path.stat().st_size):
        raise ValueError("recording file size")
    with gzip.open(path, "rb") as f:
        while True:
            data = f.read(HEADER.size)
            if not data:
                break
            h = HEADER.unpack(data)
            if sha:
                sha.update(data)
                identity = data[:24] + data[26:32] + data[36:44]
                if first is not None and first != identity:
                    raise ValueError("mixed recording headers")
                first = identity
            if (h[0] != b"BREC" or h[1] != 1 or h[2] < HEADER.size or h[7] != count
                    or h[3] != meta["mapId"] or h[6] != meta["started"] or h[4] != meta.get("layoutHash", h[4])
                    or h[5] != meta.get("engine", h[5]) or bool(h[8]) != meta.get("teamGame", bool(h[8]))
                    or bool(h[9]) != meta.get("authority", bool(h[9]))):
                raise ValueError("bad recording header")
            total += h[2] + h[11]
            if total > 8 * 1024 * 1024:
                raise ValueError("oversize recording")
            extension = f.read(h[2]-HEADER.size)
            if len(extension) != h[2]-HEADER.size:
                raise ValueError("truncated extension")
            if sha:
                sha.update(extension)
            left = h[11]
            while left:
                block = f.read(min(left, 65536))
                if not block:
                    raise ValueError("truncated chunk")
                if left == h[11] and block[0] == 6:
                    if len(block) < 16:
                        raise ValueError("truncated evidence")
                    if block[3] == 14:
                        graph = True
                    else:
                        evidence = True
                if sha:
                    sha.update(block)
                left -= len(block)
            count += 1
    if not count or total != meta.get("uncompressedBytes", total):
        raise ValueError("recording length")
    if count != meta.get("chunks", count) or (sha and sha.hexdigest() != meta["uncompressedSha256"]):
        raise ValueError("recording receipt mismatch")
    return evidence, graph


def audit(root, bootstrap=False):
    summary = Counter()
    builds = defaultdict(Counter)
    received = {}
    ledger = root / "receipts"
    for file in ledger.glob("*.json"):
        if file.is_symlink():
            summary["bad_receipt"] += 1
            continue
        raw = file.read_bytes()
        if hashlib.sha256(raw).hexdigest() != file.stem:
            summary["bad_receipt"] += 1
            continue
        try:
            for folder, name, length, sha in json.loads(raw):
                if (folder not in NAMES or not re.fullmatch(NAMES[folder], name) or
                        not re.fullmatch("[a-f0-9]{64}", sha) or type(length) is not int or length < 0):
                    raise ValueError("invalid receipt")
                if received.setdefault((folder, name), (length, sha)) != (length, sha):
                    summary["conflicting_receipts"] += 1
        except (TypeError, ValueError):
            summary["bad_receipt"] += 1
    baseline = []
    for folder in NAMES:
        if not (root / folder).is_dir():
            continue
        for path in (root / folder).iterdir():
            if path.is_symlink() or not path.is_file() or not re.fullmatch(NAMES[folder], path.name):
                summary["unrecognised"] += 1
                continue
            size = path.stat().st_size
            sha = checksum(path)
            expected = received.pop((folder, path.name), None)
            if expected and expected != (size, sha):
                summary["bad_digest"] += 1
                continue
            if not expected:
                if bootstrap:
                    baseline.append([folder, path.name, size, sha])
                else:
                    summary["no_receipt"] += 1
            summary["files"] += 1
            summary["bytes"] += size
            if folder == "diagnostics":
                try:
                    report = decode(read_raw(path))
                    if report["mode"] != "share":
                        raise ValueError("unexpected local diagnostic in remote archive")
                    key = f'{report["version"]}/{report["build"]}/{report["platform"]}'
                    builds[key]["diagnostic_pages"] += 1
                    builds[key]["pages_with_warnings"] += bool(report["warnings"])
                    summary["diagnostics"] += 1
                except (OSError, ValueError, EOFError, zlib.error):
                    summary["invalid_diagnostic"] += 1
            elif folder == "summaries":
                with path.open("rb") as file:
                    for line in file:
                        try:
                            row = json.loads(line)
                            builds[(row.get("client") or {}).get("version", "unknown")]["summaries"] += 1
                            summary["summaries"] += 1
                        except (ValueError, AttributeError):
                            summary["invalid_summary"] += 1
            elif path.name.endswith(".meta.json"):
                rec = path.with_name(path.name[:-10] + ".rec.gz")
                try:
                    meta = json.loads(path.read_bytes())
                    has_evidence, has_graph = inspect_recording(rec, meta)
                    build = builds[(meta.get("client") or {}).get("version", "unknown")]
                    build["recordings"] += 1
                    build["diagnostic_chunks"] += int(has_evidence)
                    build["graph_chunks"] += int(has_graph)
                    summary["recordings"] += 1
                except (OSError, ValueError, KeyError, TypeError, AttributeError, EOFError, struct.error, zlib.error):
                    summary["invalid_recording"] += 1
            elif not path.with_name(path.name[:-7] + ".meta.json").is_file():
                summary["missing_metadata"] += 1
    summary["missing_files"] = len(received)
    if baseline:
        ledger.mkdir(exist_ok=True)
        raw = json.dumps(baseline).encode()
        (ledger / (hashlib.sha256(raw).hexdigest() + ".json")).write_bytes(raw)
    return dict(total=summary, builds=builds)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("root", type=Path)
    parser.add_argument("--baseline", action="store_true", help="index pre-ledger local files once")
    args = parser.parse_args()
    report = audit(args.root, args.baseline)
    print(json.dumps(report))
    raise SystemExit(int(any(v for k, v in report["total"].items()
                             if k not in ("files", "bytes", "recordings", "summaries", "diagnostics"))))
