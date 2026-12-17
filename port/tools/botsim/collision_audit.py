"""Audit autonomous jump discovery from static collision and the shipped surface surveys.

Example (from the repository root):
    python port/tools/botsim/collision_audit.py --out D:/bot-audit --maps 520
Pass --maps all to process installed maps one at a time. No engine launch.
"""
import argparse
from collections import Counter
import json
import math
import os
from pathlib import Path
import subprocess
import tempfile

from collision_map import Cache, polygons
from lab import compile_lab, graph_data


# Destinations for this regression only. The scanner never receives them.
# They go into the planner AFTER it finishes surveying all boundaries.
CENTRE=(-1.70,-.20,-8.30)
DOOR=(-1.55,10.25,-7.97)
CHECKPOINTS={520: [(CENTRE,DOOR), (DOOR,CENTRE), ((-3.65,-.27,-8.30),DOOR),
                   ((.36,-.27,-8.30),DOOR)]}
# gravity, launch velocity, running speed, standing height, crouch,
# radius, walkable normal, soft fall, safe fall. Standard multiplayer.
PHYSICS=(4.17,3.08,2.25,.72,.50,.17,.64,1.73,4.0)


def check_memory():
    # Optional guard for low-memory Windows test machines. Check during
    # streaming and the scan, without launching another monitoring process.
    minimum=int(os.environ.get("BOT_AUDIT_MIN_FREE_MIB","0"))
    if minimum>0:
        from engine_journey import memory
        free,commit=memory()
        if free<minimum or commit<minimum:
            raise MemoryError(f"Stopping the audit with {free} MiB free and {commit} MiB of commit available")


def installed(disc, dlc, wanted):
    result={}
    for maps in (disc/"maps",dlc,dlc/"odst_mythic"):
        for path in sorted(maps.glob("*.map")):
            if path.suffix.lower()!=".map" or path.stem[:1].isdigit() or path.stem in ("mainmenu","campaign","shared"):
                continue
            with path.open("rb") as stream:
                mid=Cache(stream).map_id
                if mid is not None and mid > 0 and (wanted is None or mid in wanted):
                    result[mid]=path
    return result


def repeat_input(previous):
    """Keep the same test population when changing the controller."""
    rows=[]
    with previous.open() as lines:
        for line in lines:
            if line.startswith("lane "):
                _,index,a,b,*coords,tuck,_why=line.split()
                if len(coords)!=9 or int(index)!=len(rows)+1 or not all(math.isfinite(float(c)) for c in coords):
                    raise ValueError("Invalid reference lane")
                rows.append(" ".join((a,b,tuck,*coords)))
    if len(rows)!=summarize(previous)["offered"]:
        raise ValueError("Incomplete reference population")
    return f"L{len(rows)}\n"+"".join(row+"\n" for row in rows)


def pair_input(previous):
    observed={}
    with previous.open() as stream:
        for line in stream:
            if not line.startswith("pair "):
                continue
            v=line.split()[1:]
            if v[3]=="0":
                observed[tuple(map(int,v[:2]))]=(int(v[2]),v[14:20])
    if len(observed)!=summarize(previous)["pairs"]["count"]:
        raise ValueError("Incomplete reference pairs")
    return observed


