#!/usr/bin/env python3
"""Build and verify the Apple silicon and Intel Halo 3 disk images on macOS."""
import argparse
import contextlib
import hashlib
import os
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
ARCHES = ("arm64", "x86_64")
GAME_ID = "io.github.madebyjordan.halo3"
MVK_URL = "https://github.com/KhronosGroup/MoltenVK/releases/download/v1.4.2/MoltenVK-macos.tar"
MVK_SHA = "f95765a6229cb7b915990a2890ce12ebe36a730b021545d3d52ae69ce4c4024e"
TAG = re.compile(r"v[0-9]{1,4}\.[0-9]{1,4}\.[0-9]{1,4}(?:-beta\.[0-9]{1,5})?")


def run(*args, **kwargs):
    subprocess.run([str(arg) for arg in args], check=True, **kwargs)


def verify_arch(binary, cpu):
    # Apple lipo treats everything after -verify_arch as architecture names.
    run("lipo", binary, "-verify_arch", cpu)


def digest(path):
    h = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(256 * 1024), b""):
            h.update(block)
    return h.hexdigest()


def assets():
    return [f"Halo3-macos-{arch}.dmg" for arch in ARCHES]


def write_metadata(image):
    size = image.stat().st_size
    if not 0 < size <= 512 * 1024 * 1024:
        raise ValueError(f"Unexpected package size for {image.name}")
    checksum = digest(image)
    image.with_suffix(".dmg.sha256").write_bytes(f"{checksum}  {image.name}\n".encode("ascii"))


def fetch_molten(destination, staging):
    archive = staging / "MoltenVK-macos.tar"
    run("curl", "--fail", "--silent", "--show-error", "--location", "--proto", "=https",
        "--proto-redir", "=https", "--retry", "2", "-o", archive, MVK_URL)
    if digest(archive) != MVK_SHA:
        raise ValueError("MoltenVK archive does not match the pinned release.")
    with tarfile.open(archive) as tar:
        matches = [m for m in tar if m.isfile() and m.name.endswith("/dynamic/dylib/macOS/libMoltenVK.dylib")]
        if len(matches) != 1:
            raise ValueError("Expected the universal macOS MoltenVK dylib.")
        destination.parent.mkdir(exist_ok=True, parents=True)
        with tar.extractfile(matches[0]) as src, destination.open("xb") as dst:
            shutil.copyfileobj(src, dst)
    for cpu in ARCHES:
        verify_arch(destination, cpu)


def game_images(args, staging):
    test = staging / "test-update"
    run("clang", "-fobjc-arc", "-framework", "AppKit", "-framework", "Security", HERE / "test_update.m", "-o", test)
    run(test)
    out = Path(os.environ.get("OUT_DIR", REPO / "build-pc/macos")).resolve()
    env = dict(os.environ, HALO3_VERSION=args.tag, OUT_DIR=str(out), HALO3_UPDATE_REPO="madebyjordan/halo-3-reloaded")
    for key in ("HALO3_PIPELINE_KEYS", "HALO3_PLAYTEST_PROFILE", "HALO3_DATA", "HALO3_DISC", "HALO3_CONFIG"):
        env.pop(key, None)
    lib = out / "lib/libMoltenVK.dylib"
    if args.fetch_moltenvk:
        # Use a private dependency directory. Never replace an existing developer library.
        lib = staging / "vendor/libMoltenVK.dylib"
        fetch_molten(lib, staging)
        env["MOLTENVK_LIBRARY"] = str(lib)
        env.pop("MOLTENVK_LICENSE", None)
    else:
        lib = Path(env.get("MOLTENVK_LIBRARY", lib))
    if not lib.is_file():
        raise FileNotFoundError("Provide MOLTENVK_LIBRARY or pass --fetch-moltenvk.")
    for cpu in ARCHES:
        verify_arch(lib, cpu)
    for arch in ARCHES:
        # Keep only one architecture's intermediates on a hosted runner. Local
        # incremental builds and their dependencies remain in the developer's OUT_DIR.
        temporary = args.fetch_moltenvk and not args.package_only and os.environ.get("RUNNER_ENVIRONMENT") == "github-hosted"
        with (tempfile.TemporaryDirectory(dir=REPO) if temporary else contextlib.nullcontext(str(out))) as build:
            env["OUT_DIR"] = build
            if not args.package_only:
                flags = ["--arm64"] if arch == "arm64" else []
                run("bash", HERE / "build.sh", *flags, args.jobs, env=env, cwd=REPO)
            run("bash", HERE / "package.sh", "--" + arch, staging / f"Halo3-macos-{arch}.dmg", cwd=REPO, env=env)


def notarize(image):
    profile = os.environ.get("MAC_NOTARY_PROFILE")
    if profile:
        auth = ["--keychain-profile", profile]
    else:
        auth = ["--key", os.environ["MAC_NOTARY_KEY_FILE"], "--key-id", os.environ["MAC_NOTARY_KEY_ID"],
                "--issuer", os.environ["MAC_NOTARY_ISSUER_ID"]]
    run("xcrun", "notarytool", "submit", image, *auth, "--wait", "--timeout", "45m")
    run("xcrun", "stapler", "staple", image)
    run("xcrun", "stapler", "validate", image)
    run("spctl", "--assess", "--type", "open", "--context", "context:primary-signature", image)


