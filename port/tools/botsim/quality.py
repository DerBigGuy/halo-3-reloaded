"""Audit a flight model against complete attempts, including failures."""
import argparse
from collections import Counter, defaultdict
import csv
import hashlib
import json
import math
from pathlib import Path
import re
import struct
from statistics import median
import tempfile

from lab import DATA, compile_lab, flights, graph_data, physics
from travel import EVENT


def attempts(lines, match):
    """Assign exactly one outcome or exclusion to each start in one match."""
    index = 0
    active = False
    pending = {}
    counts = Counter()
    samples = []
    header = None
    last = {}
    for line in lines:
        if "botsim MS " in line:
            index += 1
            if index>match:
                break
            active = index==match
            if active:
                header = dict(re.findall(r"(\w+)=(\w+)",line))
            continue
        if not active:
            continue
        if "botsim SF " in line or "botsim B waypoints=" in line:
            header.update(dict(re.findall(r"(\w+)=(\w+)",line)))
        m = EVENT.search(line)
        if not m:
            continue
        t,p,k,a,b = m.groups()
        t,p,a,b = map(int,(t,p,a,b))
        if not 0<=p<16:
            counts["invalid_player"] += 1
            continue
        if t<last.get(p,t) or k in ("spawn","death"):
            if pending.pop(p,None):
                counts["interrupted"] += 1
        last[p] = t
        if k=="crossstart":
            if p in pending:
                counts["superseded"] += 1
            counts["starts"] += 1
            pending[p]=dict(player=p,tick=t,source=a,target=b,floor=None)
        elif k=="crossfloor" and p in pending and pending[p]["tick"]==t:
            pending[p]["floor"]=b
        elif k in ("crossland","crossfail"):
            row=pending.pop(p,None)
            if not row:
                counts["orphan_outcome"]+=1
                continue
            dt=t-row["tick"]
            if k=="crossland" and dt!=b:
                counts["bad_duration"]+=1
            elif dt<=1:
                counts["immediate"]+=1
            else:
                samples.append(dict(row,elapsed=dt,kind=a,recorded="land" if k=="crossland" else "fail",
                                    reason=b if k=="crossfail" else None))
    if header is None:
        raise ValueError("Match number not found")
    counts["unfinished"]=len(pending)
    return header,counts,samples


def metrics(rows):
    # Score only decisive predictions. Unknown cases stay in the coverage accounting.
    by_link=defaultdict(list)
    signed=[]
    for row in rows:
        by_link[row["source"],row["target"]].append(row)
    mixed=single=0
    for group in by_link.values():
        mixed+=len({r["recorded"] for r in group})>1
        timed=[r["predicted_ticks"]-r["elapsed"] for r in group
               if r["recorded"]=="land" and r["predicted"]=="advanced"]
        if timed:
            signed.append(median(timed))
            single+=len(timed)==1
    errors=sorted(map(abs,signed))
    n=len(rows)
    tp=sum(r["recorded"]=="land" and r["predicted"]=="advanced" for r in rows)
    fp=sum(r["recorded"]=="fail" and r["predicted"]=="advanced" for r in rows)
    fn=sum(r["recorded"]=="land" and r["predicted"]!="advanced" for r in rows)
    tn=n-tp-fp-fn
    def ratio(x,y):
        return round(x/y,4) if y else None
    return dict(scored=n,links=len(by_link),mixed_links=mixed,advance_land=tp,advance_fail=fp,
                nonadvance_land=fn,nonadvance_fail=tn,agreement=ratio(tp+tn,n),
                majority_reference=ratio(max(tp+fn,tn+fp),n),
                advance_precision=ratio(tp,tp+fp),failure_recall=ratio(tn,tn+fp),
                timed_links=len(errors),single_timing_links=single,
                median_abs_ticks=median(errors) if errors else None,
                p90_abs_ticks=errors[math.ceil(.9*len(errors))-1] if errors else None,
                median_signed_ticks=median(signed) if signed else None)


