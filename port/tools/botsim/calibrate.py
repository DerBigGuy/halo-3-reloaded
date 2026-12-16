"""Estimate vertical acceleration from local, uninterrupted airborne movement."""
from collections import Counter, defaultdict
import argparse
import json
import math
from pathlib import Path
from statistics import median

from recorder import frames, decode


def fit(points):
    # Least squares on a centred time axis. The quadratic term is orthogonal
    # to the linear term, so no numerical solver or external library is needed.
    if len(points)<12:
        return None
    t=[(i-(len(points)-1)/2)/30 for i in range(len(points))]
    mean2=sum(x*x for x in t)/len(t)
    q=[x*x-mean2 for x in t]
    z=[p[2] for p in points]
    avg=sum(z)/len(z)
    slope=sum(x*y for x,y in zip(t,z))/sum(x*x for x in t)
    curve=sum(x*y for x,y in zip(q,z))/sum(x*x for x in q)
    residual=max(abs(y-avg-slope*x-curve*u) for x,u,y in zip(t,q,z))
    # Reject flat sections, very short falls and arcs interrupted by a collision.
    if not (.25<-2*curve<60 and residual<.035 and max(z)-min(z)>.12):
        return None
    return -2*curve


def estimate(samples):
    active={}
    last_ground={}
    by_map=defaultdict(list)
    counts=Counter()
    for f in samples:
        slot=f["slot"]
        ident=(f.get("file"),f["epoch"],f["unit"],f["map"],f["layout"],f["gravity_trait"])
        launched=last_ground.get(slot)==(ident,f["tick"]-1)
        if f["state"]&1 and not f["state"]&4:
            last_ground[slot]=(ident,f["tick"])
        if slot in active:
            key,last,points=active[slot]
            if (key!=ident or last+1!=f["tick"] or f["state"]&(4|32) or f["reasons"]&32
                    or not all(map(math.isfinite,f["pos"])) or math.dist(points[-1],f["pos"])>.65):
                counts["interrupted"]+=1
                del active[slot]
                continue
            elif f["state"]&1:
                g=fit(points)
                if g is not None:
                    by_map[f["map"]].append(g)
                    counts["accepted"]+=1
                else:
                    counts["poor_fit"]+=1
                del active[slot]
            else:
                if len(points)>=120:
                    counts["too_long"]+=1
                    del active[slot]
                else:
                    points.append(f["pos"])
                    active[slot]=(key,f["tick"],points)
        if (launched and slot not in active and f["phase"] in (2,3) and f["kind"] in (1,2,3,4)
                and not f["state"]&(1|4|32) and not f["reasons"]&32
                and f["gravity_trait"]==1 and all(map(math.isfinite,f["pos"]))):
            active[slot]=(ident,f["tick"],[f["pos"]])
    counts["incomplete_end"]+=len(active)
    return dict(counts=counts,gravity_by_map=dict(by_map))


def candidate(report,target,reference):
    # Hold out the entire requested map. Only try calibration when multiple
    # independent layouts agree with each other and the logged physics.
    estimates=[]
    for mid,values in report["gravity_by_map"].items():
        if int(mid)==target or len(values)<5:
            continue
        g=median(values)
        if (abs(g-reference)<=reference*.2 and
                median(abs(v-g) for v in values)<=reference*.05):
            estimates.append(g)
    if len(estimates)<2 or max(estimates)-min(estimates)>reference*.1:
        raise ValueError("Need five clean arcs each on two consistent non-target maps")
    return median(estimates)


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("captures",nargs="+",type=Path)
    p.add_argument("--out",type=Path,required=True)
    args=p.parse_args()
    if len({file.resolve() for file in args.captures})!=len(args.captures):
        p.error("Duplicate capture")
    if args.out.resolve() in {file.resolve() for file in args.captures}:
        p.error("Output must be separate from the captures")
    result=estimate(dict(decode(f,row),file=file) for file in args.captures for f,row in frames(file))
    args.out.parent.mkdir(parents=True,exist_ok=True)
    args.out.write_text(json.dumps(result,indent=2),encoding="utf8")
    print(result["counts"])
    for mid,values in result["gravity_by_map"].items():
        print("Map",mid,len(values),"arcs, median gravity",round(median(values),4))


if __name__=="__main__":
    main()
