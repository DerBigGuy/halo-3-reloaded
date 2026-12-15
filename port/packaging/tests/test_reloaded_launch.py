"""Private fixtures for the no-arguments game shortcut. No games or real profiles."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
WIN = os.name == "nt"
ODST = (HERE.parent / "odst_icon_48.h").exists()
SLOT = "Odst" if ODST else "Halo3"
KEY = SLOT.lower()
PREFIX = SLOT.upper()
OTHER = "Halo3" if ODST else "Odst"


class DirectLaunch(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(temp.cleanup)
        cls.root = Path(temp.name).resolve()
        cls.program = cls.root / "Game & tools"
        cls.driver = (cls.program / ("Halo3ODST.exe" if ODST else "Halo3.exe") if WIN else
                      cls.program / "usr/bin" / ("halo3-odst-launcher" if ODST else "halo3-launcher"))
        cls.driver.parent.mkdir(parents=True)
        cls.entry = cls.driver if WIN else cls.program / "AppRun"
        if not WIN:
            cls.entry.write_bytes((HERE.parent / "AppRun").read_bytes())
        flags = (["-municode", "-lgdi32", "-lshell32", "-lcomdlg32", "-lole32", "-ladvapi32"] if WIN else
                 ["-I/usr/include/freetype2", "-I/usr/include/dbus-1.0", "-I/usr/lib/x86_64-linux-gnu/dbus-1.0/include",
                  "-lpthread", "-lm", "-ldl"])
        subprocess.run([os.environ.get("CC", "gcc" if WIN else "clang"), "-std=gnu11", "-Wall", "-Wextra",
                        "-D" + PREFIX + "_RELEASE_BUILD=1", str(HERE / "launcher_reloaded.c"), "-o", str(cls.driver),
                        *flags], check=True)

    def setUp(self):
        tmp = tempfile.TemporaryDirectory(dir=self.root)
        self.addCleanup(tmp.cleanup)
        self.local = Path(tmp.name)
        self.env = {k: v for k, v in os.environ.items()
                    if not k.startswith(("HALO3_", "ODST_", "APPIMAGE", "RECOMPLAUNCHER"))}
        self.env.update(RELOADED_TEST_ROOT=str(self.local), LOCALAPPDATA=str(self.local),
                        XDG_DATA_HOME=str(self.local), HOME=str(self.local))
        state = self.local / ("Halo Reloaded" if WIN else "halo-reloaded")
        self.file = state / "library.json"
        self.data = state / "data" / KEY
        self.data.mkdir(parents=True)
        (self.data / "launcher.ini").write_text("profile=Stale\n")
        self.install = dict(Entry=str(self.entry), Managed=True, Disc=str(self.local / "Disc & files"),
                            NeedsSetup=False, LinkedPaths=None)
        self.lib = {"Selected": 1, OTHER: {"Install": {"Entry": str(self.entry)}},
                    SLOT: {"Previous": {"Entry": str(self.entry)}, "Install": self.install},
                    "Players": [{"Profile": "Other"}], "Profile": "New Pilot", "Offline": False}

    def run_driver(self, **env):
        return subprocess.check_output([self.driver], cwd=self.root, env={**self.env, **env},
                                       encoding="utf-8", timeout=8).splitlines()

    def start(self, **env):
        raw = json.dumps(self.lib, indent=2).replace("&", r"\u0026").encode()
        self.file.write_bytes(raw)
        output = self.run_driver(**env)
        self.assertEqual(self.file.read_bytes(), raw)
        return output

    @unittest.skipUnless(WIN and not ODST, "Windows Halo 3 desktop entry")
    def test_desktop_launcher_route(self):
        app = self.local / "Programs" / "Halo Reloaded" / "launcher"
        app.mkdir(parents=True)
        target = app / "HaloReloaded.exe"
        target.write_bytes(b"fixture only")
        marker = app / ".halo-reloaded"
        marker.write_text("unrelated", encoding="utf-8")
        (app / ".launcher-version").write_text("1.5.1", encoding="utf-8")
        def route():
            return self.start(RELOADED_TEST_DESKTOP="1")
        self.assertEqual(route(), ["1", "direct"])
        marker.write_text("Halo Reloaded launcher 1", encoding="utf-8")
        self.assertEqual(route(), ["1", str(target)])
        (self.data / "launcher.ini").write_text("skip_launcher=1\n")
        self.assertEqual(route(), ["1", "direct"])
        (self.data / "launcher.ini").write_text("skip_launcher=0\n")
        target.unlink()
        self.assertEqual(route(), ["1", "direct"])
        self.install["Entry"] = str(self.local / "different.exe")
        self.assertEqual(route(), ["0"])

    def test_play_and_switch(self):
        self.assertEqual(self.start(RELOADED_TEST_PLAYER="1"), ["1", "New Pilot"])
        expected = ["1", "New Pilot", str(self.data), self.install["Disc"],
                    str(self.data / ("halo3_odst.ini" if ODST else "halo3.ini"))]
        expected += ["", str(self.local / "halo-profiles")] if ODST else [str(self.data / "launcher-dlc")]
        self.assertEqual(self.start(), expected)
        for selected in ("Player 1", None, "Pilot Two", "New Pilot"):
            self.lib["Profile"] = selected
            self.assertEqual(self.start(), ["1", selected or "Player 1"] + expected[2:])
        self.assertEqual((self.data / "launcher.ini").read_text(), "profile=Stale\n")

    def test_existing_spelling_and_old_odst_saves(self):
        legacy = self.data / "profiles"
        legacy.mkdir()
        self.lib["Players"] = [dict(Game=1, Name=name, Profiles=str(legacy), HadProgress=True)
                               for name in ["Someone Else", "New PILOT"]]
        self.assertEqual(self.start()[1], "New PILOT")
        if ODST:
            self.assertEqual(self.start()[-1], str(legacy))
            self.assertEqual(self.start(ODST_PROFILES=str(self.root))[-1], str(self.root))
            self.lib["Profile"] = "Someone New"
            self.assertEqual(self.start()[-1], str(self.local / "halo-profiles"))

    def test_link_and_upgrade_keep_folders(self):
        p = {key: str(self.local / (key + " & Co")) for key in ("Data", "Config", "Profiles", "Dlc")}
        p["Dlc"] += " \u00e9\U0001f680"
        self.install["LinkedPaths"] = p
        for managed in (False, True):
            self.install["Managed"] = managed
            expected = ["1", "New Pilot", p["Data"], self.install["Disc"] if managed else "",
                        p["Config"], p["Dlc"]]
            self.assertEqual(self.start(), expected + ([p["Profiles"]] if ODST else []))

    def test_other_copy_and_explicit_launches(self):
        for key in ("RECOMPLAUNCHER", "RECOMPLAUNCHER_DATA", PREFIX + "_PROFILE_NAME", PREFIX + "_DATA"):
            self.assertEqual(self.start(**{key: "explicit"}), ["0"])
        self.install["Entry"] += ".other"
        self.assertEqual(self.start(), ["0"])

    def test_unusable_selection_or_setup(self):
        self.install["NeedsSetup"] = True
        self.assertEqual(self.start(), ["-1"])
        self.install["NeedsSetup"] = False
        for invalid in ("", "A  B", " X", "a" * 16, "Bad\nName", "2Test"):
            self.lib["Profile"] = invalid
            self.assertEqual(self.start(), ["-1"])
        self.lib["Profile"] = "Valid"
        self.install["Disc"] = "relative"
        self.assertEqual(self.start(), ["-1"])

    def test_no_library_and_malformed(self):
        self.assertEqual(self.run_driver(), ["0"])
        for data in (b"{", b'{"Profile":"\\ud800"}', b'{"Profile":"X\\u0000Y"}',
                     json.dumps(self.lib).encode()[:-1] + b', "Profile":"Duplicate"}',
                     b'{"ignored":' + b"[" * 32 + b"]" * 32 + b"}", b" " * 262145,
                     json.dumps(self.lib).encode() + b" garbage"):
            self.file.write_bytes(data)
            self.assertEqual(self.run_driver(), ["0"])

    @unittest.skipIf(WIN, "AppImage only")
    def test_linked_appimage(self):
        self.install["Entry"] = str(self.local / "Game.AppImage")
        env = dict(self.env, APPIMAGE=self.install["Entry"])
        expected = self.start(APPIMAGE=env["APPIMAGE"])
        self.assertEqual(expected[0], "1")
        self.assertEqual(subprocess.check_output(["bash", self.entry], env=env, encoding="utf-8",
                                                 timeout=8).splitlines(), expected)


if __name__ == "__main__":
    unittest.main()
