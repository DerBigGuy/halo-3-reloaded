"""Generate public Windows build evidence without unpacking or executing files."""
import argparse
import hashlib
import json
from pathlib import Path
import re
from zipfile import ZipFile

FILES = "Halo3-Windows-files.sha256"
BUILD = "Halo3-Windows-build.txt"
REPORT = "Halo3-Windows-verification.json"
ZIP = "Halo3-Windows-Portable.zip"
SETUP = "Halo3-Setup.exe"


def digest(stream):
    sha = hashlib.sha256()
    for block in iter(lambda: stream.read(65536), b""):
        sha.update(block)
    return sha.hexdigest()


def require(condition, message):
    if not condition:
        raise ValueError(message)


def generate(folder, target, reference=None):
    manifest = (folder / FILES).read_bytes()
    files = {}
    for line in manifest.decode().splitlines():
        match = re.fullmatch(r"([0-9a-f]{64})  ([\w./-]+)", line)
        require(match, "Invalid checksum row")
        value, name = match.groups()
        require(name not in files and not name.startswith("/") and ".." not in name.split("/"),
                f"Invalid or duplicate path: {name}")
        files[name] = value
    require({"Halo3.exe", "bin/halo3.exe", "bin/update.ps1", "VERSION", "BUILD_MANIFEST.txt"} <= files.keys(),
            "Missing core Windows files")
    require({"bin/dxc/dxc.exe", "bin/dxc/dxcompiler.dll", "bin/dxc/dxil.dll", "bin/d3dcompiler_47.dll",
             "bin/shaderpack.exe", "recomplauncher.json"} <= files.keys(), "Missing Windows shader tools or settings")
    require({"bin/openssl/libcrypto-3-x64.dll", "bin/openssl/libssl-3-x64.dll", "bin/openssl/LICENSE.txt"}
            <= files.keys(), "Missing Windows OpenSSL libraries or licence")
    build = (folder / BUILD).read_bytes()
    require(hashlib.sha256(build).hexdigest() == files["BUILD_MANIFEST.txt"], "Build metadata mismatch")
    metadata = dict(line.split("=", 1) for line in build.decode().splitlines()[:4])
    require(set(metadata) == {"commit", "version", "build_type", "source_date_epoch"}, "Incomplete metadata")
    checks = ["Windows binary layout and import checks", "Build manifest hash"]
    packages = {}
    for name in ([ZIP, SETUP] if target == "release" else [ZIP if target == "windows-zip" else SETUP]):
        with (folder / name).open("rb") as stream:
            packages[name] = digest(stream)
        require((folder / (name + ".sha256")).read_text().strip() == packages[name] + "  " + name,
                f"Package checksum mismatch: {name}")
        checks.append(name + " SHA-256")
    if ZIP in packages:
        with ZipFile(folder / ZIP) as archive:
            expected = set(files) | {"bin/files.sha256", "portable.txt"}
            require(len(archive.namelist()) == len(expected) and set(archive.namelist()) == expected,
                    "Unexpected or missing ZIP entries")
            require(archive.read("bin/files.sha256") == manifest + b"END\n", "Manifest mismatch")
            for name, value in files.items():
                with archive.open(name) as stream:
                    require(digest(stream) == value, f"File mismatch: {name}")
            require(archive.read("VERSION").decode().strip() == metadata["version"], "Version mismatch")
            settings = json.loads(archive.read("recomplauncher.json"))["settings"]
            renderers = [field for field in settings if field.get("id") == "renderer"]
            key = "display/renderer"
            require(len(renderers) == 1 and renderers[0]["defaults"] == {key: "auto"} and
                    [choice["set"][key] for choice in renderers[0]["choices"]] == ["auto", "vulkan", "d3d12", "d3d11"],
                    "Invalid Windows renderer choices")
            checks.append("Windows renderer choices and Direct3D compiler files")
            providers = [field for field in settings if field.get("id") == "https_provider"]
            key = "network/https_provider"
            require(len(providers) == 1 and providers[0]["defaults"] == {key: "schannel"} and
                    [choice["set"][key] for choice in providers[0]["choices"]] == ["schannel", "openssl"],
                    "Invalid Windows HTTPS provider choices")
            checks.append("Windows Schannel default, OpenSSL opt-in, libraries and licence")
            archive.read("portable.txt")  # Verify CRC for the untracked portable marker.
        checks.append("All portable archive entries and installed file hashes")
    comparison = "Not performed"
    if reference:
        require(reference.resolve() != (folder / REPORT).resolve(), "Supply a separate build report")
        prior = json.loads(reference.read_text(encoding="utf-8"))
        require(re.fullmatch("[0-9a-f]{40}", metadata["commit"]), "A clean commit is required")
        require(prior["source"] == metadata and prior["files"] == files, "Rebuild differs")
        comparison = "All installed file hashes match supplied build report"
    result = {"source": metadata, "packages": packages, "files": files,
              "build_environment_and_dependencies": BUILD, "checks_passed": checks,
              "rebuild_comparison": comparison, "scope": "Windows packaging only. No gameplay tests."}
    (folder / REPORT).write_bytes((json.dumps(result, indent=2, sort_keys=True) + "\n").encode())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--target", choices=["release", "windows-zip", "windows-exe"], default="release")
    parser.add_argument("--compare", type=Path, help="Verification JSON from a separate build")
    args = parser.parse_args()
    generate(args.folder, args.target, args.compare)
