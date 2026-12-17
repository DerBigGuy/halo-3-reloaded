"""Deterministic, closed-loop movement scenarios. No game process or live writes."""
import argparse
from collections import Counter, defaultdict
import hashlib
import json
import math
from pathlib import Path
import struct
import subprocess
import tempfile

from lab import HERE, compile_lab, graph_data, search
from scenario_world import observe, schedule

DT = 1/30
RADIUS = .17


def vector(v, n=3):
    if len(v)!=n or not all(math.isfinite(x) and abs(x)<100000 for x in v):
        raise ValueError("Invalid coordinate or velocity")
    return list(v)


def boxes_at(boxes,t):
    result=[]
    for box in boxes:
        begin=box.get("start",0)
        if begin<=t<box.get("end",100000):
            v=vector(box.get("velocity",[0,0,0]))
            bounds=vector(box["bounds"],6)
            if any(bounds[i]>=bounds[i+3] or abs(v[i])>12 for i in range(3)):
                raise ValueError("Invalid box bounds or speed")
            result.append([x+v[i%3]*(t-begin)*DT for i,x in enumerate(bounds)])
    return result


class Survey:
    def __init__(self,g,height=.5,measured=()):
        if not 0<=height<=1: raise ValueError("Floor fraction must be between 0 and 1")
        self.height=height
        self.rects=[]
        self.cells=defaultdict(list)
        raw=g["surface"]
        _,magic,version,x,y,cell,_,_,n,_=struct.unpack_from("<i4si3f4i",raw)
        if magic!=b"SURF" or version!=1 or not (0<n<=32000 and .01<cell<5 and len(raw)>=40+n*24):
            raise ValueError("Expected surveyed map")
        # Optional contact observations affect only the offline physical
        # world. The controller still sees the original unmodified survey.
        heights=dict(measured)
        if len(heights)!=len(measured) or any(type(i)!=int or i<0 or i>=n for i in heights):
            raise ValueError("Invalid measured rectangle")
        for i in range(n):
            a,b,c,d,lo,hi,_,_,owner=struct.unpack_from("<4h2fihh",raw,40+i*24)
            if i in heights:
                z=heights[i]
                if not lo<=z<=hi:
                    raise ValueError("Measured height outside surveyed range")
                lo=hi=z
            if owner not in g["links"]: continue
            rect=(x+a*cell,y+b*cell,x+(c+1)*cell,y+(d+1)*cell,lo,hi)
            if c<a or d<b or (c-a+1)*(d-b+1)>1000000:
                raise ValueError("Invalid surveyed rectangle")
            self.rects.append(rect)
            for u in range(math.floor(rect[0]/2),math.floor(rect[2]/2)+1):
                for v in range(math.floor(rect[1]/2),math.floor(rect[3]/2)+1):
                    self.cells[u,v].append(rect)

    def support(self,x,y,top,bottom):
        hits=[(z,hi-lo) for a,b,c,d,lo,hi in self.cells.get((math.floor(x/2),math.floor(y/2)),())
              if a<=x<c and b<=y<d and bottom<=(z:=lo+(hi-lo)*self.height)<=top]
        return max(hits,default=(None,0))


def overlap(p,b,h):
    return (b[0]-RADIUS<p[0]<b[3]+RADIUS and b[1]-RADIUS<p[1]<b[4]+RADIUS
            and b[2]<p[2]+h and p[2]<b[5])


