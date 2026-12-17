"""Run ONE local headless navigation trial or audit an existing log.

Give only destinations (world units). The game chooses how to reach them.
A spawn, a launch or a landing by itself is never a completed trip.
"""
import argparse
import collections
import ctypes
import json
import math
import os
from pathlib import Path
import re
import subprocess
import time


def rows(log):
    with Path(log).open(encoding="utf-8", errors="replace") as src:
        for raw in src:
            _, found, rest = raw.partition("botsim ")
            if not found:
                continue
            fields = rest.split()
            if not fields:
                continue
            data = {}
            for field in fields[1:]:
                k, sep, v = field.partition("=")
                if sep:
                    data[k] = int(v) if re.fullmatch(r"-?\d+", v) else v
            yield fields[0], data


def xyz(r, prefix=""):
    return tuple(r[prefix + key] for key in "xyz")


def deviation(plan, actual, landing=False):
    """Signed offsets in hundredths of a world unit along and across the lane."""
    if not plan or not all(k in plan for k in ("x","y","z","tx","ty","tz")):
        return None
    a,b=xyz(plan),xyz(plan,"t")
    u,v=b[0]-a[0],b[1]-a[1]
    norm=math.hypot(u,v)
    if not norm:
        return None
    dx,dy,dz=(m-n for m,n in zip(actual,b if landing else a))
    return dict(along=round((dx*u+dy*v)/norm),across=round((dy*u-dx*v)/norm),height=dz)


class OddballObservations:
    """Describe stationary FFA holds from recorded samples, without feeding the bots."""

    def __init__(self, match, map_id):
        self.match, self.map = match, map_id
        self.spells, self.active = [], {}
        self.bots, self.people, self.flights = {}, set(), []
        self.lane_records = False

    def note(self, code, r):
        if code in ("LANE_SCAN", "LANES", "LANE", "LX"):
            self.lane_records = True
        if code not in ("S", "IT", "H") or not all(isinstance(r.get(k), int) for k in ("t","x","y","z")):
            return
        t, p = r["t"], r.get("p")
        if code == "H":
            if r.get("alive") == 1:
                self.people.add((t,p))
        elif code == "S":
            if isinstance(p,int) and isinstance(r.get("tg"),int):
                hunt = isinstance(r.get("tk"),int) and r["tk"]//10 == 6
                self.bots[t,p] = xyz(r),r["tg"],r.get("f")==1,hunt,r.get("m")=="engage"
        elif "id" in r:
            item, c = r["id"], r.get("c")
            previous = self.active.get(item)
            if r.get("st") != 2 or not isinstance(c,int) or not 0 <= c < 16:
                self.active.pop(item,None)
                return
            pos = xyz(r)
            # Never fill a missing sample or bridge a hand-off.
            if not previous or previous[0] != c or not 0 < t - previous[1][-1][0] <= 30:
                self.active[item] = c, []
                self.spells.append((item,c,self.active[item][1]))
            self.active[item][1].append((t,pos))

    def stationary(self):
        # Longest stationary span per continuous possession. A 3D box
        # with a three-unit diagonal allows shuffling around a doorway.
        # Sliding both ends stops an early step into the room splitting
        # a much longer hold. Six monotone queues keep this linear.
        for item,c,run in self.spells:
            lo,hi = ([collections.deque() for _ in range(3)] for _ in range(2))
            best = 149
            left = 0
            for j,(tick,pos) in enumerate(run):
                for a in range(3):
                    while lo[a] and run[lo[a][-1]][1][a] >= pos[a]:
                        lo[a].pop()
                    while hi[a] and run[hi[a][-1]][1][a] <= pos[a]:
                        hi[a].pop()
                    lo[a].append(j)
                    hi[a].append(j)
                while sum((run[hi[a][0]][1][a]-run[lo[a][0]][1][a])**2 for a in range(3)) > 300**2:
                    for q in lo+hi:
                        if q[0] == left:
                            q.popleft()
                    left += 1
                if tick-run[left][0] > best:
                    best, start, end = tick-run[left][0],left,j
            if best >= 150:
                yield item,c,run[start:end+1]

    def finish(self):
        from bisect import bisect_left, bisect_right
        seen = sorted(self.bots)
        for item,c,locations in self.stationary():
            times = [x[0] for x in locations]
            start, end = times[0], times[-1]
            def distance(t, pos):
                # Only compare against a real sample inside this episode.
                i = bisect_left(times,t)
                if i and t-times[i-1] < times[i]-t:
                    i -= 1
                return math.dist(locations[i][1],pos)/100.
            first = bisect_left(seen,(start,-1))
            last = bisect_right(seen,(end,16))
            counts = collections.Counter(samples=0, hunt=0, target_holder=0, trigger_holder=0,
                                         target_other=0, no_target=0, engaging=0, engaging_other=0)
            nearest = None
            visitors = set()
            for t,p in seen[first:last]:
                if p == c:
                    continue
                pos,target,trigger,hunt,engage = self.bots[t,p]
                gap = distance(t,pos)
                if nearest is None or gap < nearest[0]:
                    nearest = gap,t,p
                if gap <= 4.0:
                    visitors.add(p)
                counts["samples"] += 1
                counts["hunt"] += hunt
                counts["engaging"] += engage
                counts["engaging_other"] += engage and target>=0 and target!=c
                counts["target_holder"] += target == c
                counts["trigger_holder"] += target == c and trigger
                counts["target_other"] += target >= 0 and target != c
                counts["no_target"] += target < 0
            arrivals = [dict(p=p,t=t,lane=lane,distance=round(distance(t,pos),2))
                        for a,t,p,lane,pos in self.flights if p!=c and start<=a<t<=end]
            yield dict(match=self.match,map=self.map,item=item,holder=c,
                       human_observed=any((t,c) in self.people for t in times),
                       start=start,end=end,seconds=(end-start)/30,observations=len(times),
                       centre=[round(sum(v[i] for _,v in locations)/len(times)/100,2) for i in range(3)],
                       **counts, within_four=sorted(visitors), lane_records=self.lane_records, flights=arrivals,
                       closest=None if nearest is None else
                           dict(distance=round(nearest[0],2),t=nearest[1],p=nearest[2]))


