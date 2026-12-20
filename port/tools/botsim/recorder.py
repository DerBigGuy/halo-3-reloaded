"""Inspect a local play_NNNN.frames capture. No game process or remote services."""
import argparse
from collections import Counter, defaultdict
import json
import math
from pathlib import Path
import struct
import subprocess
import tempfile

from lab import DATA, HERE, graph_data, compile_lab, physics

FRAME = struct.Struct("<32i36f12h"+"i3f"*13+"2f")
VIEW = struct.Struct(FRAME.format+"5f"+"3fHBB"*16+"6f")
FORMATS = {b"BOTFR001": FRAME, b"BOTFR002": VIEW}
SOURCES = ("", "Sight", "Callout", "Sound", "Tracker")
FIELDS = ("epoch map engine layout terrain tick slot unit reasons bookmark intent task plan focus branch "
          "mode state buttons source step cursor length phase kind src dst place human count a b route_state").split()
VECTORS = "pos velocity goal target takeoff landing human_pos ground_normal obstacle_normal obstacle".split()
CAUSES = ["crossing failed","repeated arrival","no progress","recovery","restart","fall","no route","takeoff alignment"]
INTENTS = "none cover board engage objective pickup plan chase action hold roam coach support".split()
GOALS = ["none","apply pressure","protect home","recover objective","deliver objective","control resources","enable teammates"]
METHODS = "none advance flank guard screen intercept regroup secure search reposition".split()
REVISIONS = ["continuing","start","respawn","objective changed","deadline","route failure",
             "review","interrupted","resumed","team change","progress","score changed"]


def horizons(bits):
    def part(labels, shift):
        i=(bits>>shift)&15
        return labels[i] if i<len(labels) else "unknown"
    return dict(strategy=part(GOALS,0),method=part(METHODS,4),
                revision=part(REVISIONS,8),paused=bool(bits&4096))


def frames(file):
    with file.open("rb") as stream:
        layout=FORMATS.get(stream.read(8))
        if layout is None:
            raise ValueError("Unsupported recorder format")
        while data:=stream.read(layout.size):
            if len(data)!=layout.size:
                print("Ignoring incomplete last frame")
                break
            row = layout.unpack(data)
            f = dict(zip(FIELDS,row))
            if not (0<=f["slot"]<16 and 0<=f["count"]<=13 and 0<=f["length"]<=12):
                raise ValueError("Invalid frame at byte "+str(stream.tell()-layout.size))
            yield f,row


def decode(f,row):
    if f.get("state",0)&0xf0000:
        f["layers"]=horizons(f["state"]>>16)
    for i,name in enumerate(VECTORS):
        f[name]=row[32+i*3:35+i*3]
    f.update(zip("forward left yaw pitch shield threat".split(),row[62:68]))
    f["route"]=row[68:68+f["length"]]
    f["options"]=[row[i:i+4] for i in range(80,80+4*f["count"],4)]
    f["speed_trait"],f["gravity_trait"]=row[132:134]
    if len(row)>134:
        f.update(eye=row[134:137],view_yaw=row[137],view_pitch=row[138],contacts=[])
        if row[-6]>0:
            f["physics"]=row[-6:-2]
            f["approach"]=row[-2:]
        for slot in range(16):
            j=139+6*slot
            age,source=row[j+3:j+5]
            if 0<source<len(SOURCES) and age<=600:
                f["contacts"].append(dict(slot=slot,pos=row[j:j+3],age=age,source=SOURCES[source]))
        f["contacts"].sort(key=lambda c:c["age"])
    return f


def causes(f):
    tags=[name for i,name in enumerate(CAUSES) if f["reasons"]&(1<<i)]
    if f["bookmark"]:
        tags.insert(0,"bookmark "+str(f["bookmark"]))
    return tags


def incidents(file):
    events=[]
    recent={}
    controls={}
    for f,row in frames(file):
        key=(f["epoch"],f["slot"],f["unit"])
        tags=causes(f)
        if not tags and f["state"]&256 and f["tick"]-controls.get(key,-1800)>=1800:
            tags=["landing sample"]
            controls[key]=f["tick"]
        if not tags:
            continue
        signal=(*key,tuple(tags))
        if 0<=f["tick"]-recent.get(signal,-100)<30 and not f["bookmark"]:
            continue
        recent[signal]=f["tick"]
        f["tags"]=tags
        f["distance"]=math.dist(row[32:35],row[50:53]) if f["human"]>=0 else None
        events.append(f)
    return sorted(events,key=lambda f:(f["epoch"],f["tick"],f["slot"]))


