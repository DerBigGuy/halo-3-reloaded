#!/usr/bin/env python3
"""Aggregate community bot telemetry collected by server/server.js.

Reads Tier 1 JSON summaries (DATA_DIR/bot_telemetry/summaries/*.ndjson) and
Tier 2 gzipped BREC recordings (DATA_DIR/bot_telemetry/recordings/*.rec.gz + .meta.json)
to produce:
  1. Dataset & TrueSkill-band overview (unique player hashes, map/mode coverage)
  2. TrueSkill-banded human combat calibration metrics
  3. High-skill map power nodes & human-discovered nav links missing from shipped graphs
  4. Ranked community bot failure hotspots (falls, stuck spots, vehicle flips, nav doubts)

Usage:
    python port/tools/botsim/aggregate.py <server_data_dir>
    python port/tools/botsim/aggregate.py server/data --map 380 --min-skill 25 --json-out report.json
"""
import argparse
import collections
import glob
import gzip
import json
import math
import os
import struct
import sys

MAP_NAMES = {
    30: "Last Resort", 300: "Construct", 310: "High Ground", 320: "Guardian",
    330: "Isolation", 340: "Valhalla", 350: "Epitaph", 360: "Snowbound",
    380: "The Pit", 390: "Narrows", 400: "Sandtrap", 410: "Standoff",
    440: "Rat's Nest", 470: "Ghost Town", 480: "Foundry", 490: "Assembly",
    500: "Orbital", 520: "Blackout", 580: "Avalanche", 590: "Sandbox",
    600: "Cold Storage", 720: "Heretic", 730: "Citadel", 740: "Longshore",
}

ENGINE_NAMES = {
    1: "CTF", 2: "Slayer", 3: "Oddball", 4: "KOTH", 5: "Forge",
    6: "VIP", 7: "Juggernaut", 8: "Territories", 9: "Assault", 10: "Infection",
}

SKILL_BANDS = ["unranked", "1-14", "15-24", "25-34", "35-44", "45-50"]
BREC_HEADER = struct.Struct("<IHHiIiiHBBiIB5B2x")


def map_label(map_id):
    name = MAP_NAMES.get(map_id)
    return f"{name} ({map_id})" if name else f"Map {map_id}"


def engine_label(engine):
    return ENGINE_NAMES.get(engine, f"Engine {engine}")


def load_summaries(data_dir, map_filter=None):
    base = os.path.join(data_dir, "bot_telemetry", "summaries")
    if not os.path.isdir(base):
        base = os.path.join(data_dir, "summaries")
    records = []
    if not os.path.isdir(base):
        return records
    for path in sorted(glob.glob(os.path.join(base, "*.ndjson"))):
        with open(path, "r", encoding="utf-8") as f:
            for line in f:
                line = line.strip()
                if not line:
                    continue
                try:
                    rec = json.loads(line)
                except json.JSONDecodeError:
                    continue
                if map_filter is not None and rec.get("mapId") != map_filter:
                    continue
                records.append(rec)
    return records


def load_recordings_meta(data_dir, map_filter=None, verify_brec=False):
    base = os.path.join(data_dir, "bot_telemetry", "recordings")
    if not os.path.isdir(base):
        base = os.path.join(data_dir, "recordings")
    items = []
    if not os.path.isdir(base):
        return items
    for meta_path in sorted(glob.glob(os.path.join(base, "*.meta.json"))):
        try:
            meta = json.load(open(meta_path, "r", encoding="utf-8"))
        except Exception:
            continue
        if map_filter is not None and meta.get("mapId") != map_filter:
            continue
        rec_path = meta_path[:-10] + ".rec.gz"
        if verify_brec and os.path.isfile(rec_path):
            try:
                raw = gzip.open(rec_path, "rb").read()
                chunks = 0
                off = 0
                while off + BREC_HEADER.size <= len(raw):
                    h = BREC_HEADER.unpack_from(raw, off)
                    if h[0] != 0x43455242:
                        break
                    chunks += 1
                    off += h[2] + h[11]
                meta["verifiedChunks"] = chunks
            except Exception:
                meta["verifiedChunks"] = -1
        items.append(meta)
    return items


def cluster_spots(spot_list, radius=2.2):
    """Merge nearby [x, y, z, count, playerHash] observations into weighted 3D clusters."""
    r2 = radius * radius
    clusters = []
    for x, y, z, cnt, ph in spot_list:
        hit = None
        for c in clusters:
            dx, dy, dz = c["x"] - x, c["y"] - y, c["z"] - z
            if dx * dx + dy * dy + dz * dz <= r2:
                hit = c
                break
        if hit is None:
            clusters.append({"x": x, "y": y, "z": z, "w": cnt, "players": {ph}})
        else:
            nw = hit["w"] + cnt
            hit["x"] = (hit["x"] * hit["w"] + x * cnt) / nw
            hit["y"] = (hit["y"] * hit["w"] + y * cnt) / nw
            hit["z"] = (hit["z"] * hit["w"] + z * cnt) / nw
            hit["w"] = nw
            hit["players"].add(ph)
    clusters.sort(key=lambda c: (-len(c["players"]), -c["w"]))
    return clusters


