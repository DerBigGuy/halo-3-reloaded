"""Exhaustive serial crossing experiments on all compatible cached surveys."""
import argparse
import csv
import hashlib
import json
import struct
import subprocess
import tempfile
from collections import Counter
from pathlib import Path

from lab import compile_lab,graph_data
from mapinfo import MAPS
from scenario import Survey

TESTS=["rest","left","right","light","heavy","weak air","strong air","slow","fast","occupied"]
MODES={1:dict(inset=.6,adaptive=True),2:dict(predict=True),3:dict(predict=True,inset=.6,adaptive=True)}


def score(old,new):
    if len(old)!=len(new) or not old or min(old+new)<-8 or -1 in old+new:
        return None
    if any((x>0 and y<=0) or (y==-3 and x!=-3) for x,y in zip(old,new)):
        return None
    delay=sum(max(0,y-x) for x,y in zip(old,new) if x>0)
    fixes=sum(x<=0<y for x,y in zip(old,new))
    return (fixes,-delay) if fixes and delay<=3 else None


def choose(kind,values):
    if not kind:
        return None
    old=values[:10]
    candidates=[]
    for i,mode in enumerate([1,2,3] if kind==4 else [2],1):
        new=values[i*10:i*10+10]
        result=score(old[:3],new[:3])
        if result:
            candidates.append((result,-mode,new))
    if candidates:
        _,mode,new=max(candidates)
        checked=score(old[3:],new[3:])
        if checked:
            return dict(policy=MODES[-mode],rescues=checked[0],delay=-checked[1])


def run(exe,g,out):
    edges={s[:2]:s[2] for s in reversed(g["specials"])}
    links=[(a,b) for a,adj in g["links"].items() for b in sorted(set(adj))]
    floor=exe.parent/"floor.bin"
    floor.write_bytes(g["surface"])
    data=g["stdin"]+"".join(f"{a} {b}\n" for a,b in links)
    raw=subprocess.check_output([exe,floor,"sweep"],input=data,text=True).splitlines()
    if len(raw)!=len(links):
        raise RuntimeError("Incomplete controller output")
    totals=Counter()
    profiles=[]
    identity=dict(map=g["map"],graph=g["graph"],surface=hashlib.sha256(g["surface"]).hexdigest())
    with out.open("w",newline="") as file:
        writer=csv.writer(file)
        for pair,line in zip(links,raw):
            a,b,k,*v,origin=map(int,line.split())
            if (a,b)!=pair or k!=edges.get(pair,0) or len(v)!=(40 if k==4 else 20 if k else 3) or min(v)<-9:
                raise RuntimeError(f"Invalid controller row {pair}")
            writer.writerow([a,b,k,origin,*v])
            family="physical" if k else "walk"
            totals[family]+=1
            if v[0] in (-1,-9):
                totals[family+"_unsupported"]+=1
                continue
            totals["trials"]+=len(v)
            if origin:
                totals[family+("_nearby" if origin==1 else "_airborne")]+=1
                totals[family+"_recovered"]+=int(v[0]>0)
                continue
            totals[family+"_arrived"]+=int(v[0]>0)
            totals[family+"_robust"]+=int(min(v[:10])>0)
            selected=choose(k,v)
            if selected:
                profiles.append(dict(identity,route=[a,b],**selected))
                totals["profiles"]+=1
                totals["rescues"]+=selected["rescues"]
    return totals,profiles


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--maps",type=Path,required=True)
    p.add_argument("--out",type=Path,required=True)
    p.add_argument("--cc",default="clang++")
    args=p.parse_args()
    args.out.mkdir(parents=True,exist_ok=True)
    seen={}
    skipped={}
    counts={}
    total=Counter()
    profiles=[]
    with tempfile.TemporaryDirectory() as tmp:
        exe=compile_lab(Path(tmp),args.cc,True)
        for path in sorted(args.maps.glob("map*.bin")):
            try:
                g=graph_data(path)
                Survey(g)
            except (ValueError,struct.error) as err:
                skipped[path.name]=str(err)
                continue
            key=(g["map"],g["graph"],hashlib.sha256(g["surface"]).hexdigest())
            if key in seen:
                skipped[path.name]="duplicate of "+seen[key]
                continue
            seen[key]=path.name
            stats,passed=run(exe,g,args.out/(path.stem+".csv"))
            counts.setdefault(g["map"],Counter()).update(stats)
            total.update(stats)
            profiles.extend(passed)
            print(path.stem,stats["physical"],stats["profiles"],flush=True)
    report=dict(tests=TESTS,totals=total,maps=counts,skipped=skipped,
                surveys=[dict(map=m,graph=h,surface=s,cache=f) for (m,h,s),f in seen.items()])
    (args.out/"coverage.json").write_text(json.dumps(report,indent=2))
    (args.out/"profiles.json").write_text(json.dumps(profiles,indent=2))
    with (args.out/"summary.csv").open("w",newline="") as file:
        writer=csv.writer(file)
        writer.writerow(["map",*sorted(total)])
        for m,c in sorted(counts.items()):
            writer.writerow([MAPS.get(m,m),*[c[k] for k in sorted(total)]])
    print(total)
    if set(MAPS)-counts.keys():
        raise SystemExit("Missing maps")


if __name__=="__main__":
    main()
