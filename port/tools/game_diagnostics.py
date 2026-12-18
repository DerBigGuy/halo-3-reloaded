"""Offline H3DX review. Only numeric opt-in reports. No live services or game required."""
import argparse
from collections import Counter, defaultdict
import gzip
import hashlib
import json
from math import ceil, sqrt
from pathlib import Path
import re
import struct
import sys
import zlib

from diagnostic_schema import DOMAIN, DOMAINS, EVENTS, FIELDS, HISTOGRAM_US, METRICS, PLATFORMS, STATES


def signed(n):
    return n if n < 0x80000000 else n - 0x100000000


def token(lo, hi):
    return f"{hi & 0xffffffff:08x}{lo & 0xffffffff:08x}" if lo or hi else None


def fnv(text):
    result = 2166136261
    for b in text.encode():
        result = (result ^ b) * 16777619 & 0xffffffff
    return result


PAGE_BYTES = 32768
HISTORY = 708 * 15
LIMIT = PAGE_BYTES + HISTORY * 32


def read_raw(path):
    path = Path(path)
    if path.stat().st_size > 416 * 1024:
        raise ValueError("oversized page")
    with (gzip.open if path.suffix == ".gz" else open)(path, "rb") as f:
        data = f.read(LIMIT + 1)
    if not PAGE_BYTES <= len(data) <= LIMIT or len(data) % 32:
        raise ValueError("wrong page length")
    if re.fullmatch(r"[a-f0-9]{64}\.h3d\.gz", path.name) and hashlib.sha256(data).hexdigest() != path.name[:64]:
        raise ValueError("name disagrees with uncompressed SHA-256")
    return data


def header(data):
    h = struct.unpack_from("<96I", data)
    if h[:3] != (0x58443348, 1, 32768) or h[3] not in (1, 2) or h[4] not in (1, 2, 3, 4, 5, 7):
        raise ValueError("invalid, unsupported or revoked page")
    if h[7] not in (1, 2, 3) or h[25] not in (1, 2) or not (h[5] or h[6]):
        raise ValueError("invalid platform or launch key")
    if not 0 < h[84] < len(EVENTS) or not 0 < h[85] <= len(METRICS):
        raise ValueError("unknown event or counter version")
    if h[64] > h[16] or h[70] > h[16] or h[66] > 4 or h[67] > h[84]:
        raise ValueError("invalid timeline or incident index")
    return h


def frame_quantiles(hist, worst):
    # Upper bounds avoid pretending that a binned percentile is an exact frame duration.
    total = sum(hist)
    if not total:
        return {}
    quantiles = {}
    for q in (50, 90, 95, 99):
        threshold, cumulative = ceil(total * q / 100), 0
        for count, limit in zip(hist, (*HISTOGRAM_US, worst)):
            cumulative += count
            if cumulative >= threshold:
                quantiles[f"p{q}_upper_us"] = min(limit, worst) if worst else limit
                break
    return quantiles


