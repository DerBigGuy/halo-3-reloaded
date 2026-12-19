"""Native recorder, archive, regression and optional local HTTP round trip. No game or live service."""
from collections import defaultdict
import gzip
import hashlib
import io
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
from types import SimpleNamespace

TOOLS = Path(__file__).resolve().parents[1]
ROOT = TOOLS.parents[1]
sys.path.insert(0, str(TOOLS))
if os.name == "nt":
    sys.modules["fcntl"] = SimpleNamespace(flock=lambda *a: None, LOCK_EX=1, LOCK_NB=2)
import game_diagnostics as gd
from diagnostic_schema import DOMAINS, DOMAIN, EVENTS, FIELDS, METRICS, HISTOGRAM_US
from telemetry_collect import collect
from telemetry_sender import send
from telemetry_audit import audit


def contract():
    header = (ROOT / "include/main/port_diagnostics.h").read_text()
    events = re.findall(r"\bPD_([A-Z0-9_]+)", header.split("PD_COUNT")[0])
    metrics = re.findall(r"\bPM_([A-Z0-9_]+)", header.split("PM_COUNT")[0])
    assert tuple(events) == EVENTS[1:] and metrics == METRICS
    assert set(DOMAIN) == set(events) and len(events) == sum(len(v.split()) for v in DOMAINS.values())
    assert all(len(names) <= 4 and len(set(names)) == len(names) for names in FIELDS.values())
    # No decoder-only IDs. Check actual producer sites even in the sparse validation checkout.
    sources = """port/sdk/audio/audio_output.c
port/sdk/d3d/d3d11_backend.cpp
port/sdk/d3d/d3d12_backend.cpp
port/sdk/d3d/vulkan_backend.cpp
port/sdk/d3d/vulkan_device.cpp
port/sdk/input/kbm_bindings.c
port/sdk/input/keyboard_mouse.c
port/sdk/kernel/map_stream.c
port/sdk/kernel/rockall.cpp
port/sdk/kernel/storage.c
port/sdk/online/lan.c
port/sdk/online/live.c
port/sdk/online/mp_bots.cpp
port/sdk/online/mp_bots_diagnostic.inl
port/sdk/online/mp_bots_evidence.inl
port/sdk/online/mp_bots_shots.inl
port/sdk/online/mp_bots_telemetry.inl
port/sdk/online/telemetry_retry.inl
port/sdk/runtime/crash_linux.c
port/sdk/runtime/crash_macos.c
port/sdk/runtime/crash_windows.c
port/sdk/runtime/diagnostics.c
port/sdk/runtime/entry_linux.c
port/sdk/runtime/entry_macos.c
port/sdk/runtime/entry_windows.c
port/sdk/runtime/port_config.c
port/sdk/xam/xam.c
port/sdk/xhv/xhv_voice.c
tu/ailibxbox/squads.cpp
tu/blamlibxbox/aim_assist.cpp
tu/blamlibxbox/character_physics_mode_ground.cpp
tu/blamlibxbox/game.cpp
tu/blamlibxbox/game_achievements.cpp
tu/blamlibxbox/game_engine.cpp
tu/blamlibxbox/game_save.cpp
tu/blamlibxbox/game_state.cpp
tu/blamlibxbox/havok_collision_damage.cpp
tu/blamlibxbox/havok_vehicle_physics.cpp
tu/blamlibxbox/hs_runtime.cpp
tu/blamlibxbox/input_abstraction.cpp
tu/blamlibxbox/player_control.cpp
tu/blamlibxbox/players.cpp
tu/blamlibxbox/scenario_trigger_volumes.cpp
tu/interfacelibxbox/user_interface_window_manager.cpp
tu/networkinglibxbox/network_channel.cpp
tu/networkinglibxbox/network_connection.cpp
tu/networkinglibxbox/replication_control_view.cpp
tu/networkinglibxbox/replication_entity_manager_view.cpp
tu/networkinglibxbox/simulation.cpp
tu/networkinglibxbox/simulation_game_internal.cpp
tu/networkinglibxbox/simulation_game_weapons.cpp
tu/networkinglibxbox/simulation_netstats.cpp
tu/networkinglibxbox/simulation_world.cpp
tu/objectslibxbox/biped_ground_motor_program.cpp
tu/objectslibxbox/motor_tasks_common.cpp
tu/objectslibxbox/projectiles.cpp
tu/objectslibxbox/vehicles.cpp
tu/objectslibxbox/weapons.cpp""".split()
    data = "\n".join((ROOT / source).read_text(encoding="utf-8", errors="replace") for source in sources)
    first_args = re.findall(r"\b(?:PD_EVENT|port_diag_event)\(([^,\n;]*)", data)
    assert set(events) == set(re.findall(r"PD_(\w+)", " ".join(first_args)))
    # Check a producer operation, rather than counting a mention or a read. The six
    # indirect frame counters are also exercised at every boundary by the clock test.
    written = {m for line in data.splitlines()
               if re.search(r"\b(PD_ADD|PD_MAX|PD_INC|set_max|port_diag_add|port_diag_max|PD_STORE)\(", line)
               for m in re.findall(r"\bPM_([A-Z_0-9]+)", line)}
    frame_bins = {"FRAME_16", "FRAME_33", "FRAME_50", "FRAME_100", "FRAME_250", "FRAME_OVER250"}
    assert not set(metrics) - written - frame_bins
    bounds = data.split("edges[PD_BUCKETS - 1] = {")[1].split("};")[0]
    assert tuple(map(int, re.findall(r"\d+", bounds))) == HISTOGRAM_US