def integrate(world,p,v,ground,stick,jump,crouch,phys,boxes,accel):
    """Four substeps. Survey faces support from above only. Boxes are solid."""
    p,v=list(p),list(v)
    gravity,launch,run,tuck=phys
    h=.72-(tuck if crouch else 0)
    if jump and ground:
        v[2]=launch
        ground=False
    hit=False
    slope=False
    for _ in range(4):
        dt=DT/4
        delta=[stick[j]*run-v[j] for j in range(2)]
        scale=min(1,accel[0 if ground else 1]*dt/max(.00001,math.hypot(*delta)))
        for j in range(2):
            v[j]+=scale*delta[j]
            q=p.copy()
            q[j]+=v[j]*dt
            if any(overlap(q,b,h) for b in boxes):
                hit=True
                v[j]=0
            else:
                p=q
        z=p[2]
        p[2]+=v[2]*dt-.5*gravity*dt*dt
        v[2]-=gravity*dt
        if v[2]<=0:
            floor,span=world.support(*p[:2],z+(.13 if ground else .00001),p[2]-(.13 if ground else 0))
            for b in boxes:
                if (b[0]-RADIUS<p[0]<b[3]+RADIUS and b[1]-RADIUS<p[1]<b[4]+RADIUS
                        and p[2]<=b[5]<=z and (floor is None or b[5]>=floor)):
                    floor,span=b[5],0
            ground=floor is not None
            if ground:
                slope|=span>.15
                p[2],v[2]=floor,0
        else:
            for b in boxes:
                if overlap(p,b,h) and z+h<=b[2]:
                    hit=True
                    p[2],v[2]=b[2]-h,0
    return p,v,ground,hit,slope


def fork(file,slot,tick):
    report=json.loads(file.read_text(encoding="utf8"))
    f=next((r for r in report["tracks"][str(slot)] if r["tick"]==tick),None)
    if not f or not (f["state"]&1) or f["state"]&4:
        raise ValueError("Fork needs a recorded grounded on-foot frame")
    agent=dict(route=[f["source"],f["step"]],position=f["pos"],velocity=[*f["velocity"][:2],0])
    if "physics" in f: agent["physics"]=f["physics"]
    if "approach" in f: agent["velocity"]=[*f["approach"],0]
    reference=[]
    for sample in report["tracks"][str(slot)]:
        if sample["tick"]<tick: continue
        if sample["unit"]!=f["unit"] or sample["tick"]!=tick+len(reference): break
        reference.append(sample["pos"])
    return dict(graph=report["graph"],agents=[agent],origin=dict(slot=slot,tick=tick,reference=reference))


def prepare(exe,g,config,world):
    if config.get("graph",g["graph"])!=g["graph"]:
        raise ValueError("Scenario graph differs from cache")
    if not 1<=len(config["agents"])<=16 or len(config.get("boxes",[]))>32:
        raise ValueError("Need 1–16 agents and at most 32 boxes")
    agents=[]
    edges={s[:2]:s for s in reversed(g["specials"])}
    for spec in config["agents"]:
        phys=vector(spec.get("physics",[4.17,3.08,2.25,.22]),4)
        if not all(0<x<=m for x,m in zip(phys[:3],(60,15,12))) or not 0<=phys[3]<=.5:
            raise ValueError("Invalid physics")
        path=spec.get("route")
        if path is None:
            a,b=spec["start"],spec["goal"]
            if a not in g["links"] or b not in g["links"] or a==b:
                raise ValueError("Invalid route endpoints")
            gravity,jump,speed,tuck=phys
            path=search(exe,g,[(a,b,-1,-1,0,jump**2/(2*gravity)+.8*tuck-.08,
                                1.7*speed*jump/gravity,0)])[0]
        if not 2<=len(path)<=256 or any(b not in g["links"].get(a,[]) for a,b in zip(path,path[1:])):
            raise ValueError("Disconnected or invalid route")
        if any(edges.get((a,b),(0,0,0))[2]>4 for a,b in zip(path,path[1:])):
            raise ValueError("Portal or platform requires engine simulation")
        first=edges.get(tuple(path[:2]))
        p=vector(spec.get("position",first[3:6] if first else g["nodes"][path[0]]))
        v=vector(spec.get("velocity",[0,0,0]))
        if math.hypot(*v)>15: raise ValueError("Initial speed too high")
        grounded=spec.get("ground",True)
        events=Counter()
        if grounded:
            # The recorder's foot probe can say grounded above the deck.
            # Initialise physical contact consistently rather than starting a fall.
            z,span=world.support(*p[:2],p[2]+.45,p[2]-.45)
            if z is None: raise ValueError("No surveyed support at grounded start")
            if abs(z-p[2])>.02 or span>.15: events["approximate_floor"]+=1
            p[2]=z
            v[2]=0
        inset=spec.get("inset",0)
        if not 0<=inset<=.6: raise ValueError("Invalid steering inset")
        agents.append(dict(spec=spec,phys=phys,path=path,index=0,p=p,v=v,ground=grounded,
                           predict=bool(spec.get("predict",False)),inset=inset,adaptive=bool(spec.get("adaptive",False)),
                           track=[],events=events,result=None))
    return agents,edges


