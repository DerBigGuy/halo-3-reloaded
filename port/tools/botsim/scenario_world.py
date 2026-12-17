"""Scenario interventions and diagnostic perception. No engine state access."""
import math


def schedule(config, count, ticks):
    result={}
    fields={"tick","slot","position","velocity","impulse","ground","route","physics",
            "team","view","stick","jump","duration","goal","inset"}
    for event in config.get("events",[]):
        tick,slot=event["tick"],event["slot"]
        duration=event.get("duration",1)
        if set(event)-fields or type(slot)!=int or not 0<=slot<count:
            raise ValueError("Unknown event field or agent")
        if type(tick)!=int or type(duration)!=int or not 0<=tick<tick+duration<=ticks:
            raise ValueError("Event outside simulation")
        if duration>1 and not any(k in event for k in ("stick","jump","view")):
            raise ValueError("Duration requires a held input or view")
        if "route" in event and "goal" in event:
            raise ValueError("Choose route or goal")
        for offset in range(duration):
            row=result.setdefault(tick+offset,{}).setdefault(slot,{})
            for key,value in event.items():
                if key in ("tick","slot","duration"): continue
                if offset and key not in ("stick","jump","view"): continue
                if key in row: raise ValueError(f"Conflicting {key} at tick {tick+offset}")
                row[key]=value
    return result


def ray_box(start,end,bounds):
    """Finite segment against a solid axis-aligned box."""
    lo,hi=0.,1.
    for i in range(3):
        v=end[i]-start[i]
        if abs(v)<1e-9:
            if not bounds[i]<=start[i]<=bounds[i+3]: return False
        else:
            a=(bounds[i]-start[i])/v
            b=(bounds[i+3]-start[i])/v
            lo=max(lo,min(a,b))
            hi=min(hi,max(a,b))
            if hi<lo: return False
    return True


def visible(world,eye,target,yaw,pitch,boxes):
    dx,dy,dz=(v-u for u,v in zip(eye,target))
    distance=math.hypot(dx,dy,dz)
    if distance>25 or distance<.001: return False
    dot=(dx*math.cos(yaw)+dy*math.sin(yaw))*math.cos(pitch)+dz*math.sin(pitch)
    if dot<distance*.5 or any(ray_box(eye,target,b) for b in boxes): return False
    if abs(dz)>.0001:
        # A deck can occlude a different storey. Missing wall data stays unknown.
        cuts=[0.,1.]
        for a,b in zip(eye[:2],target[:2]):
            if a!=b:
                cuts.extend((k*2-a)/(b-a) for k in range(math.floor(min(a,b)/2)+1,math.ceil(max(a,b)/2)))
        cuts.sort()
        buckets={(math.floor((eye[0]+dx*t)/2),math.floor((eye[1]+dy*t)/2))
                 for t in ((a+b)/2 for a,b in zip(cuts,cuts[1:]))}
        for u,v in buckets:
            for a,b,c,d,z0,z1 in world.cells.get((u,v),()):
                t=(z0+(z1-z0)*getattr(world,"height",.5)-eye[2])/dz
                if 0<t<1 and a<=eye[0]+t*dx<c and b<=eye[1]+t*dy<d: return False
    return True


def observe(world,agents,t,boxes):
    # Read only the common pre-integration snapshot. Remember the last sighting,
    # never the current position of a hidden actor.
    for i,s in enumerate(agents):
        f=s["track"][-1]
        if f["tick"]!=t: continue
        memory=s.setdefault("memory",{})
        for j,other in enumerate(agents):
            if i==j: continue
            x,y,z=other["p"]
            target=[x,y,z+(.29 if other["track"][-1]["crouch"] else .42)]
            if visible(world,f["eye"],target,f["view_yaw"],f["view_pitch"],boxes):
                memory[j]=(t,target)
        f["contacts"]=[dict(slot=j,source="Sight",age=t-at,pos=pos)
                       for j,(at,pos) in memory.items() if t-at<=90]
