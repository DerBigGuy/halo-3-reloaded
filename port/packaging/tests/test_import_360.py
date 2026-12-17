"""Run the real launcher queue on a temporary folder tree. No game or display required."""
import os
from pathlib import Path
import subprocess
import tempfile


def main():
    windows = os.name == "nt"
    flags = (["-municode", "-lgdi32", "-lshell32", "-lcomdlg32", "-lole32", "-ladvapi32"] if windows else
             [*subprocess.check_output(["pkg-config", "--cflags", "freetype2", "dbus-1", "x11"], text=True).split(),
              "-lpthread", "-lm", "-ldl"])
    with tempfile.TemporaryDirectory(prefix="import-360-") as scratch:
        base = Path(scratch)
        exe = base / ("import.exe" if windows else "import")
        subprocess.run([os.environ.get("CC", "gcc" if windows else "clang"), "-std=gnu11", "-Wall", "-Wextra",
                        "-DHALO3_RELEASE_BUILD=1", str(Path(__file__).with_name("launcher_import_360.c").resolve()),
                        "-o", str(exe), *flags], cwd=base, check=True)
        data = base / "Halo 3"
        source = base / "360 backup"
        nested = source / "Content" / "1234567890" / "4D5307E6" / "00000001"
        nested.mkdir(parents=True)
        data.mkdir()
        dest = data / "import"

        def queue(folder=source, cancel=False):
            env = {k: v for k, v in os.environ.items() if not k.startswith("HALO3_")}
            env["HALO3_IMPORT_TEST"] = "1"
            if cancel:
                env["HALO3_IMPORT_CANCEL"] = "1"
            result = subprocess.check_output([str(exe), str(folder), str(data)], env=env, cwd=base,
                                             text=True, timeout=10)
            return tuple(map(int, result.split()))

        # The launchers recognise candidate headers. Full hash validation is tested in forge_maps.py.
        sample = bytearray(70000)
        sample[:4] = b"CON "
        sample[0x347] = 1
        sample[0x360:0x364] = bytes.fromhex("4d5307e6")
        sample[0x379] = 0x24
        sample[-12:] = b"last 12 data"
        (nested / "slayer11").write_bytes(sample)
        (source / "map with spaces").write_bytes(sample)
        for field in (0, 0x347, 0x360, 0x379):
            other = bytearray(sample)
            other[field] ^= 1
            (nested / f"other{field}").write_bytes(other)
        (source / "short").write_bytes(sample[:64])
        if not windows:
            (source / "linked").symlink_to(nested / "slayer11")
            (source / "cycle").symlink_to(source, target_is_directory=True)
        assert queue(cancel=True) == (0, 0, 0) and not list(dest.iterdir())
        assert queue() == (2, 0, 0)
        assert (dest / "slayer11").read_bytes() == sample
        assert (dest / "map with spaces").read_bytes() == sample
        (dest / "slayer11").write_bytes(b"previous save")
        assert queue() == (0, 2, 0)
        assert (dest / "slayer11").read_bytes() == b"previous save"
        assert (nested / "slayer11").read_bytes() == sample
        assert set(p.name for p in dest.iterdir()) == {"slayer11", "map with spaces"}
        assert queue(base / "missing") == (0, 0, 1)
        print("Passed Xbox 360 launcher filtering, cancellation, nested folders and duplicate preservation")


if __name__ == "__main__":
    main()
