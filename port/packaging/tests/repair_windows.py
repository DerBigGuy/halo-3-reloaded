"""Run on Windows with Python 3. Uses an isolated install and a loopback release."""
import ctypes
import hashlib
import http.server
import json
import os
from pathlib import Path
import subprocess
import tempfile
import threading
import zipfile

updater = Path(__file__).resolve().parents[1] / "update-windows.ps1"
tag = "v1.2.3-beta.4"
package = "Halo3-Windows-Portable.zip"


def run(root, api, expected, repair=True):
    env = dict(os.environ, HALO3_UPDATE_API_URL=api, RECOMPLAUNCHER="0",
               HALO3_UPDATE_BETA_API_URL=api + "/list", HALO3_UPDATE_WEB_URL="")
    result = subprocess.run(
        ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(updater),
         "-InstallDir", str(root), "-CurrentVersion", tag if repair else "v1.2.3-beta.3",
         "-Report", "-Channel", "beta"] + (["-Repair"] if repair else []),
        env=env, timeout=30, capture_output=True, text=True)
    assert result.returncode == expected, (result.returncode, result.stdout, result.stderr)
    return result.stdout


def test_repair():
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp) / "test install"
        (root / "bin").mkdir(parents=True)
        files = {name: name.encode() for name in (
            "Halo3.exe", "SHADER_ABI", "bin/halo3.exe", "bin/update.ps1", "bin/xiso.exe",
            "bin/xex2pe.exe", "bin/shaderpack.exe", "bin/extract-odst-dlc.exe")}
        files["VERSION"] = (tag + "\n").encode()
        files["bin/update.ps1"] = updater.read_bytes()
        files["bin/files.sha256"] = ("".join(
            f"{hashlib.sha256(data).hexdigest()}  {name}\n" for name, data in files.items()) + "END\n").encode()
        for name, data in files.items():
            (root / name).write_bytes(data)
        (root / "data").mkdir()
        prefs = root / "data/halo3.ini"
        prefs.write_bytes(b"keep")
        disc = root / "data/disc/sentinel"
        disc.parent.mkdir()
        disc.write_bytes(b"local disc")
        (root / "Uninstall.exe").write_bytes(b"installed")
        with zipfile.ZipFile(Path(tmp) / package, "w") as archive:
            for name, data in files.items():
                archive.writestr(name, data)
            archive.writestr("data/halo3.ini", b"never publish this")
            archive.writestr("data/disc/sentinel", b"never publish this")
            archive.writestr("portable.txt", b"portable")
        blob = (Path(tmp) / package).read_bytes()
        digest = hashlib.sha256(blob).hexdigest().encode()
        assets = {package: blob, package + ".sha256": b"0" * 64}
        requests = []

        class Release(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                requests.append(self.path)
                if self.path in ("/release", "/release/list"):
                    release = {"tag_name": tag, "prerelease": True, "assets": [
                        {"name": name, "browser_download_url": f"{url}/{name}"} for name in assets
                    ]}
                    body = json.dumps([release] if self.path.endswith("/list") else release).encode()
                else:
                    body = assets[self.path[1:]]
                self.send_response(200)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

        with http.server.HTTPServer(("127.0.0.1", 0), Release) as server:
            url = f"http://127.0.0.1:{server.server_port}"
            api = url + "/release"
            threading.Thread(target=server.serve_forever, daemon=True).start()
            try:
                run(root, api, 21)
                script = root / "bin/update.ps1"
                script.write_bytes(b"stale")
                (root / "VERSION").unlink()
                output = run(root, api, 10)
                assert "FIXED updater" in output and "FIXED version" in output
                assert script.read_bytes() == files["bin/update.ps1"]
                assert (root / "VERSION").read_bytes() == files["VERSION"]
                script.unlink()
                assert "FIXED updater" in run(root, api, 10)
                assert script.read_bytes() == files["bin/update.ps1"]
                # A simultaneous update owns the folder. No download or replacement.
                lock = ctypes.windll.kernel32.CreateFileW
                lock.restype = ctypes.c_void_p
                handle = lock(str(root / ".halo3-update.lock"), 0x40000000, 0, None, 4, 0, None)
                assert handle != ctypes.c_void_p(-1).value
                try:
                    assert "ISSUE busy" in run(root, api, 12)
                finally:
                    ctypes.windll.kernel32.CloseHandle(ctypes.c_void_p(handle))
                assert not requests
                game = root / "bin/halo3.exe"
                game.write_bytes(b"bad/halo3.exe")
                (root / "VERSION").unlink()
                assert "ISSUE checksum" in run(root, api, 12)
                assert game.read_bytes() == b"bad/halo3.exe"
                assert not (root / "VERSION").exists()
                assets[package + ".sha256"] = digest
                run(root, api, 10)
                run(root, api, 21)
                assert game.read_bytes() == files["bin/halo3.exe"]
                assert prefs.read_bytes() == b"keep"
                assert disc.read_bytes() == b"local disc"
                assert not (root / "portable.txt").exists()
                assert (root / "Uninstall.exe").read_bytes() == b"installed"
                # Normal portable updates use the same verification and may
                # never publish a zip's data directory over the player's files.
                (root / "Uninstall.exe").unlink()
                (root / "portable.txt").touch()
                (root / "VERSION").write_bytes(b"v1.2.3-beta.3\n")
                script.write_bytes(b"previous")
                with zipfile.ZipFile(Path(tmp) / "invalid.zip", "w") as archive:
                    for name, data in files.items():
                        archive.writestr(name, b"wrong" if name == "bin/update.ps1" else data)
                bad = (Path(tmp) / "invalid.zip").read_bytes()
                assets[package] = bad
                assets[package + ".sha256"] = hashlib.sha256(bad).hexdigest().encode()
                assert "ISSUE verify" in run(root, api, 12, repair=False)
                assert script.read_bytes() == b"previous"
                assets[package], assets[package + ".sha256"] = blob, digest
                run(root, api, 10, repair=False)
                assert (root / "VERSION").read_bytes() == files["VERSION"]
                assert script.read_bytes() == files["bin/update.ps1"]
                assert prefs.read_bytes() == b"keep"
                assert disc.read_bytes() == b"local disc"
                assert (root / "portable.txt").exists()
                assert not list(root.glob(".halo3-update-*"))
            finally:
                server.shutdown()


if __name__ == "__main__":
    test_repair()
    print("Windows package repair checks passed.")
