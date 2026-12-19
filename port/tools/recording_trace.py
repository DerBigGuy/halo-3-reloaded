"""Stream the existing BREC gameplay records and compare recorded paths with world positions."""
from collections import Counter
import math
import struct

from hit_evidence import BREC

SELF = struct.Struct("<BBHi3f3f2fbbBBIbb2bBBHHhhBB4bHbBh")
WORLD = struct.Struct("<BBhi")
OTHER = struct.Struct("<BB3hbbBBHh")
EVENT = struct.Struct("<BBbBi3f")
WEAPON = struct.Struct("<BBBBHhhh7f")
SHOT = struct.Struct("<BBBbiHBbHBBBB")
RECORDS = (None, SELF, WORLD, EVENT, WEAPON, SHOT)
SIZES = (0, 13, 14, 16, 17, 18)


def baseline(raw, *, require_first=False):
    """Yield (kind, structure, others) from tick records. The trailing chunks are decoded separately."""
    view = memoryview(raw)
    if not BREC.size <= len(view) <= 8 << 20:
        raise ValueError("recording length")
    at, match, chunk = 0, None, None
    while at < len(view):
        if len(view) - at < BREC.size:
            raise ValueError("short chunk header")
        h = BREC.unpack_from(view, at)
        end = at + h[2] + h[11]
        if h[:2] != (b"BREC", 1) or h[2] < BREC.size or end > len(view):
            raise ValueError("invalid recording header")
        key = h[3:7] + h[8:10] + h[12:]
        if (match is not None and (match != key or h[7] != chunk + 1)) or (
                require_first and match is None and h[7] != 0):
            raise ValueError("missing or mixed recording chunks")
        match, chunk = key, h[7]
        at += h[2]
        if at < end and view[at] == 6:
            at = end
            continue
        while at < end:
            kind = view[at]
            if not 0 < kind < len(RECORDS):
                raise ValueError("unknown baseline record")
            item = RECORDS[kind]
            if h[SIZES[kind]] != item.size or end - at < item.size:
                raise ValueError("unsupported or truncated baseline record")
            values = item.unpack_from(view, at)
            at += item.size
            rest = ()
            if kind == 2:
                count = values[1]
                if h[15] != OTHER.size or count > 15 or end - at < count * OTHER.size:
                    raise ValueError("invalid world sample")
                rest = tuple(OTHER.unpack_from(view, at + i * OTHER.size) for i in range(count))
                slots = {o[0] for o in rest}
                if len(slots) != count or any(i > 15 or i == h[12] for i in slots):
                    raise ValueError("duplicated or invalid world slot")
                at += count * OTHER.size
            elif kind == 1:
                if not all(math.isfinite(v) for v in values[4:12]):
                    raise ValueError("invalid motion")
            elif kind == 5 and (values[1] > 15 or not -1 <= values[3] < 16 or not -1 <= values[7] < 16):
                raise ValueError("invalid shot slots")
            yield kind, values, rest


def trajectory(raw, slot, start, end):
    """No smoothing, no interpolation across deaths or samples missing from the recorder's view."""
    if not 0 <= slot < 16 or end < start or end - start > 1800 or len(raw) < BREC.size:
        raise ValueError("invalid player or time window")
    own = BREC.unpack_from(raw)[12] == slot
    step = 1 if own else 3
    result = []
    absent = False
    for kind, row, others in baseline(raw):
        if kind != (1 if own else 2):
            continue
        tick = row[3]
        if not start <= tick <= end:
            continue
        if own:
            s = dict(tick=tick, position=row[4:7], velocity=row[7:10], move=[row[12], row[13]],
                     ground=bool(row[1] & 1), crouched=bool(row[1] & 4), firing=bool(row[14]),
                     shield=row[21], health=row[22])
        else:
            o = next((v for v in others if v[0] == slot), None)
            if not o:
                absent = True
                continue
            s = dict(tick=tick, position=[v/50 for v in o[2:5]], visible=bool(o[1] & 2),
                     crouched=bool(o[1] & 8), firing=bool(o[1] & 16), shield=o[7], health=o[8])
        s["break_before"] = not result or absent or tick - result[-1]["tick"] != step
        absent = False
        result.append(s)
        if len(result) > 1801:
            raise ValueError("excessive sample count")
    return result


def compare_path(raw, decision, end=None, graph=None):
    """Distances to sampled landmarks in world units. Proximity is not a collision or success test."""
    start = decision["tick"]
    end = min(end if end is not None else start + 150, start + 1800)
    seq = trajectory(raw, decision["slot"], start, end)
    result = {"from_tick": start, "through_tick": end, "samples": len(seq),
              "source": "self" if BREC.unpack_from(raw)[12] == decision["slot"] else "world",
              "observed": seq}
    if not seq:
        return result
    goal = decision["destination"]
    result["segments"] = sum(p["break_before"] for p in seq)
    result["distance_to_destination"] = [math.dist(seq[i]["position"], goal) for i in (0, -1)]
    result["observed_travel"] = sum(math.dist(a["position"], b["position"])
                                    for a, b in zip(seq, seq[1:]) if not b["break_before"])
    if graph and start >= graph["tick"] and not graph["meta"]["missed_changes"]:
        nodes = dict(enumerate(graph["nodes"]))
        for tick, index, value in graph["changes"]:
            if tick <= start:
                nodes[index] = value
        result["nearest_observations"] = []
        for index in decision["path"]:
            if index in nodes:
                point = nodes[index]["position"]
                distance, tick = min((math.dist(s["position"], point), s["tick"]) for s in seq)
                result["nearest_observations"].append(dict(node=index, distance=distance, tick=tick))
    return result


