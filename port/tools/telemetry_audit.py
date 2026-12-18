"""Offline streaming inventory. Writes no player IDs or per-player details to the report."""
from collections import Counter, defaultdict
import hashlib
import json
import gzip
from pathlib import Path
import struct
import zlib
import argparse
from telemetry_collect import checksum, NAMES
import re

HEADER = struct.Struct("<4sHHiIiiHBBiIB5BBx")


def inspect_recording(path, meta):
    count = total = 0
    evidence = False
    with gzip.open(path, "rb") as f:
        while True:
            data = f.read(HEADER.size)
            if not data:
                break
            h = HEADER.unpack(data)
            if (h[0] != b"BREC" or h[1] != 1 or h[2] < HEADER.size or h[7] != count
                    or h[3] != meta["mapId"] or h[6] != meta["started"]):
                raise ValueError("bad recording header")
            total += h[2] + h[11]
            if total > 8 * 1024 * 1024:
                raise ValueError("oversize recording")
            if len(f.read(h[2]-HEADER.size)) != h[2]-HEADER.size:
                raise ValueError("truncated extension")
            left = h[11]
            while left:
                block = f.read(min(left, 65536))
                if not block:
                    raise ValueError("truncated chunk")
                if left == h[11] and block[0] == 6:
                    evidence = True
                left -= len(block)
            count += 1
    if not count or total != meta.get("uncompressedBytes", total):
        raise ValueError("recording length")
    return evidence


def audit(root, bootstrap=False):
    summary = Counter()
    builds = defaultdict(Counter)
    received = {}
    ledger = root / "receipts"
    for file in ledger.glob("*.json"):
        raw = file.read_bytes()
        if hashlib.sha256(raw).hexdigest() != file.stem:
            summary["bad_receipt"] += 1
            continue
        for folder, name, length, sha in json.loads(raw):
            if not re.fullmatch(NAMES[folder], name):
                raise ValueError("invalid receipt")
            received[folder, name] = (length, sha)
    baseline = []
    for folder in NAMES:
        for path in (root / folder).iterdir():
            if not re.fullmatch(NAMES[folder], path.name):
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
            if folder == "summaries":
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
                    has_evidence = inspect_recording(rec, meta)
                    build = builds[(meta.get("client") or {}).get("version", "unknown")]
                    build["recordings"] += 1
                    build["diagnostic_chunks"] += int(has_evidence)
                    summary["recordings"] += 1
                except (OSError, ValueError, KeyError, EOFError, struct.error, zlib.error):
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
                             if k not in ("files", "bytes", "recordings", "summaries"))))