def inspect(exe, tmp, nav, cache, runs, dest, physics=PHYSICS, previous=None, markers=False, reference=None):
    g=graph_data(nav) if nav else None
    with cache.open("rb") as stream:
        level=Cache(stream)
        starts=[] if g else (level.markers() if markers else level.starts())
        if g and g["map"] != level.map_id:
            raise ValueError("Mismatched collision and navigation map IDs")
    floor=tmp/"floor.bin"
    if g:
        floor.write_bytes(g["surface"])
    # Keep the original graph as a control. No cached jump proposals.
    graph=g["stdin"].partition("\nL")[0].rstrip()+"\n" if g else ""
    if previous:
        if not g or previous.resolve()==dest.resolve():
            raise ValueError("Comparison requires a survey and a separate output directory")
        graph+=repeat_input(previous)
    if reference and reference.resolve()==dest.resolve():
        raise ValueError("Use a separate directory for the paired audit")
    fixed=pair_input(reference) if reference else {}
    with dest.open("w",encoding="utf8") as output:
        proc=subprocess.Popen([exe,"scene",floor] if g else [exe,"blind"],stdin=subprocess.PIPE,stdout=output,text=True)
        try:
            with proc.stdin as pipe:
                pipe.write(graph)
                for index,poly in enumerate(polygons(cache)):
                    if index%4096==0:
                        check_memory()
                    pipe.write(str(len(poly))+" "+" ".join("%.7f %.7f %.7f"%v for v in poly)+"\n")
                pipe.write("0\n"+" ".join(map(str,physics))+"\n")
                if starts:
                    pipe.write(str(len(starts))+"\n")
                    for pos in starts:
                        pipe.write(" ".join(map(str,(*pos,2 if markers else 0)))+"\n")
                for origin,end in runs:
                    pipe.write(" ".join(map(str,(*origin,*end)))+"\n")
                if reference:
                    pipe.write(f"P{len(fixed)}\n")
                    for (a,b),(index,_) in fixed.items():
                        pipe.write(f"{a} {b} {index}\n")
            for _ in range(60):
                check_memory()
                try:
                    proc.wait(timeout=1)
                except subprocess.TimeoutExpired:
                    continue
                break
            else:
                raise TimeoutError("Scene scan exceeded 60 seconds")
            if proc.returncode:
                raise ValueError(f"Scene reader failed with status {proc.returncode}")
        finally:
            if proc.poll() is None:
                proc.terminate()
                proc.wait(timeout=5)
    if reference and pair_input(dest)!=fixed:
        raise ValueError("Reference waypoint locations changed")
    return summarize(dest)


