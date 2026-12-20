"""Read only the local, authoritative two-player Snowbound full-film format."""
from dataclasses import dataclass
from hashlib import sha256
from pathlib import Path
import struct


def require(ok, message):
    if not ok:
        raise ValueError(message)


@dataclass(frozen=True)
class Film:
    digest: str
    seed: int
    flags: tuple

    @property
    def count(self):
        return len(self.flags)


def inspect_film(path: Path):
    with path.open("rb") as stream:
        blob = stream.read(2 * 1024 * 1024 + 1)
    require(65536 < len(blob) <= 2 * 1024 * 1024, "expected a short local full film")
    offset = 0
    chunks = {}
    for tag, fixed_size, major, minor in (
        (b"flb_", 48, 1, 2), (b"rdhc", 264, 9, 2), (b"rhta", 80, 3, 1),
        (b"hmlf", 0xfe6c, 10, 1), (b"dmlf", None, 1, 1), (b"foe_", 17, 1, 1),
    ):
        require(offset + 12 <= len(blob), f"missing chunk at {offset}")
        key, size, a, b = struct.unpack_from("<4sIHH", blob, offset)
        require((key, a, b) == (tag, major, minor), f"unexpected chunk or version at {offset}")
        require(size >= 12 and offset + size <= len(blob) and fixed_size in (None, size),
                f"unexpected chunk size at {offset}")
        chunks[tag] = offset
        offset += size
    head, end = chunks[b"hmlf"], chunks[b"foe_"]
    require(struct.unpack_from("<IB", blob, end + 12) == (end, 0), "unfinished recording")
    require(not any(blob[offset:]), "unexpected data after film footer")
    require(struct.unpack_from("<i", blob, head + 0x30)[0] == 5, "unsupported network version")
    require(blob[head + 0x90:head + 0x93] == b"\1\0\0", "expected authoritative full film without snapshot")
    mode, sim, net, rate, seed, version, campaign, map_id = struct.unpack_from("<ibbH8xI4xiii", blob, head + 0x118)
    require((mode, sim, net, rate, version, campaign, map_id) == (2, 1, 0, 30, 4, -1, 360),
            "expected local Snowbound, 30 Hz, determinism version 4")
    length, snippet = struct.unpack_from("<ii", blob, head + 0xf92c)
    require(0 < length <= 3200 and snippet == -1, "invalid duration or snippet")
    pos = chunks[b"dmlf"] + 12
    flags = []
    for i in range(length):
        require(pos + 4 <= end, f"missing length at update {i}")
        size, = struct.unpack_from("<I", blob, pos)
        pos += 4
        require(7 <= size <= min(65536, end - pos), f"incomplete update {i}")
        number, = struct.unpack_from(">I", blob, pos)
        mask = int.from_bytes(blob[pos + 4:pos + 7], "big") >> 4 & 0xffff
        require(number == i and mask == 3, f"unexpected order or players at update {i}")
        flags.append(blob[pos + 4] >> 4)
        pos += size
    require(pos == end, "film length does not cover all updates")
    return Film(sha256(blob).hexdigest(), seed, tuple(flags))