def report(log):
    stats = collections.Counter()
    stage, trials, lanes, scan, pending = {}, [], {}, {}, {}
    physical = collections.Counter()
    flights = {}
    positions = []
    cancellations = []
    cancelled = collections.Counter()
    lifecycle = {"laneentry", "lanejump", "lanestall", "lanemiss", "laneland", "laneblock",
                 "crossentry", "noroute", "crossfail", "crossstart",
                 "crossland", "crossadv", "crossfalse", "stuck", "navstall", "noRoute"}
    maps, holds = [], []
    observing = None
    for kind, r in rows(log):
        if kind == "M" and r.get("ev") in ("start","end"):
            if observing:
                holds.extend(observing.finish())
                observing = None
            if r.get("ev") == "start" and r.get("engine") == 3 and r.get("teams") == 0:
                observing = OddballObservations(len(maps)+1,r.get("map"))
        elif observing:
            observing.note(kind,r)
        slot = r.get("p")
        if kind == "M" and r.get("ev") == "start":
            maps.append(r.get("map"))
            for tr in pending.values():
                tr["end"] = "match changed"
            pending.clear()
            stage.clear()
            flights.clear()
        if kind=="E" and r.get("ev") in ("death","spawn"):
            for key in list(flights):
                if key[0]==slot:
                    flights.pop(key)["end"]=r["ev"]
        if kind == "LANE":
            lanes[len(maps),r["id"]] = r
        if kind == "LX":
            event = r["ev"]
            key = slot, r["lane"], r.get("u")
            plan=lanes.get((len(maps),r["lane"]))
            physical[event] += 1
            if event=="cancel":
                cancelled[r.get("why","unknown")]+=1
                cancellations.append(dict(map=maps[-1] if maps else None,**r,offset=deviation(plan,xyz(r))))
                continue
            if event == "input":
                if key in flights:
                    physical["superseded"] += 1
                f=dict(map=maps[-1] if maps else None,p=slot,lane=r["lane"],start=r["t"],launch=xyz(r),
                       plan=plan,launch_offset=deviation(plan,xyz(r)),unit=r.get("u"),end="unconfirmed")
                positions.append(f)
                flights[key]=f
            elif key in flights:
                f=flights[key]
                if not 0<r["t"]-f["start"]<=120:
                    flights.pop(key)
                elif event=="air":
                    f["air"]=r["t"]
                elif event in ("land","abort"):
                    flights.pop(key)
                    f.update(end=event,finish=xyz(r),ticks=r["t"]-f["start"],
                             landing_offset=deviation(f["plan"],xyz(r),True))
                    if event=="land" and f.get("air",r["t"])<r["t"]:
                        physical["observed_flight"]+=1
                        if observing:
                            observing.flights.append((f["start"],r["t"],slot,r["lane"],xyz(r)))
            else:
                physical["unpaired_"+event]+=1
        if kind in ("LANE_SCAN", "LANES"):
            scan.update(r)
        if kind == "JR":
            event = r["ev"]
            stats[event] += 1
            if event in ("spawn", "reset"):
                if slot in pending:
                    pending.pop(slot)["end"] = "lost unit"
                stage.pop(slot, None)
            if event in ("position", "arrive"):
                if event == "arrive":
                    tr = pending.pop(slot, None)
                    if (tr and tr["unit"]==r["u"] and tr["trip"]==r["trip"] and tr["goal"]==r["goal"] and
                            r["t"]>tr["start"] and r.get("ready") and
                            math.dist(xyz(r)[:2],tr["target"][:2])<47 and abs(r["z"]-tr["target"][2])<34):
                        tr["end"] = "arrived"
                        tr["ticks"] = r["t"] - tr["start"]
                        tr["arrival"] = xyz(r)
                    else:
                        stats["unpaired_arrival"] += 1
                stage[slot] = r
            if event == "start":
                prev = stage.pop(slot, None)
                if (not prev or prev["u"] != r["u"] or prev["goal"] == r["goal"] or
                        not r["ready"] or r["t"] != prev["t"] or
                        math.dist(xyz(prev, "g"), xyz(r, "g")) < 180):
                    stats["invalid_start"] += 1
                    continue
                tr = dict(p=slot, unit=r["u"], trip=r["trip"], start=r["t"],
                          origin=prev["goal"], goal=r["goal"], end="unfinished",
                          target=xyz(r,"g"), jumps=[], events=[], choices=[], ground_changes=0, contacts=[])
                trials.append(tr)
                pending[slot] = tr
        if kind == "E" and r.get("ev") in lifecycle:
            stats[r["ev"]] += 1
            if slot in pending:
                pending[slot]["events"].append([r["t"], r["ev"], r.get("a"), r.get("b")])
        if kind == "JC" and slot in pending:
            tr = pending[slot]
            if tr["trip"] != r["trip"]:
                continue
            key = [r["a"], r["b"], r["lane"]]
            if not tr["choices"] or tr["choices"][-1][1:] != key:
                tr["choices"].append([r["t"], *key])
            if r["jump"]:
                tr["jumps"].append([r["t"], r["lane"], *xyz(r)])
            if r.get("ground") != tr.get("ground", 1):
                tr["ground_changes"] += 1
                tr["contacts"].append((r["t"],r.get("ground"),r["lane"]))
            tr["ground"] = r.get("ground")
    if observing:
        holds.extend(observing.finish())
    for tr in trials:
        ev = tr["events"]
        # Require an actual jump input on the same lane, subsequent physical
        # confirmation, route progress, and a real arrival. Log order alone
        # does not establish first-attempt success.
        launches = tr["jumps"]
        clean = False
        if tr["end"] == "arrived" and len(launches) == 1:
            t, lane, *_ = launches[0]
            lands = [e for e in ev if e[1] == "laneland" and e[2] == lane and e[0] > t]
            trace=[e for e in tr["choices"] if e[0]<=t]
            air=[tick for tick,g,j in tr["contacts"] if tick>t and g==0 and j==lane]
            down=[tick for tick,g,_ in tr["contacts"] if air and tick>air[0] and g==1]
            clean = bool(lane and trace and len(lands)==1 and down and down[0]<=lands[0][0] and
                         lands[0][3]==trace[-1][2] and
                         sum(e[1]=="crossadv" and e[0]>=lands[0][0] and e[2:]==trace[-1][1:3] for e in ev)==1 and
                         not any(e[1] in {"lanemiss","lanestall","laneblock","crossentry","crossfail",
                                           "crossfalse","navstall","stuck"} for e in ev))
        tr["one_jump_arrival"] = clean
    return dict(maps=maps, holds=holds, scan=scan, events=dict(stats), lanes=len(lanes), physical=dict(physical),
                cancellations=cancellations,cancel_reasons=dict(cancelled),
                flights=positions, started=len(trials),
                arrived=sum(t["end"] == "arrived" for t in trials),
                one_jump_arrivals=sum(t["one_jump_arrival"] for t in trials), trials=trials)


