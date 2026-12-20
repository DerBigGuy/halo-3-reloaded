"""Serial CPU checks. The only executable built or run here is fixture.cpp."""
import io
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

import capture
from compare import FIELDS, compare
from film import inspect_film

HERE = Path(__file__).resolve().parent


def sample():
    # Minimal synthetic envelope and update prefixes for the Python reader.
    data = bytearray(65536)
    for pos, tag, size, major, minor in (
        (0, b"flb_", 48, 1, 2), (48, b"rdhc", 264, 9, 2), (312, b"rhta", 80, 3, 1),
        (392, b"hmlf", 0xfe6c, 10, 1), (65524, b"dmlf", 12 + 9 * 11, 1, 1)
    ):
        struct.pack_into("<4sIHH", data, pos, tag, size, major, minor)
    struct.pack_into("<i", data, 392 + 0x30, 5)
    data[392 + 0x90] = 1
    struct.pack_into("<ibbH8xI4xiii", data, 392 + 0x118, 2, 1, 0, 30, 71, 4, -1, 360)
    struct.pack_into("<ii", data, 392 + 0xf92c, 9, -1)
    for i in range(9):
        data += struct.pack("<I", 7) + struct.pack(">I", i) + b"\x10\x00\x30"
    data += struct.pack("<4sIHHIB", b"foe_", 17, 1, 1, len(data), 0)
    return data


class Offline(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory(prefix="n5-cpu-")
        cls.addClassCleanup(tmp.cleanup)
        cls.root = root = Path(tmp.name)
        path = root / "sample.bin"
        path.write_bytes(sample())
        cls.film = film = inspect_film(path)
        (root / "fixture_settings.h").write_text(
            f'#define N5_FILM "{film.digest}"\n#define N5_TICKS {film.count}\n#define N5_SEED {film.seed}u\n')
        cls.logs = {}
        linker = ["-fuse-ld=lld", "-Wl,/threads:1"] if sys.platform == "win32" else []
        for opt, cases in (("-O0", ("ok",)), ("-O2", ("reverse", "drift", "skip", "stall"))):
            exe = root / ("cpu" + opt + ".exe")
            subprocess.run(["clang++", "-std=c++17", "-D_CRT_SECURE_NO_WARNINGS", opt, "-Wall", "-Wextra", "-Werror", "-I", root,
                            HERE / "fixture.cpp", *linker, "-o", exe],
                           cwd=root, check=True, timeout=20)
            for case in cases:
                env = capture.offline_env(root)
                cls.logs[case] = subprocess.check_output([exe, case], env=env, cwd=root, timeout=5)
        cls.a = cls.pack("baseline", cls.logs["ok"])
        cls.b = cls.pack("candidate", cls.logs["reverse"])

    @classmethod
    def pack(cls, name, raw, status=0):
        path = cls.root / name
        capture.pack(io.BytesIO(raw), cls.film, name, "test", "a" * 64, status, path)
        return path

    def test_capture_with_cpu_fixture_only(self):
        profile = self.root / "profile"
        folder = profile / "cache1"
        folder.mkdir(parents=True)
        path = folder / "n5.film"
        path.write_bytes(sample())
        trace = self.root / "driver.n5"
        capture.capture(self.root / "cpu-O2.exe", profile, "fixture", trace)
        self.assertEqual(compare(self.film, self.a, trace)["ticks"], 9)
        self.assertEqual(path.read_bytes(), sample())
        with self.assertRaisesRegex(ValueError, "new trace path"):
            capture.capture(self.root / "cpu-O2.exe", profile, "fixture", trace)

    def test_stable_slots_and_full_coverage(self):
        result = compare(self.film, self.a, self.b)
        self.assertEqual((result["ticks"], result["fields"]), (9, 62))
        self.assertEqual(result["transitions"], [(1, 0, 1)])
        self.assertEqual(len(set(FIELDS)), 62)

    def test_single_bit_drift(self):
        other = self.pack("moved", self.logs["drift"])
        with self.assertRaisesRegex(ValueError, r"tick 5 \(update 4\), p1.position.x .*40c00000.*40c00001"):
            compare(self.film, self.a, other)

    def test_bad_runs(self):
        rows = self.logs["ok"].splitlines(keepends=True)
        cases = [self.logs["skip"], self.logs["stall"], b"".join(rows[:-1]), b"".join(rows[:3] + rows[4:]),
                 b"".join(rows[:3] + rows[2:]), b"".join(rows + [rows[1]]),
                 self.logs["ok"].replace(self.film.digest.encode(), b"0" * 64)]
        for raw in cases:
            with self.assertRaises(ValueError):
                self.pack("incomplete", raw)
        with self.assertRaisesRegex(ValueError, "exited"):
            self.pack("failed", self.logs["ok"], 6)
        self.assertFalse((self.root / "failed").exists())

    def test_reject_copies_and_corruption(self):
        duplicate = self.root / "duplicate"
        duplicate.write_bytes(self.a.read_bytes())
        with self.assertRaisesRegex(ValueError, "duplicate"):
            compare(self.film, self.a, duplicate)
        duplicate.write_bytes(self.b.read_bytes()[:-2])
        with self.assertRaisesRegex(ValueError, "digest"):
            compare(self.film, self.a, duplicate)
        duplicate.write_bytes(self.b.read_bytes().replace(self.film.digest.encode(), b"b" * 64))
        with self.assertRaisesRegex(ValueError, "different film"):
            compare(self.film, self.a, duplicate)

    def test_two_matching_but_invalid_runs(self):
        # Identical errors on both sides must not qualify as determinism.
        lines = self.logs["ok"].splitlines()
        row = lines[4].split()
        row[2 + FIELDS.index("seed_before")] = b"00000000"
        lines[4] = b" ".join(row)
        raw = b"\n".join(lines) + b"\n"
        a = self.pack("wrong-a", raw)
        b = self.pack("wrong-b", raw)
        with self.assertRaisesRegex(ValueError, "tick 4 .*seed_before"):
            compare(self.film, a, b)
        row[2 + FIELDS.index("p1.body")] = b"7fc00000"
        lines[4] = b" ".join(row)
        with self.assertRaisesRegex(ValueError, "invalid p1.body"):
            self.pack("nan", b"\n".join(lines) + b"\n")

    def test_reference_log(self):
        log = self.root / "recorder.log"
        lines = [f"[tick] n={n} game={n} tick={n} used={n} map=360 round=0 active=1 players=2 rng={0x80000000+n}\n"
                 for n in range(1, 10)]
        log.write_text("".join(lines))
        self.assertTrue(compare(self.film, self.a, self.b, log)["checked_recorder"])
        log.write_text("".join(lines).replace("game=7 ", "game=6 "))
        with self.assertRaisesRegex(ValueError, "tick 7 .*after"):
            compare(self.film, self.a, self.b, log)

    def test_binary_and_film_identity(self):
        file = self.root / "invalid.bin"
        for blob in (sample()[:-1], sample() + b"x", sample()[:65536], b""):
            file.write_bytes(blob)
            with self.assertRaises(ValueError):
                inspect_film(file)
        with self.assertRaisesRegex(ValueError, "N5 executable"):
            capture.binary_digest(file, self.film)
        file.write_bytes(b"x" * 65530 + b"[n5] begin 1 " + self.film.digest.encode())
        self.assertEqual(len(capture.binary_digest(file, self.film)), 64)


if __name__ == "__main__":
    unittest.main()
