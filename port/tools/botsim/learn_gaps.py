"""Find repeated, continuous, on-foot jumps across missing floor in player recordings."""
import argparse
from collections import defaultdict, deque
import subprocess
import math
from pathlib import Path
import struct
from statistics import median

from lab import graph_data, HEADER, WAYPOINT
from live_profiles import fingerprint, PAD
from playrec import HEADER as REC, SELF, WORLD, OTHER, F_JUMP, S_GROUND, S_VEHICLE
from scenario import Survey


def samples(path):
    # Stream a single recording chunk at a time. Never splice different players
    # or join the position before a death to the position after respawn.
    if path.stat().st_size>REC.size+512*1024:
        return
    data=path.read_bytes()
    if len(data)<REC.size:
        return
    h=REC.unpack_from(data)
    if (data[:4]!=b"BREC" or h[1]!=1 or h[13:16]!=(SELF.size,WORLD.size,OTHER.size)
            or not h[9] or h[2]<REC.size or h[2]+h[11]!=len(data)):
        return
    pos,end=h[2],len(data)
    while pos+2<=end:
        kind=data[pos]
        if not 1<=kind<=5:
            break
        size=h[12+kind] if kind<3 else h[13+kind]
        if kind==2:
            size+=data[pos+1]*OTHER.size
        if not size or pos+size>end:
            break
        if kind==1:
            f=SELF.unpack_from(data,pos)
            yield (h[3],h[6],h[12],h[4]),f[3],f[1],f[16],f[4:7],f[7:10]
        pos+=size


def jumps(paths,map_id=None):
    window=deque(maxlen=64)
    for path in paths:
        for cur in samples(path):
            if window and (window[-1][0]!=cur[0] or window[-1][1]+1!=cur[1] or
                           math.dist(window[-1][4],cur[4])>.32):
                window.clear()
            if ((map_id is not None and cur[0][0]!=map_id) or cur[2]&S_VEHICLE or
                    not all(math.isfinite(x) for x in (*cur[4],*cur[5]))):
                window.clear()
                continue
            window.append(cur)
            if len(window)<38 or not cur[2]&S_GROUND or abs(cur[5][2])>.35:
                continue
            # First settled contact after a standing-speed ballistic jump.
            if window[-2][5][2]>-1.0:
                continue
            for i in range(len(window)-32,5,-1):
                j=window[i]
                if not (j[3]&F_JUMP and abs(j[5][2])<.45 and window[i-1][2]&S_GROUND):
                    continue
                arc=list(window)[i:]
                if (len(arc)>54 or not 2.8<arc[1][5][2]<3.35 or
                        any(r[2]&S_GROUND for r in arc[7:-6]) or
                        not .70<max(r[4][2] for r in arc)-j[4][2]<1.35):
                    break
                if 1.7<math.dist(j[4][:2],cur[4][:2])<=3.55 and abs(cur[4][2]-j[4][2])<.7:
                    yield j[0][1],j[1],list(window)[i-6:i+1],cur[4]
                break


def nearest(g,p):
    return min((n for n in g["links"] if abs(g["nodes"][n][2]-p[2])<.5),
               key=lambda n:math.dist(g["nodes"][n],p),default=None)


def candidates(g,paths):
    world=Survey(g)
    groups=defaultdict(list)
    for match,tick,runway,land in jumps(paths,g["map"]):
        # The last grounded tick may overhang the sampled edge. Use the last
        # supported point on the actual line of travel, never the railing top.
        take=next((s[4] for s in reversed(runway) if s[2]&S_GROUND and
                   world.support(*s[4][:2],s[4][2]+.28,s[4][2]-.28)[0] is not None),None)
        if take is None or world.support(*land[:2],land[2]+.25,land[2]-.25)[0] is None:
            continue
        a,b=nearest(g,take),nearest(g,land)
        if a is None or b is None or a==b or b in g["links"][a] or len(g["links"][a])>=14:
            continue
        if math.dist(g["nodes"][a],take)>1.65 or math.dist(g["nodes"][b],land)>1.3:
            continue
        if any(s[:2]==(a,b) for s in g["specials"]):
            continue
        if not all(world.support(x,y,z+.55,z-.7)[0] is None for x,y,z in
                   (tuple((1-t)*u+t*v for u,v in zip(take,land)) for t in (.4,.5,.6))):
            continue
        groups[a,b].append((match,tick,take,land))
    for key,items in groups.items():
        cluster=max(([s for s in items if math.dist(s[2],p[2])<.65 and math.dist(s[3],p[3])<.75]
                    for p in items),key=lambda hits:(len({r[0] for r in hits}),len(hits)))
        if len({s[0] for s in cluster})>=2:
            yield key,cluster


def make_gap(edge,observations):
    take,land=(tuple(round(median(p),3) for p in zip(*(s[i] for s in observations))) for i in (2,3))
    return (*edge,4,*take,*land)


