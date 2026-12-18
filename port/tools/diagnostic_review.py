"""Offline, line-streamed launcher log review. Output uses fixed categories and numbers only."""
import argparse
from collections import Counter
import json
from pathlib import Path
import re

METRICS = {
    "frame_p99_ms": r"frame stats: frames .{0,120}?p99 ([0-9.]+)",
    "worst_frame_ms": r"frame stats: frames .{0,140}?worst ([0-9.]+) ms",
    "submit_wait_present_ms": r"submit\+gpu wait\+present ([0-9.]+) ms",
    "gpu_ms": r"frame stats: gpu ([0-9.]+) ms",
    "allocations": r"timestamps\); (\d+) memory allocations",
    "upload_peak_mib": r"upload ring peak ([0-9.]+) of",
    "pipeline_wait_ms": r"pipeline creations and waits on the draw thread: \d+ \([0-9.]+ ms, worst ([0-9.]+)",
    "poll_to_submit_ms": r"input poll-to-submit peak (\d+) ms",
    "network_frame_ms": r"frames worst (\d+) ms",
    "simulation_stalled_ms": r"stalled (\d+) ms",
    "predicted_snap_m": r"put back ([0-9.]+) m",
    "rejected_moves": r"moves rejected (\d+)",
    "hitches": r"(\d+) hitch",
}
PATTERNS = {key: re.compile(expr) for key, expr in METRICS.items()}
GROUPS = {
    "crash": r"port: exception |segmentation fault|fatal signal",
    "hang": r"port: watchdog:|application hang",
    "device_loss": r"device[_ ]lost|device[_ ]removed",
    "memory": r"out of memory|out_of_(?:host|device)_memory|allocation failed",
    "graphics": r"vulkan:|d3d1[12]:|frame stats:|shader|pipeline|swapchain",
    "audio": r"audio:|wasapi|underrun|xaudio",
    "voice": r"voice:|xhv:",
    "input": r"kbm:|controller:|xinput:|input poll",
    "interface": r"guide:|menu:|ui:|lobby friends:",
    "storage": r"storage:|save game|profile[s]?:|achievement[s]?:",
    "loading": r"map stream|cache:|loading|map load",
    "session": r"life cycle:|matchmaking|invite:|relay:|portmap:|system link:",
    "network": r"\bnet |connection lost|network:|lan:",
    "campaign": r"campaign|checkpoint|co-op",
    "bots": r"botsim |mp-bots:",
    "interpolation": r"interpolat",
}
GROUPS = {k: re.compile(v) for k, v in GROUPS.items()}
FAIL = re.compile(r"\b(failed|failure|error|timeout|lost|rejected|underrun|invalid|unsupported)\b")


def review(stream):
    lines, warnings, samples, peaks, incidents = Counter(), Counter(), Counter(), {}, []
    for index, line in enumerate(stream, 1):
        text = line[:4096].lower()
        for name, pattern in GROUPS.items():
            if pattern.search(text):
                lines[name] += 1
                if FAIL.search(text) or name in ("crash", "hang", "device_loss", "memory"):
                    warnings[name] += 1
                    if len(incidents) < 100:
                        incidents.append([index, name])
        for key, regex in PATTERNS.items():
            m = regex.search(text)
            if m:
                try:
                    value = float(m[1])
                except ValueError:
                    continue
                samples[key] += 1
                peaks[key] = max(peaks.get(key, 0), value)
    return dict(matching_lines=lines, review_flags=warnings, examples=incidents,
                metric_samples=samples, maxima=peaks)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="+", type=Path)
    args = parser.parse_args()
    for file in args.logs:
        with file.open("rb") as src:
            encoding = "utf-16" if src.read(2) in (b"\xff\xfe", b"\xfe\xff") else "utf-8-sig"
        with file.open(encoding=encoding, errors="replace") as src:
            print(json.dumps(review(src)))