def compile_probes(root):
    flags = ["clang", "-O0", "-Wall", "-Wextra", "-Werror", "-D_CRT_SECURE_NO_WARNINGS"]
    source = Path(__file__).with_name("diagnostics.c").resolve()
    subprocess.run([*flags, source, "-o", root/"recorder.exe"], check=True)
    subprocess.run([*flags, source.with_name("telemetry_retry.c"), "-o", root/"retry.exe"], check=True)
    subprocess.run([root/"retry.exe"], cwd=root, check=True)
    subprocess.run(["clang++", "-std=c++17", *flags[1:], "-I", ROOT/"include",
                    source.with_name("diagnostic_world.cpp"), "-o", root/"objects.exe"], check=True)
    subprocess.run([root/"objects.exe"], cwd=root, check=True)
    # Compile the shipping gzip encoder, Live worker job and acknowledgement parser. Only the
    # account, TLS transport and storage are stand-ins. The server smoke test receives these bytes.
    live = (ROOT/"port/sdk/online/live.c").read_text(encoding="utf-8")
    c = root / "upload.c"
    c.write_text('#define main recorder_main\n#include "' + source.as_posix() + '"\n#undef main\n' + r"""
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
#define lan_host_pages_alloc malloc
#define lan_host_pages_free(p, n) free(p)
#define str_len strlen
typedef struct { char token[8]; } live_account;
static struct { int use_tls; struct { u32 generation; } users[1]; int stop_heartbeat; } g_live;
static void live_host_lock(void) {}
static void live_host_unlock(void) {}
static int snapshot_account_locked(int i, live_account *out) { assert(i == 0); strcpy(out->token, "fixture"); return 1; }
static unsigned calls;
static int live_http_request_raw(const char *method, const char *path, const u8 *gz, u32 len, const char *mime,
    const char *encoding, int extra, const char *token, char *reply, unsigned cap) {
    assert(!strcmp(method, "POST") && !strcmp(path, "/xlive/v1/diagnostics"));
    assert(!strcmp(encoding,"gzip") && !strcmp(mime,"application/octet-stream") && !extra && token[0]);
    assert(len > 8 && len <= PD_GZIP_LIMIT);
    ++calls;
    if (calls == 1) return 503;
    u32 crc;
    memcpy(&crc, gz+len-8, sizeof(crc));
    snprintf(reply, cap, "{\"received\":%u}", calls == 2 ? crc ^ 1 : crc);
    if (calls == 3) assert(!port_storage_data_write("wire.gz", gz, len));
    return 200;
}
""" + live[live.index("static const char *skip_ws"):live.index("static int json_read_string")]
        + live[live.index("static int json_read_uint"):live.index("// ---- global Live state")]
        + live[live.index("#define LIVE_GZIP_BLOCK"):live.index("typedef struct {", live.index("static int live_gzip_compress"))]
        + live[live.index("static int diagnostics_queued;"):live.index("static void diagnostic_poll(u64 now)\n{")]
        + live[live.index("static int live_pack_recording"):live.index("static PORT_MS_ABI void bot_recording_upload_job")]
        + r"""
int main(int argc, char **argv) {
    if (argc == 2) {
        static u8 raw[1024*1024], gz[1500000];
        FILE *src = fopen(argv[1], "rb");
        assert(src);
        u32 bytes = (u32)fread(raw, 1, sizeof(raw), src);
        assert(bytes < sizeof(raw) && !ferror(src));
        fclose(src);
        u32 offset = 0, start[3], size = 0;
        for (u32 i = 0; i < 3; ++i) {
            u32 payload;
            assert(bytes - offset >= 44);
            memcpy(&payload, raw + offset + 32, 4);
            assert(payload <= bytes - offset - 44);
            start[i] = offset;
            assert(live_brec_chunk(raw, raw + offset, payload + 44, i));
            offset += 44 + payload;
        }
        assert(offset == bytes);
        assert(live_pack_with_graph(raw, bytes, start[1], start[2], gz, sizeof(gz), &size));
        assert(!port_storage_data_write("match.rec.gz", gz, size));
        return 0;
    }
    consent = 2;
    port_diag_boot();
    u32 generation = 9;
    assert(port_diag_enabled() && port_host_entry_kind(k_queue[0]) == PORT_HOST_FILE);
    diagnostic_upload_job(&generation);
    assert(!calls);
    g_live.users[0].generation = generation;
    diagnostic_upload_job(&generation);
    assert(!calls);
    g_live.use_tls = 1;
    consent = 1;
    diagnostic_upload_job(&generation);
    assert(!calls);
    consent = 2;
    diagnostic_upload_job(&generation);
    assert(calls == 1 && port_host_entry_kind(k_queue[0]) == PORT_HOST_FILE);
    diagnostic_upload_job(&generation);
    assert(calls == 2 && port_host_entry_kind(k_queue[0]) == PORT_HOST_FILE);
    diagnostic_upload_job(&generation);
    assert(calls == 3 && port_host_entry_kind(k_queue[0]) == PORT_HOST_MISSING);
    assert(g_page->metric[PM_UPLOAD_FAILED] == 2 && g_page->metric[PM_UPLOAD_SUCCESS] == 1);
    assert(g_page->metric[PM_UPLOAD_RETRIED] == 2 && g_page->latest[PD_UPLOAD].b == 3);
    return 0;
}
""")
    subprocess.run([*flags, c, "-o", root/"upload.exe"], check=True)


