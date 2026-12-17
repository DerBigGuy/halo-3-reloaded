"""Bounded, serial movement policy search. Produces evidence, never changes the game."""
import argparse
from collections import Counter
import hashlib
import json
import math
from pathlib import Path
import tempfile

from director import compare, index, summary
from lab import compile_lab, graph_data
from scenario import save, simulate

CONTROL = {"inset":0, "adaptive":False}
CANDIDATES = ({"inset":.45,"adaptive":False}, {"inset":.48,"adaptive":True},
              {"inset":.60,"adaptive":True})


def apply_policy(config,policy):
    actor=dict(config["agents"][0],predict=False)
    actor.update(policy)
    return dict(config,agents=[actor,*config["agents"][1:]])


def cases(base,track,held_out=False):
    # Find the actual first gap launch. Perturb perpendicular to that link,
    # not a fixed map axis. Use different phases and magnitudes for validation.
    launch=next((f for f in track if f["kind"]==4 and f["action"]=="jump"),None)
    if launch is None:
        raise ValueError("Need an active gap launch in slot 0")
    dx,dy=(v-u for u,v in zip(launch["takeoff"][:2],launch["landing"][:2]))
    length=math.hypot(dx,dy)
    if length<.01: raise ValueError("Degenerate launch")
    start=launch["tick"]
    end=next((f["tick"] for f in track if f["tick"]>start and f["state"]&1),track[-1]["tick"])
    if end-start<10: raise ValueError("Too little uninterrupted flight")
    phases=(.28,.64,.88) if held_out else (.12,.48)
    strength=1.8 if held_out else 2.
    for phase in phases:
        t=start+round((end-start)*phase)
        for side in (-1,1):
            impulse=[-dy*side*strength/length,dx*side*strength/length,0]
            event=dict(slot=0,tick=t,impulse=impulse)
            yield f"push {side:+} at {t}",dict(base,events=[*base.get("events",[]),event])
    if held_out:
        for height in (0.,1.):
            yield f"floor {height:g}",dict(base,floor_fraction=height)
        for factor in (.8,1.2):
            ground,air=base.get("acceleration",[14,3])
            yield f"air x{factor:g}",dict(base,acceleration=[ground,air*factor])
    else:
        yield "ordinary",base


def grade(before,after):
    fixes=losses=delay=0
    if len(before)!=len(after): raise ValueError("Different actor counts")
    for a,b in zip(before,after):
        old=a["outcome"]=="arrived"
        new=b["outcome"]=="arrived"
        fixes+=int(new and not old and not b.get("ended_before_push"))
        losses+=int(old and not new)
        if old and new:
            delay+=max(0,b["ticks"]-a["ticks"])
        if b.get("reason")=="fell below" and a.get("reason")!="fell below" and not old:
            losses+=1
    return dict(fixes=fixes,losses=losses,delay=delay)


def eligible(score):
    return score["fixes"]>0 and score["losses"]==0 and score["delay"]<=3


def trial(exe,g,config,policy):
    try:
        return simulate(exe,g,apply_policy(config,policy))["results"]
    except ValueError as err:
        events=config.get("events",[])
        if str(err)!="Event after simulation ended" or len(events)!=1 or "impulse" not in events[0]:
            raise
        results=simulate(exe,g,apply_policy(dict(config,events=[]),policy))["results"]
        for result in results:
            result["ended_before_push"]=True
        return results


def screen(exe,g,train,policies):
    rows=[]
    for label,config in train:
        old=trial(exe,g,config,CONTROL)
        rows.append(dict(label=label,before=old,after=[]))
        for policy in policies:
            rows[-1]["after"].append(trial(exe,g,config,policy))
    scores=[]
    for i,policy in enumerate(policies):
        totals=Counter()
        for row in rows:
            totals.update(grade(row["before"],row["after"][i]))
        scores.append(dict(policy=policy,**totals))
    good=[i for i,s in enumerate(scores) if eligible(s)]
    winner=max(good,key=lambda i:(scores[i]["fixes"],-scores[i]["delay"],-i),default=None)
    return winner,rows,scores


