"""Serial, cross-map gap training with a distinct validation crossing per map."""
import argparse
from collections import Counter
import hashlib
import json
import math
from pathlib import Path
import struct
import tempfile

from mapinfo import MAPS
from scenario import Survey, simulate
from train_movement import (CONTROL, cases, compile_lab, eligible,
                            grade, graph_data, screen, trial, train)

LOCKED = {"inset":.60,"adaptive":True}


PREDICT = {"predict":True,"inset":0,"adaptive":False}
CANDIDATES = (LOCKED,PREDICT,dict(LOCKED,predict=True))


def inventory(folder):
    maps={}
    skipped={}
    for path in sorted(folder.glob("map*.bin")):
        try:
            g=graph_data(path)
            Survey(g)
        except (ValueError,struct.error) as err:
            skipped[path.name]=str(err)
            continue
        # Prefer the most recent builder, then the richest connected gap survey.
        count=sum(k==4 and b in g["links"].get(a,[]) for a,b,k,*_ in g["specials"])
        value=(g["builder"],count,path)
        mid=g["map"]
        if count and (mid not in maps or value>maps[mid]):
            maps[mid]=value
    return {m:v[-1] for m,v in sorted(maps.items())},skipped


def routes(g):
    edges={s[:2]:s for s in reversed(g["specials"])}
    gaps=[s for (a,b),s in edges.items() if s[2]==4 and b in g["links"].get(a,[])]
    # Long gaps first. Withhold the reverse link and nearby landing sites.
    return sorted(gaps,key=lambda s:(-math.dist(s[3:5],s[6:8]),s[:2]))


def pick(exe,g,previous,notes,exclude=()):
    world=Survey(g)
    for s in routes(g):
        if s[:2] in exclude: continue
        if previous and (set(s[:2]) & set(previous[:2]) or
                         math.dist(s[6:],previous[6:])<2):
            continue
        x,y,z=s[3:6]
        # Both extremes must allow the same grounded start.
        supported=True
        for fraction in (0,.5,1):
            world.height=fraction
            if world.support(x,y,z+.45,z-.45)[0] is None:
                supported=False
        if not supported:
            notes["unsupported"]+=1
            continue
        config=dict(agents=[dict(route=list(s[:2]))])
        frames=simulate(exe,g,config)["tracks"]["0"]
        try:
            suite=list(cases(config,frames,previous is not None))
        except ValueError as err:
            notes[str(err)]+=1
            continue
        if previous:
            suite.append(("ordinary",config))
        return s,suite
    raise ValueError("No eligible independent gap launch")


def evaluate(exe,g):
    notes=Counter()
    first,train=pick(exe,g,None,notes)
    reserve,_=pick(exe,g,first,notes)
    second,test=pick(exe,g,first,notes,[reserve[:2],reserve[1::-1]])
    winner,rows,scores=screen(exe,g,train,CANDIDATES)
    best=CANDIDATES[winner] if winner is not None else None
    checks=[]
    totals=Counter()
    local=Counter()
    for label,cfg in test:
        old=trial(exe,g,cfg,CONTROL)
        new=trial(exe,g,cfg,PREDICT)
        chosen=new if best==PREDICT else trial(exe,g,cfg,best) if best else old
        totals.update(grade(old,new))
        local.update(grade(old,chosen))
        checks.append(dict(label=label,config=cfg,before=old,locked=new,local=chosen))
    return dict(graph=g["graph"],surface=hashlib.sha256(g["surface"]).hexdigest(),
                training=first[:2],validation=second[:2],excluded=notes,
                discovery=rows,scores=scores,candidate=best,checks=checks,
                locked=totals,local=local,accepted=best if best and eligible(local) else None)


def validate_edges(exe,folder,out,results):
    profiles=[]
    for mid,row in results.items():
        if not row["candidate"]:
            continue
        g=graph_data(folder/row["cache"])
        if (g["graph"]!=row["graph"] or
                hashlib.sha256(g["surface"]).hexdigest()!=row["surface"]):
            raise ValueError("Survey changed since screening")
        cfg=dict(agents=[dict(route=list(row["training"]))])
        result=train(exe,g,cfg,out/str(mid),(row["candidate"],))
        if result["discovery"] and any(
            a["before"]!=b["before"] or a["after"][0]!=b["after"][CANDIDATES.index(row["candidate"])]
            for a,b in zip(result["discovery"],row["discovery"])):
            raise RuntimeError("Screening outcomes changed")
        print(row["name"],result["status"],dict(result["validation"]),flush=True)
        if result["policy"]:
            profiles.append(dict(map=int(mid),graph=row["graph"],surface=row["surface"],
                                 route=row["training"],policy=result["policy"],
                                 validation=result["validation"]))
    export(out,results,profiles)


def export(out,results,profiles):
    accepted={p["map"]:p for p in profiles}
    lines=["Map,Survey,Training edge,Transfer edge,Timed rescues,Timed losses,Edge policy,Edge rescues"]
    for mid,r in results.items():
        profile=accepted.get(int(mid))
        status="accepted" if profile else "rejected" if r["candidate"] else "no qualifying candidate"
        lines.append(",".join([r["name"],r["cache"],"->".join(map(str,r["training"])),
            "->".join(map(str,r["validation"])),str(r["locked"]["fixes"]),str(r["locked"]["losses"]),
            status,str(profile["validation"]["fixes"]) if profile else ""]))
    (out/"summary.csv").write_text("\n".join(lines)+"\n")
    (out/"profiles.json").write_text(json.dumps(profiles,indent=2))


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--maps",type=Path,required=True)
    p.add_argument("--out",type=Path,required=True)
    p.add_argument("--cc",default="clang++")
    args=p.parse_args()
    maps,skipped=inventory(args.maps)
    args.out.mkdir(parents=True,exist_ok=True)
    results={}
    failures={m:"No supported survey" for m in MAPS if m not in maps}
    with tempfile.TemporaryDirectory() as tmp:
        exe=compile_lab(Path(tmp),args.cc)
        for mid,path in maps.items():
            try:
                row=evaluate(exe,graph_data(path))
            except ValueError as err:
                failures[mid]=str(err)
                print(mid,err,flush=True)
                continue
            row.update(cache=path.name,name=MAPS.get(mid,str(mid)))
            results[mid]=row
            (args.out/f"{mid}.json").write_text(json.dumps(row,indent=2,allow_nan=False))
            print(mid,row["name"],row["training"],row["validation"],dict(row["locked"]),flush=True)
        if results:
            validate_edges(exe,args.maps,args.out,results)
    report=dict(policy=PREDICT,skipped=skipped,failures=failures,maps=results)
    (args.out/"atlas.json").write_text(json.dumps(report,indent=2,allow_nan=False))
    if failures or not results:
        raise SystemExit("Incomplete coverage")


if __name__=="__main__":
    main()
