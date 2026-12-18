#!/usr/bin/env python3
"""Run an all-bot match with nobody at the controls and report how the bots played.

    python port/tools/botsim/botsim.py                  one Slayer match on the lobby's default map
    python port/tools/botsim/botsim.py --runs 3         three matches, one after another
    python port/tools/botsim/botsim.py --frames 300     also save a screenshot every 300 frames

Where the data goes: paths.py (D:/data/halo3/sim and D:/data/halo3/runs on the development machine).

What it does: starts the game with its own profile folder (never the player's), offline (HALO3_LIVE_SERVER=off,
so nothing reaches the Halo 3 Online server), with HALO3_BOT_SIM=1 so the bot AI plays for the host as well and
the game itself opens Custom Games and starts the match (port_bot_sim_director_tick). The game's error
stream, which carries the "botsim ..." lines written by port/sdk/online/mp_bots.cpp, is saved to
<out>/<tag>/game.log. The run ends when the match does, or at --seconds. analyze.py then turns the log into
numbers.

Windows only for now (paths and install layout); the game must be built (build-pc/win64/rebuild.ps1).
"""
import argparse
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", "..", ".."))
sys.path.insert(0, HERE)
import paths  # noqa: E402  (where simulation data and runs are kept: off the system drive when it can be)


# Game types by the game's own numbering (e_game_engine_type).
ENGINES = {"ctf": 1, "slayer": 2, "oddball": 3, "koth": 4, "vip": 6, "juggernaut": 7, "territories": 8,
           "assault": 9, "infection": 10}


