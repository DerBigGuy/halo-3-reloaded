"""Offline package and release tests. GitHub and git are never invoked."""
import hashlib
import io
import os
from pathlib import Path
import subprocess
import tarfile
import tempfile
import unittest
import zipfile

PUBLISH = Path(__file__).with_name("publish-beta.js")
TAG = "v1.0.0-beta.1"
LINUX = f"Halo3-{TAG}-Linux-x86_64.tar.gz"
WINDOWS = "Halo3-Windows-Portable.zip"
MAC = "Halo3-macos-arm64.dmg"
FILES = ["Halo3-Setup.exe", WINDOWS, "Halo3-x86_64.AppImage", LINUX, MAC, "Halo3-macos-x86_64.dmg"]

# This preload allows only a local tar read. A write request can only touch the fake catalog.
FAKE = r"""
const proc = require('child_process');
const fs = require('fs');
const crypto = require('crypto');
const path = require('path');
const spawn = proc.spawnSync;
const catalog = [{tag_name:'v0.20.4'}, {tag_name:'v0.21.0-beta.31', prerelease:true}];
proc.spawnSync = (cmd, args, options) => {
    if (cmd === 'tar' && args[0] === '-xzOf') return spawn(cmd, args, options);
    if (cmd !== 'gh' || process.env.MOCK === 'offline') throw Error('Unexpected process: ' + cmd);
    const ok = {status:0, stdout:''};
    if (args[0] === 'api') return {...ok, stdout:JSON.stringify(catalog)};
    if (args[0] !== 'release') throw Error('Unexpected operation');
    if (args[1] === 'create') {
        const assets = args.slice(args.indexOf('--notes-file') + 2).map(file => ({
            name:path.basename(file), state:'uploaded', size:fs.statSync(file).size,
            digest:'sha256:' + crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex')
        }));
        if (assets.length !== 12 || !args.includes('--draft')) throw Error('Incomplete release');
        if (process.env.MOCK === 'mismatch') assets[4].digest = 'sha256:wrong';
        catalog.push({tag_name:args[2], draft:true, prerelease:true, assets});
        return ok;
    }
    if (args[1] !== 'edit') throw Error('Unexpected release operation');
    console.log('MOCK PROMOTION');
    return ok;
};
"""


class CandidateTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.mock = self.root / "mock.cjs"
        self.mock.write_text(FAKE, encoding="utf-8")
        for name in FILES:
            (self.root / name).write_bytes(b"synthetic")
            self.checksum(name)
        self.pack()

    def checksum(self, name):
        digest = hashlib.sha256((self.root / name).read_bytes()).hexdigest()
        (self.root / (name + ".sha256")).write_bytes(f"{digest}  {name}\n".encode())

    def pack(self, win=TAG, linux=TAG):
        with zipfile.ZipFile(self.root / WINDOWS, "w", zipfile.ZIP_DEFLATED) as zipped:
            zipped.writestr("VERSION", win + "\n")
        with tarfile.open(self.root / LINUX, "w:gz") as archive:
            info = tarfile.TarInfo("./usr/share/halo3/VERSION")
            data = (linux + "\n").encode()
            info.size = len(data)
            archive.addfile(info, io.BytesIO(data))
        self.checksum(WINDOWS)
        self.checksum(LINUX)

    def check(self, *args, mock="offline", error=None):
        env = dict(os.environ, MOCK=mock, HALO3_OLD_BETA_REPO="", HALO3_BETA_REPO="test/repo",
                   HALO3_PUBLIC_REPO="test/repo")
        result = subprocess.run(["node", "--require", self.mock, PUBLISH, "beta", "--dist", self.root, *args],
                                cwd=self.root, env=env, capture_output=True, text=True, timeout=15)
        self.assertEqual(result.returncode, 1 if error else 0, result.stderr)
        if error:
            self.assertIn(error, result.stderr)
            self.assertNotIn("MOCK PROMOTION", result.stdout)
        return result.stdout

    def test_local(self):
        self.assertIn(TAG, self.check("--check-local", TAG))
        self.check("--check-local", TAG, "--source", "HEAD", error="--check-local requires")

    def test_missing_platforms(self):
        for name in [MAC, "Halo3-macos-x86_64.dmg.sha256", LINUX, WINDOWS]:
            file = self.root / name
            data = file.read_bytes()
            file.unlink()
            self.check("--check-local", TAG, error=name)
            file.write_bytes(data)

    def test_wrong_versions(self):
        self.pack(linux="v0.21.0-beta.30")
        self.check("--check-local", TAG, error="Cannot confirm")
        self.pack(win="v0.21.0-beta.30")
        self.check("--check-local", TAG, error="stamped")

    def test_bad_hash(self):
        (self.root / MAC).write_bytes(b"changed")
        self.check("--check-local", TAG, error="does not match")

    def test_rollover_and_draft(self):
        self.assertEqual(self.check("--next", mock="ok").strip(), TAG)
        self.assertIn("MOCK PROMOTION", self.check(mock="ok"))
        self.check(mock="mismatch", error="Stopping before promotion")


if __name__ == "__main__":
    unittest.main()