def decode(data):
    if not PAGE_BYTES <= len(data) <= LIMIT or len(data) % 32:
        raise ValueError("invalid page or history size")
    h = header(data)
    words = struct.unpack_from("<8192I", data)
    metrics = dict(zip(METRICS, words[96:96 + h[85]]))
    hist = words[192:224]
    warnings = []
    events, clip = {}, []
    history_slots = (len(data) - PAGE_BYTES) // 32
    history_sequences = set()
    for i in range(964 + history_slots):
        at = 896 + 32 * i if i < 964 else PAGE_BYTES + (i - 964)*32
        seq, ms, tick, code, *values = struct.unpack_from("<IIIIiiii", data, at)
        if not seq or (836 <= i < 964 and h[72] & 1):
            continue
        if not (seq <= h[16] and 1 <= code <= h[84]):
            raise ValueError("unknown or future event")
        if i < 708:
            if (seq - 1) % 708 != i:
                raise ValueError("invalid ring position")
        elif i < 836:
            if code != i - 708:
                raise ValueError("invalid last event position")
        elif i < 964:
            if not h[64] or seq != h[64] + i - 916:
                raise ValueError("invalid incident position")
            clip.append(seq)
        else:
            # Local mapped stores retain a physical ring. A process can terminate just
            # after reserving the next primary slot and before recycling its history slot.
            # Wire histories are packed and never legitimately contain an old slot.
            if (history_slots == HISTORY and seq == h[16] - 708 - HISTORY and
                    (seq - 1) % HISTORY == i - 964 and h[4] in (1, 4, 5, 7)):
                warnings.append("history rollover interrupted")
                continue
            if seq <= h[16] - 708 - HISTORY or seq > h[16] - 708 or seq in history_sequences:
                raise ValueError("invalid historical sequence")
            history_sequences.add(seq)
        name = EVENTS[code]
        item = {"seq": seq, "ms": ms, "tick": signed(tick), "event": name, "raw": values,
                "values": dict(zip(FIELDS[name], values))}
        if item != events.setdefault(seq, item):
            raise ValueError("event disagrees between retained copies")
    counts = {name: words[7936 + i] for i, name in enumerate(EVENTS[1:h[84] + 1], 1)}
    if h[72] & 1 or h[90]:
        warnings.append("incomplete incident replacement")
    if h[89]:
        warnings.append("incident capture contention")
    if h[93]:
        warnings.append("pending report invalid")
    if h[64] and h[64] not in clip:
        warnings.append("incident centre missing")
    elif h[64] and (events[h[64]]["event"] != EVENTS[h[67]] or events[h[64]]["ms"] != h[65]):
        raise ValueError("incident anchor disagrees with timeline")
    if sum(hist) != max(0, metrics.get("PRESENT", 0) - 1):
        warnings.append("incomplete frame histogram")
    if sum(counts.values()) != h[16] + h[24]:
        warnings.append("counter boundary crossed during capture")
    if h[17] or h[18]:
        warnings.append("capture contention or rejected samples")
    if h[23]:
        warnings.append("previous queue overflow")
    if h[30] > 32:
        warnings.append("stack truncated")
    return {
        "session": token(h[5], h[6]), "mode": ("", "local", "share")[h[3]], "state": STATES[h[4]],
        "version": ".".join(map(str, h[8:11])) + (f"-beta.{h[11]}" if h[11] else ""),
        "build": f"{h[26]:08x}", "platform": PLATFORMS[h[7]], "cpu": ("", "x64", "arm64")[h[25]],
        "elapsed_ms": h[12], "tick": signed(h[13]), "game_mode": signed(h[14]), "map": signed(h[15]),
        "sequence": h[16], "contention": h[17], "capture_errors": h[18], "coalesced": h[24],
        "exit": signed(h[19]), "fault": h[20], "rva": h[21], "access": h[22], "overflow": h[23],
        "recording_key": token(h[29], h[31]),
        "stack_rvas": list(words[32:32 + min(32, h[30])]),
        "hardware": {"ram_mb": h[27], "min_available_mb": h[28], "width": h[74], "height": h[75],
                     "vendor": h[76], "device": h[77], "driver": h[78], "renderer": h[79]},
        "incident": {"seq": h[64], "ms": h[65], "priority": h[66], "code": EVENTS[h[67]],
                     "retained": clip, "captures": h[73]},
        "last_match": token(h[68], h[69]), "ack_sequence": h[70], "sent_ms": h[71],
        "previous": {"state": STATES[h[80]] if h[80] < len(STATES) else "unknown",
                     "exit": signed(h[81]), "fault": h[82], "build": f"{h[83]:08x}"},
        "groups": {"skipped_local": h[86], "skipped_remote": h[87], "skipped_decision": h[88], "accepted": h[91]},
        "clip_busy": h[89], "invalid_value_candidates": h[92], "invalid_pending": h[93],
        "queue_attempts": h[94], "recovered_pages": h[95],
        "counters": metrics, "event_counts": counts, "frame_histogram": hist,
        "frame_us": frame_quantiles(hist, metrics.get("FRAME_WORST_US", 0)),
        "weapons": {i: [words[8064+i], words[8128+i]] for i in range(64)
                    if words[8064+i] or words[8128+i]},
        "timeline": [events[k] for k in sorted(events)], "missing_sequences": h[16] - len(events),
        "history_events": len(history_sequences), "uncompressed_bytes": len(data),
        "warnings": warnings,
    }


def recording_keys(report):
    keys = {report["recording_key"]}
    keys.update(token(*e["raw"][1:3]) for e in report["timeline"]
                if e["event"] == "CAPTURE" and e["raw"][0] == 8)
    return {key for key in keys if key}


def recording_rows(report, key, map_id, engine, authority):
    """A header identifies a candidate page. Only a contiguous interval after a marker is proven."""
    active, previous = False, 0
    for e in report["timeline"]:
        kind, (a, b, c, d) = e["event"], e["raw"]
        if e["seq"] != previous + 1 or kind in ("MAP", "WORLD"):
            active = False
        previous = e["seq"]
        if kind == "CAPTURE":
            if a == 8:
                active = bool(key and token(b, c) == key)
            elif a == 1 and active and (b, c, bool(d)) != (map_id, engine, authority):
                raise ValueError("recording metadata disagrees with page")
            elif a == 2:
                active = False
        if active:
            yield [e["seq"], e["ms"], e["tick"], kind, e["raw"]]


