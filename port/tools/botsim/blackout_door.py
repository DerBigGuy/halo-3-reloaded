"""Blackout centre deck to doorway. Compare graph choices with the same movement code."""
import argparse
import hashlib
import json
import math
from pathlib import Path
from statistics import median
import struct
import tempfile

from lab import compile_lab, graph_data, search
from learn_gaps import installed, nearest, samples, survey_key
from playrec import S_GROUND, S_VEHICLE
from scenario import simulate, save

KEY=0xbc2a945c86a9c612
SOURCES=[0,48,76,117,43,19,35,47,174,5,199]
# Coarse rail and post extents from the survey. These are scenario obstacles,
# never inputs to the game or to the choice of jump endpoints.
BOXES=[dict(bounds=b) for b in [
    [-4.36,2.66,-8.43,-2.76,3.06,-7.95],[-2.76,2.26,-8.43,-2.36,2.66,-7.44],
    [-.76,2.26,-8.43,-.36,2.66,-7.44],[-.76,2.66,-8.43,.84,3.06,-7.95],
    [-2.76,4.66,-8.05,-2.36,5.06,-7.18],[-.76,4.66,-8.05,-.36,5.46,-7.18]]]


def measurements(g,paths):
    _,_,_,x,y,c,_,_,n,_=struct.unpack_from("<i4si3f4i",g["surface"])
    rects={}
    for i in [413,526,586]:
        a,b,r,l,lo,hi,_,_,_=struct.unpack_from("<4h2fihh",g["surface"],40+i*24)
        rects[i]=x+a*c,y+b*c,x+(r+1)*c,y+(l+1)*c,lo,hi
    obs={i:[] for i in rects}
    for p in paths:
        for match,_,state,_,(sx,sy,sz),v in samples(p):
            if match[0]==g["map"] and state&S_GROUND and not state&S_VEHICLE and abs(v[2])<.12:
                for i,(a,b,r,l,lo,hi) in rects.items():
                    if a<=sx<r and b<=sy<l and lo-.05<sz<hi+.05:
                        obs[i].append(sz)
    if any(len(z)<20 for z in obs.values()):
        raise ValueError("Insufficient grounded samples for deck heights")
    return [[i,min(rects[i][5],max(rects[i][4],median(z)))] for i,z in obs.items()], [len(z) for z in obs.values()]


def captured(path,start,end):
    from recorder import frames,decode
    # One settled start per approach, independent of crossing outcome.
    last={}
    for fmt,row in frames(path):
        f=decode(fmt,row)
        t,p=f["tick"],f["slot"]
        if not (start<=t<end and f["map"]==520 and f["terrain"]==0x72e565f8 and
                f["state"]&1 and not f["state"]&4 and abs(f["velocity"][2])<.35):
            continue
        x,y,z=f["pos"]
        if not (-5<x<2 and -2.5<y<2.66 and -8.52<z<-8.16 and
                math.dist(f["goal"],(-1.55,10.25,-7.97))<2.5):
            continue
        prior=last.get((p,f["unit"]),-100)
        last[p,f["unit"]]=t
        if t>prior+45:
            yield t,p,f["pos"],[*f["velocity"][:2],0]


def compare(exe,path,recordings,out,frames=None,start=0,end=2**31):
    g=graph_data(path)
    if g["map"]!=520 or survey_key(path,g)!=KEY:
        raise ValueError("This scenario needs the original Blackout floor and waypoints")
    surface=hashlib.sha256(g["surface"]).hexdigest()
    starts=[(n,g["nodes"][n],[0,0,0],None,None) for n in SOURCES]
    if frames:
        starts.extend((nearest(g,pos),pos,v,t,p) for t,p,pos,v in sorted(captured(frames,start,end)))
        if len(starts)==len(SOURCES):
            raise ValueError("No eligible recorded approaches")
    queries=[(n,88,-1,-1,0,1.23,2.82,0) for n,*_ in starts]
    base=search(exe,g,queries)
    mismatch,negative=installed(exe,g,path,queries,check_key=KEY^1)
    if g["links"]!=mismatch["links"] or base!=negative:
        raise RuntimeError("A different survey picked up the learned routes")
    enhanced,routes=installed(exe,g,path,queries)
    if 122 not in enhanced["links"][76] or 76 not in enhanced["links"][122]:
        raise RuntimeError("Missing demonstrated crossing")
    measured,counts=measurements(g,sorted(recordings.glob("m520_*.rec")))
    report=dict(graph=g["graph"],surface=surface,heights=measured,samples=counts,runs=[])
    out.mkdir(parents=True,exist_ok=True)
    failures=[]
    conditions=[("midpoint",.5,[]),("lower",0.,[]),("measured",.5,measured)]
    if frames:
        conditions.append(("captured",.5,measured))
    for label,height,ms in conditions:
        wins=[0,0]
        total=0
        for (n,pos,velocity,tick,slot),original,learned in zip(starts,base,routes,strict=True):
            if (tick is not None)!=(label=="captured"):
                continue
            total+=1
            control=None
            for j,(graph,route) in enumerate([(g,original),(enhanced,learned)]):
                # Explicit identical spawn even when the first edge is special.
                actor=dict(route=route,position=pos,velocity=velocity)
                config=dict(agents=[actor],ticks=300,floor_fraction=height,boxes=BOXES,
                            graph=g["graph"],surface=surface,measured_floors=ms,demonstrated=bool(j))
                trial=simulate(exe,graph,config)
                result=trial["results"][0]
                track=trial["tracks"]["0"]
                jumps=[f["pos"] for f in track if f["action"]=="jump"]
                report["runs"].append(dict(floor=label,start=n,slot=slot,tick=tick,position=pos,velocity=velocity,
                                           demonstrated=bool(j),jumps=jumps,**result))
                arrived=result["outcome"]=="arrived"
                wins[j]+=int(arrived)
                if j and label in ("measured","lower"):
                    if (not arrived or (76,122) not in zip(route,route[1:]) or
                            not any(-2.36<x<-.76 and 1.95<y<2.68 for x,y,z in jumps)):
                        failures.append((label,n))
                if (label=="measured" and n==0) or (label=="captured" and total==1):
                    if j:
                        trial["baseline"]={"0":control}
                    else:
                        control=[f["pos"] for f in track]
                    folder=out/"capture" if label=="captured" else out
                    save(trial,folder/("after" if j else "before"))
        print(label, "original",wins[0], "learned",wins[1], "of",total)
    (out/"results.json").write_text(json.dumps(report,indent=2,allow_nan=False),encoding="utf8")
    if failures:
        raise RuntimeError(f"Doorway approach regressed for {failures}")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--map",type=Path,required=True)
    parser.add_argument("--recordings",type=Path,required=True)
    parser.add_argument("--out",type=Path,required=True)
    parser.add_argument("--frames",type=Path)
    parser.add_argument("--ticks",nargs=2,type=int,default=(0,2**31))
    args=parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        compare(compile_lab(Path(tmp),"clang++"),args.map,args.recordings,args.out,args.frames,*args.ticks)