def encode_goals(goals):
    if not 2 <= len(goals) <= 16:
        raise ValueError("Provide 2–16 destinations")
    pts = [tuple(float(s) for s in spec.split(",")) for spec in goals]
    if any(len(p) != 3 or not all(abs(v) < 9999 for v in p) for p in pts):
        raise ValueError("Destinations use x,y,z in world units")
    cm = [tuple(round(v * 100) for v in p) for p in pts]
    if any(math.dist(a,b) < 180 for a,b in zip(cm,cm[1:]+cm[:1])):
        raise ValueError("Adjacent destinations must be at least 1.8 units apart")
    return ";".join(",".join(map(str,p)) for p in cm)


class Memory(ctypes.Structure):
    _fields_ = [("size", ctypes.c_ulong), ("load", ctypes.c_ulong)] + [
        (k, ctypes.c_ulonglong) for k in ("total", "free", "commit", "available", "v", "av", "extended")]


def memory():
    m = Memory()
    m.size = ctypes.sizeof(m)
    if not ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(m)):
        raise OSError("Cannot check available memory")
    return m.free >> 20, m.available >> 20


def environment(args, data, local):
    env = {k:v for k,v in os.environ.items() if not k.upper().startswith(("HALO3_", "PORT_"))}
    env.update(HALO3_DATA=str(data), HALO3_DISC=str(local/"halo3"/"disc"),
               HALO3_SHADER_PACK=str(local/"halo3"/"shaders"/"halo3_shaders.pack"),
               PORT_STUB_CONTINUE="1", HALO3_SKIP_INTRO="1", HALO3_AUDIO_BACKEND="null",
               HALO3_LIVE_SERVER="off", HALO3_PROFILE_NAME="BotSim", HALO3_CUSTOM_BOTS="1",
               HALO3_BOT_LOG="1", HALO3_BOT_SIM="1", HALO3_BOT_SIM_TEAMS="0",
               HALO3_BOT_SIM_ENGINE=str(args.engine), HALO3_BOT_SIM_MAPS=str(args.map),
               HALO3_INPUT_SCRIPT="900000:space", HALO3_VULKAN="0", HALO3_HEADLESS="1",
               HALO3_FAST_SIM="1", HALO3_BOT_SIM_JOURNEY=encode_goals(args.goal))
    # The copy of the disc excludes DLC levels. Give the content reader
    # the installed add-on root while keeping all writes in the test folder.
    env["HALO3_DLC"] = os.environ.get("HALO3_DLC") or str(local/"halo3"/"dlc")
    if args.fresh:
        env["HALO3_BOT_SIM_SURVEY"] = "1"
    if args.combat:
        env["HALO3_BOT_SIM_JOURNEY_COMBAT"] = "1"
    if args.profile:
        env["HALO3_BOT_SIM_JOURNEY_PROFILE"] = "1"
    return env


