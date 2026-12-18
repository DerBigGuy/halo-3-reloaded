"""Pull the telemetry spool into an operator-only archive. No shell and no credential copies."""
import argparse
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

NAMES = {"summaries": r"m-?\d+_e-?\d+_[a-f0-9]{32}\.ndjson",
         "recordings": r"[a-zA-Z0-9_-]+\.(?:meta\.json|rec\.gz)"}


def checksum(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def collect(root, reader, writer):
    count = size = 0
    while True:
        header = reader.readline(65536)
        if not header.endswith(b"\n"):
            raise IOError("missing batch header")
        batch = json.loads(header)
        if batch == []:
            return count, size
        if not batch or len(batch) > 100:
            raise ValueError("invalid batch")
        for folder, name, length, expected in batch:
            if not re.fullmatch(NAMES[folder], name) or not 0 <= length <= 64 * 1024 * 1024:
                raise ValueError("invalid file")
            directory = root / folder
            directory.mkdir(exist_ok=True)
            if directory.resolve() != directory:
                raise IOError("redirected archive directory")
            if shutil.disk_usage(root).free < (5 << 30) + length:
                raise IOError("archive reserve reached")
            path = directory / name
            tmp = directory / (name + ".partial")
            if tmp.is_symlink() or path.is_symlink():
                raise IOError("unexpected link")
            left = length
            with tmp.open("wb") as out:
                while left:
                    block = reader.read(min(65536, left))
                    if not block:
                        raise IOError("short transfer")
                    out.write(block)
                    left -= len(block)
                out.flush()
                os.fsync(out.fileno())
            if checksum(tmp) != expected:
                raise IOError("invalid content")
            if path.exists():
                if checksum(path) != expected:
                    raise IOError("archive conflict")
                tmp.unlink()
            else:
                tmp.rename(path)
            count += 1
            size += length
        # Keep a durable batch receipt locally so offline integrity checks can detect bit rot.
        receipt = hashlib.sha256(header).hexdigest()
        ledger = root / "receipts"
        ledger.mkdir(exist_ok=True)
        with (ledger / (receipt + ".json")).open("wb") as file:
            file.write(header)
            file.flush()
            os.fsync(file.fileno())
        writer.write(receipt.encode() + b"\n")
        writer.flush()


def run(args):
    if not args.archive.is_dir() or shutil.disk_usage(args.archive).free < (5 << 30):
        raise IOError("archive unavailable or reserve reached")
    source = Path(__file__).with_name("telemetry_sender.py").read_bytes()
    command = ["ssh.exe", "-T", "-o", "BatchMode=yes", "-o", "ConnectTimeout=10",
               "-o", "StrictHostKeyChecking=yes", "-o", "IdentitiesOnly=yes",
               "-o", "ServerAliveInterval=15", "-o", "ServerAliveCountMax=3",
               "-i", str(Path.home() / ".ssh/halo3_server"), args.host,
               "sudo -n -u halo3 python3 -Bu -c 'import sys;exec(sys.stdin.buffer.read(%d))'" % len(source)]
    with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0)) as proc:
        proc.stdin.write(source)
        proc.stdin.flush()
        result = collect(args.archive.resolve(), proc.stdout, proc.stdin)
        proc.stdin.close()
        if proc.wait(timeout=30):
            raise IOError("remote collector failed")
        return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--archive", required=True, type=Path)
    parser.add_argument("--host", required=True)
    args = parser.parse_args()
    log = args.archive / "collection.log"
    if log.exists() and log.stat().st_size > 1048576:
        log.replace(args.archive / "collection.previous.log")
    stamp = datetime.now(timezone.utc).isoformat()
    try:
        files, total = run(args)
        status = f"verified {files} files, {total} bytes"
    except Exception as exc:
        status = f"failed {type(exc).__name__}: {exc}"
        raise
    finally:
        with log.open("a", encoding="utf8") as f:
            print(stamp, status, file=f)
        if sys.stdout is not None:
            print(status)
