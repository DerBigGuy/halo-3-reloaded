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
    if (!live_pack_recording(raw, size, 64, gz, atoi(argv[2]), &n)) return 1;
    f = fopen(argv[3], "wb");
    fwrite(gz, 1, n, f);
    fclose(f);
    return 0;
}
""")
    subprocess.run(["clang", "-D_CRT_SECURE_NO_WARNINGS", str(source), "-o", exe], check=True)
    out.write_bytes(complete)
    packed = root / "match.rec.gz"
    for cap, expected in [(4096, complete), (80, base)]:
        subprocess.run([exe, out, str(cap), packed], check=True)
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