def join_recording(report, path):
    from hit_evidence import report as match_report
    from bot_reconstruction import recording_graph, reconstruct
    with (gzip.open if path.suffix == ".gz" else open)(path, "rb") as f:
        data = f.read((8 << 20) + 1)
    if len(data) > 8 << 20:
        raise ValueError("oversized recording")
    info = match_report(data)
    if not info.get("recording_key") or info["recording_key"] not in recording_keys(report):
        raise ValueError("no verified recording link")
    graph = None
    try:
        graph = recording_graph(data)
    except ValueError as exc:
        if "no graph" not in str(exc).lower():
            raise
    else:
        metadata = graph["meta"]
        field = "first_bot_incident" if metadata["cause"] >= 0 else "end_of_match_graph"
        info[field] = reconstruct(graph)
        info["decision_coverage"] = {
            "recorded_choices": metadata["choices"], "discarded_choices": metadata["discarded"],
            "graph_changes_lost": metadata["missed_changes"],
            "retained_choices_on_page_across_matches": sum(e["event"] == "CHOICE" for e in report["timeline"]),
        }
    linked = list(recording_rows(report, info["recording_key"], info["map"], info["engine"], info["authority"]))
    from recording_trace import check_traversals
    analysis = replay(linked)
    info["choice_samples_in_linked_window"] = len(analysis["decisions"])
    info["traversal_evidence"] = check_traversals(data, analysis["traversals"], graph)
    return info


def symbolicate(report, map_path, version, image_base=None):
    """Find preceding symbols in a matching Windows LLD map or ELF/Mach-O nm listing."""
    if f"{fnv(version):08x}" != report["build"]:
        raise ValueError("release string does not match the report")
    windows = report["platform"] == "windows"
    if windows and image_base is not None:
        raise ValueError("the Windows image base comes from the LLD map")
    if not windows and (image_base is None or not 0 <= image_base < 1 << 64):
        raise ValueError("supply the linked image base of the matching binary")
    wanted = {v for v in [report["rva"], *report["stack_rvas"]] if v}
    address, best, recognised = image_base, {}, False
    with Path(map_path).open(encoding="utf-8", errors="replace") as f:
        for line in f:
            if windows:
                if "Preferred load address is" in line:
                    address = int(line.split()[-1], 16)
                if address is None or not re.match(r"\s*[0-9a-fA-F]+:[0-9a-fA-F]+\s", line):
                    continue
                parts = line.split()
                if len(parts) < 4 or not re.fullmatch(r"[0-9a-fA-F]{8,16}", parts[2]):
                    continue
                start, name = int(parts[2], 16) - address, parts[1]
            else:
                # Only text symbols. Ignore undefined entries and globals in data segments.
                match = re.fullmatch(r"\s*([0-9a-fA-F]{1,16})\s+[Tt]\s+(.+)", line.rstrip())
                if not match:
                    continue
                start, name = int(match[1], 16) - address, match[2]
            if not 0 <= start < 1 << 32:
                continue
            recognised = True
            for rva in wanted:
                if start <= rva and (rva not in best or start > best[rva][0]):
                    best[rva] = start, name
    if not recognised:
        raise ValueError("unrecognised symbols or wrong image base")
    return {hex(rva): {"nearest_symbol": name, "offset": rva - start}
            for rva, (start, name) in best.items()}


# These predicates reproduce decisions the observer can make on a bounded numeric trace. They do
# not rerun physics, rendering or networking. A symptom is never proof of its underlying cause.
def symptom(name, values):
    a, b, c, d = values
    if name == "FAILURE":
        return {1: "simulation_failure", 2: "crossing_failure", 3: "navigation_stall",
                4: "false_landing", 5: "stuck", 13: "no_route"}.get(a, "failure")
    if name == "GPU_ERROR":
        return "graphics_error"
    if name == "BLOCK":
        return "progress_block"
    if name == "SCRIPT_ERROR":
        return "script_failure"
    if name == "CHECKSUM" and d == 2 and not b:
        return "simulation_out_of_sync"
    if (name == "CHECKSUM" and d) or (name == "VERIFY" and d & 7):
        return "determinism_failure"
    if name == "SAVE" and (a == 2 and c != d or a == 3 and not c):
        return "save_failure"
    if name == "FRAME" and a >= 300000:
        return "frame_gap"
    if name == "TICK" and a >= 300:
        return "simulation_gap"
    if name == "THREAD" and a == 1:
        return "heartbeat_gap"
    if name == "DISCONNECT":
        return "disconnect"
    if name == "ALLOCATION" and not b:
        return "allocation_failure"
    if name == "STREAM" and a:
        return "stream_timeout" if d else "stream_error"
    if name == "TRAVERSAL" and a == 3:
        return "crossing_failure"
    if name == "REPLICATION" and not a:
        return "replicated_fire_rejected"
    if name == "POSITION" and d:
        return "warp"
    if name == "CHECKPOINT" and a == 2:
        return "checkpoint_cancelled"
    if name == "AUDIO":
        return {1: "audio_underrun", 2: "audio_device_lost", 4: "audio_recovery_failed"}.get(a)
    if name == "PEER" and d >= 50:
        return "loss_at_least_5_percent"
    if name == "UPLOAD" and not 200 <= c < 300:
        return "upload_failed"
    if name == "CAPTURE":
        return {4: "recording_size_limit", 5: "recording_read_failure", 7: "graph_size_limit",
                9: "recording_buffer_overflow", 10: "recording_chunk_limit", 11: "recording_write_failure",
                12: "recording_tail_failure", 13: "recording_chunk_invalid"}.get(a)
    if name == "QUALITY" and b:
        return "recording_truncated"
    if name == "STORAGE" and b:
        return "storage_status"
    if name == "REJECT":
        return "filtered_input"
    if name == "VOICE" and b > c:
        return "voice_drop"
    if name == "ENTITY" and d:
        return "replication_error"
    if name == "JOIN" and b >= 400:
        return "join_failure"
    if name == "RESTORE" and not b:
        return "restore_unsuccessful"
    if name == "INCIDENT" and 0 < b < len(EVENTS):
        return "incident_" + EVENTS[b].lower()
    return None


