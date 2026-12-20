"""Run a prepared N5 test binary with an isolated offline profile on a stable test host."""
import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import platform
import subprocess
import tempfile
import uuid

from compare import SCHEMA, decode
from film import inspect_film, require


def binary_digest(path, film):
    # Avoid starting a normal game binary or a probe prepared for another film.
    marker = b"[n5] begin 1 " + film.digest.encode()
    found = False
    tail = b""
    digest = sha256()
    with path.open("rb") as src:
        while chunk := src.read(65536):
            digest.update(chunk)
            if not found:
                found = marker in tail + chunk
                tail = chunk[-len(marker):]
    require(found, "expected an N5 executable prepared for this film")
    return digest.hexdigest()


def pack(stream, film, build, host, binary, exit_code, output):
    require(exit_code == 0, f"game exited with code {exit_code}")
    require(0 < len(build.strip()) <= 100, "provide a short build label")
    meta = dict(schema=SCHEMA, run=uuid.uuid4().hex, film=film.digest, count=film.count, build=build,
                host=host, binary=binary, exit=exit_code)
    digest = sha256()
    count = 0
    started = ended = False
    with tempfile.TemporaryFile() as trace:
        trace.write(json.dumps(meta, ensure_ascii=True).encode() + b"\n")
        while raw := stream.readline(4096):
            if b"[n5]" not in raw:
                continue
            line = raw.rstrip(b"\r\n")
            require(line.startswith(b"[n5] ") and not ended, "interleaved or trailing observer output")
            if line.startswith(b"[n5] error"):
                raise ValueError(line.decode("ascii", errors="replace"))
            if not started:
                require(line == f"[n5] begin 1 {film.digest}".encode(), "missing start or binary prepared for a different film")
                started = True
            elif line == b"[n5] end":
                ended = True
            else:
                require(count < film.count, "extra applied update")
                decode(line, film, count)
                digest.update(line + b"\n")
                trace.write(line + b"\n")
                count += 1
        require(started and ended and count == film.count, f"unfinished playback after {count} ticks")
        trace.write(b"end " + digest.hexdigest().encode() + b"\n")
        trace.seek(0)
        with output.open("xb") as dest:
            while chunk := trace.read(65536):
                dest.write(chunk)


def offline_env(data):
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith("HALO3_")}
    env.update(HALO3_DATA=str(data), HALO3_N5="1", HALO3_CONFIG="0", HALO3_LIVE_SERVER=":",
               HALO3_LAN="0", HALO3_PORT_MAPPING="0", HALO3_MODDED_MAPS="0", HALO3_CUSTOM_BOTS="0")
    return env


def capture(executable, data, build, output):
    path = data / "cache1/n5.film"
    film = inspect_film(path)
    require(not output.exists() and output.parent.is_dir(), "choose a new trace path in an existing directory")
    binary = binary_digest(executable, film)
    env = offline_env(data)
    with tempfile.TemporaryFile() as log:
        result = subprocess.run([executable], cwd=executable.parent, env=env, stdin=subprocess.DEVNULL,
                                stdout=log, stderr=subprocess.STDOUT, timeout=360)
        require(inspect_film(path) == film, "film changed during playback")
        require(binary_digest(executable, film) == binary, "test program changed during playback")
        log.seek(0)
        pack(log, film, build, platform.system() + "-" + platform.machine(), binary, result.returncode, output)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("executable", type=Path, help="instrumented game executable")
    cli.add_argument("data", type=Path, help="dedicated offline data directory with cache1/n5.film")
    cli.add_argument("build", help="revision or test build label")
    cli.add_argument("output", type=Path, help="new local .n5 trace")
    args = cli.parse_args()
    try:
        capture(args.executable.resolve(), args.data.resolve(), args.build, args.output.resolve())
        print(f"Captured {args.output}")
    except (ValueError, OSError, subprocess.TimeoutExpired) as exc:
        cli.exit(1, f"N5 capture failed. {exc}\n")
