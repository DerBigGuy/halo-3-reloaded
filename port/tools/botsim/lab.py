"""Offline route regression lab. No game, renderer or persistent training writes."""
import argparse
import hashlib
import itertools
from collections import Counter
import json
import math
import os
from pathlib import Path
import random
import re
import struct
from statistics import median
import subprocess
import sys
import tempfile
from collections import deque, defaultdict

from mapinfo import HEADER, WAYPOINT, MAPS, TRAIN_LINKS, MAX_WAYPOINTS
from travel import analyse, EVENT

HERE = Path(__file__).resolve().parent
SDK = HERE.parents[1] / "sdk/online"
DATA = Path(os.getenv("LOCALAPPDATA", ".")) / "halo3"


def section(src, start, end="\n}"):
    i = src.index(start)
    return src[i:src.index(end, i) + len(end)] + "\n"


def compile_lab(tmp, cc, optimize=False):
    # Extract definitions verbatim. One observation hook copies the completed
    # parent chain before the planner truncates it to its eleven-step preview.
    src = (SDK / "mp_bots.cpp").read_text(encoding="utf8")
    motion = (SDK / "mp_bots_motion.inl").read_text(encoding="utf8")
    graph = section(src, "struct s_bot_waypoint {", "\n};")
    graph += section(src, "enum {\n    _nav_special_hop", "static int g_special_indexed = -1;")
    (tmp / "graph.inc").write_text(graph, encoding="utf8")
    planner = section(src, "static const s_nav_special *nav_special_find(")
    planner += '#include "mp_bots_traversals.inl"\n'
    # Old player examples remain in the lab for comparison only.
    planner += '#include "mp_bots_gap_routes.inl"\n'
    planner += '#include "mp_bots_reliability.inl"\n'
    planner += section(src, "struct s_route_prefs {", "\n};")
    planner += section(motion, "static void motion_delay_leg(")
    planner += section(motion, "static float motion_delay(")
    planner += section(src, "static float route_taste(", "static int g_route_ahead_count;")
    search = section(src, "static int nav_next_step(")
    hook = "int step = goal_node;"
    if search.count(hook) != 1:
        raise ValueError("Update the path observer for the changed production planner")
    planner += search.replace(hook, "capture(parent,start_node,goal_node);\n    " + hook)
    planner += section(src, "static int nav_closest_reachable(")
    (tmp / "planner.inc").write_text(planner, encoding="utf8")
    surface = (SDK/"mp_bots_surface.inl").read_text(encoding="utf8")
    floor = surface[surface.index("#define SURF_MAX_RECTS"):surface.index("static bool surf_index(void)")]
    floor += section(surface,"static bool surf_index(void)")
    floor += section(surface,"static int surf_find(")
    floor += section(surface,"static int surf_find_support(")
    floor += section(surface,"static bool surf_segment_supported(")
    floor += '#include "mp_bots_portals.inl"\n'
    floor += surface[surface.index("#define SURF_MAX_BLOCKS"):surface.index("static void surf_blocks_reset(")]
    floor += surface[surface.index("static float surf_portal_block_penalty("):surface.index("static long g_surf_ticks_on")]
    floor += section(surface,"static bool surf_file_read(")
    # The cached file uses 32-bit longs even on LP64 hosts.
    (tmp/"floor.inc").write_text(re.sub(r"\blong\b","int",floor), encoding="utf8")
    # Include the production start and end selectors. Picking two nearest
    # nodes in Python can put a journey on the other side of a railing.
    select=section(src,"static bool bot_ground_between(",";")
    select+=section(src,"static bool bot_ground_between(const real_point3d &a, const real_point3d &b, long ignore_unit, float max_drop)")
    select+=section(src,"static bool nav_walk_clear(")
    select+=section(src,"static int nav_find_nearest(")
    select+=section(src,"static int nav_find_nearest_reachable(")
    (tmp/"select.inc").write_text(select,encoding="utf8")
    runtime=(SDK/"mp_bots_traversal_runtime.inl").read_text(encoding="utf8")
    # Tactical layer consumes new links as discovery runs. Test the same
    # incremental distance update and full recomputation side by side.
    places=(SDK/"mp_bots_places.inl").read_text(encoding="utf8")
    rooms=section(places,"#define PLACE_MAX ","static s_places g_places;")
    (tmp/"place_types.inc").write_text(rooms,encoding="utf8")
    rooms=section(places,"static int places_lane_end(")
    rooms+=section(places,"static void places_add_way(")
    rooms+=section(places,"static void places_add_lanes(")
    rooms+=section(places,"static void places_measure_walk(")
    (tmp/"places.inc").write_text(rooms,encoding="utf8")
    (tmp/"probe.inc").write_text(section(runtime,"static bool nav_lane_probe(")+
                                 section(runtime,"static bool nav_lane_ready("),encoding="utf8")
    # The spawn trial runs the host's per-life checks as well as the
    # steering. Replace only the local event sink and the world bindings.
    spawn=(SDK/"mp_bots_spawn_runtime.inl").read_text(encoding="utf8")
    (tmp/"spawn_drive.inc").write_text(
        section(spawn,"struct s_spawn_life {","static s_spawn_audit g_spawn_audit;")+
        section(spawn,"static bool spawn_drive_tick("),encoding="utf8")
    # For blind collision tests reuse the actual floor survey, waypoint
    # ownership and special-link rules. Only the engine bindings are stubbed.
    survey=(SDK/"mp_bots_survey.inl").read_text(encoding="utf8")
    def part(start,end):
        i=survey.index(start)
        return survey[i:survey.index(end,i)]
    scan=part("#define SV_MAX_COLS","struct s_bot_physics {")
    scan+=part("struct s_sv_layer {","static double sv_now_ms(")
    scan+=part("static float sv_jump_reach(","static const s_collision_test_flags")
    scan+=part("static int sv_scan_col(","static void sv_begin(")
    scan+=part("static bool sv_start_spreading(","static bool sv_step(")
    scan+=survey[survey.index("static int sv_walk_to("):]
    (tmp/"survey.inc").write_text(section(src,"static bool nav_play_anchor(")+section(src,"static bool nav_lost_playable_floor(")+section(src,"template<class Visitor> static void nav_topology_exits(")+section(src,"static int nav_prune_topology(")+scan,encoding="utf8")
    exe = tmp / "routes.exe"
    subprocess.run([cc, "-std=c++17", "-O1" if optimize else "-O0", "-I", tmp, "-I", SDK, "-x", "c++", HERE / "route_fixture.h",
                    "-o", exe], check=True)
    return exe