def replay(rows):
    """Rebuild ordered observations without interpolating missing samples or mixing matches."""
    context, issues, crossings, movements = {}, [], {}, {}
    domains, by_event, phases = Counter(), Counter(), Counter()
    legs, samples, choices = [], [], {}
    fire, open_shots = [], {}
    detached = Counter()
    previous = segment = 0
    map_id = mode = sink = None
    for seq, ms, tick, name, values in rows:
        if (type(seq) is not int or seq <= previous or seq > 0xffffffff or name not in DOMAIN or
                type(ms) is not int or not 0 <= ms < 2**32 or type(tick) is not int or
                not -2**31 <= tick < 2**31 or len(values) != 4 or
                not all(type(v) is int and -2147483648 <= v < 2147483648 for v in values)):
            raise ValueError("invalid ordered replay")
        gap = previous + 1 != seq
        if gap or name in ("MAP", "WORLD"):
            context.clear()
            crossings.clear()
            open_shots.clear()
            segment += 1
            if gap:
                map_id = mode = sink = None
        previous = seq
        domains[DOMAIN[name]] += 1
        by_event[name] += 1
        a, b, c, d = values
        if name == "MAP":
            map_id, mode = a, b
        elif name == "WORLD":
            mode, map_id = a, b
        elif name == "AUDIO":
            if a == 0:
                sink = b
            elif a in (2, 4):
                sink = 0
            elif a == 3:
                sink = 1
        near_without_credit = None
        if name in ("WEAPON", "DAMAGE", "RESOLUTION") and a & (1 << 24) and not a & 16:
            player, shot = a & 15, (a >> 8) & 65535
            key = (player, shot, c if name == "DAMAGE" else b)
            if name == "WEAPON":
                if key in open_shots:
                    open_shots[key]["status"] = "identifier_reused"
                record = dict(seq=seq, tick=tick, map=map_id, player=player, shot=shot, weapon=b,
                              target=c, error_tenths=d, status="pending_or_missing")
                fire.append(record)
                open_shots[key] = record
            elif key not in open_shots:
                detached[name] += 1
            elif name == "DAMAGE":
                open_shots[key].update(victim=b, delay_ticks=d, credit_seq=seq)
            else:
                record = open_shots.pop(key)
                record.update(resolution_seq=seq, closed_tick=tick, state=c, resolved_victim=d)
                if (c & 4 or bool(c & 1) != ("credit_seq" in record) or
                        (c & 1 and (d != record["victim"] or c & 128)) or (not c & 1 and d != -1)):
                    record["status"] = "inconsistent_evidence"
                else:
                    record["status"] = "credited" if c & 1 else "incomplete" if c & 128 else "no_credit"
                    # Match the baseline BREC rule. A visibility bit alone can cover an
                    # enemy far from the reticle. A missing launch cannot qualify either.
                    if (record["status"] == "no_credit" and c & 32 and 0 <= record["target"] < 16
                            and 0 <= record["error_tenths"] < 10):
                        near_without_credit = record
        if name == "TRAVERSAL":
            if a == 1:
                crossings[b] = (c, d, tick)
            elif a in (2, 3):
                start = crossings.get(b)
                leg = dict(player=b, outcome="landed" if a == 2 else "failed",
                           kind=c, start=start, tick=tick, map=map_id)
                if a == 3:
                    leg["reason"] = d
                else:
                    leg["duration"] = d
                legs.append(leg)
        if name in ("LOCAL_MOTION", "CONTROL", "SPEED", "TRAIT") and tick >= 0:
            k = (segment, tick, a)
            if name == "LOCAL_MOTION":
                movements[k] = {}
            if k in movements:
                movement = movements[k]
                movement[name] = values[1:]
                if len(movement) == 4:
                    x, y, identity = movement["CONTROL"]
                    samples.append(dict(tick=tick, seq=seq, map=map_id, slot=a, segment=segment,
                                        source={1: "local", 2: "remote"}.get(identity >> 16, "unspecified"),
                                        unit=identity & 65535, move_x1000=[x, y],
                                        position_x100=movement["LOCAL_MOTION"], velocity_x100=movement["SPEED"],
                                        traits_and_seat=movement["TRAIT"]))
                    del movements[k]
        if name in ("ROUTE", "BOT_VIEW", "CHOICE", "GOAL", "PATH", "PLAN", "TEAM", "COMMIT", "TEMPER", "SIGHT"):
            context.setdefault(a, {})[name] = [seq, tick, *values[1:]]
        if name == "CHOICE":
            choices[segment, tick, a] = dict(player=a, tick=tick, map=map_id, selected=b, best=c, reason=d, options=[])
        if name == "CANDIDATE":
            choice = choices.get((segment, tick, a & 255))
            if choice:
                choice["options"].append(dict(index=(a >> 8) & 255, kind=a >> 16, base_x100=b,
                                               personality_x100=c, score_x100=d, other_x100=d-b-c))
        why = "near_aim_without_credit" if near_without_credit else symptom(name, values)
        if why:
            # Earlier pages also recorded silent clock padding. There is no device evidence in it.
            if why == "audio_underrun" and sink in (0, 2):
                why = "silent_output_padding"
            item = {"seq": seq, "ms": ms, "tick": tick, "symptom": why, "map": map_id, "mode": mode}
            if near_without_credit:
                item.update({k: near_without_credit[k] for k in ("player", "weapon", "shot", "target", "error_tenths")})
                item["fire_sequence"] = near_without_credit["seq"]
            if name == "FRAME":
                if b in (1, 2, 3):
                    phase = {1: "menu_or_startup", 2: "first_30_ticks", 3: "in_map"}[b]
                    item.update(map=d, mode=c)
                elif map_id is None:
                    phase = "unknown"
                elif map_id < 0 or tick < 0:
                    phase = "menu_or_startup"
                else:
                    phase = "first_30_ticks" if tick < 30 else "in_map"
                phases[phase] += 1
                item.update(phase=phase, gap_us=a)
            if (name == "FAILURE" and a > 1) or name == "TRAVERSAL":
                item["preceding_bot_samples"] = context.get(b, {}).copy()
                item["last_observed_leg"] = crossings.get(b)
            if name == "VERIFY":
                item["mismatches"] = [label for bit, label in enumerate(("update", "game_time", "random_state"))
                                      if d & (1 << bit)]
            issues.append(item)
        if name == "TRAVERSAL" and a in (2, 3):
            crossings.pop(b, None)
    return {"symptoms": issues, "domains": dict(domains), "events": dict(by_event),
            "frame_gap_phases": dict(phases), "traversals": legs, "decisions": list(choices.values()),
            "complete_motion_samples": len(samples), "movement": samples,
            "human_shots": fire, "unlinked_shot_events": dict(detached)}