def reject(fn):
    try:
        fn()
    except (ValueError, OSError, EOFError):
        return
    raise AssertionError("invalid record accepted")


def check_matrix(data, mode):
    report = gd.decode(data)
    assert report["mode"] == mode
    assert report["history_events"] > 300 and not report["missing_sequences"]
    assert report["version"] == "1.0.0-beta.11" and report["build"] == f'{gd.fnv("v1.0.0-beta.11"):08x}'
    for i, name in enumerate(EVENTS[1:], 1):
        values = [i * 113, -i, i * 7, -i * 29]
        assert any(row["event"] == name and row["raw"] == values and
                   row["values"] == dict(zip(FIELDS[name], values)) for row in report["timeline"]), name
    assert report["counters"] == {name: i + 11 for i, name in enumerate(METRICS)}
    replay = gd.replay(gd.trace(report, full=True))
    assert set(replay["domains"]) == set(DOMAINS)
    assert not any(v["absent"] for v in gd.coverage(set(replay["events"])).values())
    rows = gd.Counter()
    gd.tally_unique([], report["timeline"], rows)
    snapshot = gd.evidence_summary(dict(launches=1, calls=report["event_counts"], rows=rows, metrics=report["counters"]))
    assert snapshot["areas_with_all_types"] == len(DOMAINS) == 23
    assert snapshot["retained_events"] == snapshot["supported_events"] == 127
    assert snapshot["supplied_metrics"] == 96 and not snapshot["missing_metrics"]
    # Deliberately seeded counters describe no real frames. It must be flagged.
    assert "incomplete frame histogram" in report["warnings"]
    return report


def recording_wire(root):
    # Native precision writer and graph writer, then the production client packer.
    from hit_evidence import BREC
    from recording_trace import SELF, WORLD, OTHER, SHOT
    outputs = []
    for name in ("hit_evidence", "bot_reconstruction"):
        target, out = root/(name + ".exe"), root/(name + ".bin")
        subprocess.run(["clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-D_CRT_SECURE_NO_WARNINGS",
                        TOOLS/"tests"/(name + ".cpp"), "-o", target], check=True)
        subprocess.run([target, out] + (["linked"] if name == "hit_evidence" else []), check=True)
        outputs.append(out.read_bytes())

    def chunk(index, payload):
        header = bytearray(BREC.pack(b"BREC", 1, 44, 380, 123456, 1, 1700000000, index, 1, 1, 1, len(payload),
                                    1, SELF.size, WORLD.size, OTHER.size, 20, 40, SHOT.size))
        header[43] = 1
        return bytes(header) + payload

    baseline = SHOT.pack(5, 0, 35, 2, 10, 1, 11, 2, 42, 3, 10, 0, 0)
    raw = chunk(0, baseline) + chunk(1, outputs[0]) + chunk(2, outputs[1])
    src = root / "match.raw"
    src.write_bytes(raw)
    subprocess.run([root/"upload.exe", src], cwd=root, check=True)
    packed = root / "match.rec.gz"
    assert gzip.decompress(packed.read_bytes()) == raw
    return packed