def graph_data(file):
    if file.stat().st_size > 8*1024*1024:
        raise ValueError("Map cache exceeds lab limit")
    data = file.read_bytes()
    magic, version, builder, size, degree, mid, layout, engine, _, n = struct.unpack_from("<4s5iI3i", data)
    if (magic, version, size, degree) != (b"BMAP", 3, WAYPOINT, 14) or not 2 <= n <= MAX_WAYPOINTS:
        raise ValueError("Expected a version 3 bot map with 48-byte waypoints")
    nodes, links, kinds = [], [], []
    for i in range(n):
        x,y,z,*adj,k,kind = struct.unpack_from("<3f14hBB", data, HEADER+i*size)
        if k > degree or not all(math.isfinite(v) for v in (x,y,z)) or any(j<0 or j>=n for j in adj[:k]):
            raise ValueError(f"Invalid node {i}")
        nodes.append((x,y,z))
        links.append(adj[:k])
        kinds.append(kind)
    offset = HEADER+n*size+8+8*TRAIN_LINKS+4*MAX_WAYPOINTS
    count, = struct.unpack_from("<i", data, offset)
    if not 0 <= count <= 3000:
        raise ValueError("Invalid special count")
    specials = [struct.unpack_from("<hhB3x6f", data, offset+4+i*32) for i in range(count)]
    for a,b,_,*coords in specials:
        if not (0<=a<n and 0<=b<n and all(map(math.isfinite,coords))):
            raise ValueError("Invalid special link")
    inputs = [f"{n} {count}"]
    for pos,kind,adj in zip(nodes,kinds,links):
        inputs.append(" ".join(map(str, (*pos,kind,len(adj),*adj))))
    inputs.extend(" ".join(map(str, row)) for row in specials)
    surface=data[offset+4+count*32:]
    lanes=[]
    if len(surface)>=4:
        end=4+struct.unpack_from("<I",surface)[0]
        if end>len(surface):
            raise ValueError("Truncated surface")
        tail=surface[end:]
        surface=surface[:end]
        if tail:
            if len(tail)<8 or tail[:4]!=b"TRV1":
                raise ValueError("Unknown traversal format")
            total,=struct.unpack_from("<I",tail,4)
            if total>4096 or len(tail)!=8+44*total:
                raise ValueError("Invalid lane count")
            inputs.append(f"L{total}")
            for a,b,k,tuck,blocked,*v in struct.iter_unpack("<hhBBBx9f",tail[8:]):
                if not (k==4 and 0<=a<n and 0<=b<n and a!=b and tuck<=1 and blocked<=1 and all(map(math.isfinite,v))):
                    raise ValueError("Invalid jump lane")
                lanes.append((a,b,tuck|(blocked<<1),*v))
                inputs.append(" ".join(map(str,lanes[-1])))
    live = {i:[j for j in adj if kinds[j]!=5] for i,adj in enumerate(links) if kinds[i]!=5}
    for a,b,*_ in lanes:
        if a not in live or b not in live:
            raise ValueError("Jump lane points at pruned waypoint")
        if b not in live[a]:
            live[a].append(b)
    return dict(map=mid, engine=engine, layout=f"{layout:08x}", builder=builder,
                graph=hashlib.sha256(data[HEADER:HEADER+n*size]+data[offset:offset+4+count*32]+(tail if lanes else b"")).hexdigest(),
                surface=surface, lanes=lanes, nodes=nodes, links=live, specials=specials,
                stdin="\n".join(inputs)+"\n")