def run_once(args):
    if os.name != "nt":
        raise OSError("This runner needs the Windows headless build")
    exe = args.exe.resolve(strict=True)
    out = args.out.resolve()
    local = Path(os.environ["LOCALAPPDATA"])
    cwd = local/"Programs"/"Halo 3"
    data = out/"data"
    env = environment(args, data, local)
    if not cwd.is_dir() or not Path(env["HALO3_DISC"]).is_dir():
        raise OSError("Local Halo 3 installation unavailable")
    from collision_audit import installed
    if args.map not in installed(Path(env["HALO3_DISC"]),Path(env["HALO3_DLC"]),[args.map]):
        raise OSError("Requested map is unavailable under the configured disc and add-on roots")
    processes = subprocess.check_output(["tasklist.exe", "/fo", "csv", "/nh"], creationflags=0x08000000)
    for line in processes.lower().splitlines():
        if line.startswith((b'"halo3', b'"halo 3', b'"'+os.fsencode(exe.name.lower())+b'"')):
            raise RuntimeError("Another game copy is already running")
    free, commit = memory()
    if free < 2600 or commit < 5200:
        raise RuntimeError(f"Insufficient memory headroom ({free} MiB available, {commit} MiB commit left)")
    out.mkdir(parents=True, exist_ok=False)
    data.mkdir()
    log = out/"game.log"
    cfg = {"map":args.map, "goals":args.goal, "engine":args.engine, "fresh":args.fresh,
           "combat":args.combat, "profile":args.profile, "seconds":args.seconds, "exe":str(exe)}
    (out/"trial.json").write_text(json.dumps(cfg,indent=2))
    print(f"Starting one offline run, {free} MiB free", flush=True)
    started = time.monotonic()
    with log.open("wb") as output:
        proc = subprocess.Popen([exe],cwd=cwd,env=env,stdout=output,stderr=subprocess.STDOUT,
                                stdin=subprocess.DEVNULL,creationflags=0x08000000)
    reason = "process exited"
    low = free
    arrivals = 0
    tail = b""
    try:
        with log.open("rb") as stream:
            while proc.poll() is None:
                free, commit = memory()
                low = min(low, free)
                if free < 1450 or commit < 3500:
                    reason = "stopped for low memory"
                    break
                if time.monotonic()-started >= args.seconds:
                    reason = "time limit"
                    break
                if log.stat().st_size > 32*1024*1024:
                    reason = "log limit"
                    break
                chunk = stream.read(512*1024)
                lines = tail + chunk
                if any(m in lines.lower() for m in (b"device lost", b"device_lost", b"out of memory",
                                                      b"port: exception", b"out_of_memory", b"vulkan: up on")):
                    reason = "stopped for engine or device error"
                    break
                done, _, tail = lines.rpartition(b"\n")
                tail = tail[-1024:]
                if b"botsim D ev=set_map " in done and re.search(rb"botsim D ev=set_map [^\n]*ok=0",done):
                    reason = "map rejected in lobby"
                    break
                arrivals += len(re.findall(rb"botsim JR [^\n]* ev=arrive ",done))
                start = re.search(rb"botsim M .*?ev=start [^\n]*?map=(\d+)",done)
                if start and int(start[1]) != args.map:
                    reason = "wrong map"
                    break
                if b"botsim M " in done and b" ev=end" in done:
                    reason = "match ended"
                    break
                if arrivals >= args.arrivals:
                    reason = "arrival limit"
                    break
                time.sleep(.10)
    finally:
        if proc.poll() is None:
            proc.terminate()
        proc.wait(timeout=5)
    cfg.update(seconds_used=round(time.monotonic()-started,2), result=reason, low_free_mib=low, exit=proc.returncode)
    (out/"trial.json").write_text(json.dumps(cfg,indent=2))
    print(reason, cfg["seconds_used"], "seconds, minimum free MiB", low, flush=True)
    if reason.startswith("stopped") or reason == "process exited" and proc.returncode != 0:
        raise SystemExit("Stopped. Inspect trial.json and game.log before further work.")
    return log


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--report",type=Path,help="Only read an existing log")
    ap.add_argument("--exe",type=Path)
    ap.add_argument("--out",type=Path,help="A new directory, including isolated save data")
    ap.add_argument("--map",type=int)
    ap.add_argument("--goal",action="append",help="Repeat --goal=x,y,z for each destination")
    ap.add_argument("--engine",type=int,default=2)
    ap.add_argument("--combat",action="store_true",help="Offer a hunt task and leave combat enabled")
    ap.add_argument("--profile",action="store_true",help="Log nearby geometry between the first two goals")
    ap.add_argument("--fresh",action="store_true",help="Resurvey even when the game ships a floor map")
    ap.add_argument("--seconds",type=int,default=60)
    ap.add_argument("--arrivals",type=int,default=12)
    args = ap.parse_args()
    if args.report:
        log = args.report
    else:
        if not (args.map and args.exe and args.out and args.goal and 1 <= args.seconds <= 90 and args.arrivals > 0):
            ap.error("Need --map, --exe, --out, --goal, 1–90 seconds and a positive arrival limit")
        log = run_once(args)
    data = report(log)
    if args.report and args.out:
        args.out.mkdir(parents=True,exist_ok=True)
    if args.out:
        (args.out/"journeys.json").write_text(json.dumps(data,indent=2))
    brief = {k:v for k,v in data.items() if k not in ("trials","flights","cancellations","holds")}
    brief["stationary_ffa_holds"] = len(data["holds"])
    people = [h for h in data["holds"] if h["human_observed"]]
    if people:
        h = max(people,key=lambda r:r["seconds"])
        brief["longest_observed_human_hold"] = dict(h,flights=len(h["flights"]))
    print(json.dumps(brief,indent=2))
    if not args.report and (data["maps"] != [args.map]):
        raise SystemExit("Requested scenario did not run. See trial.json")
    if not data["started"] and not args.report:
        raise SystemExit("No complete starting position observed")


if __name__ == "__main__":
    main()