def metrics(track):
    result=Counter()
    for a,b in zip(track,track[1:]):
        if b["tick"]!=a["tick"]+1 or b["unit"]!=a["unit"]:
            result["gaps"]+=1
            continue
        d=math.dist(a["pos"],b["pos"])
        result["distance"]+=d
        result["intent_changes"]+=a["intent"]!=b["intent"]
        result["route_changes"]+=a["route"]!=b["route"]
        result["edge_braking_ticks"]+=bool(a["state"]&6144)
        result["forward_hits"]+=bool(a["state"]&32)
        result["objective_ticks"]+=a["intent"]==4
        if a["state"]&1 and not a["state"]&4:
            yaw=a["yaw"]
            dx=a["forward"]*math.cos(yaw)-a["left"]*math.sin(yaw)
            dy=a["forward"]*math.sin(yaw)+a["left"]*math.cos(yaw)
            if math.hypot(dx,dy)>.5 and d>.01:
                advance=dx*(b["pos"][0]-a["pos"][0])+dy*(b["pos"][1]-a["pos"][1])
                result["opposing_motion_ticks"]+=advance<-.005
        if a["state"]&64:
            result["travel_ticks"]+=1
            result["progress"]+=math.dist(a["pos"],a["goal"])-math.dist(b["pos"],a["goal"])
            if d<.01 and math.hypot(a["forward"],a["left"])>.5:
                result["pushing_ticks"]+=1
        b["acceleration"]=[30*(y-x) for x,y in zip(a["velocity"],b["velocity"])]
    return dict(result)


def probe_approaches(file,report,g,cc):
    edges={s[:2]:s for s in g["specials"]}
    requests=[]
    inputs=[]
    legacy=None
    for track in report["tracks"].values():
        for f in track:
            a,b=f["source"],f["step"]
            edge=edges.get((a,b))
            if not edge or b not in g["links"].get(a,()) or not f["phase"] or f["state"]&5!=1:
                continue
            if f["kind"] not in (1,2,3,4) or edge[2]!=f["kind"]:
                continue
            if math.dist(f["takeoff"],edge[3:6])>.02 or math.dist(f["landing"],edge[6:])>.02:
                continue
            if "physics" in f:
                params=f["physics"]
                vx,vy=f["approach"]
            elif "eye" not in f:
                if legacy is None:
                    legacy=physics(file.with_suffix(".log"),g,f["epoch"])
                params=(legacy["gravity"]*f["gravity_trait"],legacy["jump"],legacy["run"]*f["speed_trait"],.22)
                vx,vy=f["velocity"][:2]
            else:
                continue
            dx,dy=(v-u for u,v in zip(edge[3:5],edge[6:8]))
            span=math.hypot(dx,dy)
            if span<.01:
                continue
            for name,x,y in [("Measured",vx,vy),("Stopped",0.,0.),("Aligned run",params[2]*dx/span,params[2]*dy/span)]:
                requests.append((f,name))
                inputs.append(" ".join(map(str,(a,b,*f["pos"],x,y,*params)))+"\n")
    if not inputs:
        raise ValueError("No grounded approach matched the cached link and takeoff geometry")
    with tempfile.TemporaryDirectory() as tmp:
        exe=compile_lab(Path(tmp),cc)
        floor=Path(tmp)/"floor.bin"
        floor.write_bytes(g["surface"])
        run=subprocess.run([exe,floor,"approach"],input=g["stdin"]+"".join(inputs),
                           text=True,capture_output=True,check=True,timeout=30)
    lines=run.stdout.splitlines()
    if len(lines)!=len(requests):
        raise ValueError("Incomplete approach probes")
    for (f,name),line in zip(requests,lines):
        action,*target=line.split()
        f.setdefault("probes",{})[name]=dict(action=action,target=list(map(float,target)))