def run_one(args, tag):
    local = os.environ.get("LOCALAPPDATA", "")
    exe = args.exe or os.path.join(REPO, "build-pc", "win64", "probe", "halo3_probe.exe")
    install_dir = os.path.join(local, "Programs", "Halo 3")
    main_data = os.path.join(local, "halo3")
    sim_data = paths.sim_data()
    out = os.path.join(args.out, tag)
    os.makedirs(out, exist_ok=True)
    os.makedirs(sim_data, exist_ok=True)
    for name in os.listdir(out):
        if name.startswith("frame_"):
            os.remove(os.path.join(out, name))

    env = dict(os.environ)
    env.update({
        "HALO3_DATA": sim_data,
        "HALO3_DISC": os.path.join(main_data, "disc"),
        "HALO3_SHADER_PACK": args.shader_pack or os.path.join(main_data, "shaders", "halo3_shaders.pack"),
        "PORT_STUB_CONTINUE": "1",
        "HALO3_SKIP_INTRO": "1",
        "HALO3_AUDIO_BACKEND": "null",
        "HALO3_LIVE_SERVER": "off",
        "HALO3_PROFILE_NAME": "BotSim",
        "HALO3_CUSTOM_BOTS": str(args.bots),
        "HALO3_BOT_LOG": "1",
        "HALO3_BOT_SIM": "1",
    })
    env.pop("HALO3_INPUT_SCRIPT", None)
    for name in ("HALO3_BOT_SIM_AB", "HALO3_BOT_SIM_TEAMS", "HALO3_BOT_SIM_MAPS", "HALO3_BOT_SIM_ENGINE",
                 "HALO3_BOT_SIM_SURVEY", "HALO3_BOT_SIM_WEAPON"):
        env.pop(name, None)
    if args.weapon and not args.engine:
        args.engine = "slayer"
    if args.weapon:
        env["HALO3_BOT_SIM_WEAPON"] = args.weapon
    if args.engine:
        env["HALO3_BOT_SIM_ENGINE"] = str(ENGINES.get(args.engine, args.engine))
    if args.teams is not None:
        env["HALO3_BOT_SIM_TEAMS"] = str(args.teams)
    if args.maps:
        env["HALO3_BOT_SIM_MAPS"] = args.maps
    if args.ab:
        env["HALO3_BOT_SIM_AB"] = str(args.ab)
    if args.survey:
        env["HALO3_BOT_SIM_SURVEY"] = "1"
    if args.script:
        env["HALO3_INPUT_SCRIPT"] = args.script
    elif args.headless:
        # A script that does nothing until long after the match: it keeps controller 0 signed in, so the lobby does
        # not depend on a real pad being on (one that went to sleep held every lobby at "controller detached").
        env["HALO3_INPUT_SCRIPT"] = "900000:space"
    if args.headless:
        env["HALO3_VULKAN"] = "0"
        env["HALO3_HEADLESS"] = "1"
        if args.fast:
            env["HALO3_FAST_SIM"] = "1"
    else:
        env["HALO3_VULKAN"] = "1"
        env["HALO3_WINDOW_MODE"] = "windowed"
        env["HALO3_RESOLUTION"] = args.resolution
        env["HALO3_FPS"] = str(args.fps)
        if args.frames > 0:
            env["HALO3_DUMP_FRAMES"] = out.replace("\\", "/")
            env["HALO3_DUMP_EVERY"] = str(args.frames)

    log_path = os.path.join(out, "game.log")
    started = time.time()
    with open(log_path, "wb") as log:
        proc = subprocess.Popen([exe], cwd=install_dir, env=env, stdin=subprocess.DEVNULL, stdout=log,
                                stderr=subprocess.STDOUT, creationflags=0x08000000)  # CREATE_NO_WINDOW
    result = "time limit"
    seen = 0
    match_started = False
    ended_at = None
    ends = 0
    try:
        while True:
            if proc.poll() is not None:
                result = "game exited with code %s" % proc.returncode
                break
            now = time.time()
            if now - started > args.seconds:
                break
            try:
                with open(log_path, "rb") as f:
                    f.seek(seen)
                    chunk = f.read()
                    seen += len(chunk)
            except OSError:
                chunk = b""
            if b"botsim M" in chunk:
                if b"ev=start" in chunk:
                    match_started = True
                ends += chunk.count(b"ev=end")
                if ends >= args.matches and ended_at is None:
                    ended_at = now
            if ended_at is not None and now - ended_at > 4.0:
                result = "%d match(es) ended" % ends
                break
            if not match_started and now - started > args.start_timeout:
                result = "match never started"
                break
            time.sleep(0.5)
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait(timeout=20)
    print("[%s] %s after %.0f s -> %s" % (tag, result, time.time() - started, log_path))
    return log_path


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--runs", type=int, default=1, help="times to start the game, one after another")
    ap.add_argument("--matches", type=int, default=1,
                    help="matches to play per start (the game goes back to the lobby and starts the next itself)")
    ap.add_argument("--seconds", type=int, default=900, help="longest one run may take, in real seconds")
    ap.add_argument("--start-timeout", type=int, default=90, help="give up if no match has started by then")
    ap.add_argument("--bots", type=int, default=7, help="bots added to the custom game (plus the host's player)")
    ap.add_argument("--tag", default="run", help="name of this run's folder under --out")
    ap.add_argument("--out", default=paths.runs(), help="where runs are kept (see paths.py)")
    ap.add_argument("--frames", type=int, default=0, help="save a screenshot every N frames (0 = none)")
    ap.add_argument("--resolution", default="1280x720")
    ap.add_argument("--shader-pack", default="", help="shader pack to use (default: the installed one)")
    ap.add_argument("--fps", type=int, default=60, help="frame rate cap (HALO3_FPS); 0 = uncapped")
    ap.add_argument("--headless", action="store_true", help="no window and no graphics card (HALO3_VULKAN=0)")
    ap.add_argument("--fast", action="store_true", help="with --headless: run as fast as the machine allows")
    ap.add_argument("--script", default="", help="extra scripted button presses (HALO3_INPUT_SCRIPT syntax)")
    ap.add_argument("--exe", default="", help="game executable (default: build-pc/win64/probe/halo3_probe.exe)")
    ap.add_argument("--ab", type=int, default=0,
                    help="Disable selected behaviours for odd-numbered players. Sum of 1 retreat, "
                         "2 grenade dodge, 4 evade jump, 8 high ground, 16 pursuit, 32 motion tracker, "
                         "64 adaptive routes. Use 16777216 for the whole-match team strategy control "
                         "and compare against a separate match without this bit.")
    ap.add_argument("--teams", type=int, default=None, choices=(0, 1), help="1 = team game, 0 = free for all")
    ap.add_argument("--maps", default="",
                    help="map ids to play, one per match in turn, e.g. 30,320,390 (30 Last Resort, 300 Construct, "
                         "310 High Ground, 320 Guardian, 330 Isolation, 340 Valhalla, 350 Epitaph, 360 Snowbound, "
                         "380 Narrows, 390 The Pit, 400 Sandtrap, 410 Standoff)")
    ap.add_argument("--engine", default="",
                    help="game type, the game's default variant of it: " + ", ".join(sorted(ENGINES)) +
                         " (or its number). Default: whatever the lobby opens on (Slayer)")
    ap.add_argument("--weapon", default="",
                    help="what everyone starts with: its number in the game's list of starting weapons, and "
                         "optionally the second weapon's (-1 none), e.g. 6,-1. For testing one weapon")
    ap.add_argument("--survey", action="store_true",
                    help="survey each level as it loads (as for a Forge map variant), not the shipped or saved map")
    ap.add_argument("--no-analyze", action="store_true")
    args = ap.parse_args()

    logs = []
    for i in range(args.runs):
        tag = args.tag if args.runs == 1 else "%s%d" % (args.tag, i + 1)
        logs.append(run_one(args, tag))
    if not args.no_analyze:
        import analyze
        analyze.report(logs)


if __name__ == "__main__":
    main()
