"""CPU-only test of the saved-map codec, catalogue and real host filesystem.

Run with Python 3 and Clang. Optional additional arguments are raw Xbox map BLFs.
The test program only writes inside disposable data directories.
"""

import hashlib
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def fixture():
    """Construct the wire bytes independently of the C implementation."""
    data = bytearray(0xE1E9)

    def put(at, fmt, *values):
        struct.pack_into(">" + fmt, data, at, *values)

    put(0, "4sIHHH", b"_blf", 0x30, 1, 2, 0xFFFE)
    put(0x30, "4sIHHHH", b"chdr", 0x108, 9, 2, 12070, 167)
    put(0x138, "4sIHH", b"mapv", 0xE0A0, 12, 1)
    put(0xE1D8, "4sIHHIB", b"_eof", 17, 1, 1, 0xE1D8, 0)
    for base in (0x40, 0x148):
        put(base, "Q32s128s16sIB", 0 if base == 0x148 else 0x1234567890ABCDEF,
            "Tést 地図".encode("utf-16-be"), b"Test description", b"Test author", 10, 1)
        put(base + 0xC0, "QQQiiiiiHHQ", 0x1122334455667788, 0xE1F0, 0x489A0FF5,
            0, -1, 410, 0, -1, 65535, 0, 0xFEDCBA9876543210)
    v = 0x148
    put(v + 0xF8, "4HI6fI2fBB2xI", 12, 1, 2, 1, 410, -120, 120, -120, 120,
        -20, 60, 10, 800, 42.5, 1, 0, 0x23ADA720)
    put(v + 0x130, "Hhiii", 0x29, -1, -1, -1, -1)
    obj = v + 0x130 + 0x54
    put(obj, "Hhiii9fihBBH6B4f", 3, -2, -1, -1, 0, 1.25, -3, 11, 1, 0, 0, 0, 0, 1,
        0x11223344, 0x1234, 3, 4, 0x123, 3, 8, 1, 25, 5, 3, 1.5, 2.5, 3.5, 4.5)
    put(v + 0xD330, "14h", 0, *([-1] * 13))
    put(v + 0xD34C, "I4Bf", 0xE2000211, 1, 10, 1, 25, 42.5)
    put(v + 0xDF4C, "80I", *range(0xE9000000, 0xE9000050))
    return bytes(data)


def usermap(payload, magic=b"CON ", title=0x4D5307E6, kind=1, name=b"sandbox.map"):
    """Single-level STFS with a root file table and SHA-1 for each block."""
    header = bytearray(0xB000)
    header[:4] = magic
    struct.pack_into(">II", header, 0x340, 0xAD0E, kind)
    struct.pack_into(">I", header, 0x360, title)
    copies = 2 if magic == b"CON " else 1
    struct.pack_into("<BBBH", header, 0x379, 0x24, 0, 2 - copies, 1)
    count = (len(payload) + 4095) // 4096
    struct.pack_into(">I", header, 0x395, count + 1)
    directory = bytearray(4096)
    struct.pack_into("40sB", directory, 0, name, len(name))
    directory[0x29:0x32] = bytes([count, 0, 0, count, 0, 0, 1, 0, 0])
    struct.pack_into(">HI", directory, 0x32, 0xFFFF, len(payload))
    blocks = directory + payload.ljust(count * 4096, b"\0")
    hashes = bytearray(4096)
    for i in range(count + 1):
        digest = hashlib.sha1(blocks[i * 4096:(i + 1) * 4096]).digest()
        following = i + 1 if 0 < i < count else 0xFFFFFF
        struct.pack_into(">20sI", hashes, i * 24, digest, 0x80000000 | following)
    header[0x381:0x395] = hashlib.sha1(hashes).digest()
    return bytes(header + hashes * copies + blocks)