def intervene(exe,g,world,s,cmd):
    if s["result"]:
        raise ValueError("Intervention after agent stopped")
    if "team" in cmd: s["spec"]["team"]=cmd["team"]
    if "inset" in cmd:
        if not 0<=cmd["inset"]<=.6: raise ValueError("Inset must be 0 to 0.6 wu")
        s["inset"]=cmd["inset"]
    reset=any(k in cmd for k in ("position","route","goal","physics"))
    if reset:
        spec=dict(position=cmd.get("position",s["p"]),velocity=s["v"],
                  ground=cmd.get("ground",s["ground"]),physics=cmd.get("physics",s["phys"]))
        if "goal" in cmd:
            spec.update(start=min(g["links"],key=lambda n:math.dist(g["nodes"][n],spec["position"])),
                        goal=cmd["goal"])
        else:
            spec["route"]=cmd.get("route",s["path"][s["index"]:])
        fresh=prepare(exe,g,dict(agents=[spec]),world)[0][0]
        for key in ("path","index","phys","ground","p","v"): s[key]=fresh[key]
        s["events"].update(fresh["events"])
        s["events"]["reset"]+=1
    if "ground" in cmd: s["ground"]=bool(cmd["ground"])
    if "velocity" in cmd: s["v"]=vector(cmd["velocity"])
    if "impulse" in cmd:
        s["v"]=[a+b for a,b in zip(s["v"],vector(cmd["impulse"]))]
    if math.hypot(*s["v"])>30: raise ValueError("Intervention speed too high")
    if s["v"][2]>0: s["ground"]=False
    return reset


def control(proc,i,t,agent,occupied,override,reset):
    p,v=agent["p"],agent["v"]
    a,b=agent["path"][agent["index"]:agent["index"]+2]
    args=(i,t+100,a,b,int(agent["ground"]),int(occupied),override,int(reset),int(agent["adaptive"])+2*int(agent["predict"]),*p,*v[:2],*agent["phys"],agent["inset"])
    proc.stdin.write(" ".join(map(str,args))+"\n")
    proc.stdin.flush()
    reply=proc.stdout.readline().split()
    if len(reply)!=11: raise RuntimeError("Controller rejected scenario input")
    return reply[0],list(map(float,reply[1:3])),list(map(float,reply[3:6])),*map(int,reply[6:])