def summarize(log):
    out={}
    choices={}
    checks={}
    contacts={}
    failures=Counter()
    inactive=set()
    pairs={}
    floor_path=None
    starts=[Counter() for _ in range(3)]
    journeys=[]
    variants=[]
    routes=[]
    with log.open() as lines:
        for line in lines:
            if not line.strip():
                continue
            kind,*v=line.split()
            if kind=="survey":
                out["survey"]=dict(zip("starts columns layers moves nodes specials rects".split(),map(int,v),strict=True))
            elif kind=="effort":
                out["effort"]=dict(zip(("bad_access","reanchored","peak","budget"),map(int,v),strict=True))
            elif kind=="prune":
                out["prune"]=dict(zip(("connected","removed"),map(int,v),strict=True))
            elif kind=="scan":
                if "offered" in out:
                    raise ValueError("Multiple scene scans")
                keys="triangles ticks rects anchors candidates rays spheres offered full rejected"
                out.update(zip(keys.split(),map(int,v),strict=True))
            elif kind=="lane":
                if int(v[0]) in choices or len(v)!=14:
                    raise ValueError("Duplicate or malformed lane")
                choices[int(v[0])]=int(v[-1])
            elif kind=="check":
                if int(v[0]) in checks or len(v)!=4:
                    raise ValueError("Duplicate or incomplete lane trial")
                checks[int(v[0])]=v[1:]
                for counts,outcome in zip(starts,v[1:]):
                    counts[outcome]+=1
            elif kind=="contacts":
                if len(v)!=2 or int(v[0]) in contacts or not 0<=int(v[1])<=7:
                    raise ValueError("Duplicate or malformed contact result")
                contacts[int(v[0])]=int(v[1])
            elif kind=="miss":
                reason=("no_confirmation","fell","timeout","grounded_stall","retry_exhausted","approach","yield")[int(v[2])]
                failures[reason]+=1
            elif kind=="inactive":
                inactive.add(int(v[0]))
            elif kind=="floor_path":
                floor_path=list(map(int,v))
            elif kind=="trial":
                if floor_path and floor_path[:3]!=list(map(int,v[:3])):
                    raise ValueError("Floor path is for a different trial")
                journeys.append(dict(origin=int(v[0]),goal=int(v[1]),case=int(v[2]),result=v[3],
                                     ticks=int(v[4]),jumps=int(v[5]),advances=int(v[6]),contacts=int(v[7]),
                                     launch=list(map(float,v[8:11])),landing=list(map(float,v[11:14])),
                                     finish=list(map(float,v[14:17])),
                                     floor_steps=floor_path[3] if floor_path else None,
                                     corner_steps=floor_path[4] if floor_path else None))
                floor_path=None
            elif kind=="pair":
                if len(v)!=23 or not all(math.isfinite(float(x)) for x in v[14:]):
                    raise ValueError("Malformed deck pair")
                key=tuple(map(int,v[:2]))
                pass_id=int(v[3])
                if pass_id not in (0,1) or pass_id in pairs.setdefault(key,{}):
                    raise ValueError("Malformed or duplicate deck pair")
                pairs[key][pass_id]=v
            elif kind=="choice":
                variants.append(dict(origin=int(v[0]),goal=int(v[1]),seed=int(v[2]),step=int(v[3]),
                                     lane=int(v[4]),count=int(v[5]),launch=list(map(float,v[6:9])),
                                     landing=list(map(float,v[9:12])),result=v[12],jumps=int(v[13]),
                                     advances=int(v[14]),contacts=int(v[15]),finish=list(map(float,v[16:19]))))
            elif kind=="path":
                routes.append(dict(origin=int(v[0]),goal=int(v[1]),discovery=bool(int(v[2])),
                                   path=[list(map(int,k.split(":"))) for k in v[4:]]))
    if "offered" not in out or sorted(choices)!=list(range(1,len(choices)+1)) or len(choices)!=out["offered"] or not checks.keys()<=choices.keys():
        raise ValueError("Lane accounting mismatch")
    if contacts and contacts.keys()!=checks.keys():
        raise ValueError("Incomplete body contact accounting")
    if not inactive<=choices.keys():
        raise ValueError("Unknown inactive lane")
    # Old logs may predate reporting scrapes. Unknown is distinct
    # from zero contacts. A jump that finished can still scrape a rail.
    if contacts or not checks:
        out["first_clean"]=sum(status=="ok" and not (contacts[k] & (1<<i))
                               for k,row in checks.items() for i,status in enumerate(row))
        out["clean_all"]=sum(row==["ok"]*3 and not contacts[k] for k,row in checks.items())
    outcomes=Counter(s for row in checks.values() for s in row)
    baseline,enabled,comparison,direct=Counter(),Counter(),Counter(),Counter()
    for key,row in pairs.items():
        if (len(row)!=2 or row[0][:3]!=row[1][:3] or row[0][4:6]!=row[1][4:6] or
                row[0][14:20]!=row[1][14:20] or int(row[0][7])!=0 or int(row[0][8])!=0 or
                row[0][6] in ("direct","multi") or
                ((row[1][6] in ("direct","multi")) != (int(row[1][7])>0 and int(row[1][8])>0)) or
                (int(row[1][7]) and int(row[1][7]) not in choices)):
            raise ValueError(f"Invalid control comparison for {key}")
        before,after=row[0][9],row[1][9]
        baseline[before]+=1
        enabled[after]+=1
        if row[1][6]=="direct":
            direct[after]+=1
        outcome=("both" if before=="arrived" else "gain") if after=="arrived" else (
                 "loss" if before=="arrived" else "neither")
        comparison[outcome]+=1
    out["pairs"]=dict(count=len(pairs),before=dict(baseline),after=dict(enabled),
                      direct=dict(direct),comparison=dict(comparison))
    out["inactive"]=len(inactive)
    out["inactive_checks"]=dict(Counter(v for k,row in checks.items() if k in inactive for v in row))
    out["routable_standard"]=sum(k not in inactive and v==0 for k,v in choices.items())
    out["routable_checks"]=dict(Counter(v for k,row in checks.items() if k not in inactive and choices[k]==0 for v in row))
    out["failure_reasons"]=dict(failures)
    out["start_results"]=[dict(c) for c in starts]
    out["checks_standard"]=dict(Counter(v for k,row in checks.items() if choices[k]==0 for v in row))
    out["checks_faster"]=dict(Counter(v for k,row in checks.items() if choices[k]==1 for v in row))
    out["stable_standard"]=sum(choices[k]==0 and row==["ok"]*3 for k,row in checks.items())
    out.update(standard=sum(v==0 for v in choices.values()),trait_only=sum(v==1 for v in choices.values()),
               blocked=sum(v>=2 for v in choices.values()),unchecked=len(choices)-len(checks),
               checks=dict(outcomes),passed_all=sum(row==["ok"]*3 for row in checks.values()),
               routes=routes,journeys=journeys,variants=variants)
    return out


