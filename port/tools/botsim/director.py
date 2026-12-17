"""Run one control and a bounded set of alternative histories, serially."""
import argparse
import hashlib
import html
import json
import math
from pathlib import Path
import tempfile

from lab import compile_lab, graph_data
from scenario import simulate, save


def summary(report):
    """Keep only a compact reference and one checksum per tick for comparisons."""
    return {slot:[(f["pos"],f["action"],hashlib.sha256(
        json.dumps(f,sort_keys=True,allow_nan=False).encode()).hexdigest()) for f in track]
        for slot,track in report["tracks"].items()}


def compare(base,other,at):
    first=None
    separation=0.
    for slot,track in other.items():
        ref=base[slot]
        for t,(a,b) in enumerate(zip(ref,track)):
            if a[2]!=b[2]:
                first=min(t,first) if first is not None else t
            separation=max(separation,math.dist(a[0],b[0]))
        if len(ref)!=len(track):
            end=min(len(ref),len(track))
            first=end if first is None else min(first,end)
    if first is not None and first<at:
        raise ValueError(f"History diverged before intervention at tick {first}")
    return first,round(separation,4)


def variants(spec):
    cases=list(spec.get("branches",[]))
    sweep=spec.get("sweep")
    if sweep:
        for value in sweep["values"]:
            event={**sweep["event"],sweep["field"]:value}
            cases.append(dict(name=sweep["field"]+" "+str(value),events=[event]))
    if not 1<=len(cases)<=32: raise ValueError("Choose 1 to 32 branches")
    for case in cases:
        if set(case)-{"name","events","boxes"} or not (case.get("events") or case.get("boxes")):
            raise ValueError("Each branch needs named events or obstacles")
        if not isinstance(case.get("name"),str): raise ValueError("Branch name missing")
    return cases


def run(exe,g,config,spec,out):
    cases=variants(spec)
    report=simulate(exe,g,config)
    ref=summary(report)
    save(report,out/"control")
    rows=[dict(name="Control",path="control",results=report["results"],first=None,separation=0)]
    del report
    for i,case in enumerate(cases,1):
        events=case.get("events",[])
        boxes=case.get("boxes",[])
        at=min([e["tick"] for e in events]+[b.get("start",0) for b in boxes])
        if at>=max(map(len,ref.values())): raise ValueError("Branch after end of control")
        trial=dict(config,events=config.get("events",[])+events,boxes=config.get("boxes",[])+boxes)
        report=simulate(exe,g,trial)
        first,delta=compare(ref,summary(report),at)
        report["baseline"]={slot:[f[0] for f in frames] for slot,frames in ref.items()}
        report["event"]["tags"]=[case["name"]]
        report["event"]["tick"]=at
        folder=f"case-{i:02d}"
        save(report,out/folder)
        rows.append(dict(name=case["name"],path=folder,first=first,intervention=at,
                         separation=delta,results=report["results"]))
        del report
    return rows


def index(rows,out):
    (out/"comparison.json").write_text(json.dumps(rows,indent=2),encoding="utf8")
    page="""<!doctype html><meta charset="utf-8"><meta name="viewport" content="width=device-width">
<title>Bot movement experiments</title><style>body{background:#0c1825;color:#e0edf8;font:16px system-ui;max-width:1080px;margin:6vh auto;padding:18px}
small,a{color:#76e6d6}table{border-collapse:collapse;width:100%;text-align:left;font-variant-numeric:tabular-nums}
td,th{padding:14px 9px;border-bottom:1px solid #355062}th,p{color:#a5bfd6}tr:hover{background:#152839}
a{display:block}td:last-child{white-space:pre-line}strong{color:#ffc577}</style>
<small>BOTSIM &nbsp; / &nbsp; OFFLINE EXPERIMENT</small><h1>Movement comparison</h1>
<p>Open a run to inspect its intervention. Observer overlays the control path in mint.
First change compares all saved fields, including inputs. Maximum separation uses simultaneous positions across all actors.</p>
<table><tr><th>Run</th><th>Intervention tick</th><th>First change</th><th>Max separation</th><th>Outcome by slot</th></tr>"""
    for r in rows:
        results="<br>".join("P%d · %s · %d ticks%s"%(i,a["reason"] or a["outcome"],a["ticks"]," *" if a["approximate"] else "")
                            for i,a in enumerate(r["results"]))
        first=r["first"] if r["first"] is not None else "—"
        page+=f'<tr><td><a href="{r["path"]}/run.html">{html.escape(r["name"])}</a></td><td>{r.get("intervention","—")}</td><td>{first}</td><td>{r["separation"]:.2f} wu</td><td>{results}</td></tr>'
    page+="</table><p>* Estimated height used for at least one contact. Outcomes are simulations at 30 ticks per second.</p>"
    (out/"index.html").write_text(page,encoding="utf8")


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for key in ("map","scenario","experiment","out"): p.add_argument("--"+key,type=Path,required=True)
    p.add_argument("--cc",default="clang++")
    args=p.parse_args()
    config=json.loads(args.scenario.read_text(encoding="utf-8-sig"))
    spec=json.loads(args.experiment.read_text(encoding="utf-8-sig"))
    g=graph_data(args.map)
    config.setdefault("graph",g["graph"])
    config.setdefault("surface",hashlib.sha256(g["surface"]).hexdigest())
    with tempfile.TemporaryDirectory() as tmp:
        rows=run(compile_lab(Path(tmp),args.cc),g,config,spec,args.out)
    index(rows,args.out)
    for row in rows:
        print(row["name"],row["first"],row["separation"],[(a["outcome"],a["ticks"]) for a in row["results"]])


if __name__=="__main__": main()
