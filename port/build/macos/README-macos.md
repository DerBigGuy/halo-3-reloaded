# macOS port

The game requires macOS 14.4 or later. The default x86_64 build runs on Intel Macs and through Rosetta 2 on
Apple silicon. Build with `--arm64` to run natively on Apple silicon. The asset tools build for the host architecture.

Status: builds, boots, plays audio (CoreAudio), opens a Cocoa window and renders: the main menu with its 3D background
and the first campaign level (HUD, weapon, foliage, lighting) through the Vulkan renderer over MoltenVK, checked from
`HALO3_DUMP_FRAMES` output. Rectangle lists (screen-space copies and effects) go through the tessellator
(`helper_rect_tess`, shaderpack `--rect-tess`) because MoltenVK has no geometry shaders. A per-frame GPU wait is on
by default (`HALO3_VULKAN_SYNC=0` to disable): without it Metal loses the device on a stale resource reference that
Linux and Windows drivers tolerate. Untested: gamepad rumble, voice chat, the on-screen keyboard dialog, the Guide.

## Build
1. A **case-sensitive** volume for the repo (the SDK include forwarders collide otherwise):
   `hdiutil create -size 60g -type SPARSEBUNDLE -fs "Case-sensitive APFS" -volname halo3-src halo3-src.sparsebundle`
   then attach it and clone there.
2. Use Apple Clang 21 or later and install Odin for the asset tools (`brew install odin`).
   To extract a retail ISO from the repo root, run
   `odin build port/tools/xiso -out:/tmp/halo3-xiso -o:speed` and
   `/tmp/halo3-xiso extract --progress /path/to/Halo3.iso /path/to/halo3-disc`. Then run
   `port/build/macos/setup.sh /path/to/halo3-disc` (default.pe + the ABI 6 shader pack).
3. `port/build/macos/build.sh` -> `build-pc/macos/halo3`. Incremental builds track compiler dependencies and the
   link fails on unresolved symbols. `CLEAN=1` rebuilds the game and keeps the installed libraries and tools.
4. Install a `libMoltenVK.dylib` with the matching architecture in `build-pc/macos/lib/`.
   The MoltenVK release's universal macOS dylib works with both builds.
5. To run the x86_64 build on Apple silicon, install Rosetta if needed with `softwareupdate --install-rosetta`.
   Run `HALO3_DISC=/path/to/halo3-disc port/build/macos/run.sh`.

The build uses the original fonts by default. For optional HD text, add the FreeType include directory to `CPATH`
when building and put an architecture-compatible `libfreetype.6.dylib` in `build-pc/macos/lib/`.

Halo 3 Online HTTPS uses the macOS trust store. Set `HALO3_TLS_CA_FILE` when connecting to a server that requires a
custom CA certificate.

## Launch from Finder

Build the game for the desired architecture and place a matching MoltenVK in its `lib` directory.
Then package the app for that architecture.

```sh
port/build/macos/package.sh --x86_64 "$HOME/Applications/Halo 3 Intel.app"
port/build/macos/package.sh --arm64 "$HOME/Applications/Halo 3 ARM64.app"
```

Set `TOOLS_DIR` to use existing tools for the requested architecture or universal tools.
The packager builds missing or incompatible asset tools with Odin for macOS 14.4.

Use a `.dmg` destination with `package.sh` to make a disk image for installation. Open the image and drag Halo 3
to Applications. Halo 3 checks for a newer installer for your architecture on launch. You can also choose
**Halo 3 → Game Setup → Check for Updates**. The updater verifies the installer and replaces the app in place.
Your saves remain in Application Support. Set `HALO3_NO_UPDATE=1` to skip the automatic check.

On first launch, choose your retail Halo 3 ISO or extracted disc folder in **Game Setup**. You can also select
ODST Disc 2 here. Click **Set Up and Play** to prepare the game data and shaders under
`~/Library/Application Support/Halo 3 macOS`. Later launches go straight to the game using the saved disc.
The app writes stdout and stderr to `halo3.log` in that data folder. Each game launch replaces the previous log.
To change discs, add maps, or check for updates, choose **Halo 3 → Game Setup** in the menu bar or hold Option
while launching the app.

When an update changes the bundled shader preparation tools, the launcher regenerates its shader pack using the
saved disc files. An explicit `HALO3_SHADER_PACK` is a read-only input. If you use one, supply a pack that covers
the maps you want to play, including any ODST maps you add.