def score(samples,counts,g,trials):
    kinds={s[:2]:s[2] for s in reversed(g["specials"])}
    rows=[]
    excluded=Counter()
    for row in samples:
        a,b=row["source"],row["target"]
        probe=trials.get(f"{a}-{b}",{}).get("nominal")
        if b not in g["links"].get(a,[]) or kinds.get((a,b)) not in (1,2,3,4):
            why="outside_graph_or_unsupported"
        elif kinds[a,b]!=row["kind"]:
            why="kind_mismatch"
        elif not probe:
            why="not_probed"
        elif probe["status"] in ("slope","unmodelled","unsurveyed"):
            why=probe["status"]
        elif row["floor"]!=probe["target"] or probe["target"]<0:
            why="floor_mismatch_or_missing"
        elif probe["status"] not in ("advanced","missed","timeout","aborted"):
            why="ambiguous_"+probe["status"]
        else:
            rows.append(dict(row,predicted=probe["status"],predicted_ticks=probe["tick"]))
            continue
        excluded[why]+=1
    for key in ("immediate","interrupted","unfinished","superseded","bad_duration"):
        if counts[key]:
            excluded[key]=counts[key]
    if sum(excluded.values())+len(rows)!=counts["starts"]:
        raise ValueError("Unbalanced attempt accounting")
    stats=metrics(rows)
    warnings=[]
    if not rows:
        warnings.append("No scorable attempts")
    elif stats["agreement"]<=stats["majority_reference"]:
        warnings.append("Agreement does not beat the in-sample majority reference")
    if not stats["timed_links"]:
        warnings.append("No comparable arrival times")
    if len(rows)<counts["starts"]/2:
        warnings.append("Fewer than half of starts scored")
    if not (stats["advance_land"]+stats["nonadvance_land"]) or stats["failure_recall"] is None:
        warnings.append("Missing a recorded outcome class")
    if counts["orphan_outcome"] or counts["invalid_player"] or counts["bad_duration"]:
        warnings.append("Event stream has unmatched outcomes, invalid players or invalid durations")
    return dict(starts=counts["starts"],excluded=dict(excluded),orphans=counts["orphan_outcome"],
                invalid_player_events=counts["invalid_player"],metrics=stats,warnings=warnings),rows


def audit(log,match,cache,saved=None):
    with log.open(encoding="utf8",errors="replace") as stream:
        header,counts,samples=attempts(stream,match)
    g=graph_data(cache)
    dims=struct.unpack_from("<4i",g["surface"],24) if len(g["surface"])>=40 else ()
    if any(str(v)!=header.get(k) for k,v in [("map",g["map"]),("engine",g["engine"]),
            ("waypoints",len(g["nodes"]))]) or not dims or any(
            header.get(k)!=str(v) for k,v in zip(("w","h","rects","portals"),dims)):
        raise ValueError("Log and cache disagree or lack geometry metadata")
    params=physics(log,g,match)
    signature=dict(graph=g["graph"],layout=g["layout"],surface=hashlib.sha256(g["surface"]).hexdigest(),
                   physics=params,map=g["map"],engine=g["engine"])
    if saved:
        report=json.loads(saved.read_text(encoding="utf8"))
        if any(report["config"].get(k)!=v for k,v in signature.items()):
            raise ValueError("Cached predictions use a different map, graph, surface or physics")
        trials=report["flights"]
    else:
        edges=sorted({(r["source"],r["target"]) for r in samples
                      if r["target"] in g["links"].get(r["source"],[])})
        with tempfile.TemporaryDirectory() as d:
            exe=compile_lab(Path(d),"clang++")
            trials=flights(exe,g,[dict(path=edge) for edge in edges],params)
    result,rows=score(samples,counts,g,trials)
    result.update(config=signature,match=match,terrain=header.get("terrain"),log=log.name,
                  mode="saved subset" if saved else "observed links",cache=cache.name)
    return result,rows


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log",type=Path)
    parser.add_argument("--match",required=True,type=int,help="1-based MS record")
    parser.add_argument("--map",required=True,type=Path)
    parser.add_argument("--score",type=Path,help="Reuse a flight score.json without compiling")
    parser.add_argument("--out",type=Path,default=DATA/"botsim-lab/quality-check")
    parser.add_argument("--strict",action="store_true",help="Exit 1 when evidence warnings are present")
    args=parser.parse_args()
    try:
        report,rows=audit(args.log,args.match,args.map,args.score)
    except (ValueError,OSError,KeyError) as err:
        parser.error(str(err))
    args.out.mkdir(parents=True,exist_ok=True)
    name=f"{args.log.stem}-{args.match}-{report['config']['layout']}-"+("subset" if args.score else "observed")
    (args.out/(name+".json")).write_text(json.dumps(report,indent=2),encoding="utf8")
    with (args.out/(name+".csv")).open("w",newline="",encoding="utf8") as stream:
        writer=csv.DictWriter(stream,fieldnames="player tick source target floor elapsed kind recorded reason predicted predicted_ticks".split())
        writer.writeheader()
        writer.writerows(rows)
    print(json.dumps(report,indent=2))
    return 1 if args.strict and report["warnings"] else 0


if __name__=="__main__":
    raise SystemExit(main())
