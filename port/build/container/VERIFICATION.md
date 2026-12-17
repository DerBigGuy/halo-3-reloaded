# Windows release verification

## Check a download

Choose the tag matching the installed VERSION file on [GitHub Releases](https://github.com/madebyjordan/halo-3-reloaded/releases).
Download `Halo3-Windows-files.sha256` and `Halo3-Windows-verification.json` directly from that release.
The JSON lists the source commit, installed file hashes, package hashes, checks and rebuild status.
`Halo3-Windows-build.txt` contains the compiler, linker, build recipe hashes and installed build dependencies.

From the game folder, compare these PowerShell results to the two separate paths in the public list.
The first file is the standalone launcher. The second is the game.

```powershell
Get-FileHash -Algorithm SHA256 -LiteralPath .\Halo3.exe, .\bin\halo3.exe
```

With GNU coreutils, run `sha256sum -c /path/to/Halo3-Windows-files.sha256` from the game folder to
check every listed file. User settings, the portable marker, disc data and saves are excluded.
For the original archive or installer, compare its SHA-256 with the corresponding package entry.
A match establishes equality to the published bytes. It does not establish file safety.
If a file is missing or differs, record the version, path and observed hash for support.
Leave quarantined files in place.

## Windows beta HTTPS

The Windows build records the OpenSSL source version and checksum in its build manifest.
The installer and portable archive include both x64 libraries and the licence in
`bin/openssl`. The game loads them only when the player selects **OpenSSL**.

On a Windows development machine, `python -B port/tools/tests/live_schannel.py` tests both
providers over loopback. It uses Clang, the Windows SDK and Git for Windows. For a packaged build,
set `HALO3_TEST_OPENSSL_DIR` to the absolute path of the verified package's `bin/openssl` directory
before running the test. The override is for the test runner only. With no override it uses the
OpenSSL 3 DLLs installed with Git for Windows or a standalone x64 OpenSSL installation.

During the beta, try normal sign-in first. If it fails, choose **Settings → Network → HTTPS Provider
(Beta) → OpenSSL**, restart and try again on the same PC. Record the Windows version, beta build,
outcome with each provider and relevant `live: HTTPS` lines from each launch before restarting.
The provider selection or v4 retry produces one local message per process. A handshake
error alone does not establish a cipher mismatch. Both providers use the Windows certificate policy.

## Rebuild on a separate build host

Use a clean Linux checkout of the release tag and Python 3.9+, Git, Docker or Podman. The desktop release target requires no retail files. Keep media, extracted reference files and build outputs outside source control.
The [Containerfile](Containerfile) pins base images by digest, LLVM/LLD, MinGW, CMake, Ninja,
Odin and static dependencies. Compare the generated build inventories to identify differences in
system packages. Use the same default compiler options and commit timestamp.
On each host, with the exact tag checked out, run the following from the repository root.

```bash
export HALO3_VERSION="$(git describe --tags --exact-match HEAD)"
export SOURCE_DATE_EPOCH="$(git log -1 --format=%ct)"
CLEAN=1 JOBS=1 BUILD_TYPE=Release bash port/build/container/build.sh desktop-release
```

Use the same desktop release target on both hosts.
Transfer only its verification JSON back as `/tmp/rebuild.json`. The comparison checks the source
metadata and every installed file hash, including the build inventory. Installer container bytes
are reported separately. The tool cannot attest that a second host was independent.
Without a second report, rebuild status remains “Not performed”.

## Stage before publication

1. Push the clean numbered tag and create its draft on GitHub. Set prerelease for beta tags.
2. Run `python3 -B port/build/container/test_windows_report.py`. Run the private platform checks
   in [CONTRIBUTING.md](../../../CONTRIBUTING.md) and record results separately from the packaging checks.
3. With GitHub CLI authenticated, run the following commands. Omit `--compare /tmp/rebuild.json`
   on both commands if a second build is unavailable. Choose this before uploading.

```bash
python3 -B port/build/container/stage_windows.py build-pc/dist --compare /tmp/rebuild.json --upload
python3 -B port/build/container/stage_windows.py build-pc/dist --compare /tmp/rebuild.json
```

The first command adds missing Windows assets to the draft. The second checks the remote hashes.
Both reject a wrong commit, mismatched hashes or an already published release. Neither publishes.
Resolve any draft conflicts before continuing.

4. Attach the Linux assets and checksums. Run [macOS release](../../../.github/workflows/macos-release.yml)
   for the tag with **Publish** enabled while the release is a draft. Check both Mac images and checksums.
5. Review all assets and release notes before publishing. Future game releases lock on publication.
   Corrections require a new tag. The separate Halo Reloaded launcher uses its own update channel.