def trace(report, full=False):
    retained = set(report["incident"]["retained"])
    return [[e["seq"], e["ms"], e["tick"], e["event"], e["raw"]]
            for e in report["timeline"] if full or not retained or e["seq"] in retained]


def write_case(path, report):
    rows = trace(report)[-964:]
    case = {"format": "H3DX-case-1", "session": report["session"], "build": report["build"],
            "state": report["state"], "fault": report["fault"], "rva": report["rva"],
            "anchor": report["incident"]["seq"], "rows": rows, "expected": replay(rows)}
    with Path(path).open("x", encoding="utf-8") as out:
        json.dump(case, out, separators=(",", ":"))


def check_case(path):
    if path.stat().st_size > 2 << 20:
        raise ValueError("case too large")
    case = json.loads(path.read_bytes())
    if case.get("format") != "H3DX-case-1" or len(case["rows"]) > 964:
        raise ValueError("unsupported incident")
    actual = json.loads(json.dumps(replay(case["rows"])))
    if actual != case["expected"]:
        raise ValueError("diagnostic replay changed")
    return actual


def coverage(seen, counts=None, details=None):
    """Presence of evidence by event type. A zero count is not evidence that a test ran."""
    supported = set(DOMAIN if counts is None else counts)
    observed = {k for k, v in (counts or {}).items() if v} | seen
    result = {}
    for key, names in DOMAINS.items():
        kinds = set(names.split())
        item = dict(declared_types=len(kinds), retained=sorted(kinds & seen),
                    absent=sorted(kinds - seen), counter_only=sorted((kinds & observed) - seen),
                    unseen=sorted((kinds & supported) - observed), unsupported=sorted(kinds - supported))
        if counts is not None and details is not None:
            item["calls"] = sum(counts.get(k, 0) for k in kinds)
            item["rows"] = sum(details.get(k, 0) for k in kinds)
        result[key] = item
    return result


def new_evidence():
    return dict(launches=0, calls=Counter(), rows=Counter(), metrics=Counter())


def evidence_summary(evidence):
    calls, rows, metrics = (evidence[k] for k in ("calls", "rows", "metrics"))
    areas = coverage(set(rows), calls, rows)
    return dict(launches=evidence["launches"], declared_events=len(DOMAIN),
                supported_events=len(calls), retained_events=len(rows),
                declared_metrics=len(METRICS), supplied_metrics=len(metrics),
                missing_metrics=sorted(set(METRICS) - set(metrics)),
                areas_with_rows=sum(bool(v["retained"]) for v in areas.values()),
                areas_with_all_types=sum(not v["absent"] for v in areas.values()), areas=areas)