def verify_bundle(app, tag, arch):
    with (app / "Contents/Info.plist").open("rb") as stream:
        info = plistlib.load(stream)
    expected = tag[1:].split("-")[0]
    if (info["CFBundleIdentifier"] != GAME_ID or
            info["CFBundleExecutable"] != "Halo3Launcher" or info["CFBundleShortVersionString"] != expected or
            info.get("CFBundlePackageType") != "APPL" or info.get("CFBundleVersion") != expected or
            info["LSMinimumSystemVersion"] != "14.4" or "Halo3PlaytestProfile" in info):
        raise ValueError(f"Unexpected app metadata in {app.name}")
    run("codesign", "--verify", "--deep", "--strict", "--all-architectures", app)
    verify_arch(app / "Contents/MacOS/Halo3Launcher", arch)
    if (info.get("Halo3ReleaseVersion", "v" + expected) != tag or info["Halo3Architecture"] != arch or
            info["Halo3SetupProtocol"] != 1 or info["Halo3UpdateRepository"] != "madebyjordan/halo-3-reloaded"):
        raise ValueError("Game build does not match the release.")
    manifest = app / "Contents/Resources/recomplauncher.json"
    if not manifest.is_file() or digest(manifest) != digest(REPO / manifest.name):
        raise ValueError("The Halo 3 settings manifest is missing or out of date.")
    for path in ("MacOS/halo3-game", "Resources/Tools/xiso", "Resources/Tools/shaderpack",
                 "Resources/Tools/xex2pe", "Resources/Tools/extract-odst-dlc", "Frameworks/libMoltenVK.dylib"):
        verify_arch(app / "Contents" / path, arch)
    for file in app.rglob("*"):
        if file.suffix.lower() in {".map", ".iso", ".xex", ".pe", ".pack", ".bik"}:
            raise ValueError(f"Player-supplied content is not permitted in a release: {file.name}")


def verify_image(image, tag, signed):
    arch = image.stem.split("-")[-1]
    run("hdiutil", "verify", image, stdout=subprocess.DEVNULL)
    if signed:
        run("codesign", "--verify", "--strict", image)
    # Do not recursively clean up the mounted filesystem, even on a failed detach.
    mount = Path(tempfile.mkdtemp(prefix="halo3-verify-"))
    run("hdiutil", "attach", "-readonly", "-nobrowse", "-noautoopen", "-mountpoint", mount, image,
        stdout=subprocess.DEVNULL)
    try:
        app = mount / "Halo 3.app"
        verify_bundle(app, tag, arch)
    finally:
        run("hdiutil", "detach", mount)
        if mount.exists():
            mount.rmdir()


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("component", choices=("game",))
    cli.add_argument("--tag", help="Existing game tag, including the v prefix and any -beta.N suffix")
    cli.add_argument("--output", type=Path, required=True)
    cli.add_argument("--jobs", type=int, default=1)
    cli.add_argument("--package-only", action="store_true", help="Reuse local game binaries for an ad-hoc dry run")
    cli.add_argument("--fetch-moltenvk", action="store_true", help="Use the pinned universal MoltenVK binary")
    cli.add_argument("--notarize", action="store_true", help="Send signed DMGs to Apple and staple them before hashing")
    options = cli.parse_args()
    if not TAG.fullmatch(options.tag or ""):
        cli.error("Provide a game tag such as v0.21.0-beta.31 or v0.21.0.")
    if options.jobs < 1:
        cli.error("Use at least one job.")
    identity = os.environ.get("SIGN_IDENTITY") or "-"
    if options.notarize and identity == "-":
        cli.error("Notarization requires SIGN_IDENTITY.")
    if options.package_only and (options.notarize or identity != "-"):
        cli.error("A public package must build the matching game revision.")
    if sys.platform != "darwin":
        cli.error("Mac builds require macOS with Xcode command line tools.")
    output = options.output.resolve()
    output.mkdir(exist_ok=True, parents=True)
    names = assets()
    for name in names:
        for ext in ("", ".sha256"):
            if os.path.lexists(output / (name + ext)):
                cli.error(f"Choose a fresh output directory. {name + ext} already exists.")
    with tempfile.TemporaryDirectory(prefix=".mac-build-", dir=output) as temp:
        staging = Path(temp)
        game_images(options, staging)
        for name in names:
            image = staging / name
            if options.notarize:
                notarize(image)
            verify_image(image, options.tag, identity != "-")
            write_metadata(image)
        # Release the set only after all checks and both architecture builds succeed.
        for name in names:
            for ext in ("", ".sha256"):
                item = staging / (name + ext)
                item.rename(output / item.name)
                print(output / item.name)


if __name__ == "__main__":
    main()