def traversal_report(records):
    """Only compare hosts reporting this schema. Missing beta.8 values are unknown."""
    groups = {}
    for record in records:
        combat = record.get("combat")
        if not record.get("authority") or not isinstance(combat, dict):
            continue
        m = combat.get("botMovement")
        if not isinstance(m, dict) or m.get("researchVersion") != 1:
            continue
        key = (record.get("mapId"), record.get("engine"), record.get("layoutHash"))
        row = groups.setdefault(key, dict(mapId=key[0], engine=key[1], layoutHash=key[2], matches=0))
        row["matches"] += 1
        for name in ("liveSeconds", "crossStarts", "crossLanded", "landingTicks", "crossMissed",
                     "crossTimeout", "crossGroundStall", "crossExhausted", "entryStalls", "travelStarts",
                     "travelGains", "travelTimeouts", "travelInterrupted", "travelDeaths", "travelRetries",
                     "gainTicks", "pacingEpisodes"):
            value = m.get(name)
            if type(value) is int and 0 <= value <= 2147483647:
                row[name] = row.get(name, 0) + value
    return list(groups.values())


def summarize(records, rec_metas, min_skill=0, min_players=1):
    players = {r.get("playerHash", "") for r in records}
    total_sec = sum(r.get("durationSec", 0) for r in records)
    by_band = collections.defaultdict(list)
    by_map = collections.defaultdict(list)
    by_mode = collections.Counter()

    for r in records:
        ts = r.get("trueskill") or {}
        band = ts.get("skillBand", "unranked")
        by_band[band].append(r)
        by_map[r.get("mapId", -1)].append(r)
        by_mode[r.get("engine", 0)] += 1

    # Combat profiles by TrueSkill band
    combat_bands = {}
    for band in SKILL_BANDS:
        rs = by_band.get(band, [])
        if not rs:
            continue
        kills = sum((r.get("combat") or {}).get("kills", 0) for r in rs)
        deaths = sum((r.get("combat") or {}).get("deaths", 0) for r in rs)
        assists = sum((r.get("combat") or {}).get("assists", 0) for r in rs)
        grenades = sum((r.get("combat") or {}).get("grenades", 0) for r in rs)
        melees = sum((r.get("combat") or {}).get("melees", 0) for r in rs)
        mins = max(1e-6, sum(r.get("durationSec", 0) for r in rs) / 60.0)
        bkt = [0, 0, 0, 0]
        zooms, crouches, strafes, dis_sum, dis_n = [], [], [], 0.0, 0
        for r in rs:
            c = r.get("combat") or {}
            db = c.get("distBuckets") or []
            for i in range(min(4, len(db))):
                bkt[i] += db[i]
            if "zoomPct" in c:
                zooms.append(float(c["zoomPct"]))
            if "crouchFightPct" in c:
                crouches.append(float(c["crouchFightPct"]))
            if "strafeRate" in c:
                strafes.append(float(c["strafeRate"]))
            dc = int(c.get("disengageCount", 0) or 0)
            ds = float(c.get("disengageShield", -1) or -1)
            if dc > 0 and ds >= 0:
                dis_sum += ds * dc
                dis_n += dc
        bkt_tot = sum(bkt) or 1
        combat_bands[band] = {
            "matches": len(rs),
            "players": len({r.get("playerHash", "") for r in rs}),
            "kd": round(kills / max(1, deaths), 2),
            "kpm": round(kills / mins, 2),
            "grenadesPerMin": round(grenades / mins, 2),
            "meleesPerMin": round(melees / mins, 2),
            "distPct": [round(100.0 * x / bkt_tot, 1) for x in bkt],
            "zoomPct": round(sum(zooms) / max(1, len(zooms)), 1),
            "crouchFightPct": round(sum(crouches) / max(1, len(crouches)), 1),
            "strafeRate": round(sum(strafes) / max(1, len(strafes)), 2),
            "disengageShield": round(dis_sum / dis_n, 2) if dis_n > 0 else None,
            "assists": assists,
        }

    # Per-map spatial/nav + hotspot aggregation
    maps_out = {}
    for map_id, mrs in sorted(by_map.items()):
        nodes = {}
        missing_links = {}
        falls_raw, stuck_raw, flips_raw = [], [], []
        doubts = collections.defaultdict(lambda: {"count": 0, "players": set()})

        for r in mrs:
            ph = r.get("playerHash", "")
            eff = int(((r.get("trueskill") or {}).get("effectiveSkill")) or 0)
            if eff >= min_skill:
                for n in r.get("topNodes") or []:
                    nid = n.get("id")
                    if nid is None:
                        continue
                    slot = nodes.setdefault(nid, {
                        "id": nid, "x": n.get("x", 0), "y": n.get("y", 0), "z": n.get("z", 0),
                        "visits": 0, "dwell": 0, "kills": 0, "deaths": 0, "players": set(),
                    })
                    slot["visits"] += int(n.get("v", n.get("visits", 0)) or 0)
                    slot["dwell"] += int(n.get("d", n.get("dwell", 0)) or 0)
                    slot["kills"] += int(n.get("k", n.get("kills", 0)) or 0)
                    slot["deaths"] += int(n.get("dt", n.get("deaths", 0)) or 0)
                    slot["players"].add(ph)

                for l in r.get("usedLinks") or []:
                    fl = int(l.get("fl", (1 if l.get("jumped") else 0) | (2 if l.get("added") else 0)) or 0)
                    if (fl & 2) == 0:
                        continue
                    key = (int(l.get("f", l.get("from", -1))), int(l.get("t", l.get("to", -1))))
                    slot = missing_links.setdefault(key, {
                        "from": key[0], "to": key[1], "uses": 0, "jumped": False, "players": set(),
                        "fx": l.get("fx"), "fy": l.get("fy"), "fz": l.get("fz"),
                        "tx": l.get("tx"), "ty": l.get("ty"), "tz": l.get("tz"),
                    })
                    slot["uses"] += int(l.get("u", l.get("uses", 1)) or 1)
                    if fl & 1:
                        slot["jumped"] = True
                    slot["players"].add(ph)

            hs = r.get("hotspots") or {}
            for x, y, z, cnt in hs.get("falls") or []:
                falls_raw.append((float(x), float(y), float(z), int(cnt), ph))
            for x, y, z, cnt in hs.get("stuck") or []:
                stuck_raw.append((float(x), float(y), float(z), int(cnt), ph))
            for x, y, z, cnt in hs.get("flips") or []:
                flips_raw.append((float(x), float(y), float(z), int(cnt), ph))
            for f_id, t_id, cnt in hs.get("doubts") or []:
                d = doubts[(int(f_id), int(t_id))]
                d["count"] += int(cnt)
                d["players"].add(ph)

        top_nodes = [
            {**v, "players": len(v["players"])}
            for v in nodes.values() if len(v["players"]) >= min_players
        ]
        top_nodes.sort(key=lambda x: -(x["kills"] * 8 + x["dwell"] * 2 + x["visits"]))

        top_links = [
            {**v, "players": len(v["players"])}
            for v in missing_links.values() if len(v["players"]) >= min_players
        ]
        top_links.sort(key=lambda x: (-x["players"], -x["uses"]))

        top_doubts = [
            {"from": k[0], "to": k[1], "count": v["count"], "players": len(v["players"])}
            for k, v in doubts.items()
        ]
        top_doubts.sort(key=lambda x: (-x["players"], -x["count"]))

        maps_out[map_id] = {
            "name": map_label(map_id),
            "matches": len(mrs),
            "players": len({r.get("playerHash", "") for r in mrs}),
            "topNodes": top_nodes[:12],
            "missingLinks": top_links[:16],
            "falls": [{k: (len(v) if k == "players" else round(v, 2) if isinstance(v, float) else v)
                       for k, v in c.items()} for c in cluster_spots(falls_raw)[:10]],
            "stuck": [{k: (len(v) if k == "players" else round(v, 2) if isinstance(v, float) else v)
                       for k, v in c.items()} for c in cluster_spots(stuck_raw)[:10]],
            "flips": [{k: (len(v) if k == "players" else round(v, 2) if isinstance(v, float) else v)
                       for k, v in c.items()} for c in cluster_spots(flips_raw)[:8]],
            "doubts": top_doubts[:12],
        }

    return {
        "overview": {
            "matches": len(records),
            "uniquePlayers": len(players),
            "totalHours": round(total_sec / 3600.0, 2),
            "recordingsCount": len(rec_metas),
            "recordingsMB": round(sum(m.get("compressedBytes", 0) for m in rec_metas) / 1048576.0, 2),
            "byMode": {engine_label(k): v for k, v in by_mode.most_common()},
        },
        "traversal": traversal_report(records),
        "combatBySkill": combat_bands,
        "maps": maps_out,
    }


