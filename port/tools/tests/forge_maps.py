"""CPU-only test of the saved-map codec, catalogue and real host filesystem.

Run with Python 3 and Clang. Optional additional arguments are raw Xbox map BLFs.
The test program only writes inside disposable data directories.
"""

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


def main():
    here = Path(__file__).resolve().parent
    kernel = here.parents[1] / "sdk/kernel"
    host = {"win32": "windows", "darwin": "macos", "linux": "linux"}[sys.platform]
    sources = ("forge_blf", "forge_files", "content", "storage", "storage_" + host, "stfs")
    with tempfile.TemporaryDirectory(prefix="forge-test-") as scratch:
        tmp = Path(scratch)
        exe = tmp / ("forge_maps.exe" if os.name == "nt" else "forge_maps")
        subprocess.run(["clang", "-std=c11", "-Wall", "-Wextra", "-Werror",
                        "-fms-extensions", "-DHALO3_64BIT=1", "-D_CRT_SECURE_NO_WARNINGS",
                        "-include", str(kernel.parent / "runtime/port_abi.h"), str(here / "forge_maps.c"),
                        *(str(kernel / (s + ".c")) for s in sources), "-o", str(exe)],
                       cwd=tmp, check=True)
        for i, source in enumerate([None, *map(Path, sys.argv[1:])]):
            if source and source.stat().st_size > 0xF000:
                raise ValueError(f"Expected a plain Xbox map BLF: {source}")
            original = source.read_bytes() if source else fixture()
            root = tmp / str(i)
            forge = root / "forge"
            forge.mkdir(parents=True)
            (forge / "User map with a long filename and spaces.BLF").write_bytes(original)
            (forge / "wrong type.blf").write_bytes(b"CON " + original[4:])
            (forge / "short.blf").write_bytes(original[:0xE1E8])
            (forge / "other.bin").write_bytes(original)
            (forge / "oversized.blf").write_bytes(original.ljust(0xF001, b"\0"))
            subprocess.run([str(exe), str(root), "real" if source else "fixture"], cwd=tmp,
                           env={**os.environ, "HALO3_DATA": str(root)}, check=True)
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
            assert not list((root / "content").rglob("*.header"))
            assert not list((root / "content").rglob("*.tmp"))
            print("Passed", source.name if source else "synthetic Xbox map", len(original), "bytes")


if __name__ == "__main__":
    main()
