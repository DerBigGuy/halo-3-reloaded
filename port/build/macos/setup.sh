#!/usr/bin/env bash
# port/build/macos/setup.sh DISC_DIR: one-time asset preparation (needs Odin: brew install odin).
#   unpacks default.xex -> default.pe, then translates the Xenos shaders into the ABI 6 (bindless) shader pack, with rectangle lists as tessellation modules (MoltenVK has no geometry shaders).
#   Set HALO3_DLC to include extracted DLC maps in that shader pack.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../../.." && pwd)
disc=${1:?usage: setup.sh DISC_DIR}
data="${HALO3_DATA:-$HOME/Library/Application Support/halo3}"
tools=$repo/build-pc/macos/tools
mkdir -p "$tools" "$data/shaders"
for t in xex2pe shaderpack xiso; do
  [ -x "$tools/$t" ] && [ ! "$repo/port/tools/$t/main.odin" -nt "$tools/$t" ] || odin build "$repo/port/tools/$t" -out:"$tools/$t" -o:speed
done
"$tools/xex2pe" "$disc/default.xex" "$data/default.pe"
dlc_args=()
if [ -n "${HALO3_DLC:-}" ]; then dlc_args=(--dlc-dir "$HALO3_DLC"); fi
# Title Update 2 has three additional shaders in the game executable.
game=${HALO3_GAME:-$repo/build-pc/macos/halo3}
if [ ! -f "$game" ] && [ -z "${HALO3_GAME:-}" ]; then game="$repo/build-pc/macos/halo3-arm64"; fi
game_args=()
if [ -f "$game" ]; then game_args=(--game "$game"); fi
"$tools/shaderpack" ${game_args[@]+"${game_args[@]}"} --xenos --xenos-abi 6 --rect-tess --all --progress --maps-dir "$disc/maps" --executable "$data/default.pe" \
  ${dlc_args[@]+"${dlc_args[@]}"} --out "$data/shaders/halo3_shaders_macos.pack" -j "$(sysctl -n hw.ncpu)"
mkdir -p "$repo/build-pc/macos/lib"
echo "setup: done. Put an x86_64 libMoltenVK.dylib in build-pc/macos/lib (Homebrew's is arm64-only; see README-macos.md)."