def check_traversals(raw, legs, graph=None):
    """Check times against independent position samples. Never promote proximity to physical success."""
    if not legs:
        return []
    if len(raw) < BREC.size or len(legs) > 964:
        raise ValueError("invalid crossing window")
    header = BREC.unpack_from(raw)
    if not header[9]:
        return []
    own = header[12]
    by_slot, results = {}, []
    targets = {}
    if graph:
        for c in graph["crossings"]:
            targets.setdefault((c["start"], c["end"]), []).append(c)
    for leg in legs:
        start, end, slot = leg.get("start"), leg["tick"], leg["player"]
        if leg.get("map") is not None and leg["map"] != header[3]:
            raise ValueError("unrelated traversal on another map")
        result = dict(leg, map=header[3], position_source="self" if own == slot else "world", samples=0)
        results.append(result)
        if not start or not (0 <= slot <= 15 and 0 <= end-start[2] <= 240):
            result["coverage"] = "unpaired"
            continue
        by_slot.setdefault(slot, []).append((start[2], end, result))
        edges = targets.get(tuple(start[:2]), [])
        if len(edges) == 1:
            c = edges[0]
            result["reference"] = {"takeoff": c["takeoff"], "landing": c["landing"],
                                   "snapshot_tick": graph["tick"], "rise": c["rise"]}
    cursors = {}
    for slot, pending in by_slot.items():
        pending.sort(key=lambda w: w[0])
        cursors[slot] = 0

    def sample(slot, tick, pos, ground):
        if slot not in by_slot:
            return
        pending = by_slot[slot]
        # World samples arrive every three ticks. Allow the first observation after landing.
        tolerance = 0 if own == slot else 2
        i = cursors[slot]
        while i < len(pending) and pending[i][1] + tolerance < tick:
            i += 1
        cursors[slot] = i
        while i < len(pending) and pending[i][0] <= tick:
            start, end, result = pending[i]
            i += 1
            if tick > end + tolerance:
                continue
            if result["samples"] and tick - result["last_tick"] != (1 if own == slot else 3):
                result["discontinuous"] = True
            if not result["samples"]:
                result.update(first_tick=tick, first=pos, grounded_start=ground, peak_z=pos[2])
            result["samples"] += 1
            result.update(last_tick=tick, last=pos, grounded_end=ground, peak_z=max(result["peak_z"], pos[2]))
            if ground is False:
                result["airborne_observed"] = True

    if by_slot:
        for kind, row, others in baseline(raw):
            if kind == 1:
                sample(own, row[3], row[4:7], bool(row[1] & 1))
            elif kind == 2:
                for other in others:
                    if other[0] in by_slot:
                        sample(other[0], row[3], [v/50 for v in other[2:5]], None)
    for result in results:
        if "coverage" in result:
            continue
        tolerance = 0 if result["player"] == own else 2
        if (not result["samples"] or result.get("discontinuous") or
                result["first_tick"] - result["start"][2] > tolerance or result["last_tick"] < result["tick"]):
            result["coverage"] = "incomplete"
            continue
        result["coverage"] = "continuous"
        p, q = result["first"], result["last"]
        result["net_displacement"] = math.dist(p, q)
        result["observed_rise"] = q[2] - p[2]
        result["height_above_first"] = result["peak_z"] - p[2]
        if "reference" in result:
            ref = result["reference"]
            result["distance_from_takeoff"] = math.dist(p, ref["takeoff"])
            result["distance_from_landing"] = math.dist(q, ref["landing"])
        if result["outcome"] == "landed" and result["net_displacement"] < 0.15:
            result["flag"] = "reported_landing_with_little_displacement"
    return results


def legacy_totals(raw):
    """One match of counts. Use host observations only for shot outcomes."""
    counts, weapons = Counter(), {}
    near_aim = None
    for kind, row, others in baseline(raw, require_first=True):
        if kind == 1:
            counts["player_samples"] += 1
        elif kind == 2:
            counts["world_samples"] += 1
            counts["bot_positions"] += sum(bool(o[1] & 64) for o in others)
        elif kind == 5:
            counts["shot_records"] += 1
            if row[2] & 4:
                counts["bot_shot_records"] += 1
                continue
            entry = weapons.setdefault(row[6], Counter())
            entry["human_shots"] += 1
            if row[2] & 128:
                entry["observation_ended_in_flight"] += 1
                continue
            entry["with_player_credit"] += bool(row[2] & 1)
            entry["with_enemy_credit"] += (row[2] & 3) == 3
            if 0 <= row[7] < 16 and row[2] & 32 and row[9] < 10:
                entry["visible_within_one_degree"] += 1
                entry["visible_within_one_degree_without_credit"] += not row[2] & 1
                if near_aim is None and row[6] in (11, 14) and not row[2] & 1:
                    near_aim = row[4]
    authority = bool(BREC.unpack_from(raw)[9])
    return dict(samples=counts, authority=authority, host_weapon_counts=weapons if authority else {},
                first_near_aim_tick=near_aim if authority else None)