def with_gap(g,edge):
    """Copy just what the planner and simulation consume. The cache stays untouched."""
    a,b=edge[:2]
    if a==b or a not in g["links"] or b not in g["links"] or b in g["links"][a]:
        raise ValueError("Invalid additional direction")
    lines=g["stdin"].splitlines()
    row=lines[1+a].split()
    if int(row[4])>=14:
        raise ValueError("Full neighbour list")
    row[4]=str(int(row[4])+1)
    lines[1+a]=" ".join([*row,str(b)])
    lines[0]=f'{len(g["nodes"])} {len(g["specials"])+1}'
    lines.insert(1+len(g["nodes"])+len(g["specials"])," ".join(map(str,edge)))
    links=dict(g["links"])
    links[a]=[*links[a],b]
    return dict(g,links=links,specials=[*g["specials"],edge],stdin="\n".join(lines)+"\n")


def landing(g,edge):
    """Aim inside the first stable landing strip instead of at the end of the roll-out."""
    w=Survey(g,0.)
    x,y,z=edge[6:]
    dx,dy=x-edge[3],y-edge[4]
    span=math.hypot(dx,dy)
    if span<1.7:
        return None
    ux,uy=dx/span,dy/span
    # Leave at least a body diameter of deck on the near side and clear both shoulders.
    for i in range(9,-1,-1):
        tx,ty=x-.08*i*ux,y-.08*i*uy
        if all(w.support(tx+u*ux-v*uy,ty+u*uy+v*ux,z+.24,z-.24)[0] is not None
               for u in (-.34,0,.14) for v in (-.17,0,.17)):
            return (*edge[:6],round(tx,3),round(ty,3),z)
    return None


def approaches(edge):
    a,b,_,x,y,z,tx,ty,_=edge
    span=math.hypot(tx-x,ty-y)
    ux,uy=(tx-x)/span,(ty-y)/span
    # Start on the runway, including off-axis and stationary entries.
    for back,side,speed in [(.8,0,0),(.8,.2,2),(.9,-.24,1.75),(.6,.42,1.7),
                            (.8,-.45,0),(.1,0,0)]:
        yield dict(route=[a,b],position=[x-back*ux-side*uy,y-back*uy+side*ux,z],
                   velocity=[ux*speed,uy*speed,0])


def verify(exe,g,edge):
    from scenario import simulate
    augmented=with_gap(g,edge)
    for agent in approaches(edge):
        for height in (0.,.5):
            try:
                r=simulate(exe,augmented,dict(agents=[agent],floor_fraction=height))
            except ValueError as exc:
                if str(exc)!="No surveyed support at grounded start":
                    raise
                return False
            track=r["tracks"]["0"]
            launched=[f for f in track if f["action"]=="jump"]
            if (len(launched)!=1 or not launched[0]["state"]&1 or
                    r["results"][0]["outcome"]!="arrived" or
                    math.dist(track[-1]["pos"][:2],edge[6:8])>.8):
                return False
    return True


def survey_key(path,g):
    data=path.read_bytes()
    end=HEADER+WAYPOINT*len(g["nodes"])
    return fingerprint(data[HEADER:end]+data[end+PAD:])


def installed(exe,g,path,queries,check_key=None):
    """Ask the game code to install its matched links and plan with their costs."""
    key=survey_key(path,g) if check_key is None else check_key
    stdin=g["stdin"]+f'{g["map"]} {key:x}\n'+"".join(" ".join(map(str,q))+"\n" for q in queries)
    rows=subprocess.check_output([exe,"examples"],input=stdin,text=True,timeout=15).splitlines()
    count=int(rows[0])
    if len(rows)!=count+1+len(queries):
        raise ValueError("Incomplete example routes")
    for row in rows[1:count+1]:
        a,b,k,*coords=row.split()
        g=with_gap(g,(int(a),int(b),int(k),*map(float,coords)))
    return g,[list(map(int,r.split())) for r in rows[count+1:]]


def build(folder,recordings,output):
    from lab import compile_lab
    import tempfile
    lines=["// Generated by botsim/learn_gaps.py from repeated, independently recorded jumps."]
    with tempfile.TemporaryDirectory() as tmp:
        exe=compile_lab(Path(tmp),"clang++")
        for path in sorted(folder.glob("map*.bin")):
            g=graph_data(path)
            paths=sorted(recordings.glob('m%d_*.rec'%g["map"]))
            for pair,obs in sorted(candidates(g,paths)):
                edge=landing(g,make_gap(pair,obs))
                if not edge or not verify(exe,g,edge):
                    print(g["map"],pair,"excluded")
                    continue
                h=survey_key(path,g)
                def point(p):
                    return "{"+", ".join(f"{v:.3f}f" for v in p)+"}"
                lines.append("    {%d, 0x%016xULL, %d, %d, %s, %s}," %
                             (g["map"],h,*pair,point(edge[3:6]),point(edge[6:])))
                print(g["map"],pair,len(obs),"demonstrations, 12 approaches passed")
    if len(lines)<2:
        raise ValueError("No demonstrated gap passed verification")
    output.write_text("\n".join(lines)+"\n",encoding="ascii")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--surveys",type=Path,required=True)
    parser.add_argument("--recordings",type=Path,required=True)
    parser.add_argument("--out",type=Path,required=True)
    args=parser.parse_args()
    build(args.surveys,args.recordings,args.out)
