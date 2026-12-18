import hashlib
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch
from zipfile import ZipFile

import stage_windows
from windows_report import BUILD, FILES, REPORT, SETUP, ZIP, generate


def sha(data):
    return hashlib.sha256(data).hexdigest()


class ReportTests(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.commit = "a" * 40
        build = f"commit={self.commit}\nversion=v1.2.3\nbuild_type=Release\nsource_date_epoch=1\n"
        self.entries = {"BUILD_MANIFEST.txt": build.encode(), "VERSION": b"v1.2.3\n",
                        "Halo3.exe": b"launcher", "bin/halo3.exe": b"game", "bin/update.ps1": b"update"}
        self.entries.update({f"bin/dxc/{name}": b"fixture" for name in ("dxc.exe", "dxcompiler.dll", "dxil.dll")})
        self.entries.update({f"bin/openssl/{name}": b"fixture" for name in
                             ("libcrypto-3-x64.dll", "libssl-3-x64.dll", "LICENSE.txt")})
        self.entries["bin/shaderpack.exe"] = b"fixture"
        self.entries["bin/d3dcompiler_47.dll"] = b"fixture"
        fragment = Path(__file__).resolve().parents[2] / "packaging/windows_renderer.json.in"
        self.entries["recomplauncher.json"] = ('{"settings": [' + fragment.read_text().strip().rstrip(",") + ']}').encode()
        manifest = "".join(f"{sha(data)}  {name}\n" for name, data in self.entries.items()).encode()
        (self.root / FILES).write_bytes(manifest)
        (self.root / BUILD).write_bytes(build.encode())
        self.entries.update({"bin/files.sha256": manifest + b"END\n", "portable.txt": b"portable"})
        self.package()

    def package(self):
        with ZipFile(self.root / ZIP, "w") as archive:
            for name, data in self.entries.items():
                archive.writestr(name, data)
        (self.root / SETUP).write_bytes(b"setup")
        for name in [SETUP, ZIP]:
            (self.root / (name + ".sha256")).write_text(sha((self.root / name).read_bytes()) + "  " + name)

    def test_missing_shader_tool(self):
        manifest = self.root / FILES
        manifest.write_bytes(b"".join(row for row in manifest.read_bytes().splitlines(True) if b"dxc.exe" not in row))
        with self.assertRaisesRegex(ValueError, "Missing Windows shader tools"):
            generate(self.root, "release")

    def test_missing_https_files(self):
        manifest = self.root / FILES
        rows = manifest.read_bytes().splitlines(True)
        for filename in (b"libcrypto-3-x64.dll", b"libssl-3-x64.dll", b"openssl/LICENSE.txt"):
            with self.subTest(filename=filename):
                manifest.write_bytes(b"".join(row for row in rows if filename not in row))
                with self.assertRaisesRegex(ValueError, "Missing Windows OpenSSL"):
                    generate(self.root, "release")

    def test_compare(self):
        generate(self.root, "release")
        report = self.root / REPORT
        other = self.root / "other.json"
        other.write_bytes(report.read_bytes())
        generate(self.root, "release", other)
        self.assertIn("match", json.loads(report.read_bytes())["rebuild_comparison"])
        data = json.loads(other.read_bytes())
        data["files"]["Halo3.exe"] = "0" * 64
        other.write_text(json.dumps(data))
        with self.assertRaisesRegex(ValueError, "Rebuild differs"):
            generate(self.root, "release", other)

    def test_modified(self):
        self.entries["Halo3.exe"] = b"different"
        self.package()
        with self.assertRaisesRegex(ValueError, "File mismatch"):
            generate(self.root, "release")

    def test_missing(self):
        del self.entries["bin/halo3.exe"]
        self.package()
        with self.assertRaisesRegex(ValueError, "missing ZIP"):
            generate(self.root, "release")

    def test_draft(self):
        remote = {}
        def fake(*args):
            if args[0] == "api":
                return self.commit
            if args[1] == "view":
                return json.dumps(dict(tagName="v1.2.3", isDraft=True, isImmutable=False, isPrerelease=False,
                                       assets=[dict(name=n, digest=d) for n, d in remote.items()]))
            self.assertEqual(args[:2], ("release", "upload"))
            for name in args[5:]:
                remote[Path(name).name] = "sha256:" + sha(Path(name).read_bytes())
        with patch.object(stage_windows, "gh", fake):
            stage_windows.stage(self.root, None, True)
            self.assertEqual(len(remote), 7)
            stage_windows.stage(self.root, None, False)
            remote[ZIP] = "conflict"
            with self.assertRaisesRegex(ValueError, "Draft conflict"):
                stage_windows.stage(self.root, None, True)


if __name__ == "__main__":
    unittest.main()