New profiles start at 30 FPS with retail render resolution, draw distance, texture filtering, and shadow quality.
Display preferences are available in the game and in the app's `halo3.ini`.

Set `HALO3_PIPELINE_KEYS` to warm known pipelines for the matching shader pack. Local builds use ad hoc signing.
The app includes the project's license and the bundled tools' notices. The included MoltenVK license comes
from the 1.4.2 release. Set `MOLTENVK_LICENSE` if your copy of MoltenVK comes with different notices.

For public distribution, set `SIGN_IDENTITY` to a Developer ID Application identity. The packager enables
Hardened Runtime for executables and adds secure timestamps. Submit and staple the resulting disk image through
Apple's notarization service. [Apple's notarization instructions](https://developer.apple.com/documentation/security/notarizing-macos-software-before-distribution)

For release updates, package with `HALO3_VERSION` set to the numeric release tag, such as `0.17.1` for
`v0.17.1`. Publish `Halo3-macos-arm64.dmg` and `Halo3-macos-x86_64.dmg` as assets on that GitHub release.
The app checks the release asset's SHA-256 digest and validates the replacement bundle. Set `HALO3_UPDATE_REPO`
at package time to use a different release repository.

## Offline couch play

Set `HALO3_LIVE_SERVER=''` and `HALO3_LAN=0` for offline play. Use the same `HALO3_DATA` path for setup and launch
to keep saves and generated shaders in a separate folder. Set `HALO3_CONFIG` to a path such as
`"$HALO3_DATA/halo3.ini"` to keep settings there too.

Connect both controllers before launch. In the local lobby, use the second controller to join and select a
profile or guest. To add bots, open **Start Menu → Settings → Network → Custom Game Bots**, choose a count and
host an offline **Custom Games** lobby.

For the 13 extra maps, choose **Halo 3 → Game Setup → Add ODST Disc 2** and select the ISO or extracted
folder. The app imports the maps and includes them in its shader pack. Command-line builds can still set
`HALO3_DLC=/path/to/dlc` for both `setup.sh` and `run.sh`.

## How it works
- Game units need the MS C++ ABI and a 4-byte `long`. `compile_unit.sh` emits IR for the corresponding Windows target.
  `ir2macho.py` strips COMDATs, fixes sections, makes the Win64 calling convention explicit, renames libc references
  to the `__ms_*` forwarders, and weakens duplicate definitions. Clang lowers the result to Mach-O.
- The process `main` runs the Cocoa loop; the game's `main` (`__real_main`) runs on its own thread (`entry_macos.c`).
- Platform layers: `port/sdk/*/*_macos.{c,m}`.

## Native Apple silicon

Run the same asset setup as above, then build and launch with:

```sh
port/build/macos/build.sh --arm64
HALO3_DISC=/path/to/halo3-disc port/build/macos/run.sh --arm64
```

The native executable is `build-pc/macos/halo3-arm64`. Use `--arm64-objects` to compile the game and SDK objects only.
Both commands use `build-pc/macos/obj-arm64`.

On an Apple M5 Max, the native build opened the main menu in a Cocoa window, initialized CoreAudio, and rendered
gameplay in Sierra 117 and an offline Valhalla match.

The ARM64 kernel maps Xbox memory in a 4 GiB arena above the low address range reserved by macOS. The physical
memory and its read-only alias keep their Xbox offsets. Tag and resource pointers still occupy 32 bits, including
pointers to static resources embedded in the executable.

## Performance (Apple M3, 10-core GPU, Rosetta 2)
Measured with `HALO3_FRAME_STATS=300` and `HALO3_GPU_PASS_TRACE=300`: the main menu holds the 30 FPS cap; the first
campaign level runs at about 16-20 FPS with the GPU taking 35-50 ms a frame (up to ~115 ms in heavy scenes). The GPU is the limit,
not the CPU. About 60% of GPU time is two scene render passes (~700 draws each, ~7 ms), the rest ~100 small compute
dispatches and encoder switches. Tried, with no meaningful gain: `spirv-opt` on the shader pack, Metal argument
buffer mode 1 vs 2, batched buffer destruction instead of the per-frame GPU wait (`HALO3_VULKAN_SYNC=0`), a lower
output size (`HALO3_RES`, which does not change the internal render size). Reaching 30 FPS in gameplay would need
renderer work (fewer encoder switches, merged compute dispatches, cheaper bindless texture fetches), not tuning.