def through_opening(row):
    """Blackout regression only. Require flight through the clear span, in either direction.

    These two cuts are assertions on completed results, never sent to
    discovery, the route planner, the controller or a running game.
    """
    a,b=sorted((row["launch"],row["landing"]),key=lambda p:p[1])
    if not (a[1]<=2.67 and b[1]>=4.65):
        return False
    for y in (2.67,4.65):
        x=a[0]+(b[0]-a[0])*(y-a[1])/(b[1]-a[1])
        if not (-2.36+PHYSICS[5]<x<-.76-PHYSICS[5]):
            return False
    return True


def verify_journeys(result, runs):
    """Fail closed when a journey is omitted, completed twice or walks around."""
    routes=result["routes"]
    trips=result["journeys"]
    if not runs or len(routes)!=2*len(runs) or len(trips)!=9*len(runs):
        raise ValueError("Missing control paths or destination trials")
    central=0
    for i,(_,end) in enumerate(runs):
        ctrl,chosen=routes[2*i:2*i+2]
        if (ctrl["discovery"] or not chosen["discovery"] or
                (ctrl["origin"],ctrl["goal"])!=(chosen["origin"],chosen["goal"]) or
                any(lane for _,lane in ctrl["path"]) or
                sum(lane>0 for _,lane in chosen["path"])!=1):
            raise ValueError(f"Journey {i} did not select a discovered crossing")
        if runs==CHECKPOINTS[520]:
            cases=result["variants"][16*i:16*i+16]
            if (len(result["variants"])!=16*len(runs) or any(
                    case["seed"]!=n or (case["origin"],case["goal"])!=(chosen["origin"],chosen["goal"])
                    for n,case in enumerate(cases))):
                raise ValueError(f"Missing preference trials for journey {i}")
            # Every variant must land and reach the actual goal without
            # scraping the body or retrying. A clean angled vault over a
            # low side rail is a valid distinct path. Count it separately
            # from the specific opening required of the 36 base trials.
            central+=sum(through_opening(row) for row in cases)
            valid=sum(row["step"]>=0 and row["count"]==1 and row["lane"]>0
                      and row["result"]=="arrived" and row["advances"]==1 and row["jumps"]==1 and
                      row["contacts"]==0 and math.dist(row["finish"][:2],end[:2])<.451 and
                      abs(row["finish"][2]-end[2])<.321 for row in cases)
            if valid!=16:
                raise ValueError(f"Journey {i} reached goal cleanly in only {valid} of 16 preference trials")
        for j,trip in enumerate(trips[9*i:9*i+9]):
            if (trip["origin"]!=chosen["origin"] or trip["goal"]!=chosen["goal"] or
                    trip["case"]!=j or trip["result"]!="arrived" or
                    # Centre and doorway must use the full clear span.
                    # Side origins may vault the rail if the whole body
                    # clears it, once, and reaches the same destination.
                    (runs==CHECKPOINTS[520] and i<2 and not through_opening(trip)) or
                    trip["jumps"]!=1 or trip["advances"]!=1 or trip["contacts"]!=0 or not trip["floor_steps"] or
                    not math.dist(trip["finish"][:2],end[:2])<.451 or
                    not abs(trip["finish"][2]-end[2])<.321):
                raise ValueError(f"Journey {i}, start {j} failed: {trip}")
    if runs==CHECKPOINTS[520]:
        central+=sum(through_opening(t) for t in trips)
        if central<.90*(len(trips)+len(result["variants"])):
            raise ValueError(f"Only {central} trips flew through the clear centre")