def simulate(exe,g,config):
    ticks=config.get("ticks",150)
    if not 1<=ticks<=900: raise ValueError("Use 1–900 ticks")
    surface=hashlib.sha256(g["surface"]).hexdigest()
    if config.get("surface",surface)!=surface:
        raise ValueError("Scenario floor survey differs from cache")
    if config.get("measured_floors") and "surface" not in config:
        raise ValueError("Measured heights require a floor hash")
    world=Survey(g,config.get("floor_fraction",.5),config.get("measured_floors",()))
    agents,edges=prepare(exe,g,config,world)
    for s in agents: s["spec"]=dict(s["spec"])
    timeline=schedule(config,len(agents),ticks)
    accel=vector(config.get("acceleration",[14,3]),2)
    if not all(0<=x<=100 for x in accel): raise ValueError("Invalid acceleration")
    floor=exe.parent/"floor.bin"
    floor.write_bytes(g["surface"])
    proc=subprocess.Popen([exe,floor,"scenario"],stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True)
    try:
        proc.stdin.write(g["stdin"])
        for t in range(ticks):
            boxes=boxes_at(config.get("boxes",[]),t)
            changes=timeline.get(t,{})
            resets={i:intervene(exe,g,world,agents[i],cmd) for i,cmd in changes.items()}
            moves={}
            for i,s in enumerate(agents):
                if s["result"]: continue
                spec,p,v=s["spec"],s["p"],s["v"]
                a,b=s["path"][s["index"]:s["index"]+2]
                e=edges.get((a,b))
                land=e[6:] if e else g["nodes"][b]
                occupied=any(j!=i and spec.get("team") is not None and spec["team"]==other["spec"].get("team")
                             and math.dist(other["p"][:2],land[:2])<.85 and abs(other["p"][2]-land[2])<1
                             for j,other in enumerate(agents))
                cmd={**spec.get("inputs",{}).get(str(t),{}),**changes.get(i,{})}
                override=int(cmd.get("jump",-1))
                if override not in (-1,0,1): raise ValueError("Invalid jump override")
                act,stick,target,phase,src,dst,crouch,reason=control(proc,i,t,s,occupied,override,resets.get(i,False))
                if "stick" in cmd:
                    stick=vector(cmd["stick"],2)
                    if math.hypot(*stick)>1.00001: raise ValueError("Stick outside unit circle")
                jump=act=="jump"
                yaw=math.atan2(target[1]-p[1],target[0]-p[0])
                f=dict(tick=t,slot=i,unit=i+1,pos=p,velocity=v,action=act,target=target,goal=g["nodes"][s["path"][-1]],
                    state=8|16|int(s["ground"]),buttons=2*jump,phase=phase,kind=e[2] if e else 0,src=src,dst=dst,
                    takeoff=e[3:6] if e else p,landing=land,route=s["path"][s["index"]:s["index"]+12],cursor=1,
                    source=a,step=b,route_state=1,ground_normal=[0,0,1],forward=math.cos(yaw)*stick[0]+math.sin(yaw)*stick[1],
                    left=math.cos(yaw)*stick[1]-math.sin(yaw)*stick[0],yaw=yaw,pitch=0,options=[],intent=0,
                    eye=[p[0],p[1],p[2]+(.34 if crouch else .52)],view_pitch=-.18,view_yaw=yaw,threat=0,human=-1,
                    boxes=boxes,manual=bool(cmd),crouch=bool(crouch))
                if "view" in cmd: f["view_yaw"],f["view_pitch"]=vector(cmd["view"],2)
                if s["predict"]: f.update(predict=True)
                if s["inset"]: f.update(inset=s["inset"],adaptive=s["adaptive"])
                if cmd: f["intervention"]=cmd
                s["track"].append(f)
                s["events"][act]+=1
                if act=="abort":
                    f["reason"]=["invalidated","fell below","deadline","grounded stall","retries exhausted",
                                 "entry stalled","landing occupied"][reason]
                    s["result"]="aborted"
                    continue
                if act=="advance":
                    s["index"]+=1
                    if s["index"]==len(s["path"])-1:
                        s["result"]="arrived"
                        continue
                if t==ticks-1: continue
                moves[i]=integrate(world,p,v,s["ground"],stick,jump,crouch,s["phys"],boxes,accel)
            if len(agents)>1: observe(world,agents,t,boxes)
            # Resolve against a common snapshot, never the previous slot's new state.
            blocked=set()
            for i,s in enumerate(agents):
                for j in range(i):
                    a=moves[i][0] if i in moves else s["p"]
                    b=moves[j][0] if j in moves else agents[j]["p"]
                    if abs(a[2]-b[2])<.65 and math.dist(a[:2],b[:2])<2*RADIUS:
                        blocked.update((i,j))
            for i,(p,v,ground,hit,slope) in moves.items():
                s=agents[i]
                if i in blocked:
                    p[:2]=s["p"][:2]
                    v[:2]=[0,0]
                    s["events"]["peer"]+=1
                if hit: s["events"]["obstacle"]+=1
                if slope: s["events"]["approximate_floor"]+=1
                s["track"][-1]["collision"]="peer" if i in blocked else "box" if hit else ""
                s.update(p=p,v=v,ground=ground)
            if all(s["result"] for s in agents):
                if any(at>t for at in timeline): raise ValueError("Event after simulation ended")
                break
        proc.stdin.close()
        if proc.wait(timeout=5): raise RuntimeError("Controller exited with an error")
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
        proc.stdout.close()
        proc.stdin.close()
    results=[dict(outcome=s["result"] or "timeout",ticks=len(s["track"]),events=s["events"],
                  reason=s["track"][-1].get("reason",""),
                  approximate=bool(config.get("measured_floors") or s["events"]["approximate_floor"]),
                  route=s["path"]) for s in agents]
    return dict(simulation=True,graph=g["graph"],surface=surface,config=config,results=results,
                event=dict(map=g["map"],tick=0,slot=0,tags=["Movement scenario"]),
                nodes={str(i):g["nodes"][i] for s in agents for f in s["track"] for i in f["route"]},
                tracks={str(i):s["track"] for i,s in enumerate(agents)},floors=world.rects,
                metrics={},intents=["Navigate"])