def extract(file,event,maps,probe_cc=None):
    tracks=defaultdict(list)
    tick=event["tick"]
    for f,row in frames(file):
        if (f["epoch"]!=event["epoch"] or f["layout"]!=event["layout"] or
                not tick-90<=f["tick"]<=tick+60 or f["reasons"]&32):
            continue
        if f["slot"]==event["slot"] and f["unit"]!=event["unit"]:
            continue
        tracks[str(f["slot"])].append(decode(f,row))
    track=tracks[str(event["slot"])]
    if not track:
        raise ValueError("No movement frames for this event")
    report=dict(event=event,tracks=tracks,metrics=metrics(track),intents=INTENTS,nodes={},cases=[])
    layout=f"{event['layout']&0xffffffff:08x}"
    cache=maps/f"map{event['map']}_e{event['engine']}_{layout}.bin"
    if cache.exists():
        g=graph_data(cache)
        if (g["layout"],g["map"],g["engine"])!=(layout,event["map"],event["engine"]):
            raise ValueError("Cache header differs from captured layout")
        report["graph"]=g["graph"]
        ids={i for samples in tracks.values() for sample in samples for i in sample["route"]}
        for f in sorted(track,key=lambda f:abs(f["tick"]-tick)):
            ids.update(f["route"])
            for a,b in [(f["a"],f["b"]),(f["source"],f["step"])]:
                if b in g["links"].get(a,[]) and [a,b] not in report["cases"]:
                    report["cases"].append([a,b])
        report["nodes"]={str(i):g["nodes"][i] for i in ids if i in g["links"]}
        data=g["surface"]
        if len(data)>=40:
            _,magic,ver,x,y,cell,_,_,n,_=struct.unpack_from("<i4si3f4i",data)
            if magic==b"SURF" and ver==1 and 0<n<=32000 and len(data)>=40+24*n:
                cx,cy,cz=min(track,key=lambda f:abs(f["tick"]-tick))["pos"]
                floors=[]
                for i in range(n):
                    a,b,c,d,lo,hi=struct.unpack_from("<4h2f",data,40+i*24)
                    rect=[x+a*cell,y+b*cell,x+(c+1)*cell,y+(d+1)*cell,lo,hi]
                    if rect[0]<=cx+20 and rect[2]>=cx-20 and rect[1]<=cy+20 and rect[3]>=cy-20 and lo<=cz+8 and hi>=cz-8:
                        floors.append(rect)
                report["floors"]=sorted(floors,key=lambda r:r[4])
        if probe_cc:
            probe_approaches(file,report,g,probe_cc)
    elif probe_cc:
        raise ValueError("Approach probes require a matching surveyed map")
    return report


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("file",type=Path)
    choice=p.add_mutually_exclusive_group()
    choice.add_argument("--bookmark",type=int)
    choice.add_argument("--incident",type=int)
    p.add_argument("--slot",type=int)
    p.add_argument("--probe",action="store_true",help="Evaluate fresh approaches with the current crossing planner")
    p.add_argument("--cc",default="clang++")
    p.add_argument("--maps",type=Path,default=DATA/"bot_maps")
    p.add_argument("--out",type=Path,default=Path(tempfile.gettempdir())/"botsim-replay")
    args=p.parse_args()
    events=incidents(args.file)
    matches=[]
    for i,e in enumerate(events,1):
        if args.slot is not None and e["slot"]!=args.slot: continue
        if args.bookmark is not None and e["bookmark"]!=args.bookmark: continue
        if args.incident is not None and i!=args.incident: continue
        matches.append(e)
        print(i,"map",e["map"],"tick",e["tick"],"player",e["slot"],", ".join(e["tags"]))
    if not matches:
        p.error("No matching incident or landing sample")
    event=min(matches,key=lambda e:e["distance"] if e["distance"] is not None else math.inf) if args.bookmark else matches[0]
    report=extract(args.file,event,args.maps,args.cc if args.probe else None)
    if "graph" not in report: print("Matching cache unavailable. Showing recorded coordinates only.")
    blob=json.dumps(report,allow_nan=False)
    args.out.mkdir(parents=True,exist_ok=True)
    (args.out/"incident.json").write_text(blob,encoding="utf8")
    html=(HERE/"recorder.html").read_text(encoding="utf8")
    (args.out/"incident.html").write_text(html.replace("__DATA__",blob),encoding="utf8")
    print("Selected player",event["slot"],report["metrics"],args.out)


if __name__=="__main__":
    main()