def totals(results):
    """Aggregate observed trials, with no map averaging or guessed outcomes."""
    rows=list(results.values())
    if not rows:
        raise ValueError("No map results")
    if len({r.get("source") for r in rows})!=1:
        raise ValueError("Mixed input populations")
    summed=lambda key: sum(r[key] for r in rows)
    out=dict(maps=len(rows),source=rows[0].get("source"))
    for k in ("offered","standard","trait_only","blocked","full","rejected","unchecked",
              "inactive","routable_standard","stable_standard","passed_all"):
        out[k]=summed(k)
    for key in ("first_clean","clean_all"):
        if all(key in r for r in rows):
            out[key]=summed(key)
    for k in ("checks","checks_standard","checks_faster","routable_checks","failure_reasons"):
        out[k]=dict(sum((Counter(r[k]) for r in rows),Counter()))
    out["approaches"]=sum(out["checks"].values())
    out["pairs"]=dict(count=sum(r["pairs"]["count"] for r in rows))
    for k in ("before","after","direct","comparison"):
        out["pairs"][k]=dict(sum((Counter(r["pairs"][k]) for r in rows),Counter()))
    for r in [*rows,out]:
        p=r["pairs"]
        c=Counter(p["comparison"])
        if (r["offered"]!=r["standard"]+r["trait_only"]+r["blocked"] or
                sum(r["checks"].values())!=3*(r["offered"]-r["unchecked"]) or
                r.get("first_clean",0)>r["checks"].get("ok",0) or
                p["count"]!=sum(c.values()) or
                any(sum(p[k].values())!=p["count"] for k in ("before","after")) or
                p["before"].get("arrived",0)!=c["both"]+c["loss"] or
                p["after"].get("arrived",0)!=c["both"]+c["gain"]):
            raise ValueError("Inconsistent denominators in map results")
    return out


