"""Run the Windows upgrade worker and handoff script in an offline portable install."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
import uuid


PACKAGING = Path(__file__).resolve().parents[1]


@unittest.skipUnless(os.name == "nt" and shutil.which("gcc"), "Windows with MinGW required")
class WindowsHandoff(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.root = Path(tmp.name) / "Test install"
        (cls.root / "bin").mkdir(parents=True)
        (cls.root / "portable.txt").touch()
        cls.driver = cls.root / "Halo3.exe"
        subprocess.run(["gcc", "-std=gnu11", "-DHALO3_RELEASE_BUILD", "-Wall", "-Wextra",
                        str(PACKAGING / "tests/launcher_handoff_windows.c"), "-o", str(cls.driver),
                        "-lgdi32", "-lshell32", "-lcomdlg32", "-lole32", "-ladvapi32"], check=True)

        # Keep the real report and handoff code. Omit all network and game update
        # functions and resolve the installed launcher only inside the fixture.
        script = (PACKAGING / "update-windows.ps1").read_text(encoding="utf-8")
        script = (script[:script.index("function ConvertFrom-LauncherPointer")] +
                  script[script.index("function New-LauncherStartInfo"):script.index("function Get-BuildVersion")])
        local = "[Environment]::GetFolderPath('LocalApplicationData')"
        if script.count(local) != 1:
            raise ValueError("Expected one launcher install path")
        (cls.root / "bin/update.ps1").write_text(script.replace(local, "$InstallDir"), encoding="utf-8")
        app = cls.root / "Programs/Halo Reloaded/launcher"
        app.mkdir(parents=True)
        os.link(cls.driver, app / "HaloReloaded.exe")
        (app / ".halo-reloaded").write_bytes(b"Halo Reloaded launcher 1")
        (app / ".launcher-version").write_bytes(b"1.4.0")

    def probe(self, **options):
        env = {k: v for k, v in os.environ.items()
               if not k.startswith(("HALO3_", "RECOMPLAUNCHER", "TEST_"))}
        key = "Local\\Halo3Test-" + uuid.uuid4().hex
        env.update(TEST_STANDALONE_CLOSED=key, TEST_HANDOFF_CONFIRMED=key + "-ack", **options)
        return subprocess.run([str(self.driver)], cwd=self.root, env=env, check=True,
                              text=True, capture_output=True, timeout=20).stdout.strip()

    def test_close_while_reloaded_is_open(self):
        self.assertEqual(self.probe(), "exit=23 progress=96 close=1 handoff=1 error=0")

    def test_rejected(self):
        self.assertEqual(self.probe(TEST_REJECT="1"), "exit=12 progress=96 close=0 handoff=0 error=1")

    def test_cancelled(self):
        self.assertEqual(self.probe(TEST_CANCEL="1"), "exit=14 progress=0 close=0 handoff=0 error=0")


if __name__ == "__main__":
    unittest.main()