def tally_unique(intervals, timeline, rows):
    # A periodic page includes older pinned observations. Count each sequence once,
    # including late evidence from a hole inside a previously observed range.
    i = 0
    for e in timeline:
        seq = e["seq"]
        while i < len(intervals) and intervals[i][1] < seq:
            i += 1
        if i == len(intervals) or seq < intervals[i][0]:
            rows[e["event"]] += 1


def session_index(paths):
    grouped = defaultdict(list)
    for path in paths:
        folder = path / "diagnostics" if (path / "diagnostics").is_dir() else path
        files = sorted(folder.glob("*.h3d*")) if folder.is_dir() else [folder]
        for file in files:
            if file.name.endswith((".h3d", ".h3d.gz")):
                data = read_raw(file)
                if struct.unpack_from("<5I", data) == (0x58443348, 1, 32768, 0, 6):
                    continue
                h = header(data)
                grouped[(token(h[5], h[6]), h[26], h[7])].append((h[16], h[12], h[4] != 1, file))
    return grouped


def merge_ranges(intervals, sequences):
    """Count the union of retained sequence numbers without expanding potentially huge holes."""
    new = []
    for seq in sequences:
        if new and seq == new[-1][1] + 1:
            new[-1][1] = seq
        else:
            new.append([seq, seq])
    result = []
    for lo, hi in sorted(intervals + new):
        if result and lo <= result[-1][1] + 1:
            result[-1][1] = max(hi, result[-1][1])
        else:
            result.append([lo, hi])
    return result


def pairs(report, paired):
    # Match keys can change within a launch. Never assign a previous match the last key
    # in the header. The retained participant marker or an explicit checkpoint is required.
    key, previous, marker_tick = None, 0, None
    for e in report["timeline"]:
        name, (a, b, c, d) = e["event"], e["raw"]
        if e["seq"] != previous + 1 or name in ("MAP", "WORLD"):
            key = None
        previous = e["seq"]
        if name == "PARTICIPANT":
            key, marker_tick = token(a, b), e["tick"]
        elif name == "VERIFY":
            # The native observer emits a new marker before each check. A stale marker
            # after a ring wrap must never match two unrelated games.
            if key and marker_tick == e["tick"]:
                paired[(key, a, d & 48)][report["session"]] = (b, c, bool(d & 8))
            key = None


def compare_pairs(paired):
    # Key by both the update and evidence type. An observed object difference alone never
    # relabels an engine verification as a failure.
    result = {"paired_updates": 0, "unpaired_updates": 0, "different_verify_inputs": [],
              "motion": {"paired": 0, "unpaired": 0, "differences": []},
              "position_vitality": {"paired": 0, "unpaired": 0, "differences": []}}
    for (key, update, mode), players in sorted(paired.items()):
        hosts = [v for v in players.values() if v[2]]
        clients = [v for v in players.values() if not v[2]]
        layer = {16: "motion", 32: "position_vitality"}.get(mode)
        if mode and not layer:
            continue
        enough = len(hosts) == 1 and bool(clients)
        difference = enough and any(v[:2] != hosts[0][:2] for v in clients)
        if layer:
            result[layer]["paired" if enough else "unpaired"] += 1
            if difference:
                result[layer]["differences"].append([key, update])
        else:
            result["paired_updates" if enough else "unpaired_updates"] += 1
            if difference:
                result["different_verify_inputs"].append([key, update])
    return result


def interval(k, n):
    # Wilson 95% interval for the proportion of launches with an observation.
    if not n:
        return [None, None]
    z = 1.96
    p = k / n
    centre = (p + z*z/(2*n)) / (1 + z*z/n)
    radius = z * sqrt((p * (1-p) + z*z/(4*n))/n) / (1 + z*z/n)
    return [max(0.0, centre - radius), min(1.0, centre + radius)]


def compare(left, right, minimum=30):
    out = {}
    # An active page can become a fault or normal exit on the next launch. Do not compare
    # differently censored launches, or count an active report as a successful completion.
    lcount = left.get("completed_affected", left["affected"])
    rcount = right.get("completed_affected", right["affected"])
    for symptom_name in sorted(set(left["affected"]) | set(right["affected"])):
        n, m = left.get("completed", left["sessions"]), right.get("completed", right["sessions"])
        a, b = lcount.get(symptom_name, 0), rcount.get(symptom_name, 0)
        lo, hi = interval(a, n), interval(b, m)
        result = "inconclusive"
        if min(n, m) < minimum:
            result = "insufficient_launches"
        elif hi[0] > lo[1]:
            result = "more_often"
        elif hi[1] < lo[0]:
            result = "less_often"
        out[symptom_name] = {"counts": [a, b], "denominators": [n, m],
                             "wilson95": [lo, hi], "signal": result, "newly_observed": not a and b > 0}
    return out


