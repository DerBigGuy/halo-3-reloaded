"""Replay the timed-round slice only. No player simulation or graphics are linked."""
import argparse
from hashlib import sha256
from pathlib import Path
import re
import subprocess
import sys
import tempfile

from compare import recording_rows
from film import inspect_film, require

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
UNIT = "tu/blamlibxbox/game_engine.cpp"
KEYS = ("time", "round", "active", "state", "desired", "start", "seconds", "timer")


def extract(text):
    """Use the production clock and state transitions with narrow test dependencies."""
    def method(name):
        matches = list(re.finditer(r"^[a-z][^\n(){;=]*\b" + name + r"\([^;\n]*\)\n\{", text, re.M))
        require(len(matches) == 1, f"review extraction for {name}")
        pos = matches[0].start()
        depth = 0
        for brace in re.finditer(r"//[^\n]*|/\*.*?\*/|[{}]", text[pos:], re.S):
            if brace[0] == "{":
                depth += 1
            elif brace[0] == "}":
                depth -= 1
                if depth == 0:
                    return text[pos:pos + brace.end()]
        raise ValueError(f"missing end of {name}")

    for name in (
        "game_engine_in_round", "game_engine_get_round", "game_engine_set_desired_state",
        "game_engine_end_round_internal", "game_engine_check_round_time_limit_seconds",
        "game_engine_20_ticks_to_seconds", "game_engine_get_time_left_in_ticks",
        "game_engine_update_after_game_update_state", "game_engine_server_respond_to_new_state",
    ):
        yield method(name)
    # The local case has no score winner and ends before game finalization.
    # Keep the production timeout decision and the entire inter-round countdown.
    winner = method("game_engine_check_for_round_winner")
    yield winner[:winner.index("    if (!round_ended)")] + "}"
    after = method("game_engine_update_after_game")
    yield after[:after.index("    if (game_engine_globals->game_finished)")] + "}"


def replay(text, film, minutes, tmp):
    (tmp / "engine.inl").write_text("\n".join(extract(text)), encoding="utf-8")
    app = tmp / "rounds.exe"
    linker = ["-fuse-ld=lld", "-Wl,/threads:1"] if sys.platform == "win32" else []
    subprocess.run(["clang++", "-std=c++17", "-O1", "-fms-extensions", "-ffp-contract=off", "-fno-fast-math",
                    "-I", tmp, HERE / "rounds.cpp", *linker, "-o", app],
                   check=True, cwd=tmp, timeout=20)
    raw = subprocess.check_output([app, str(minutes)], input=bytes(65 + flag for flag in film.flags), cwd=tmp, timeout=5)
    rows = [tuple(map(int, line.split())) for line in raw.splitlines()]
    require(len(rows) == film.count and all(len(row) == len(KEYS) for row in rows), "incomplete timer output")
    return rows


def verify(rows, log):
    changes = []
    source = recording_rows(log)
    try:
        for n, row in enumerate(rows, 1):
            r = next(source, None)
            require(r and all(r.get(key) == n for key in ("n", "tick", "used")) and
                    r.get("players") == 2 and r.get("map") == 360, f"wrong recorded boundary {n}")
            for key, value in zip(("game", "round", "active"), row[:3]):
                require(r.get(key) == value, f"tick {n} {key} expected {r.get(key)}, got {value}")
            if n == 1 or row[1:3] != rows[n - 2][1:3]:
                changes.append((n, *row[1:3]))
        require(next(source, None) is None, "extra recorded ticks")
    finally:
        source.close()
    require([c[1:] for c in changes] == [(0, 1), (0, 0), (1, 0), (1, 1)], "expected the two-round M5 case")
    return changes


def run(path, log, reference, root=ROOT):
    film = inspect_film(path)
    with path.open("rb") as stream:
        # Win64 game options at 0x118 within the film header, variant at
        # 0x228 in options. The live flags sit at 264, not the BLF offset.
        stream.seek(392 + 0x118 + 0x228)
        rules = stream.read(268)
    require(int.from_bytes(rules[:4], "little") == 2 and not (rules[264] & 1) and rules[265:268] == b"\1\2\0",
            "expected one-minute, two-round individual Slayer")
    ref = subprocess.check_output(["git", "rev-parse", "--verify", "--end-of-options", reference + "^{commit}"],
                                  cwd=root, text=True, timeout=10).strip()
    before = subprocess.check_output(["git", "show", ref + ":" + UNIT], cwd=root, timeout=10).decode()
    current = (root / UNIT).read_text(encoding="utf-8")
    with tempfile.TemporaryDirectory(prefix="n5-rounds-") as directory:
        prior = replay(before, film, rules[265], Path(directory))
        rows = replay(current, film, rules[265], Path(directory))
    for n, (expected, observed) in enumerate(zip(prior, rows), 1):
        for key, a, b in zip(KEYS, expected, observed):
            require(a == b, f"tick {n} {key} expected {a}, got {b}")
    changes = verify(rows, log)
    digest = sha256("".join(" ".join(map(str, row)) + "\n" for row in rows).encode()).hexdigest()
    print(f"Timed round slice passed for {len(rows)} ticks, {ref[:12]} and local sources")
    print(f"Changes (tick, round, active) {changes}")
    print(f"Eight-field SHA-256 {digest}")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("film", type=Path)
    cli.add_argument("recording_log", type=Path)
    cli.add_argument("--reference", default="v0.21.0-beta.30")
    args = cli.parse_args()
    run(args.film, args.recording_log, args.reference)