def check_imports(tmp, exe):
    """Exercise the actual STFS reader, catalogue and host filesystem, with no retail data."""
    root = tmp / "imports"
    drop = root / "import" / "Content" / "1000000000000001" / "4D5307E6" / "00000001"
    drop.mkdir(parents=True)
    saved = root / "content" / "1000000000000001" / "4D5307E6" / "00000001"
    (saved / "slayer22").mkdir(parents=True)
    (saved / "slayer22" / "variant.slayer").write_bytes(b"previous save")
    (saved / "forge").mkdir()
    loose = "usermap00000000516EEEF92"
    (saved / "forge" / (loose.lower() + ".blf")).write_bytes(fixture())
    (drop / loose).write_bytes(usermap(fixture()))
    (drop / "slayer22").write_bytes(usermap(b"replacement", name=b"variant.slayer"))
    # Package discovery is separate from the game's variant decoder.
    payloads = {
        "usermap00000000516EEEF91": "sandbox.map", "slayer11": "variant.slayer", "ctf12": "variant.ctf",
        "oddball13": "variant.oddball", "koth14": "variant.koth", "juggernaut15": "variant.jugg",
        "territories16": "variant.terries", "assault17": "variant.assault", "vip18": "variant.vip",
        "infection19": "variant.zombiez", "film20": "feature.film", "clip21": "snippet.clip",
        "screenshot23": "screen.shot",
    }
    for name, payload in payloads.items():
        data = fixture() if payload == "sandbox.map" else b"sample " + payload.encode()
        (drop / name).write_bytes(usermap(data, name=payload.encode()))
    renamed = usermap(b"renamed", name=b"variant.ctf")
    (drop / "My game type.bin").write_bytes(renamed)
    (drop / "duplicate.bin").write_bytes(renamed)
    identity = "ctf" + renamed[0x381:0x395].hex()[:39]
    # Simulate a previous interruption. Never reuse or remove an unowned staging directory.
    interrupted = saved / (".import-" + renamed[0x381:0x395].hex().upper() + "0")
    interrupted.mkdir()
    (interrupted / "keep").write_bytes(b"unchanged")
    damaged = bytearray(usermap(b"damaged", name=b"variant.koth"))
    damaged[-4096] ^= 1
    for name, data in {
        "koth01": damaged, "koth02": damaged[:-4096],
        "koth03": usermap(b"wrong title", title=1, name=b"variant.koth"),
        "koth04": usermap(b"wrong kind", kind=2, name=b"variant.koth"),
        "koth05": usermap(b"not a save", magic=b"LIVE", name=b"variant.koth"),
        "campaign": usermap(b"private", name=b"mmiof.bmf"),
        "empty": usermap(b"", name=b"screen.shot"), "bad map": usermap(b"truncated"),
    }.items():
        (drop / name).write_bytes(data)
    outside = tmp / "not-imported"
    outside.mkdir()
    (outside / "ctf99").write_bytes(usermap(b"outside", name=b"variant.ctf"))
    if os.name != "nt":
        (root / "import" / "other").symlink_to(outside, target_is_directory=True)
        (root / "import" / "ctf98").symlink_to(outside / "ctf99")
    originals = {p: hashlib.sha256(p.read_bytes()).digest() for p in drop.iterdir()}

    def catalogue(mode="imports", override=""):
        result = subprocess.run([str(exe), str(root), mode], cwd=tmp, check=True, text=True, stdout=subprocess.PIPE,
                                env={**os.environ, "HALO3_DATA": str(root), "HALO3_IMPORT": str(override)})
        names = result.stdout.lower().splitlines()
        assert len(names) == len(set(names)), names
        return set(names)

    expected = {name.lower() for name in payloads} | {"slayer22", loose.lower(), identity}
    assert catalogue("imports-delete") == expected
    assert not (saved / "slayer11").exists()
    assert (saved / "slayer11.imported").exists()
    assert (saved / "slayer22" / "variant.slayer").read_bytes() == b"previous save"
    assert (saved / identity / "variant.ctf").read_bytes() == b"renamed"
    assert (saved / "usermap00000000516eeef91" / "sandbox.map").read_bytes() == fixture()
    assert not (saved / loose.lower()).exists()
    assert (interrupted / "keep").read_bytes() == b"unchanged"
    assert list(saved.glob(".import-*")) == [interrupted]
    assert not list(saved.glob("koth0*"))
    assert all(hashlib.sha256(p.read_bytes()).digest() == before for p, before in originals.items())
    expected.remove("slayer11")
    assert catalogue() == expected
    assert catalogue(override=outside) == expected | {"ctf99"}
    print("Passed Xbox 360 import, hash rejection, save preservation and deletion across restarts")


