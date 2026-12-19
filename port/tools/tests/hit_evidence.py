"""Offline writer -> real live.c gzip -> uploaded recording reader, no accounts or network."""
import gzip
from pathlib import Path
import subprocess
import sys
import tempfile

tools = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(tools))
from hit_evidence import BREC, report
from incident_clip import clip
from diagnostic_review import review


def chunk(index, payload, host=1):
    return BREC.pack(b"BREC", 1, 44, 310, 2, 1, 123, index, 0, host, 1, len(payload),
                     0, 67, 8, 14, 20, 40, 16) + payload


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    exe = root / "probe.exe"
    out = root / "events"
    subprocess.run(["clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-D_CRT_SECURE_NO_WARNINGS",
                    str(Path(__file__).with_suffix(".cpp")), "-o", exe], check=True)
    subprocess.run([exe, out], check=True)
    payload = out.read_bytes()
    base = chunk(0, bytes([3]) + bytes(19))
    complete = base + chunk(1, payload)
    assert report(base)["coverage"] == "no evidence chunk"
    assert report(chunk(0, payload, 0))["launches"] == {"11 client observation only": 1}
    for malformed in [complete[:-1], chunk(0, payload[:-24]), chunk(0, payload[:1] + bytes(1) + payload[2:]),
                      base + chunk(2, payload)]:
        try:
            report(malformed)
        except ValueError:
            continue
        raise AssertionError("accepted broken evidence")
    assert report(chunk(0, payload[:-4] + bytes([1, 0, 0, 0])))["coverage"] == "partial"

    bots = (tools.parent / "sdk/online/mp_bots.cpp").read_text(encoding="utf-8")
    (root / "writer.inc").write_text(bots[bots.index("#define BOT_REC_BUFFER"):bots.index('#include "mp_bots_evidence.inl"')])
    start = bots.index("static void rec_end(void)\n{")
    (root / "finish.inc").write_text(bots[start:bots.index("static unsigned short rec_weapon(", start)])
    subprocess.run(["clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-D_CRT_SECURE_NO_WARNINGS",
                    "-I", root, tools/"tests"/"recording_failures.cpp", "-o", exe], check=True)
    subprocess.run([exe], check=True)

    # Use the production callback order, flags and shot IDs, including early damage,
    # an overlapping bot shot and a round ending before the projectile has settled.
    from game_diagnostics import replay
    from diagnostic_schema import EVENTS
    shots = (tools.parent / "sdk/online/mp_bots_shots.inl").read_text(encoding="utf-8")
    (root/"observer.inc").write_text(
        shots[shots.index("#define BOT_SHOT_OPEN "):shots.index("static void rec_shot_weapon(")] +
        shots[shots.index("static void rec_shot_write("):shots.index("static void bot_shots_log(")] +
        shots[shots.index("static void bot_shot_mark_landed("):shots.index("// What the firer was doing")] +
        shots[shots.index("static void bot_shot_landed("):shots.index("// Once a tick, after the play recorder")])
    subprocess.run(["clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-D_CRT_SECURE_NO_WARNINGS",
                    "-I", root, tools/"tests"/"shot_observer.cpp", "-o", exe], check=True)
    rows = []
    for line in subprocess.check_output([exe], text=True).splitlines():
        tick, code, *values = map(int, line.split())
        rows.append([len(rows)+1, tick*33, tick, EVENTS[code], values])
    trace = replay(rows)
    assert [(s["shot"], s["status"]) for s in trace["human_shots"]] == [
        (65532, "credited"), (6, "credited"), (7, "no_credit"), (8, "no_credit"), (9, "incomplete")]
    assert [s["delay_ticks"] for s in trace["human_shots"][:2]] == [0, 2]
    assert [(i["shot"], i["symptom"]) for i in trace["symptoms"]] == [(7, "near_aim_without_credit")]
    assert not trace["unlinked_shot_events"]

    live = (tools.parent / "sdk/online/live.c").read_text()
    source = root / "pack.c"
    source.write_text("""
#include <stdlib.h>
#include <stdio.h>
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
#define lan_host_pages_alloc malloc
#define lan_host_pages_free(p, n) free(p)
""" + live[live.index("#define LIVE_GZIP_BLOCK"):live.index("typedef struct {", live.index("static int live_gzip_compress"))]
        + live[live.index("static int live_pack_recording"):live.index("static PORT_MS_ABI void bot_recording_upload_job")]
        + """
int main(int argc, char **argv) {
    u8 raw[4096], gz[4096];
    u32 n = 0;
    FILE *f = fopen(argv[1], "rb");
    u32 size = (u32)fread(raw, 1, sizeof(raw), f);
    fclose(f);
    if (argc == 2) {
        if (!live_brec_chunk(raw, raw, 64, 0) || !live_brec_chunk(raw, raw+64, size-64, 1)) return 2;
        if (live_brec_chunk(raw, raw, 63, 0) || live_brec_chunk(raw, raw+64, size-64, 2)) return 3;
        raw[64+20] ^= 1;
        if (live_brec_chunk(raw, raw+64, size-64, 1)) return 4;
        return 0;
    }
    if (!live_pack_with_graph(raw, size, 64, argc > 4 ? atoi(argv[4]) : 0, gz, atoi(argv[2]), &n)) return 1;
    f = fopen(argv[3], "wb");
    fwrite(gz, 1, n, f);
    fclose(f);
    return 0;
}
""")
    subprocess.run(["clang", "-D_CRT_SECURE_NO_WARNINGS", str(source), "-o", exe], check=True)
    out.write_bytes(complete)
    subprocess.run([exe, out], check=True)
    packed = root / "match.rec.gz"
    for cap, expected in [(4096, complete), (80, base)]:
        subprocess.run([exe, out, str(cap), packed], check=True)
        assert gzip.decompress(packed.read_bytes()) == expected
    # A full graph can exceed the size limit without taking the precision records with it.
    import random
    noisy = complete + random.Random(3).randbytes(1700)
    out.write_bytes(noisy)
    for cap, expected in [(4096, noisy), (900, complete), (80, base)]:
        subprocess.run([exe, out, str(cap), packed, str(len(complete))], check=True)
        assert gzip.decompress(packed.read_bytes()) == expected
    result = report(complete, True)
    assert result["launches"] == {"11 damage observed": 1}
    assert result["records"][2]["ray"] == [0, 0, .125]
    assert result["rejected_queues"] == result["recovered_candidates"] == 1
    assert result["records"][-2]["reason"] == "navstall"
    assert result["records"][-3]["step"] == 31
    assert result["records"][-4]["ping_ms"] == 45
    assert result["credited_hits"] == 1
    assert result["credit_checks"] == {"credited with vitality decrease": 1}
    import struct
    from hit_evidence import HEADER
    ended = bytearray(complete)
    at = len(base) + BREC.size
    while at < len(ended):
        event = HEADER.unpack_from(ended, at)
        if event[3] == 10:
            struct.pack_into("<i", ended, at + HEADER.size + 12, 128)
            break
        at += event[1]
    assert report(ended)["credit_checks"] == {"observation ended in flight": 1}
    assert result["model_tests"] == {"contact": 1}
    assert result["coverage"] == "no reported drops"
    incident = report(clip(complete, 150, 5))
    assert incident["runtime"]["totals"]["warps"] == 2
    assert incident["incidents"] == {"navstall": 1} and not incident["launches"]
    assert report(clip(complete, 10, 1))["credited_hits"] == 1
    diagnostics = review(["frame stats: frames 1..90: 12.0 ms/frame (83 FPS), median 12, p99 22.1, worst 24.0 ms",
                          "port: exception 0xc0000005 reading 0x8"])
    assert diagnostics["maxima"]["frame_p99_ms"] == 22.1
    assert diagnostics["review_flags"]["crash"] == 1
print("Hit evidence checks passed")
