"""Run over the operator's SSH connection. No listener, no paths supplied by the recipient."""
import fcntl
import hashlib
import json
from pathlib import Path
import re
import sys
import time
import uuid

ROOT = Path("/opt/halo3-server/data/bot_telemetry")
SIZE = 65536


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def send(root, reader, writer):
    pending = root / "pending"
    pending.mkdir(mode=0o700, exist_ok=True)
    lock = (pending / ".lock").open("a")
    fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    # Rotate append-only logs on the same filesystem. New matches open a fresh file.
    rotated = False
    for src in (root / "summaries").glob("*.ndjson"):
        if re.fullmatch(r"m-?\d+_e-?\d+\.ndjson", src.name) and not src.is_symlink():
            src.rename(pending / (src.stem + "_" + uuid.uuid4().hex + ".ndjson"))
            rotated = True
    if rotated:
        time.sleep(2)
    groups = []
    for path in pending.glob("*.ndjson"):
        if re.fullmatch(r"m-?\d+_e-?\d+_[a-f0-9]{32}\.ndjson", path.name):
            groups.append([path])
    recordings = root / "recordings"
    for meta in sorted(recordings.glob("*.meta.json")):
        rec = recordings / (meta.name[:-10] + ".rec.gz")
        if rec.is_file() and time.time() - meta.stat().st_mtime > 10:
            groups.append([rec, meta])
        elif not rec.exists() and time.time() - meta.stat().st_mtime > 3600:
            # A disconnect between the two unlinks can leave an already-verified sidecar.
            groups.append([meta])
    for rec in recordings.glob("*.rec.gz"):
        meta = recordings / (rec.name[:-7] + ".meta.json")
        if not meta.exists() and time.time() - rec.stat().st_mtime > 3600:
            groups.append([rec])
    batch, size = [], 0
    for group in groups + [None]:
        if batch and (group is None or size >= 8 * 1024 * 1024 or len(batch) >= 96):
            manifest = []
            for p in batch:
                folder = "summaries" if p.parent == pending else "recordings"
                manifest.append([folder, p.name, p.stat().st_size, digest(p)])
            header = json.dumps(manifest).encode() + b"\n"
            writer.write(header)
            for p, (_, _, length, _) in zip(batch, manifest):
                with p.open("rb") as stream:
                    while length:
                        block = stream.read(min(length, SIZE))
                        if not block:
                            raise IOError("short source")
                        writer.write(block)
                        length -= len(block)
            writer.flush()
            if reader.readline(100) != hashlib.sha256(header).hexdigest().encode() + b"\n":
                raise IOError("receipt missing")
            for path, (_, _, _, checksum) in zip(batch, manifest):
                if path.is_symlink() or digest(path) != checksum:
                    raise IOError("source changed")
            for path in batch:
                path.unlink()
            batch, size = [], 0
        if group:
            if any(p.is_symlink() or not p.is_file() for p in group):
                raise IOError("unexpected file")
            batch.extend(group)
            size += sum(p.stat().st_size for p in group)
    writer.write(b"[]\n")
    writer.flush()
    lock.close()


if __name__ == "__main__":
    send(ROOT, sys.stdin.buffer, sys.stdout.buffer)