def print_report(report, min_skill):
    for row in report["traversal"]:
        print("Bot traversal", json.dumps(row, sort_keys=True))
    ov = report["overview"]
    print("=== Community Bot Telemetry Overview ===")
    print(f"Summaries : {ov['matches']} matches | {ov['uniquePlayers']} unique players | {ov['totalHours']:.2f} hours")
    print(f"Recordings: {ov['recordingsCount']} files ({ov['recordingsMB']:.2f} MB gzipped)")
    if ov["byMode"]:
        modes = ", ".join(f"{k}: {v}" for k, v in ov["byMode"].items())
        print(f"Modes     : {modes}")

    print("\n=== TrueSkill-Banded Human Combat Profile ===")
    if not report["combatBySkill"]:
        print("  (no telemetry summaries found)")
    else:
        print(f"  {'Band':<9} {'Matches':>7} {'Players':>7} {'K/D':>6} {'Zoom%':>6} {'Crch%':>6} {'Strf/s':>6} {'DisSh':>6}  {'Range <6/6-14/14-26/26+'}")
        for band, c in report["combatBySkill"].items():
            dis = f"{c['disengageShield']:.2f}" if c["disengageShield"] is not None else "  - "
            rng = "/".join(f"{p:4.1f}" for p in c["distPct"])
            print(f"  {band:<9} {c['matches']:>7} {c['players']:>7} {c['kd']:>6.2f} {c['zoomPct']:>6.1f} "
                  f"{c['crouchFightPct']:>6.1f} {c['strafeRate']:>6.2f} {dis:>6}  {rng}")

    print(f"\n=== Per-Map Spatial Insights (minSkill >= {min_skill}) & Bot Failure Hotspots ===")
    for map_id, m in report["maps"].items():
        print(f"\n--- {m['name']} ({m['matches']} matches, {m['players']} players) ---")
        if m["topNodes"]:
            print("  Top Human Power/Hold Nodes:")
            for n in m["topNodes"][:6]:
                print(f"    node {n['id']:>4} ({n['x']:>6.1f},{n['y']:>6.1f},{n['z']:>5.1f}) "
                      f"kills={n['kills']} dwell={n['dwell']}s visits={n['visits']} players={n['players']}")
        if m["missingLinks"]:
            print("  Human-Used Links Missing from Shipped Graph:")
            for l in m["missingLinks"][:8]:
                tag = " [jump]" if l["jumped"] else ""
                print(f"    {l['from']:>4} -> {l['to']:<4} uses={l['uses']} players={l['players']}{tag}")
        if m["falls"]:
            print("  Bot Fall Hotspots:")
            for c in m["falls"][:5]:
                print(f"    ({c['x']:>6.1f},{c['y']:>6.1f},{c['z']:>5.1f}) count={c['w']} players={c['players']}")
        if m["stuck"]:
            print("  Bot Stuck Hotspots:")
            for c in m["stuck"][:5]:
                print(f"    ({c['x']:>6.1f},{c['y']:>6.1f},{c['z']:>5.1f}) count={c['w']} players={c['players']}")
        if m["flips"]:
            print("  Bot Vehicle Flip Hotspots:")
            for c in m["flips"][:5]:
                print(f"    ({c['x']:>6.1f},{c['y']:>6.1f},{c['z']:>5.1f}) count={c['w']} players={c['players']}")
        if m["doubts"]:
            print("  Most-Doubted Nav Edges:")
            for d in m["doubts"][:5]:
                print(f"    {d['from']:>4} -> {d['to']:<4} count={d['count']} players={d['players']}")


def main():
    ap = argparse.ArgumentParser(description="Aggregate community bot telemetry collected by server.js")
    ap.add_argument("data_dir", help="Server DATA_DIR (containing bot_telemetry/)")
    ap.add_argument("--map", type=int, default=None, help="Filter to a single map ID (e.g. 380 for The Pit)")
    ap.add_argument("--min-skill", type=int, default=0, help="Minimum TrueSkill for spatial node/link insights")
    ap.add_argument("--min-players", type=int, default=1, help="Minimum unique players for node/link consensus")
    ap.add_argument("--verify-brec", action="store_true", help="Decompress and verify BREC chunks in recordings/")
    ap.add_argument("--json-out", default=None, help="Write full aggregated report JSON to this path")
    args = ap.parse_args()

    records = load_summaries(args.data_dir, map_filter=args.map)
    rec_metas = load_recordings_meta(args.data_dir, map_filter=args.map, verify_brec=args.verify_brec)
    report = summarize(records, rec_metas, min_skill=args.min_skill, min_players=args.min_players)
    print_report(report, args.min_skill)
    if args.json_out:
        with open(args.json_out, "w", encoding="utf-8") as f:
            json.dump(report, f, indent=2)
        print(f"\nWrote JSON report to {args.json_out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