def new_group():
    return {"sessions": 0, "pages": 0, "affected": Counter(), "outcomes": Counter(),
            "event_totals": Counter(), "diagnostic_modes": Counter(), "hardware": Counter(),
            "completed": 0, "completed_affected": Counter(), "observed_ms": 0,
            "page_samples": Counter(), "event_types_seen": Counter(), "retained_types": Counter(),
            "completed_ms": 0, "collection": Counter(), "capture_peak_us": 0,
            "frame_histogram": [0] * 32, "worst_us": 0, "sequences": 0, "retained": 0, "coalesced": 0,
            "quality": Counter(), "configuration_symptoms": defaultdict(Counter),
            "evidence": defaultdict(new_evidence)}


def review(paths, baseline=None, current=None):
    grouped = session_index(paths)
    if not grouped:
        raise ValueError("no non-revoked H3DX reports found")
    groups = defaultdict(new_group)
    failures = Counter()
    seen, paired = set(), defaultdict(dict)
    all_calls, all_rows = Counter(), Counter()
    for (session, _, _), pages in grouped.items():
        intervals, symptoms, warnings = [], set(), set()
        retained_types, unique_rows = set(), Counter()
        silent_only = False
        last, prior = None, None
        for _, _, _, path in sorted(pages):
            r = decode(read_raw(path))
            if last and (r["sequence"] < last["sequence"] or r["mode"] != last["mode"]):
                raise ValueError("inconsistent session")
            if prior:
                clash = any(e["seq"] in prior and prior[e["seq"]] != e for e in r["timeline"])
                if clash:
                    raise ValueError("different events have the same session sequence")
            prior = {e["seq"]: e for e in r["timeline"]}
            tally_unique(intervals, r["timeline"], unique_rows)
            intervals = merge_ranges(intervals, prior)
            retained_types.update(e["event"] for e in r["timeline"])
            result = replay(trace(r, full=True))
            for it in result["symptoms"]:
                why = it["symptom"]
                if why == "silent_output_padding":
                    silent_only = True
                else:
                    symptoms.add(why)
                    if "phase" in it:
                        symptoms.add("frame_gap_" + it["phase"])
            warnings.update(r["warnings"])
            pairs(r, paired)
            last = r
        # All counters are cumulative for one launch. Never sum periodic snapshots of the same launch.
        r = last
        group = groups[f'{r["version"]}/{r["build"]}/{r["platform"]}']
        hw = r["hardware"]
        config = f'{hw["vendor"]:04x}.{hw["device"]:04x}.{hw["driver"]}.{hw["renderer"]}'
        group["sessions"] += 1
        group["pages"] += len(pages)
        group["hardware"][config] += 1
        group["diagnostic_modes"][r["mode"]] += 1
        evidence = group["evidence"][r["mode"]]
        evidence["launches"] += 1
        evidence["calls"].update(r["event_counts"])
        evidence["rows"].update(unique_rows)
        evidence["metrics"].update(r["counters"].keys())
        all_calls.update(r["event_counts"])
        all_rows.update(unique_rows)
        group["outcomes"][r["state"]] += 1
        seen.update(retained_types)
        group["retained_types"].update(retained_types)
        group["event_types_seen"].update(k for k, count in r["event_counts"].items() if count)
        group["event_totals"].update(r["event_counts"])
        group["observed_ms"] += r["elapsed_ms"]
        for key in ("RECORD_ATTEMPTS", "RECORD_COMPLETE", "RECORD_OMISSIONS", "RECORD_DROPS",
                    "UPLOAD_ATTEMPTS", "UPLOAD_FAILED", "UPLOAD_RETRIED", "UPLOAD_SUCCESS",
                    "TELEMETRY_ERRORS", "CAPTURE_SAMPLES", "CAPTURE_US", "INCIDENTS",
                    "INCIDENTS_SUPPRESSED", "INCIDENTS_REPLACED", "VERIFICATIONS"):
            group["collection"][key] += r["counters"].get(key, 0)
        for key in ("overflow", "contention", "capture_errors", "clip_busy", "invalid_value_candidates",
                    "invalid_pending", "queue_attempts", "recovered_pages"):
            group["page_samples"][key] += r[key]
        group["capture_peak_us"] = max(group["capture_peak_us"], r["counters"].get("CAPTURE_WORST_US", 0))
        group["sequences"] += r["sequence"]
        group["retained"] += sum(hi - lo + 1 for lo, hi in intervals)
        group["coalesced"] += r["coalesced"]
        group["quality"].update(warnings)
        if r["state"] in ("fault", "watchdog", "interrupted"):
            symptoms.add(r["state"])
        if r["state"] in ("exit", "normal") and r["exit"]:
            symptoms.add("nonzero_exit")
        if r["state"] in ("fault", "watchdog"):
            address = r["rva"] or next(iter(r["stack_rvas"]), 0)
            failures[f'{r["platform"]}/{r["build"]}/{r["state"]}/{r["fault"]:08x}/{address:08x}'] += 1
        for name, key in (("GPU_ERRORS", "graphics_error"), ("CHECKSUM_ERRORS", "simulation_out_of_sync"),
                          ("CROSS_FAILED", "crossing_failure"), ("UPLOAD_FAILED", "upload_failed"),
                          ("AUDIO_UNDERRUNS", "audio_underrun"), ("RECORD_DROPS", "recording_truncated"),
                          ("WARPS", "warp"), ("MEMORY_FAILURES", "allocation_failure"),
                          ("SCRIPT_FAILURES", "script_failure"), ("VOICE_DROPS", "voice_drop"),
                          ("DISCONNECTS", "disconnect"), ("STREAM_FAILURES", "stream_error")):
            if r["counters"].get(name) and not (name == "AUDIO_UNDERRUNS" and silent_only):
                symptoms.add(key)
        if r["counters"].get("FRAME_WORST_US", 0) >= 300000:
            symptoms.add("frame_gap")
        group["affected"].update(symptoms)
        if r["state"] != "active":
            group["completed"] += 1
            group["completed_ms"] += r["elapsed_ms"]
            group["completed_affected"].update(symptoms)
        group["configuration_symptoms"][config].update(symptoms)
        group["worst_us"] = max(group["worst_us"], r["counters"].get("FRAME_WORST_US", 0))
        for i, count in enumerate(r["frame_histogram"]):
            group["frame_histogram"][i] += count
    for group in groups.values():
        group["evidence"] = {mode: evidence_summary(values) for mode, values in group["evidence"].items()}
        group["missing_sequences"] = group["sequences"] - group["retained"]
        group["frames"] = frame_quantiles(group["frame_histogram"], group["worst_us"])
        group["retention_fraction"] = group["retained"] / group["sequences"] if group["sequences"] else None
        col = group["collection"]
        group["sampled_capture_mean_us"] = col["CAPTURE_US"] / col["CAPTURE_SAMPLES"] if col["CAPTURE_SAMPLES"] else None
        group["absent_types"] = sorted(set(DOMAIN) - set(group["event_types_seen"]))
        group["observed_without_detail"] = sorted(set(group["event_types_seen"]) - set(group["retained_types"]))
    result = {"groups": groups, "fault_groups": failures, "coverage": coverage(seen, all_calls, all_rows),
              "observed_event_types": len(seen), "verification": compare_pairs(paired),
              "scope": "Received opt-in launches. Snapshot loss and selection affect rates. A launch is not a unique player."}
    if baseline or current:
        if baseline not in groups or current not in groups or baseline == current:
            raise ValueError("choose two distinct observed build/platform groups")
        if baseline.split("/")[-1] != current.split("/")[-1]:
            raise ValueError("compare the same platform")
        result["comparison"] = compare(groups[baseline], groups[current])
        result["comparison_scope"] = ("Final reports only. Active sessions are censored. Review exposure, "
                                      "hardware and retention before interpreting an association as a regression.")
    return result


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("paths", type=Path, nargs="+", help="H3DX pages, diagnostics directories or an exported case")
    p.add_argument("--recording", type=Path, help="verify and join one linked Full Recording")
    p.add_argument("--session", action="store_true", help="decode one full retained timeline")
    p.add_argument("--coverage", action="store_true", help="only show event availability by build, area and sharing mode")
    p.add_argument("--export", type=Path, help="write an incident regression case from one page")
    p.add_argument("--replay", action="store_true", help="check one exported incident against its expected findings")
    p.add_argument("--symbols", type=Path, help="Windows LLD map or Linux/macOS nm -n listing for a single page")
    p.add_argument("--symbol-version", help="exact embedded release string of the matching executable")
    p.add_argument("--image-base", type=lambda value: int(value, 0),
                   help="linked address of first ELF PT_LOAD or Mach-O __TEXT (e.g. 0x100000000)")
    p.add_argument("--baseline", help="version/build/platform from a review")
    p.add_argument("--current", help="comparison version/build/platform")
    args = p.parse_args()
    if args.coverage:
        if args.session or args.export or args.symbols or args.replay or args.recording or args.baseline or args.current:
            p.error("use --coverage on its own with one or more inputs")
        reports = review(args.paths)
        output = {name: group["evidence"] for name, group in reports["groups"].items()}
    elif args.session or args.export or args.symbols or args.replay or args.recording:
        if len(args.paths) != 1:
            p.error("this operation needs one page or case")
        if args.replay:
            output = check_case(args.paths[0])
        else:
            output = decode(read_raw(args.paths[0]))
            output["analysis"] = replay(trace(output, full=True))
            if args.recording:
                output["recording"] = join_recording(output, args.recording)
            if args.symbols:
                if not args.symbol_version:
                    p.error("provide --symbol-version with --symbols")
                output["symbols"] = symbolicate(output, args.symbols, args.symbol_version, args.image_base)
            if args.export:
                write_case(args.export, output)
            if not args.session:
                output.pop("timeline")
    else:
        output = review(args.paths, args.baseline, args.current)
    print(json.dumps(output, sort_keys=True))


if __name__ == "__main__":
    try:
        main()
    except (ValueError, KeyError, OSError, EOFError, TypeError, struct.error, zlib.error) as exc:
        sys.exit(f"diagnostic review failed: {exc}")
