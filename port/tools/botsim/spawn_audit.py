"""Replay the live spawn probes against local static collision and shipped surveys.

The optional observed log supplies only first bot positions. No engine or
object simulation. Stream one map at a time. Only coordinates, exit
classifications, travel ticks and counts go to the optional JSON file.
"""
import argparse
from collections import Counter
import json
import os
from pathlib import Path
import subprocess
import tempfile

from collision_audit import Cache, PHYSICS, check_memory, installed, polygons
from lab import compile_lab, graph_data
from live_profiles import unpack


def observed_starts(path,mid):
    """Use the first allied or opposing bot sample within one second of spawn.
    This is an offline motion test. No names or combat data go to the probes.
    """
    from team_replay import fields
    starts, born, enabled, now = [], {}, False, -1
    with Path(path).open("rb") as stream:
        for line in stream:
            if line.startswith(b"botsim MS "):
                enabled = fields(line)["map"] == mid
                born.clear()
            if not enabled:
                continue
            if line.startswith(b"botsim M ") and b"ev=end" in line:
                enabled = False
            elif line.startswith(b"botsim E ") and b"ev=spawn " in line:
                rec = fields(line)
                born[rec["p"]] = rec["t"]
            elif line.startswith(b"botsim DF "):
                now = int(line.split()[2])
            elif line.startswith(b"botsim DP "):
                p, _, bot, x, y, z, *_ = map(int,line.split()[2:])
                if p in born and bot and 0 <= now-born[p] <= 30:
                    starts.append((x/100,y/100,z/100))
                    del born[p]
    return starts


def audit(exe, nav, path, tmp, observed=None):
    check_memory()
    graph = graph_data(nav)
    with path.open("rb") as src:
        cache = Cache(src)
        if cache.map_id != graph["map"]:
            raise ValueError("Mismatched map and survey")
        seeds = [(p,0) for p in cache.starts()] + [(p,2) for p in cache.markers()]
        starts = (cache.starts() + cache.markers(spawn_only=True) if observed is None else
                  observed_starts(observed,cache.map_id))
    floor = tmp / "floor.bin"
    floor.write_bytes(graph["surface"])
    with tempfile.TemporaryFile(mode="w+t",encoding="ascii") as result, subprocess.Popen(
            [exe, "spawn-samples" if observed else "spawns", floor],stdin=subprocess.PIPE,stdout=result,text=True) as proc:
        try:
            with proc.stdin as pipe:
                pipe.write(graph["stdin"].partition("\nL")[0].rstrip()+"\n")
                for i, face in enumerate(polygons(path)):
                    if i % 4096 == 0:
                        check_memory()
                    pipe.write(str(len(face))+" "+" ".join("%.7f %.7f %.7f" % v for v in face)+"\n")
                pipe.write("0\n"+" ".join(map(str, PHYSICS))+"\n")
                pipe.write(str(len(seeds))+"\n")
                for pos,kind in seeds:
                    pipe.write("%.7f %.7f %.7f %d\n" % (*pos,kind))
                for pos in starts:
                    pipe.write("%.7f %.7f %.7f\n" % pos)
            code = proc.wait(timeout=30)
            result.seek(0)
            output = result.readlines()
            resurvey = bool(output and output[0].startswith("survey "))
            if resurvey:
                output.pop(0)
            if code or len(output) != len(starts):
                raise ValueError(f"Invalid fixture output for {path.stem}")
        except BaseException:
            proc.kill()
            raise
    results = []
    for start, line in zip(starts, output):
        normal, slow, valid, owner, kind, heading, *coords = line.split()
        status = ("unsupported" if not int(valid) else "unresolved" if not int(kind)
                  else "mapped" if int(owner) >= 0 else "connector")
        controller = []
        if len(coords) != (16 if int(valid) and int(owner) < 0 else 6):
            raise ValueError("Unexpected spawn controller output, rebuild the route fixture")
        for i in range(6,len(coords),5):
            ticks, plans, launches, retries, rejoined = map(int,coords[i:i+5])
            controller.append(dict(ticks=ticks,plans=plans,launches=launches,retries=retries,rejoined=bool(rejoined)))
        results.append(dict(origin=start, resurvey=resurvey, status=status, adjusted=int(valid)==2, owner=int(owner), kind=int(kind),
                            controller=controller,
                            ticks=[int(normal),int(slow)], heading=int(heading), takeoff=list(map(float, coords[:3])),
                            landing=list(map(float, coords[3:]))))
    return results


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    root = Path(os.environ.get("LOCALAPPDATA", ".")) / "halo3"
    parser.add_argument("--disc", type=Path, default=Path(os.environ.get("HALO3_DISC",root/"disc")))
    parser.add_argument("--dlc", type=Path, default=Path(os.environ.get("HALO3_DLC",root/"dlc")))
    parser.add_argument("--maps", default="390", help="Comma-separated map IDs or all")
    parser.add_argument("--exe", type=Path, help="Existing routes fixture from lab.compile_lab")
    parser.add_argument("--output", type=Path)
    parser.add_argument("--observed", type=Path, help="Replay first recorded bot positions instead of map markers")
    args = parser.parse_args()
    requested = None if args.maps == "all" else set(map(int, args.maps.split(",")))
    with tempfile.TemporaryDirectory(prefix="bot-spawn-") as temp:
        tmp = Path(temp)
        unpack(tmp, requested)
        navs = {int(p.stem[3:].split("_")[0]): p for p in tmp.glob("map*.bin")}
        if not navs or (requested and navs.keys() != requested):
            parser.error("No shipped survey for one or more requested maps")
        levels = installed(args.disc,args.dlc,navs)
        if levels.keys() != navs.keys():
            parser.error(f"Missing local maps {sorted(navs.keys()-levels.keys())}")
        exe = args.exe or compile_lab(tmp, "clang++")
        results, total = {}, Counter()
        for mid in sorted(navs):
            rows = audit(exe,navs[mid],levels[mid],tmp,args.observed)
            results[mid] = rows
            counts = Counter(r["status"] for r in rows)
            counts["adjusted"] = sum(r["adjusted"] for r in rows)
            counts["both_trials_arrive"] = sum(min(r["ticks"]) > 0 for r in rows)
            checked = [r["controller"] for r in rows if r["controller"]]
            counts["controller_starts"] = len(checked)
            counts["controller_both_arrive"] = sum(all(t["ticks"]>0 for t in pair) for pair in checked)
            total.update(counts)
            print(mid, len(rows), "resurvey" if rows and rows[0]["resurvey"] else "shipped", dict(counts), flush=True)
        print(len(results), "maps", sum(len(x) for x in results.values()), "starts", dict(total))
        if args.output:
            args.output.write_text(json.dumps(results,allow_nan=False), encoding="utf8")


if __name__ == "__main__":
    main()