def report(folder,maps=None,require_journeys=False,require_pairs=False):
    """Regenerate the counts from primary trial rows, even on a PC without the game."""
    from mapinfo import MAPS
    manifest=json.loads((folder/"summary.json").read_text(encoding="utf8"))
    wanted=set(map(int,manifest)) if not maps else set(MAPS) if maps=="all" else set(map(int,maps.split(",")))
    if wanted-set(map(int,manifest)):
        raise ValueError(f"Missing maps in report: {sorted(wanted-set(map(int,manifest)))}")
    if require_journeys and not any(mid in CHECKPOINTS for mid in wanted):
        raise ValueError("No destination checks requested for the selected map IDs")
    results={}
    for mid in sorted(wanted):
        saved=manifest[str(mid)]
        r=summarize(folder/f"{mid}.txt")
        if any(saved.get(k)!=v for k,v in r.items() if k in saved):
            raise ValueError(f"Summary differs from the raw trial rows for map {mid}")
        if require_journeys and mid in CHECKPOINTS:
            verify_journeys(r,CHECKPOINTS[mid])
        if require_pairs and r["routable_standard"] and not r["pairs"]["count"]:
            raise ValueError(f"No deck-pair comparisons for map {mid}")
        r["source"]=saved["source"]
        results[mid]=r
    return totals(results)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    default=Path(os.environ.get("LOCALAPPDATA","."))/"halo3"
    parser.add_argument("--maps",help="Comma-separated IDs or all. Runs default to 520 and reports default to all recorded maps.")
    parser.add_argument("--disc",type=Path,default=Path(os.environ.get("HALO3_DISC",default/"disc")))
    parser.add_argument("--dlc",type=Path,default=Path(os.environ.get("HALO3_DLC",default/"dlc")))
    parser.add_argument("--surveys",type=Path,help="Unpacked .bin files from live_profiles.unpack")
    action=parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--out",type=Path)
    action.add_argument("--report",type=Path,help="Verify recorded trial rows and print totals without compiling or loading the game")
    parser.add_argument("--blind",action="store_true",help="Rebuild from the scenario starts only")
    parser.add_argument("--markers",action="store_true",help="Rebuild using stock multiplayer markers instead of generic player starts")
    parser.add_argument("--require-journeys",action="store_true",
                        help="Require all Blackout starts to reach the door or centre with one clean discovered jump")
    parser.add_argument("--repeat",type=Path,help="Retest exact lanes from a previous survey audit directory")
    parser.add_argument("--pairs",action="store_true",help="Compare destination-only controls for all standard directed platform pairs")
    parser.add_argument("--pairs-from",type=Path,help="Reuse complete endpoint set from an earlier paired run")
    parser.add_argument("--trace-pair",type=int,help="Record controls for a pair by its reference lane ID")
    parser.add_argument("--trace-lane",type=int,help="Record stick and contact details for this crossing ID")
    parser.add_argument("--compiler",default="clang++")
    args=parser.parse_args()
    if args.report:
        print(json.dumps(report(args.report,args.maps,args.require_journeys,args.pairs),indent=2))
        return
    args.maps=args.maps or "520"
    args.blind=args.blind or args.markers
    if args.repeat and args.blind:
        parser.error("--repeat cannot be combined with --blind")
    args.pairs=bool(args.pairs or args.pairs_from or args.trace_pair is not None)
    if args.pairs:
        os.environ["BOT_SCENE_PAIRS"]="1"
    if args.trace_pair is not None:
        os.environ["BOT_SCENE_TRACE_PAIR"]=str(args.trace_pair)
    if args.trace_lane is not None:
        os.environ["BOT_SCENE_TRACE_LANE"]=str(args.trace_lane)
    args.out.mkdir(exist_ok=True,parents=True)
    with tempfile.TemporaryDirectory() as directory:
        tmp=Path(directory)
        selected=None if args.maps=="all" else list(map(int,args.maps.split(",")))
        files={}
        if not args.blind:
            if not args.surveys:
                from live_profiles import unpack
                args.surveys=tmp/"survey"
                unpack(args.surveys)
            files={int(p.stem[3:].split("_")[0]):p for p in sorted(args.surveys.glob("map*_*.bin"))}
        paths=installed(args.disc,args.dlc,selected)
        wanted=selected if selected is not None else sorted(paths if args.blind else files)
        missing=set(wanted)-paths.keys()
        if not args.blind:
            missing.update(set(wanted)-files.keys())
        if missing or not wanted:
            raise ValueError(f"Missing map inputs for {sorted(missing) or 'all maps'}")
        if args.require_journeys and not any(mid in CHECKPOINTS for mid in wanted):
            parser.error("--require-journeys requires a map with destination checks")
        check_memory()
        exe=compile_lab(tmp,args.compiler,optimize=True)
        subprocess.run([exe,"lanes"],check=True)
        results={}
        for mid in wanted:
            check_memory()
            result=inspect(exe,tmp,None if args.blind else files[mid],paths[mid],CHECKPOINTS.get(mid,()),
                           args.out/f"{mid}.txt",previous=args.repeat/f"{mid}.txt" if args.repeat else None,markers=args.markers,
                           reference=args.pairs_from/f"{mid}.txt" if args.pairs_from else None)
            results[mid]=result
            r=result
            print(mid,paths[mid].stem,"lanes",r["offered"],"standard",r["standard"],
                  "all three",r["passed_all"],"trials",r["checks"],flush=True)
            if args.pairs:
                print(mid,"deck pairs",r["pairs"]["count"],r["pairs"]["comparison"],flush=True)
            result["source"]=("repeated_lanes" if args.repeat else
                              "multiplayer_markers_and_collision" if args.markers else
                              "spawn_and_collision" if args.blind else "shipped_survey_and_collision")
            (args.out/"summary.json").write_text(json.dumps(results,indent=2),encoding="utf8")
            if args.require_journeys and mid in CHECKPOINTS:
                verify_journeys(result,CHECKPOINTS[mid])
                trials=result["journeys"]+result["variants"]
                openings=sum(through_opening(row) for row in trials)
                print(mid,len(trials),"clean journeys,",openings,"centre,",len(trials)-openings,
                      "alternate trajectories",flush=True)


    counts=totals(results)
    print(counts["maps"],"maps,",counts.get("first_clean","unknown"),"clean first jumps of",counts["approaches"],
          "approaches,",counts["pairs"]["count"],"pairs",counts["pairs"]["comparison"])


if __name__=="__main__":
    main()