def save(report,out):
    out.mkdir(parents=True,exist_ok=True)
    (out/"scenario.json").write_text(json.dumps(report["config"],indent=2),encoding="utf8")
    blob=json.dumps(report,allow_nan=False).replace("<","\\u003c")
    (out/"result.json").write_text(blob,encoding="utf8")
    template=(HERE/"recorder.html").read_text(encoding="utf8")
    (out/"run.html").write_text(template.replace("__DATA__",blob),encoding="utf8")


def apply_profile(config,g,profiles):
    actor=config["agents"][0]
    route=actor.get("route",[])
    if len(route)!=2 or any("route" in e or "goal" in e for e in config.get("events",[])):
        raise ValueError("Profiles require a fixed single crossing")
    surface=hashlib.sha256(g["surface"]).hexdigest()
    matches=[r for r in profiles if r["map"]==g["map"] and r["graph"]==g["graph"]
             and r["surface"]==surface and r["route"]==route]
    if len(matches)!=1:
        raise ValueError("Expected one matching crossing profile")
    policy=matches[0]["policy"]
    if set(policy)-{"predict","inset","adaptive"}:
        raise ValueError("Unknown steering setting")
    updated=dict(actor,predict=False,inset=0,adaptive=False)
    updated.update(policy)
    return dict(config,agents=[updated,*config["agents"][1:]])


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--profiles",type=Path)
    parser.add_argument("--map",type=Path,required=True)
    parser.add_argument("--out",type=Path,required=True)
    parser.add_argument("--cc",default="clang++")
    source=parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--scenario",type=Path)
    source.add_argument("--incident",type=Path)
    source.add_argument("--route",type=int,nargs="+")
    parser.add_argument("--slot",type=int,default=0)
    parser.add_argument("--tick",type=int)
    parser.add_argument("--repeat",action="store_true",help="Check deterministic replay in a new controller")
    parser.add_argument("--expect",nargs="+",choices=["arrived","timeout","aborted"],
                        help="Assert outcomes in slot order after saving the trace")
    args=parser.parse_args()
    g=graph_data(args.map)
    if args.incident: config=fork(args.incident,args.slot,args.tick)
    elif args.route: config=dict(agents=[dict(route=args.route)])
    else: config=json.loads(args.scenario.read_text(encoding="utf-8-sig"))
    if args.profiles:
        config=apply_profile(config,g,json.loads(args.profiles.read_text(encoding="utf8")))
    config.setdefault("graph",g["graph"])
    if not config.get("measured_floors"):
        config.setdefault("surface",hashlib.sha256(g["surface"]).hexdigest())
    with tempfile.TemporaryDirectory() as tmp:
        exe=compile_lab(Path(tmp),args.cc)
        if config.get("demonstrated"):
            from learn_gaps import installed
            g,_=installed(exe,g,args.map,[])
        report=simulate(exe,g,config)
        if args.repeat:
            # Keep just the hash across runs, including every position and decision.
            def digest(run):
                h=hashlib.sha256()
                for track in run["tracks"].values():
                    for frame in track:
                        h.update(json.dumps(frame,sort_keys=True,allow_nan=False).encode())
                h.update(json.dumps(run["results"],sort_keys=True).encode())
                return h.hexdigest()
            expected=digest(report)
            del report
            report=simulate(exe,g,config)
            if expected!=digest(report):
                raise RuntimeError("Controller replay diverged")
            print("Repeated trace verified",expected)
    save(report,args.out)
    print(json.dumps(report["results"]))
    if args.expect and args.expect!=[r["outcome"] for r in report["results"]]:
        raise SystemExit("Unexpected scenario outcome")


if __name__=="__main__": main()