def search(exe, g, queries):
    rows = "".join(" ".join(map(str,q))+"\n" for q in queries)
    result = subprocess.run([exe], input=g["stdin"]+rows, text=True, capture_output=True, check=True, timeout=30)
    paths = [list(map(int,row.split())) for row in result.stdout.splitlines()]
    if len(paths)!=len(queries):
        raise ValueError("Incomplete planner output")
    for (a,b,*_), path in zip(queries,paths):
        if path and (path[0]!=a or path[-1]!=b or len(set(path))!=len(path) or
                     any(v not in g["links"][u] for u,v in zip(path,path[1:]))):
            raise ValueError(f"Invalid route {a} to {b}")
    return paths


def reachable(links, a, b, skip=None):
    if a == b:
        return a in links
    seen = {a}
    queue = deque([a])
    while queue:
        u = queue.popleft()
        for v in links[u]:
            if (u,v)==skip or v in seen:
                continue
            if v==b:
                return True
            seen.add(v)
            queue.append(v)
    return False


def replay(log, g):
    # Each match has its own clock. Select only this map/mode, then collect
    # position samples around the worst repeat from that match.
    header = re.compile(r"botsim MS map=(\d+) engine=(\d+)")
    sample = re.compile(r"botsim S t=(\d+) p=(\d+) x=(-?\d+) y=(-?\d+) z=(-?\d+)")
    def lines(match=None):
        active = False
        index = 0
        with log.open(errors="replace", encoding="utf8") as stream:
            for line in stream:
                h = header.search(line)
                if h:
                    index += 1
                    active = tuple(map(int,h.groups()))==(g["map"],g["engine"])
                if active and (match is None or index==match):
                    yield index,line
    best = {}
    for index, group in itertools.groupby(lines(), lambda r:r[0]):
        counts,_,_ = analyse(line for _,line in group)
        if counts["longest restart run"] > best.get("ticks",0):
            best = dict(match=index, ticks=counts["longest restart run"], start=counts["restart tick"],
                        player=counts["restart player"], edge=[counts["restart from"],counts["restart to"]])
    if best:
        trace = []
        previous = None
        for _,line in lines(best["match"]):
            if "ev=cross" in line:
                event = EVENT.search(line)
                if event and int(event[2])==best["player"]:
                    if event[3]=="crossland" and int(event[1])==best["start"] and previous==best["edge"]:
                        best["commit_ticks"] = int(event[5])
                    if event[3]=="crossstart":
                        previous = [int(event[4]),int(event[5])]
            row = sample.search(line)
            if row:
                t,p,*xyz = map(int,row.groups())
                if p==best["player"] and best["start"]-60<=t<=best["start"]+best["ticks"]+60:
                    trace.append([t,*[v/100 for v in xyz]])
        best["trace"] = trace
        a,b = best["edge"]
        best["matched"] = b in g["links"].get(a,[])
    return best


def same_crossing(specials, edge, path):
    failed = specials.get(edge)
    for leg in zip(path,path[1:]):
        if leg==edge:
            return True
        other = specials.get(leg)
        if failed and other and failed[2]==other[2] and math.dist(failed[3:6],other[3:6])<0.8 and math.dist(failed[6:],other[6:])<1.2:
            return True
    return False


def recurring_failures(samples,g):
    kinds={s[:2]:s[2] for s in g["specials"]}
    count=Counter()
    players=defaultdict(set)
    for row in samples:
        a,b=row["source"],row["target"]
        if (row["recorded"]=="fail" and a!=b and b in g["links"].get(a,[]) and
                kinds.get((a,b))==row["kind"]):
            count[a,b]+=1
            players[a,b].add(row["player"])
    return {(a,b):dict(failures=n,players=len(players[a,b]))
            for (a,b),n in count.most_common() if n>=2}


