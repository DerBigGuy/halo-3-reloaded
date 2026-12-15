"""Stage Windows evidence on a numbered draft. Never publish or replace assets."""
import argparse
import json
from pathlib import Path
import re
import subprocess

from windows_report import BUILD, FILES, REPORT, SETUP, ZIP, digest, generate, require

REPO = "madebyjordan/halo-3-reloaded"


def gh(*args):
    return subprocess.check_output(["gh", *args], text=True).strip()


def draft(tag):
    release = json.loads(gh("release", "view", tag, "--repo", REPO, "--json",
                            "tagName,isDraft,isImmutable,isPrerelease,assets"))
    require(release["tagName"] == tag and release["isDraft"] and not release["isImmutable"],
            "Expected an existing mutable draft")
    require(release["isPrerelease"] == ("-beta." in tag), "Wrong prerelease setting")
    return {asset["name"]: asset.get("digest") for asset in release["assets"]}


def stage(folder, reference, upload):
    generate(folder, "release", reference)
    source = json.loads((folder / REPORT).read_bytes())["source"]
    tag = source["version"]
    require(re.fullmatch(r"v\d+\.\d+\.\d+(-beta\.\d+)?", tag), "Invalid release version")
    require(source["build_type"] == "Release" and re.fullmatch("[0-9a-f]{40}", source["commit"]),
            "Expected a clean Release build")
    require(gh("api", f"repos/{REPO}/commits/{tag}", "--jq", ".sha") == source["commit"],
            "Remote tag does not match the build")
    names = [ZIP, SETUP, ZIP + ".sha256", SETUP + ".sha256", FILES, BUILD, REPORT]
    expected = {}
    for name in names:
        with (folder / name).open("rb") as stream:
            expected[name] = "sha256:" + digest(stream)
    remote = draft(tag)
    for name in names:
        require(name not in remote or remote[name] == expected[name], f"Draft conflict: {name}")
    missing = [str(folder / name) for name in names if name not in remote]
    if upload and missing:
        gh("release", "upload", tag, "--repo", REPO, *missing)
        remote = draft(tag)
    require(all(remote.get(name) == value for name, value in expected.items()), "Draft missing Windows assets")
    print(f"{tag}: all seven Windows assets match. Draft remains unpublished.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--compare", type=Path, help="Report from the independent rebuild")
    parser.add_argument("--upload", action="store_true", help="Upload missing Windows assets to the draft")
    options = parser.parse_args()
    stage(options.folder, options.compare, options.upload)