def train(exe,g,base,out,policies=CANDIDATES):
    if base.get("events") or base["agents"][0].get("inputs"):
        raise ValueError("Start with an unscripted approach")
    base=dict(base,graph=base.get("graph",g["graph"]),
              surface=base.get("surface",hashlib.sha256(g["surface"]).hexdigest()))
    original=simulate(exe,g,apply_policy(base,CONTROL))
    discovery=list(cases(base,original["tracks"]["0"]))
    validation=list(cases(base,original["tracks"]["0"],True))
    del original
    selected,rows,scores=screen(exe,g,discovery,policies)
    # Never select a runner-up based on what happens during validation.
    checks=[]
    total=Counter()
    if selected is not None:
        policy=policies[selected]
        for label,config in validation:
            old=trial(exe,g,config,CONTROL)
            new=trial(exe,g,config,policy)
            checks.append(dict(label=label,before=old,after=new))
            total.update(grade(old,new))
    accepted=selected is not None and eligible(total)
    decision=dict(status="passed offline" if accepted else "rejected",selected=selected,
                  candidates=scores,validation=total,discovery=rows,checks=checks)
    out.mkdir(parents=True,exist_ok=True)
    # Reproduce a saved improvement and a regression in fresh controllers.
    evidence=[]
    shown=set()
    def pair(label,config,i,old,new):
        score=grade(old,new)
        kind="regression" if score["losses"] else "rescue" if score["fixes"] else None
        if not kind or kind in shown: return
        shown.add(kind)
        control=simulate(exe,g,apply_policy(config,CONTROL))
        if control["results"]!=old: raise RuntimeError("Control changed")
        baseline={k:[f["pos"] for f in v] for k,v in control["tracks"].items()}
        reference=summary(control)
        save(control,out/(kind+"-control"))
        del control
        early=new[0].get("ended_before_push")
        change=simulate(exe,g,apply_policy(dict(config,events=[]) if early else config,policies[i]))
        if early:
            for result in change["results"]:
                result["ended_before_push"]=True
        if change["results"]!=new: raise RuntimeError("Candidate changed")
        change["baseline"]=baseline
        save(change,out/(kind+"-trial"))
        for suffix,res in (("control",old),("trial",new)):
            evidence.append(dict(name=f"{kind} / {label} / {suffix} / policy {i}",
                                 path=kind+"-"+suffix,results=res,first=None,separation=0))
        # Ignore policy settings when locating the first behavioural difference.
        for frames in change["tracks"].values():
            for frame in frames:
                frame.pop("predict",None)
                frame.pop("inset",None)
                frame.pop("adaptive",None)
        evidence[-1]["first"],evidence[-1]["separation"]=compare(reference,summary(change),0)
    if selected is not None:
        for row,(_,cfg) in zip(checks,validation):
            pair(row["label"],cfg,selected,row["before"],row["after"])
    for i in sorted(range(len(scores)),key=lambda i:i!=selected):
        for row,(_,cfg) in zip(rows,discovery):
            pair(row["label"],cfg,i,row["before"],row["after"][i])
    index(evidence,out)
    decision["config"]=base
    decision["replays"]=sorted(shown)
    decision["policy"]=policies[selected] if accepted else None
    (out/"decision.json").write_text(json.dumps(decision,indent=2,allow_nan=False),encoding="utf8")
    return decision


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for key in ("map","scenario","out"): p.add_argument("--"+key,type=Path,required=True)
    p.add_argument("--cc",default="clang++")
    p.add_argument("--lock",type=Path,help="Use the winning policy from a saved decision.json")
    args=p.parse_args()
    policies=CANDIDATES
    if args.lock:
        policy=json.loads(args.lock.read_text(encoding="utf-8-sig")).get("policy")
        if policy not in CANDIDATES:
            p.error("No accepted steering policy from this trainer in the supplied decision")
        policies=(policy,)
    base=json.loads(args.scenario.read_text(encoding="utf-8-sig"))
    with tempfile.TemporaryDirectory() as tmp:
        result=train(compile_lab(Path(tmp),args.cc),graph_data(args.map),base,args.out,policies)
    for i,score in enumerate(result["candidates"]): print(i,score)
    print(result["status"],"selected",result["selected"],"validation",dict(result["validation"]))


if __name__=="__main__": main()