def main():
    here = Path(__file__).resolve().parent
    kernel = here.parents[1] / "sdk/kernel"
    host = {"win32": "windows", "darwin": "macos", "linux": "linux"}[sys.platform]
    sources = ("forge_blf", "forge_files", "content", "storage", "storage_" + host, "stfs", "xex_crypt")
    with tempfile.TemporaryDirectory(prefix="forge-test-") as scratch:
        tmp = Path(scratch)
        exe = tmp / ("forge_maps.exe" if os.name == "nt" else "forge_maps")
        # Only the SHA-1 functions are needed from the runtime crypto unit.
        strip = {"darwin": ["-Wl,-dead_strip"], "linux": ["-ffunction-sections", "-Wl,--gc-sections"],
                 "win32": ["-ffunction-sections", "-Wl,/opt:ref"]}[sys.platform]
        subprocess.run(["clang", *strip, "-std=c11", "-Wall", "-Wextra", "-Werror",
                        "-fms-extensions", "-DHALO3_64BIT=1", "-D_CRT_SECURE_NO_WARNINGS",
                        "-include", str(kernel.parent / "runtime/port_abi.h"), str(here / "forge_maps.c"),
                        *(str(kernel / (s + ".c")) for s in sources), "-o", str(exe)],
                       cwd=tmp, check=True)
        check_imports(tmp, exe)
        for magic, name in [(b"CON ", "usermap00000000516EEEF91"), (b"LIVE", "renamed.blf"),
                            (b"PIRS", "My map.bin")]:
            root = tmp / ("package-" + magic.decode().strip())
            forge = root / "forge"
            forge.mkdir(parents=True)
            raw = fixture().ljust(0xF000, b"\0")
            package = usermap(raw, magic)
            (forge / name).write_bytes(package)
            bad = bytearray(package)
            bad[-4096] ^= 1
            rejects = [bad, package[:-1], usermap(raw, title=1), usermap(raw, kind=2),
                       usermap(raw, name=b"other.map"), usermap(raw[:-1] + b"x"), usermap(raw + b"x")]
            for index, data in enumerate(rejects):
                (forge / f"bad{index}").write_bytes(data)
            before = set(forge.iterdir())
            subprocess.run([str(exe), str(root), "fixture"], cwd=tmp,
                           env={**os.environ, "HALO3_DATA": str(root), "HALO3_IMPORT": ""}, check=True)
            output = forge / (name + ".blf")
            assert set(forge.iterdir()) == before | {output}
            assert output.read_bytes() == raw and (forge / name).read_bytes() == package
            print("Passed packaged map", name)
        for i, source in enumerate([None, *map(Path, sys.argv[1:])]):
            if source and source.stat().st_size > 0xF000:
                raise ValueError(f"Expected a plain Xbox map BLF: {source}")
            original = source.read_bytes() if source else fixture()
            root = tmp / str(i)
            forge = root / "forge"
            forge.mkdir(parents=True)
            (forge / "User map with a long filename and spaces.BLF").write_bytes(original)
            # Never replace an existing sibling, even if it is not a valid map.
            (forge / "existing").write_bytes(usermap(fixture()))
            (forge / "existing.blf").write_bytes(b"keep this file")
            (forge / "wrong type.blf").write_bytes(b"CON " + original[4:])
            (forge / "short.blf").write_bytes(original[:0xE1E8])
            (forge / "other.bin").write_bytes(original)
            (forge / "oversized.blf").write_bytes(original.ljust(0xF001, b"\0"))
            subprocess.run([str(exe), str(root), "real" if source else "fixture"], cwd=tmp,
                           env={**os.environ, "HALO3_DATA": str(root), "HALO3_IMPORT": ""}, check=True)
            outputs = list((root / "content").rglob("*.blf"))
            assert len(outputs) == 1
            saved = outputs[0].read_bytes()
            assert len(saved) == 0xE1E9 and saved[:14] == original[:14]
            assert saved[0x138:0x144] == original[0x138:0x144]
            assert saved[0xE1D8:] == fixture()[0xE1D8:]
            assert saved[0x48:0x68] == saved[0x150:0x170] == "Edited".encode("utf-16-be").ljust(32, b"\0")
            assert saved[0x248:0x278] == original[0x248:0x278]
            assert saved[0x148 + 0xD330:0x148 + 0xDF4C] == original[0x148 + 0xD330:0x148 + 0xDF4C]
            assert (forge / "User map with a long filename and spaces.BLF").read_bytes() == original
            assert (forge / "existing.blf").read_bytes() == b"keep this file"
            assert not list((root / "content").rglob("*.header"))
            assert not list((root / "content").rglob("*.tmp"))
            print("Passed", source.name if source else "synthetic Xbox map", len(original), "bytes")


if __name__ == "__main__":
    main()