def approach_count(incoming, goal, skip=None):
    """Count starting nodes with a directed route to goal, including goal."""
    seen = {goal}
    queue = deque([goal])
    while queue:
        v = queue.popleft()
        for u in incoming.get(v, ()):
            if u not in seen and (u,v) != skip:
                seen.add(u)
                queue.append(u)
    return len(seen)


def evaluate(exe,g,args,record,failures=None):
    links = g["links"]
    special = {s[:2]:s for s in reversed(g["specials"])}
    usable = {i:list(adj) for i,adj in links.items()}
    if args.jump:
        for (u,v),s in special.items():
            rise = s[8]-s[5]
            if ((s[2] in (1,2) and rise>args.jump+0.15) or
                (s[2]==4 and rise>=-0.25 and math.dist(s[3:5],s[6:8])>args.gap+0.35)):
                usable[u] = [j for j in usable.get(u,[]) if j!=v]
    rng = random.Random(args.seed)
    live = sorted(links)
    if len(live)<2:
        raise ValueError("Too few live nodes")
    pairs = []
    if args.incident:
        scenario=json.loads(args.incident.read_text(encoding="utf8"))
        if scenario.get("graph")!=g["graph"] or not scenario.get("cases"):
            raise ValueError("Incident needs matching cached graph and at least one recorded link")
        for a,b in scenario["cases"]:
            if b not in links.get(a,[]) or a==b:
                raise ValueError("Incident contains an invalid link")
            if (a,b) not in pairs:
                pairs.append((a,b))
    target = args.goal
    if target:
        dst = min(live,key=lambda i:math.dist(g["nodes"][i],target))
        if math.dist(g["nodes"][dst],target)>5:
            raise ValueError("Goal is more than five units from the saved graph")
    if record.get("matched"):
        a,b = record["edge"]
        if (a,b) not in pairs:
            pairs.append((a,b))
        if target and dst!=a and dst!=b and (a,dst) not in pairs:
            pairs.append((a,dst))
    for edge in failures or ():
        if edge not in pairs:
            pairs.append(edge)
    if target:
        starts = [i for i in live if i!=dst and (i,dst) not in pairs]
        pairs.extend((a,dst) for a in rng.sample(starts,min(len(starts),args.cases//3)))
    # Stable, unique random pairs independent of run order.
    while len(pairs)<min(args.cases,len(live)*(len(live)-1)):
        pair = tuple(rng.sample(live,2))
        if pair not in pairs:
            pairs.append(pair)
    pairs = pairs[:args.cases]
    paths = search(exe,g,[(a,b,-1,-1,0,args.jump,args.gap,0) for a,b in pairs])
    rows, queries = [], []
    for (a,b),path in zip(pairs,paths):
        row = dict(start=a,goal=b,path=path)
        if failures and (a,b) in failures:
            row["observed_failures"]=failures[a,b]
        if not path:
            row["status"] = "disconnected" if not reachable(links,a,b) else "trait limited" if not reachable(usable,a,b) else "miss"
        else:
            k = (len(path)-2)//2
            if record.get("matched") and tuple(record["edge"]) in zip(path,path[1:]):
                k = path.index(record["edge"][0])
            u,v = path[k:k+2]
            row["edge"] = [u,v]
            row["status"] = "only route"
            for group in range(2 if (u,v) in special else 1):
                for ticks in (75,150,225,300):
                    queries.append((a,b,u,v,ticks,args.jump,args.gap,group))
            if (u,v) in special:
                queries.append((a,b,u,v,300,args.jump,args.gap,2))
        rows.append(row)
    incoming = {}
    for u, neighbours in usable.items():
        for v in neighbours:
            incoming.setdefault(v, []).append(u)
    alternatives = iter(search(exe,g,queries))
    for row in rows:
        if not row["path"]:
            continue
        edge = tuple(row["edge"])
        for group in range(2 if edge in special else 1):
            for ticks in (75,150,225,300):
                alt = next(alternatives)
                if not alt:
                    raise ValueError("Soft penalty disconnected a route")
                if not group and edge not in zip(alt,alt[1:]) and "alternative" not in row:
                    row.update(status="detour", alternative=alt, ticks=ticks)
                if "candidate" not in row and not same_crossing(special,edge,alt):
                    row.update(candidate=alt, group=group, penalty=ticks)
        if edge in special:
            shared=next(alternatives)
            if not shared:
                raise ValueError("Team crossing evidence disconnected a reachable goal")
            row["teammate"]=shared
            row["same_crossing"]=same_crossing(special,edge,shared)
        if "alternative" not in row and reachable(usable,row["start"],row["goal"],edge):
            row["status"] = "retained"
        if row["status"] == "only route":
            before = approach_count(incoming, row["goal"])
            after = approach_count(incoming, row["goal"], edge)
            row.update(reachable_before=before, reachable_after_cut=after, lost_starts=before-after)
        if "alternative" in row and same_crossing(special,edge,row["alternative"]):
            row["status"] = "similar crossing"
    return rows


def physics(log,g,match):
    active = False
    index = 0
    with log.open(errors="replace",encoding="utf8") as stream:
        for line in stream:
            if "botsim MS " in line:
                index += 1
                active = (not match or index==match) and f"botsim MS map={g['map']} engine={g['engine']} " in line
            if active and "botsim PH read=1 " in line:
                fields = dict(re.findall(r"(\w+)=(-?\d+)",line))
                gravity,scale,jump,run = (int(fields[k])/100 for k in ("gravity","gscale","jumpv","run"))
                if 0.05<scale<5:
                    gravity *= scale
                if 0.25<gravity<60 and 0.5<jump<20 and 0.5<=run<=12:
                    return dict(gravity=gravity,jump=jump,run=run)
    raise ValueError("No valid PH telemetry for this map and mode")


PROBES = {"nominal":(1,0),"short":(.8,0),"long":(1.2,0),"left":(1,.25),"right":(1,-.25)}


def observed_flights(log,g,match,trials):
    """Pair starts and outcomes. Exclude the one-tick restart loop from timing."""
    active = False
    index = 0
    pending = {}
    samples = {}
    with log.open(errors="replace",encoding="utf8") as stream:
        for line in stream:
            if "botsim MS " in line:
                index += 1
                active = (not match or index==match) and f"botsim MS map={g['map']} engine={g['engine']} " in line
                pending.clear()
            if not active or "botsim E " not in line:
                continue
            event = EVENT.search(line)
            if not event:
                continue
            t,p,k,a,b = event.groups()
            if k=="crossstart":
                pending[p] = int(t),f"{a}-{b}"
            elif k in ("death","spawn","crossland","crossfail") and p in pending:
                start,edge = pending.pop(p)
                if edge not in trials or int(t)-start!=int(b) or k!="crossland" or int(b)<2:
                    continue
                samples.setdefault(edge,[]).append(int(b))
    return {edge:dict(count=len(values),median=median(values)) for edge,values in samples.items()}


def flights(exe,g,rows,params):
    special = {s[:2] for s in g["specials"] if 1<=s[2]<=4}
    edges = {}
    for row in rows:
        row["flights"] = []
        for key in ("path","alternative","candidate"):
            path = row.get(key,[])
            for edge in zip(path,path[1:]):
                if edge in special:
                    name = f"{edge[0]}-{edge[1]}"
                    edges[name] = edge
                    if name not in row["flights"]:
                        row["flights"].append(name)
    floor = exe.parent/"floor.bin"
    floor.write_bytes(g["surface"])
    stdin = g["stdin"]+"{gravity} {jump} {run}\n".format(**params)
    stdin += "".join(f"{a} {b} {v} {d}\n" for a,b in edges.values() for v,d in PROBES.values())
    run = subprocess.run([exe,floor],input=stdin,text=True,capture_output=True,timeout=30)
    if run.returncode==3:
        raise ValueError("Cache lacks a valid surveyed floor")
    run.check_returncode()
    lines = run.stdout.splitlines()
    if len(lines)!=len(edges)*len(PROBES):
        raise ValueError("Incomplete crossing results")
    results = {}
    output = iter(lines)
    for name in edges:
        results[name] = {}
        for probe in PROBES:
            status,tick,dst,hit,t,x,y,z,ratio,sx,sy = next(output).split()
            results[name][probe] = dict(status=status,tick=int(tick),target=int(dst),floor=int(hit),
                                        seconds=float(t),end=list(map(float,(x,y,z))),speed_ratio=float(ratio),
                                        launch_xy=[float(sx),float(sy)])
    return results


def replay_contacts(exe,g,scenario):
    track=scenario["tracks"][str(scenario["event"]["slot"])]
    specs={s[:2]:s for s in reversed(g["specials"])}
    inputs=[]
    results=[]
    for i,f in enumerate(track):
        if not f["state"]&128:
            continue
        a,b=f["a"],f["b"]
        sp=specs.get((a,b))
        result=dict(start=f["tick"],edge=[a,b],outcome="incomplete")
        results.append(result)
        if not sp or sp[2]!=f["kind"] or b not in g["links"].get(a,[]) or (
                math.dist(sp[3:6],f["takeoff"])>.01 or math.dist(sp[6:],f["landing"])>.01):
            result["outcome"]="geometry mismatch"
            continue
        frames=[f]
        for j in track[i+1:i+151]:
            if j["tick"]!=frames[-1]["tick"]+1 or j["unit"]!=f["unit"]:
                break
            frames.append(j)
            if j["state"]&256:
                result["recorded_landing"]=j["tick"]
            if not j["phase"] or j["state"]&(128|256) or j["reasons"]&1:
                break
        if len(frames)<2:
            continue
        result["outcome"]="pending"
        inputs.append(f"{a} {b} {len(frames)}\n")
        for j in frames:
            inputs.append(" ".join(map(str,(*j["pos"],j["state"],j["speed_trait"],j["gravity_trait"],
                                            int(bool(j.get("buttons",0)&2)))))+"\n")
    if inputs:
        floor=exe.parent/"floor.bin"
        floor.write_bytes(g["surface"])
        proc=subprocess.run([exe,floor,"recorded"],input=g["stdin"]+"".join(inputs),
                            capture_output=True,text=True,check=True,timeout=15)
        pending=[r for r in results if r["outcome"]=="pending"]
        if len(pending)!=len(proc.stdout.splitlines()):
            raise ValueError("Missing contact replay output")
        for r,line in zip(pending,proc.stdout.splitlines()):
            r["outcome"],elapsed=line.split()
            if int(elapsed)>=0:
                r["decision"]=r["start"]+int(elapsed)
    return results


def flight_checks(exe):
    subprocess.run([exe,"lanes"],check=True)
    # The lower deck takes longer than the former 50-tick limit.
    for z,expected in ((0,"advanced"),(-2,"advanced"),(3,"unmodelled")):
        data = struct.pack("<4si3f4i",b"SURF",1,0,0,1,3,1,2,0)
        data += struct.pack("<4h2fihh",0,0,0,0,0,0,0,0,0)
        data += struct.pack("<4h2fihh",2,0,2,0,z,z,0,0,1)
        g = dict(surface=struct.pack("<i",len(data))+data,specials=[(0,1,4)],
                 stdin=f"2 1\n0.5 0.5 0 0 1 1\n2.5 0.5 {z} 0 0\n0 1 4 0.5 0.5 0 2.5 0.5 {z}\n")
        result = flights(exe,g,[{"path":[0,1]}],dict(gravity=4.17,jump=3.08,run=2.25))["0-1"]["nominal"]
        if (result["status"]!=expected or (z==0 and (result["tick"]!=45 or result["floor"]!=1))
                or (z==-2 and (result["tick"]!=59 or result["floor"]!=1))):
            raise ValueError(f"Expected {expected} for height {z}, got {result}")
        if z==0:
            g.update(specials=[(0,1,4,.5,.5,0,2.5,.5,0)],links={0:[1]})
            if search(exe,g,[(0,1,0,1,300,0,0,2)])!=[[0,1]]:
                raise ValueError("A teammate lost the only available route")
            base=dict(a=0,b=1,unit=1,kind=4,takeoff=[.5,.5,0],landing=[2.5,.5,0],
                      speed_trait=1,gravity_trait=1,reasons=0)
            frames=[dict(base,state=129,tick=1,phase=2,pos=base["takeoff"]),
                    dict(base,state=0,tick=2,phase=2,pos=base["landing"]),
                    dict(base,state=257,tick=3,phase=0,pos=base["landing"])]
            case=dict(event=dict(slot=1),tracks={"1":frames})
            r=replay_contacts(exe,g,case)[0]
            if r["outcome"]!="advanced" or r["decision"]!=3:
                raise ValueError("Contact replay advanced before touching ground")
            frames[1]["tick"]=4
            if replay_contacts(exe,g,case)[0]["outcome"]!="incomplete":
                raise ValueError("Contact replay bridged a missing tick")
    print("Surveyed flight checks passed")


def checks(tmp, cc):
    subprocess.run([sys.executable,"-B","-m","unittest","discover","-s",HERE,"-p","test_*.py"],check=True)
    for case in ("bot_crossing","bot_director","bot_team","bot_reason","bot_horizon","bot_journey","bot_recorder","bot_reliability","bot_connectivity","bot_discovery"):
        exe = tmp / (case+".exe")
        subprocess.run([cc,"-std=c++17","-O0",HERE.parent/"tests"/(case+".cpp"),"-o",exe],check=True)
        if case=="bot_recorder":
            from test_recorder import verify_fixture
            # The recorder intentionally refuses to overwrite earlier frames.
            # A reused build directory must still start a fresh test capture.
            with tempfile.TemporaryDirectory(dir=tmp,prefix="capture-") as capture:
                path=Path(capture)/"fixture.frames"
                subprocess.run([exe,path],check=True)
                verify_fixture(path)
        else:
            subprocess.run([exe],check=True)


def compare(old, report):
    if old["config"]!=report["config"] or len(old["rows"])!=len(report["rows"]):
        raise ValueError("Baseline uses a different graph or scenario set")
    lost = []
    for prev,now in zip(old["rows"],report["rows"]):
        if prev["path"] and not now["path"]:
            lost.append([now["start"],now["goal"]])
    return lost


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--map",type=Path,help="Version 3 bot map cache")
    p.add_argument("--incident",type=Path,help="Prioritise recorded directed links from incident.json")
    p.add_argument("--log",type=Path,help="Optional recorded match log")
    p.add_argument("--failures",type=int,help="Prioritise links with repeated failures in this 1-based match")
    p.add_argument("--flight",action="store_true",help="Probe surveyed crossings with physics from --log")
    p.add_argument("--calibration",type=Path,help="Also evaluate held-out gravity from calibrate.py")
    p.add_argument("--goal",type=float,nargs=3,metavar=("X","Y","Z"))
    p.add_argument("--cases",type=int,default=100)
    p.add_argument("--seed",type=int,default=380)
    p.add_argument("--jump",type=float,default=0)
    p.add_argument("--gap",type=float,default=0)
    p.add_argument("--out",type=Path,default=Path(tempfile.gettempdir())/"botsim-lab")
    p.add_argument("--baseline",type=Path)
    p.add_argument("--cc",default="clang++")
    p.add_argument("--checks",action="store_true",help="Also run standalone bot and log checks")
    args = p.parse_args()
    if args.flight and (not args.log or args.jump or args.gap):
        p.error("--flight requires --log and unmodified movement limits")
    if not 1<=args.cases<=250 or not all(math.isfinite(x) for x in [args.jump,args.gap,*(args.goal or [])]):
        p.error("Use 1-250 cases and finite coordinates")
    if min(args.jump,args.gap)<0 or bool(args.jump)!=bool(args.gap):
        p.error("Specify both positive jump and gap limits or neither")
    if not args.map:
        maps = list((DATA/"bot_maps").glob("map380_e3_*.bin"))
        if len(maps)!=1:
            p.error("Specify --map to select a single cached layout")
        args.map = maps[0]
    g = graph_data(args.map)
    record = replay(args.log,g) if args.log else {}
    failures={}
    if args.failures is not None:
        if not args.log:
            p.error("--failures requires --log")
        from quality import attempts
        with args.log.open(encoding="utf8",errors="replace") as stream:
            header,_,samples=attempts(stream,args.failures)
        if (int(header["map"]),int(header["engine"]),int(header.get("waypoints",-1)))!=(
                g["map"],g["engine"],len(g["nodes"])):
            p.error("Failure sample and cached map differ")
        if record.get("match")!=args.failures:
            record={}
        failures=recurring_failures(samples,g)
        print("Repeated failed links",len(failures))
    if args.log and not record:
        print("No repeated start found for this map and mode in the supplied log")
    if record and not record["matched"]:
        print("Recorded link missing from cache. Skipping that scenario.")
    selected_match=args.failures or record.get("match")
    params = physics(args.log,g,selected_match) if args.flight else None
    adjusted=None
    if args.calibration:
        if not params:
            p.error("--calibration requires --flight")
        from calibrate import candidate
        try:
            adjusted=dict(params,gravity=candidate(json.loads(args.calibration.read_text(encoding="utf8")),
                                                   g["map"],params["gravity"]))
        except (KeyError,ValueError) as exc:
            p.error(str(exc))
    with tempfile.TemporaryDirectory() as temp:
        if args.checks:
            checks(Path(temp),args.cc)
        exe = compile_lab(Path(temp),args.cc)
        if args.checks:
            flight_checks(exe)
        rows = evaluate(exe,g,args,record,failures)
        trials = flights(exe,g,rows,params) if params else {}
        calibrated = flights(exe,g,rows,adjusted) if adjusted else {}
        contacts = replay_contacts(exe,g,json.loads(args.incident.read_text(encoding="utf8"))) if args.incident else []
    cfg = {k:g[k] for k in ("map","engine","graph","layout","builder")}
    cfg.update(jump=args.jump,gap=args.gap,pairs=[[r["start"],r["goal"]] for r in rows])
    cfg["replayed_edge"] = record.get("edge") if record.get("matched") else None
    if params:
        cfg.update(physics=params,surface=hashlib.sha256(g["surface"]).hexdigest(),
                   probes={k:list(v) for k,v in PROBES.items()})
    scores = Counter(r["status"] for r in rows)
    report = dict(config=cfg,rows=rows,record=record,scores=scores,name=MAPS.get(g["map"],str(g["map"])),flights=trials)
    regressions = []
    if args.incident:
        report["contacts"]=contacts
        print("Recorded crossing replays",dict(Counter(r["outcome"] for r in contacts)))
    if params:
        observed = observed_flights(args.log,g,selected_match,trials)
        report["observed"] = observed
        if adjusted:
            common=[e for e in observed if trials[e]["nominal"]["status"]=="advanced" and
                    calibrated[e]["nominal"]["status"]=="advanced"]
            def timing_error(dataset):
                return median(abs(dataset[e]["nominal"]["tick"]-observed[e]["median"])
                              for e in common) if common else None
            report["calibration"]=dict(physics=adjusted,common=len(common),
                base_ticks=timing_error(trials),candidate_ticks=timing_error(calibrated),
                lost=[e for e in trials if trials[e]["nominal"]["status"]=="advanced" and
                      calibrated[e]["nominal"]["status"]!="advanced"])
            print("Held-out comparison",report["calibration"])
        errors = [abs(v["median"]-trials[e]["nominal"]["tick"]) for e,v in observed.items()
                  if trials[e]["nominal"]["status"]=="advanced"]
        print("Timed links with modelled arrivals",len(errors),"median absolute difference in ticks",
              median(errors) if errors else "unavailable")
        print("Nominal crossings",len(trials),dict(Counter(r["nominal"]["status"] for r in trials.values())))
        print("Advanced in all five probes",sum(all(p["status"]=="advanced" for p in r.values()) for r in trials.values()))
    lost = []
    if args.baseline:
        previous = json.loads(args.baseline.read_text(encoding="utf8"))
        lost = compare(previous,report)
        for edge,tests in previous.get("flights",{}).items():
            if edge in trials:
                regressions.extend((edge,k) for k,v in tests.items()
                                   if v["status"]=="advanced" and trials[edge][k]["status"]!="advanced")
        print("Lost crossing probes:",len(regressions),regressions[:5])
        print("Previously probed links no longer routed:",len(set(previous.get("flights",{}))-set(trials)))
        changes = Counter((a["status"],b["status"]) for a,b in zip(previous["rows"],rows)
                          if a["status"]!=b["status"])
        print("Changed route categories:",dict(changes))
    print(report["name"],len(rows),"cases",dict(scores))
    worst = max(rows, key=lambda r:r.get("lost_starts",0), default={})
    if worst.get("lost_starts"):
        print("Largest sampled loss if closed", worst["edge"], "goal", worst["goal"],
              "reachable from", worst["reachable_before"], "nodes down to", worst["reachable_after_cut"])
    print("Additional detours from grouping nearby crossings:",sum(r.get("group",0) for r in rows))
    shared=[r for r in rows if "teammate" in r]
    print("Distinct teammate detours after two failed attempts",
          sum(not r["same_crossing"] for r in shared),"of",len(shared))
    if record:
        print("Recorded repeat",record["edge"],record["ticks"],"ticks. First query",rows[0])
    if args.baseline:
        print("Previously reachable pairs lost:",lost)
    args.out.mkdir(parents=True,exist_ok=True)
    target = args.out/"score.json"
    if args.baseline and args.baseline.resolve()==target.resolve():
        p.error("Choose another --out folder to preserve the baseline")
    target.write_text(json.dumps(report,indent=2),encoding="utf8")
    report.update(nodes=g["nodes"],links=g["links"],specials=g["specials"])
    template = (HERE/"lab.html").read_text(encoding="utf8")
    (args.out/"routes.html").write_text(template.replace("__DATA__",json.dumps(report)),encoding="utf8")
    print(args.out)
    return int(bool(lost or scores["miss"] or regressions))


if __name__=="__main__":
    sys.exit(main())