def archive_round_trip(root, wire):
    inbox = root / "server"
    out = root / "archive"
    inbox.mkdir()
    out.mkdir()
    spool = inbox / "diagnostics"
    spool.mkdir()
    data = gzip.decompress(wire.read_bytes())
    check_matrix(data, "share")
    name = hashlib.sha256(data).hexdigest() + ".h3d.gz"
    real_server = "--server" in sys.argv
    if real_server:
        recordings = inbox/"recordings"
        recordings.mkdir()
        packed = recording_wire(root)
        env = {**os.environ, "HALO3_TEST_DIAG_FIXTURE": str(wire), "HALO3_TEST_DIAG_ACCEPTED": str(spool),
               "HALO3_TEST_BREC_FIXTURE": str(packed), "HALO3_TEST_BREC_ACCEPTED": str(recordings)}
        result = subprocess.run(["node", "server/test/smoke.js"], cwd=ROOT, env=env,
                                capture_output=True, text=True, errors="replace")
        if result.returncode:
            print(result.stdout[-600:], result.stderr[-1200:])
            result.check_returncode()
        assert len(list(recordings.iterdir())) == 2
        for item in recordings.iterdir():
            os.utime(item, (100, 100))  # completed recording beyond the collector's grace interval
        print("Local authenticated server and capacity checks passed")
    else:
        (spool / name).write_bytes(gzip.compress(data))
    assert list(spool.iterdir()) == [spool / name]
    payload = io.BytesIO()
    reject(lambda: send(inbox, io.BytesIO(), payload))
    assert (spool / name).exists()
    header, body = payload.getvalue().split(b"\n", 1)
    reply = io.BytesIO()
    assert collect(out, io.BytesIO(header+b"\n"+body+b"[]\n"), reply) == (3 if real_server else 1, len(body))
    assert (spool / name).exists()
    send(inbox, io.BytesIO(reply.getvalue()), io.BytesIO())
    assert not (spool / name).exists()
    stored = out / "diagnostics" / name
    assert gd.read_raw(stored) == data
    check_matrix(gd.read_raw(stored), "share")
    inventory = audit(out)
    assert inventory["total"]["diagnostics"] == 1 and not inventory["total"]["missing_files"]
    if real_server:
        import telemetry_review as tr
        assert not list(recordings.iterdir()) and inventory["total"]["recordings"] == 1
        rec, = (out/"recordings").glob("*.rec.gz")
        assert rec.read_bytes() == packed.read_bytes()
        joined = gd.join_recording(gd.decode(data), rec)
        assert joined["launches"] == {"11 damage observed": 1} and joined["credited_hits"] == 1
        assert joined["decision_coverage"]["recorded_choices"] == 1280
        assert joined["first_bot_incident"]["shortest_by_edges"] == [1, 3]
        result = tr.run(out)
        assert not result["invalid"]
        group, = result["builds"].values()
        assert group["matched_recordings"] == group["graph_recordings"] == 1
        case = root/"linked-server-case"
        extracted = tr.extract(out, hashlib.sha256(rec.read_bytes()).hexdigest()[:20], case, tick=101)
        assert extracted["verified"] and extracted["context_verified"]
        assert tr.check_case(case, details=True)["analysis"]["events"]["ROUTE"] == 1
        print("Native BREC plus diagnostic link, server, archive and offline replay passed")
    stored.write_bytes(stored.read_bytes()[:-1])
    reject(lambda: gd.read_raw(stored))
    assert audit(out)["total"]["bad_digest"] == 1


def check_journey(path):
    r = gd.decode(gd.read_raw(path))
    analysis = gd.replay(gd.trace(r, full=True))
    assert not r["warnings"] and not r["missing_sequences"]
    # An independent, named-field expectation in every domain catches a swapped label or unit.
    examples = {
        "match_results": ("SCORE", "score", 25),
        "bot_navigation": ("TRAVERSAL", "source_or_type", 82),
        "bot_combat": ("BOT_VIEW", "age_ticks", 2),
        "bot_decisions": ("CANDIDATE", "lean", -30),
        "bot_personality_teamwork": ("TEMPER", "team_x100", 83),
        "hit_registration": ("DAMAGE", "delay_ticks", 1),
        "movement": ("LOCAL_MOTION", "y_x100", -55),
        "weapons": ("TRIGGER", "report", 11),
        "objectives": ("OBJECTIVE", "delta_or_task", 1),
        "vehicles": ("WHEEL", "suspension", 2),
        "physics": ("CONTACT", "nz_x1000", 1000),
        "network": ("PEER", "loss_permille", 75),
        "sessions": ("SESSION", "status_or_world", 200),
        "campaign_coop": ("MISSION", "zone", 3),
        "graphics": ("GPU_PASS", "gpu_us", 8123),
        "performance": ("FRAME", "gap_us", 349149),
        "audio_voice": ("AUDIO", "stage", 3),
        "input": ("INPUT_TIME", "poll_to_submit_us", 201),
        "ui": ("UI", "screen", 12345),
        "saves_progression": ("SAVE", "expected_or_flags", 4096),
        "stability": ("RETURN", "exit", 0),
        "hardware": ("GPU", "vendor", 4098),
        "collection": ("UPLOAD", "status", 503),
    }
    assert set(examples) == set(DOMAINS) == set(analysis["domains"])
    for area, (event, field, expected) in examples.items():
        assert DOMAIN[event] == area
        assert any(x["event"] == event and x["values"][field] == expected for x in r["timeline"]), event
    assert analysis["frame_gap_phases"] == {"menu_or_startup": 1, "first_30_ticks": 1}
    leg, = analysis["traversals"]
    assert leg["start"] == (82, 102, 53) and leg["duration"] == 40 and leg["map"] == 320
    option = analysis["decisions"][0]["options"][1]
    assert (option["kind"], option["personality_x100"], option["other_x100"]) == (3, 20, 20)
    movement, = analysis["movement"]
    assert movement["source"] == "local" and movement["unit"] == 1
    assert r["weapons"][11] == [2, 1]
    assert [s["symptom"] for s in analysis["symptoms"]] == [
        "frame_gap", "frame_gap", "loss_at_least_5_percent", "near_aim_without_credit",
        "audio_device_lost", "upload_failed", "save_failure"]
    assert r["incident"]["code"] == "SAVE"
    review = gd.review([path.parents[1]])
    g, = review["groups"].values()
    assert g["retention_fraction"] == 1 and g["completed"] == 1
    assert "frame_gap_in_map" not in g["affected"]
    # Gaps and world changes invalidate old attribution, even within the same launch.
    rows = gd.trace(r, full=True)
    leg_start = next(i for i, row in enumerate(rows) if row[3] == "TRAVERSAL")
    rows.pop(leg_start + 1)
    partial = gd.replay(rows)
    assert not partial["complete_motion_samples"] and partial["traversals"][0]["start"] is None
    verify = next(e for e in r["timeline"] if e["event"] == "VERIFY")
    verify["seq"] += 1
    pairs = defaultdict(dict)
    gd.pairs(r, pairs)
    assert not pairs
    assert gd.compare({"sessions": 160, "completed": 0, "affected": {"fault": 80},
                       "completed_affected": {}}, g)["fault"]["signal"] == "insufficient_launches"


