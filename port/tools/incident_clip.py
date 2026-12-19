"""Extract a simulation-tick window for offline inspection with the existing BREC readers."""
import argparse
import gzip
from pathlib import Path
import struct

from hit_evidence import BREC, HEADER, decode


def clip(raw, tick, radius=150):
    if radius < 0:
        raise ValueError("negative radius")
    decode(raw)  # validate all original chunks before filtering
    at = count = kept = 0
    chunks = bytearray()
    while at < len(raw):
        h = BREC.unpack_from(raw, at)
        end = at + h[2] + h[11]
        start = at + h[2]
        header = bytearray(raw[at:start])
        at = end
        if end - start >= HEADER.size and raw[start] == 6 and raw[start+3] == 14:
            # Graph, node revisions and ranked decisions form one independently validated unit.
            struct.pack_into("<H", header, 24, count)
            chunks.extend(header)
            chunks.extend(raw[start:end])
            count += 1
            continue
        payload = bytearray()
        written = 0
        while start < end:
            kind = raw[start]
            if kind == 6:
                _, size, _, event, t, _, _ = HEADER.unpack_from(raw, start)
                if event == 7:
                    if written:
                        payload.extend(HEADER.pack(6, 24, 1, 7, tick, -1, -1))
                        # Retain original drop count. Omitted records outside the clip are intentional.
                        payload.extend(struct.pack("<I", written))
                        payload.extend(raw[start+20:start+24])
                    start += size
                    continue
            else:
                if kind not in (1, 2, 3, 4, 5):
                    raise ValueError("unknown baseline record")
                size = h[{1: 13, 2: 14, 3: 16, 4: 17, 5: 18}[kind]]
                if kind == 2:
                    size += h[15] * raw[start+1]
                t = tick if kind == 4 else struct.unpack_from("<i", raw, start+4)[0]
            if not size or start+size > end:
                raise ValueError("invalid record length")
            if (kind == 6 and event == 19) or abs(t-tick) <= radius:
                payload.extend(raw[start:start+size])
                written += kind == 6
                kept += kind != 4 and (kind != 6 or event != 19)
            start += size
        if payload:
            struct.pack_into("<H", header, 24, count)
            struct.pack_into("<I", header, 32, len(payload))
            chunks.extend(header)
            chunks.extend(payload)
            count += 1
    if not kept:
        raise ValueError("empty incident")
    decode(chunks)
    return bytes(chunks)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recording", type=Path)
    parser.add_argument("tick", type=int)
    parser.add_argument("output", type=Path)
    parser.add_argument("--radius", type=int, default=150)
    args = parser.parse_args()
    with gzip.open(args.recording, "rb") as f:
        raw = f.read(8388609)
    if len(raw) > 8388608:
        raise ValueError("oversize recording")
    result = clip(raw, args.tick, args.radius)
    with args.output.open("xb") as f:
        f.write(gzip.compress(result, compresslevel=3, mtime=0))
