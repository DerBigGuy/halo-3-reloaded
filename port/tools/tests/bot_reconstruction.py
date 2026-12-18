"""Exercise the actual C++ navigation and decision writer, then independently replay its output."""
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from hit_evidence import BREC, decode
from bot_reconstruction import recording_graph, reconstruct, route
from incident_clip import clip
from recording_trace import SELF, WORLD, OTHER, SHOT, legacy_totals, check_traversals, compare_path
import struct


def baseline_chunk(payload, authority=1, index=0):
    return BREC.pack(b"BREC", 1, 44, 310, 2, 1, 123, index, 0, authority, 1, len(payload),
                     0, SELF.size, WORLD.size, OTHER.size, 20, 40, SHOT.size) + payload


def check_motion():
    data = bytearray()
    for tick in range(7):
        sample = bytearray(SELF.size)
        struct.pack_into("<BBHi3f", sample, 0, 1, int(tick in (0, 6)), 0, tick, tick/6, 0, 1 if tick == 3 else 0)
        data.extend(sample)
        if tick % 3 == 0:
            data.extend(WORLD.pack(2, 1, 0, tick))
            data.extend(OTHER.pack(1, 64, 100, 40, 5, 0, 0, 255, 255, 1, 0))
    data.extend(SHOT.pack(5, 0, 32, -1, 4, 1, 11, 1, 150, 7, 10, 4, 0))
    data.extend(SHOT.pack(5, 1, 36, -1, 4, 1, 11, 0, 150, 7, 10, 4, 0))
    raw = baseline_chunk(data)
    shots = legacy_totals(raw)
    assert shots["samples"]["bot_positions"] == 3 and shots["samples"]["shot_records"] == 2
    assert shots["host_weapon_counts"][11]["visible_within_one_degree_without_credit"] == 1
    assert not legacy_totals(baseline_chunk(data, 0))["host_weapon_counts"]
    legs = [dict(player=i, outcome="landed", start=(82, 102, 0), tick=6) for i in range(3)]
    local, world, missing = check_traversals(raw, legs)
    assert local["coverage"] == "continuous" and local["airborne_observed"] and local["grounded_end"]
    assert local["height_above_first"] == 1 and local["net_displacement"] == 1
    assert world["flag"] == "reported_landing_with_little_displacement" and world["grounded_end"] is None
    assert missing["coverage"] == "incomplete" and "flag" not in missing
    assert not check_traversals(baseline_chunk(data, 0), legs)
    choice = {"tick": 0, "slot": 0, "destination": (1, 0, 0), "path": []}
    assert compare_path(raw, choice)["distance_to_destination"] == [1, 0]
    for bad in (raw[:-1], baseline_chunk(data[:-1]), baseline_chunk(data, index=4),
                baseline_chunk(WORLD.pack(2, 1, 0, 5)), baseline_chunk(b"\xff")):
        try:
            legacy_totals(bad)
        except ValueError:
            continue
        raise AssertionError("malformed motion recording was accepted")


check_motion()


def chunk(i, data):
    return BREC.pack(b"BREC", 1, 44, 310, 2, 1, 123, i, 0, 1, 1, len(data),
                     0, 67, 8, 14, 20, 40, 16) + data


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    exe, out = root/"fixture.exe", root/"nav"
    subprocess.run(["clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-D_CRT_SECURE_NO_WARNINGS",
                    str(Path(__file__).with_suffix(".cpp")), "-o", exe], check=True)
    subprocess.run([exe, out], check=True)
    base = chunk(0, bytes([3])+bytes(19))
    data = base + chunk(1, out.read_bytes())
    g = recording_graph(data)
    r = reconstruct(g)
    assert r["invalid_scores"] == 0 and r["choice"]["age"] == 5 and r["choice"]["subject"] == 7
    assert r["choice"]["reason_name"] == "kept commitment" and r["choice"]["options"][0]["personality"] == .3
    assert r["choice"]["selected"] != r["choice"]["best"] and r["decision_age_ticks"] == 1
    assert r["shortest_by_edges"] == [1, 3] and r["without_planned_edge"] == []
    assert r["planned_crossings"][0]["distance"] == 5 and r["planned_crossings"][0]["rise"] == 1
    assert g["meta"]["discarded"] == 171 and len(g["choices"]) == 1280
    assert route(g, 0, 3) == [0, 1, 3] and route(g, 3, 0) == [] and route(g, 0, 3, 102) == []
    assert reconstruct(recording_graph(clip(data, 0, 1))) == r
    for bad in (data[:-2], base+chunk(1, out.read_bytes()[:-1]), base+chunk(1, out.read_bytes()+b"!")):
        try:
            decode(bad)
        except ValueError:
            continue
        raise AssertionError("malformed graph was accepted")
    print("Bot graph, revision, commitment, evidence retention and clipping checks passed")