def check_review(folder, shared):
    import telemetry_review as tr
    from hit_evidence import BREC, HEADER
    from recording_trace import SHOT

    archive = folder/"catalog"
    for d in ("recordings", "diagnostics", "receipts", "summaries"):
        (archive/d).mkdir(parents=True, exist_ok=True)
    page = shared.read_bytes()
    assert gd.decode(page)["mode"] == "share"
    name = hashlib.sha256(page).hexdigest() + ".h3d.gz"
    files = {("diagnostics", name): gzip.compress(page)}
    # A second snapshot has overlapping observations of the same recording.
    later = bytearray(page)
    struct.pack_into("<I", later, 12*4, gd.header(page)[12] + 1)
    files["diagnostics", hashlib.sha256(later).hexdigest() + ".h3d.gz"] = gzip.compress(later)
    client = {"version": "1.0.0-beta.11"}
    summary = {"client": client, "authority": True, "combat": {"botMovement": {"crossStarts": 8}}}
    files["summaries", "m310_e2_" + "a"*32 + ".ndjson"] = json.dumps(summary).encode()+b"\n"

    def chunk(n, payload):
        return BREC.pack(b"BREC", 1, 44, 310, 2, 1, 123, n, 0, 1, 1, len(payload),
                         0, 74, 8, 16, 20, 40, SHOT.size) + payload
    raw = chunk(0, SHOT.pack(5, 3, 32, -1, 59, 1, 11, 7, 42, 5, 10, 0, 0))
    payload = HEADER.pack(6, 24, 1, 19, 0, -1, -1) + bytes([11]) * 8
    payload += HEADER.pack(6, 32, 1, 13, 60, -1, -1) + struct.pack("<4i", 3, 1, 0, 0)
    payload += HEADER.pack(6, 24, 1, 7, 75, -1, -1) + struct.pack("<2I", 2, 0)
    raw += chunk(1, payload)
    recording = gzip.compress(raw)
    files["recordings", "abc.rec.gz"] = recording
    meta = dict(client=client, mapId=310, layoutHash=2, engine=1, started=123, playerHash="excluded",
                teamGame=False, authority=True, compressedBytes=len(recording), uncompressedBytes=len(raw))
    meta.update(uncompressedSha256=hashlib.sha256(raw).hexdigest(), chunks=2)
    files["recordings", "abc.meta.json"] = json.dumps(meta).encode()
    receipt = []
    for (area, name), data in files.items():
        (archive/area/name).write_bytes(data)
        receipt.append([area, name, len(data), hashlib.sha256(data).hexdigest()])
    ledger = json.dumps(receipt).encode()
    (archive/"receipts"/(hashlib.sha256(ledger).hexdigest()+".json")).write_bytes(ledger)
    cold = tr.run(archive, cache=True)
    warm = tr.run(archive, cache=True)
    assert not cold["invalid"] and cold["reused"] == 0 and warm["reused"] == 1
    assert warm["builds"] == cold["builds"] and b"excluded" not in json.dumps(warm).encode()
    counts, = warm["diagnostics"]["groups"].values()
    evidence = counts["evidence"]["share"]
    assert evidence["launches"] == 1 and counts["pages"] == 2
    assert sum(v["rows"] for v in evidence["areas"].values()) == len(gd.decode(page)["timeline"])
    probe = gd.coverage({"MATCH"}, {"MATCH": 3, "SCORE": 8, "SPAWN": 0}, {"MATCH": 2})["match_results"]
    assert probe["calls"] == 11 and probe["rows"] == 2
    assert probe["counter_only"] == ["SCORE"] and probe["unseen"] == ["SPAWN"] and probe["unsupported"] == ["DEATH"]
    b = warm["builds"]["1.0.0-beta.11"]
    assert b["movement"]["crossStarts"] == 8 and b["matched_recordings"] == 1
    assert b["host_weapon_counts"]["11"]["visible_within_one_degree_without_credit"] == 1
    assert audit(archive)["total"]["recordings"] == 1
    from telemetry_audit import inspect_recording
    reject(lambda: inspect_recording(archive/"recordings"/"abc.rec.gz", dict(meta, chunks=3)))
    reject(lambda: inspect_recording(archive/"recordings"/"abc.rec.gz", dict(meta, uncompressedSha256="0"*64)))
    reject(lambda: tr.recording_row(tr.initial(), dict(meta, uncompressedSha256="0"*64), tr.inspect(raw)))
    assert gd.symptom("CAPTURE", [13, 1, 3, 0]) == "recording_chunk_invalid"
    example, = cold["case_examples"]
    assert example["reason"] == "navstall"
    case = folder/"case"
    report = tr.extract(archive, example["recording"], case)
    assert report["verified"] and report["tick"] == 60 and report["clipped_rows"]["shot_records"] == 1
    detail = tr.check_case(case, details=True)
    assert detail["context_verified"] and not detail["context_trimmed"]
    assert detail["analysis"]["complete_motion_samples"] == 1
    assert len(detail["analysis"]["movement"]) == 1 and b["matched_pages"] == 2
    packed = (case/"context.bin.gz").read_bytes()
    (case/"context.bin.gz").write_bytes(packed[:-1] + bytes([packed[-1] ^ 1]))
    reject(lambda: tr.check_case(case))
    (case/"context.bin.gz").write_bytes(packed)
    assert tr.check_case(case)["context_verified"]
    reject(lambda: tr.extract(archive, example["recording"], case))
    reject(lambda: tr.extract(archive, example["recording"], archive/"derived"))
    (case/"incident.rec.gz").write_bytes(b"broken")
    reject(lambda: tr.check_case(case))
    damaged = bytearray(recording)
    damaged[10] ^= 1
    (archive/"recordings"/"abc.rec.gz").write_bytes(damaged)
    assert tr.run(archive, cache=True)["invalid"] == {"recordings": 1}


