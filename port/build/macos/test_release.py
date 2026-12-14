"""Portable tests for release metadata and the Mac release pipeline. No real builds."""
import contextlib
import hashlib
import io
import os
from pathlib import Path
import plistlib
import sys
import tarfile
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import release


class MacReleaseTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.base = Path(tmp.name)
        self.output = self.base / "output"

    def cli(self, *args):
        with patch.object(sys, "argv", ["release.py", *args, "--output", str(self.output)]), \
             patch.object(release.sys, "platform", "darwin"), \
             contextlib.redirect_stderr(io.StringIO()), contextlib.redirect_stdout(io.StringIO()):
            release.main()

    @staticmethod
    def games(args, folder):
        for name in release.assets():
            (folder / name).write_bytes(b"local test")

    def test_asset_set(self):
        self.assertEqual(release.assets(), ["Halo3-macos-arm64.dmg", "Halo3-macos-x86_64.dmg"])

    def test_require_a_game_version(self):
        for bad in ("", "v1", "1.2.3", "halo-reloaded", "v1.2.3-beta.", "v1.2.3-rc.2", "v1.2.3/path"):
            with self.subTest(bad), self.assertRaises(SystemExit):
                self.cli("game", "--tag", bad)

    def test_refuse_unsigned_notary_and_signed_prebuilt(self):
        with patch.dict(os.environ, {"SIGN_IDENTITY": "-"}), self.assertRaises(SystemExit):
            self.cli("game", "--tag", "v0.21.0", "--notarize")
        with patch.dict(os.environ, {"SIGN_IDENTITY": "test"}), self.assertRaises(SystemExit):
            self.cli("game", "--package-only", "--tag", "v0.21.0")

    def test_no_overwrite(self):
        self.output.mkdir()
        image = self.output / release.assets()[0]
        image.write_bytes(b"previous")
        with self.assertRaises(SystemExit):
            self.cli("game", "--tag", "v0.21.0")
        self.assertEqual(image.read_bytes(), b"previous")

    def test_both_architectures_before_export(self):
        def check(image, tag, signed):
            if "x86_64" in image.name:
                raise ValueError("invalid Intel build")

        with patch.object(release, "game_images", self.games), patch.object(release, "verify_image", check):
            with self.assertRaises(ValueError):
                self.cli("game", "--tag", "v0.21.0-beta.31")
        self.assertEqual(list(self.output.iterdir()), [])

    def test_hash_after_stapling(self):
        def staple(image):
            with image.open("ab") as stream:
                stream.write(b"stapled")

        with patch.dict(os.environ, {"SIGN_IDENTITY": "test"}), patch.object(release, "game_images", self.games), \
             patch.object(release, "notarize", staple), patch.object(release, "verify_image") as verify:
            self.cli("game", "--tag", "v0.21.0-beta.31", "--notarize")
        self.assertEqual(verify.call_count, 2)
        self.assertEqual(len(list(self.output.iterdir())), 4)
        for name in release.assets():
            data = (self.output / name).read_bytes()
            self.assertTrue(data.endswith(b"stapled"))
            digest = hashlib.sha256(data).hexdigest()
            self.assertEqual((self.output / (name + ".sha256")).read_bytes(), f"{digest}  {name}\n".encode())

    def test_game_metadata(self):
        tag = "v0.21.0-beta.31"
        app = self.base / "Halo 3.app"
        manifest = app / "Contents/Resources/recomplauncher.json"
        manifest.parent.mkdir(parents=True)
        manifest.write_bytes((release.REPO / manifest.name).read_bytes())
        info = dict(CFBundleIdentifier=release.GAME_ID, CFBundleExecutable="Halo3Launcher",
                    CFBundleVersion="0.21.0", CFBundlePackageType="APPL",
                    CFBundleShortVersionString="0.21.0", LSMinimumSystemVersion="14.4",
                    Halo3Architecture="arm64", Halo3ReleaseVersion=tag, Halo3SetupProtocol=1,
                    Halo3UpdateRepository="madebyjordan/halo-3-reloaded")
        path = app / "Contents/Info.plist"
        with patch.object(release, "run"):
            path.write_bytes(plistlib.dumps(info))
            release.verify_bundle(app, tag, "arm64")
            original = manifest.read_bytes()
            manifest.write_bytes(b"{}")
            with self.assertRaisesRegex(ValueError, "settings manifest"):
                release.verify_bundle(app, tag, "arm64")
            manifest.write_bytes(original)
            for key, wrong in (("Halo3Architecture", "x86_64"), ("Halo3ReleaseVersion", "v0.21.0-beta.30"),
                               ("Halo3SetupProtocol", 0), ("Halo3PlaytestProfile", "local"),
                               ("CFBundleVersion", "0.20.0"), ("CFBundlePackageType", "BNDL"),
                               ("Halo3UpdateRepository", "madebyjordan/halo-3"), ("CFBundleIdentifier", "other")):
                path.write_bytes(plistlib.dumps({**info, key: wrong}))
                with self.subTest(key), self.assertRaises(ValueError):
                    release.verify_bundle(app, tag, "arm64")

    def test_dependency_digest_checked_before_extraction(self):
        (self.base / "MoltenVK-macos.tar").write_bytes(b"wrong archive")
        with patch.object(release, "run"), patch.object(tarfile, "open") as unpack:
            with self.assertRaisesRegex(ValueError, "pinned release"):
                release.fetch_molten(self.base / "libMoltenVK.dylib", self.base)
            unpack.assert_not_called()

    def test_extract_only_one_mac_library(self):
        archive = self.base / "MoltenVK-macos.tar"
        target = self.output / "libMoltenVK.dylib"
        members = ["MoltenVK/dynamic/dylib/macOS/libMoltenVK.dylib", "ignored-file"]
        with patch.object(release, "run") as commands:
            for duplicate in (True, False):
                with tarfile.open(archive, "w") as tar:
                    for name in members + (["extra/" + members[0]] if duplicate else []):
                        entry = tarfile.TarInfo(name)
                        entry.size = 4
                        tar.addfile(entry, io.BytesIO(b"data"))
                with patch.object(release, "MVK_SHA", release.digest(archive)):
                    if duplicate:
                        with self.assertRaisesRegex(ValueError, "universal macOS"):
                            release.fetch_molten(target, self.base)
                        self.assertFalse(target.exists())
                    else:
                        release.fetch_molten(target, self.base)
                        self.assertEqual(target.read_bytes(), b"data")
                        self.assertFalse((self.base / "ignored-file").exists())
                        for cpu in release.ARCHES:
                            commands.assert_any_call("lipo", target, "-verify_arch", cpu)

    def test_game_build_checks_moltenvk_one_architecture_at_a_time(self):
        lib = self.base / "libMoltenVK.dylib"
        lib.write_bytes(b"test")
        args = SimpleNamespace(tag="v0.21.0", fetch_moltenvk=False, package_only=True)
        with patch.dict(os.environ, {"MOLTENVK_LIBRARY": str(lib)}), patch.object(release, "run") as commands:
            release.game_images(args, self.base)
        checks = [c.args for c in commands.call_args_list if c.args[0] == "lipo"]
        self.assertEqual(checks, [("lipo", lib, "-verify_arch", cpu) for cpu in release.ARCHES])

    def test_no_empty_or_oversize_image(self):
        image = self.base / release.assets()[0]
        image.touch()
        with self.assertRaises(ValueError):
            release.write_metadata(image)
        with patch.object(Path, "stat") as stat:
            stat.return_value.st_size = 512 * 1024 * 1024 + 1
            with self.assertRaises(ValueError):
                release.write_metadata(image)
        self.assertFalse(image.with_suffix(".dmg.sha256").exists())


if __name__ == "__main__":
    unittest.main()