def run(root):
    contract()
    compile_probes(root)

    def launch(area, mode, test):
        dest = root / area
        folder = dest / "diagnostics"
        folder.mkdir(parents=True, exist_ok=True)
        subprocess.run([root/"recorder.exe", str(mode), test], cwd=dest, check=True)
        return folder / "active.h3d"

    assert not launch("settings", 0, "off").exists()
    local = launch("settings", 1, "matrix")
    check_matrix(local.read_bytes(), "local")
    launch("settings", 2, "local")
    assert not (local.parent/"pending0.h3d").exists()
    assert (local.parent/"previous-local.h3d").exists()
    launch("settings", 2, "revoke")
    reject(lambda: gd.decode(local.read_bytes()))
    assert not list(local.parent.glob("pending*.h3d"))
    launch("locked", 2, "queue")
    locked = launch("locked", 2, "locked-revoke")
    launch("locked", 2, "locked-enable")
    reject(lambda: gd.decode(locked.read_bytes()))
    launch("locked", 2, "enabled-clean")
    assert not list(locked.parent.glob("pending*.h3d"))
    origin = launch("share", 2, "matrix")
    raw = origin.read_bytes()
    check_matrix(raw, "share")
    for word, value in ((0, 0), (1, 99), (3, 0), (4, 6), (7, 0), (25, 3), (64, 99999),
                        (84, 128), (85, 97), (224, 9000), (227, 254), (224+8*709+3, 2)):
        bad = bytearray(raw)
        struct.pack_into("<I", bad, 4*word, value)
        reject(lambda: gd.decode(bad))
    subprocess.run([root/"upload.exe"], cwd=origin.parents[1], check=True)
    archive_round_trip(root, origin.parents[1]/"wire.gz")

    timers = gd.decode(launch("timers", 1, "timers").read_bytes())
    assert sum(timers["frame_histogram"]) == 7 and timers["frame_us"]["p99_upper_us"] == 0x7fffffff
    assert not timers["warnings"]
    after_race = gd.decode(launch("publication", 2, "publication").read_bytes())
    assert not after_race["missing_sequences"] and after_race["ack_sequence"] > 1500
    history = launch("history", 2, "history")
    windows = gd.decode(gd.read_raw(history))
    assert windows["history_events"] == gd.HISTORY and windows["missing_sequences"] > 0
    assert windows["timeline"][-1]["seq"] == windows["sequence"]
    torn = bytearray(gd.read_raw(history))
    struct.pack_into("<I", torn, 4*4, 4)
    struct.pack_into("<I", torn, 16*4, windows["sequence"] + 1)
    rescued = gd.decode(torn)
    assert "history rollover interrupted" in rescued["warnings"]
    assert rescued["history_events"] == gd.HISTORY - 1
    struct.pack_into("<I", torn, 4*4, 2)
    reject(lambda: gd.decode(torn))
    bad = bytearray(gd.read_raw(history))
    bad[gd.PAGE_BYTES:gd.PAGE_BYTES+32] = bad[gd.PAGE_BYTES+32:gd.PAGE_BYTES+64]
    reject(lambda: gd.decode(bad))
    incident = launch("incident", 2, "incident")
    first = incident.parents[1]/"early.h3d"
    early = gd.decode(first.read_bytes())
    assert len(early["incident"]["retained"]) == 128 and early["incident"]["code"] == "TRAVERSAL"
    assert early["missing_sequences"] > 0 and early["coalesced"] == 0
    case = root / "incident.json"
    gd.write_case(case, early)
    result = gd.check_case(case)
    assert result["symptoms"][0]["last_observed_leg"] == [709, 31, 133]
    edited = json.loads(case.read_bytes())
    edited["rows"][80][4][0] = 2
    case.write_text(json.dumps(edited))
    reject(lambda: gd.check_case(case))
    last = gd.decode(incident.read_bytes())
    assert last["incident"]["code"] == "CHECKSUM"
    assert any(s.get("mismatches") == ["game_time", "random_state"] for s in gd.replay(gd.trace(last))["symptoms"])
    summary = gd.review([incident, first, first])
    g = next(iter(summary["groups"].values()))
    assert g["pages"] == 3 and g["sessions"] == 1 and g["affected"]["crossing_failure"] == 1
    assert g["affected"]["determinism_failure"] == 1 and g["sequences"] == last["sequence"]
    assert g["missing_sequences"] <= min(early["missing_sequences"]+10, last["missing_sequences"])
    assert gd.compare(g, g)["crossing_failure"]["signal"] == "insufficient_launches"
    assert gd.compare({"sessions": 100, "affected": {}},
                      {"sessions": 100, "affected": {"fault": 35}})["fault"]["signal"] == "more_often"
    fairness = gd.decode(launch("fairness", 2, "fairness").read_bytes())
    assert fairness["invalid_pending"] == 1 and fairness["queue_attempts"] == 4
    overlap = gd.decode(launch("overlap", 1, "overlap").read_bytes())
    all_rows = gd.trace(overlap, full=True)
    analysis = gd.replay(all_rows)
    assert analysis["events"]["VOLUME"] == 4 and overlap["event_counts"]["VOLUME"] == 62
    assert analysis["events"]["MOVEMENT"] == 2
    assert [(s["shot"], s["status"]) for s in analysis["human_shots"]] == [(410, "no_credit"), (411, "credited")]
    assert not analysis["unlinked_shot_events"]
    screened = [v for v in analysis["symptoms"] if v["symptom"] == "near_aim_without_credit"]
    assert len(screened) == 1 and screened[0]["shot"] == 410 and screened[0]["error_tenths"] == 7
    for error, target, state in [(10, 2, 32), (220, 2, 32), (0, -1, 32), (0, 2, 0), (0, 2, 160)]:
        samples = [[1, 1, 10, "WEAPON", [1 << 24, 14, target, error]],
                   [2, 2, 70, "RESOLUTION", [1 << 24, 14, state, -1]]]
        assert not gd.replay(samples)["symptoms"]
        assert not gd.replay(samples[1:])["symptoms"]
    end_early = gd.replay([[1, 1, 10, "WEAPON", [1 << 24, 11, 1, 0]],
                           [2, 2, 11, "RESOLUTION", [1 << 24, 11, 160, -1]]])
    assert not end_early["symptoms"] and end_early["human_shots"][0]["status"] == "incomplete"
    dropped = gd.replay([r for r in all_rows if r[3] != "DAMAGE"])
    assert not any(s["status"] == "credited" for s in dropped["human_shots"])
    assert dropped["unlinked_shot_events"]["RESOLUTION"] == 2
    for permission in (1, 2):
        check_journey(launch(f"journey-{permission}", permission, "journey"))
    movement = launch("motion", 1, "motion")
    check_review(root, launch("shared-motion", 2, "share-motion"))
    report = gd.decode(movement.read_bytes())
    from hit_evidence import BREC, HEADER
    from incident_clip import clip
    assert report["recording_key"] == "0b" * 8
    def event(seq, kind, raw):
        return dict(seq=seq, event=kind, raw=raw, ms=seq*30, tick=seq)
    key = int("0b"*4, 16)
    mark = [8, key, key, 1]
    rows = [event(1, "ROUTE", [0]*4), event(2, "CAPTURE", mark), event(3, "ROUTE", [0]*4),
            event(7, "ROUTE", [0]*4), event(8, "CAPTURE", mark), event(9, "ROUTE", [0]*4),
            event(10, "CAPTURE", [2, 0, 1, 0]), event(11, "ROUTE", [0]*4)]
    def linked_rows():
        return list(gd.recording_rows(dict(timeline=rows), report["recording_key"], 310, 1, True))
    assert [e[0] for e in linked_rows()] == [2, 3, 8, 9]
    rows[5] = event(9, "CAPTURE", [1, 320, 1, 1])
    reject(linked_rows)
    payload = HEADER.pack(6, 24, 1, 19, 0, -1, -1) + bytes([11]) * 8
    payload += HEADER.pack(6, 32, 1, 13, 75, -1, -1) + struct.pack("<4i", 3, 1, 0, 0)
    payload += HEADER.pack(6, 24, 1, 7, 78, -1, -1) + struct.pack("<2I", 2, 0)
    raw = BREC.pack(b"BREC", 1, 44, 310, 2, 1, 123, 0, 0, 1, 1, len(payload),
                    0, 67, 8, 14, 20, 40, 16) + payload
    linked = root / "linked.rec"
    linked.write_bytes(clip(raw, 75, 5))
    assert gd.join_recording(report, linked)["incidents"] == {"navstall": 1}
    linked.write_bytes(raw[:60]+bytes([9])*8+raw[68:])
    reject(lambda: gd.join_recording(report, linked))
    assert report["frame_us"]["p99_upper_us"] == 330000 and report["frame_us"]["p50_upper_us"] == 8000
    assert report["counters"]["FRAME_GAPS"] == 1 and report["groups"]["skipped_local"] == 1
    assert report["groups"]["skipped_decision"] == 1 and report["warnings"] == []
    assert gd.replay(gd.trace(report, full=True))["complete_motion_samples"] == 1
    paired = defaultdict(dict)
    gd.pairs(report, paired)
    assert gd.compare_pairs(paired)["unpaired_updates"] == 1
    report["session"] = "client"
    verify = next(e for e in report["timeline"] if e["event"] == "VERIFY")
    verify["raw"][3] = 0
    gd.pairs(report, paired)
    assert gd.compare_pairs(paired)["paired_updates"] == 1 and not gd.compare_pairs(paired)["different_verify_inputs"]
    verify["raw"][2] += 1
    gd.pairs(report, paired)
    assert len(gd.compare_pairs(paired)["different_verify_inputs"]) == 1
    hosts = defaultdict(dict)
    for user, role, motion, vitality in (("host", 8, 900, 700), ("client", 0, 965, 700)):
        rows = []
        for mode, digest in [(0, 1258), (16, motion), (32, vitality)]:
            rows.append(dict(event="PARTICIPANT", tick=120, seq=len(rows)+1, raw=[31, 41, 310, 2]))
            rows.append(dict(event="VERIFY", tick=120, seq=len(rows)+1, raw=[120, 56, digest, role | mode]))
        gd.pairs(dict(session=user, timeline=rows), hosts)
    result = gd.compare_pairs(hosts)
    assert result["paired_updates"] == 1 and not result["different_verify_inputs"]
    assert result["motion"]["paired"] == 1 and len(result["motion"]["differences"]) == 1
    assert result["position_vitality"]["paired"] == 1 and not result["position_vitality"]["differences"]
    previous = launch("crash", 2, "fault")
    crashed = gd.decode(previous.read_bytes())
    assert crashed["state"] == "fault" and crashed["stack_rvas"] == [1000]
    symbol_map = root / "fixture.txt"
    symbol_map.write_text(" Preferred load address is 00400000\n 0001:00000380 Fixture 0000000000400380 f unit.obj\n")
    crashed["platform"] = "windows"
    assert gd.symbolicate(crashed, symbol_map, "v1.0.0-beta.11")["0x384"]["offset"] == 4
    reject(lambda: gd.symbolicate(crashed, symbol_map, "different build"))
    reject(lambda: gd.symbolicate(crashed, symbol_map, "v1.0.0-beta.11", 0))
    for platform, base in [("linux", 0), ("macos", 0x100000000)]:
        crashed["platform"] = platform
        symbol_map.write_text(f"{base+896:016x} t LocalText\n{base+897:016x} D NotCode\n"
                              f"{base+990:016x} T OtherFrame\n   U _external\n")
        symbols = gd.symbolicate(crashed, symbol_map, "v1.0.0-beta.11", base)
        assert symbols["0x384"] == {"nearest_symbol": "LocalText", "offset": 4}
        assert symbols["0x3e8"] == {"nearest_symbol": "OtherFrame", "offset": 10}
        reject(lambda: gd.symbolicate(crashed, symbol_map, "v1.0.0-beta.11"))
    assert gd.symptom("CHECKSUM", [10, 0, 1, 2]) == "simulation_out_of_sync"
    assert gd.symptom("CHECKSUM", [10, 1, 1, 2]) == "determinism_failure"
    launch("crash", 2, "previous")
    assert not (previous.parent/"pending0.h3d").exists()
    interrupted = launch("abnormal", 2, "interrupted")
    assert "incomplete incident replacement" in gd.decode(interrupted.read_bytes())["warnings"]
    launch("abnormal", 2, "recovered")
    recovered = gd.decode(interrupted.read_bytes())
    assert recovered["state"] == "exit" and recovered["previous"]["state"] == "interrupted"
    for _ in range(7):
        queued = launch("queue", 2, "queue")
    assert gd.decode(queued.read_bytes())["overflow"] == 1
    assert len(list(queued.parent.glob("pending*.h3d"))) == 4 and (queued.parent/"overflow-local.h3d").exists()
    launch("queue", 0, "off")
    assert not list(queued.parent.glob("pending*.h3d"))
    print(f"Verified {len(EVENTS)-1} event IDs, {len(METRICS)} metrics and {len(DOMAINS)} synthetic domains")
    print("Consent, wrap, recovery, queue, archive, comparisons, replay and corruption checks passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        run(Path(folder).resolve())
