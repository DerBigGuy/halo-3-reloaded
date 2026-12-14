#!/usr/bin/env bash
# port/build/macos/run.sh [--arm64] [game args]: runs the macOS build with the settings MoltenVK needs.
#   HALO3_DISC   extracted retail disc (default.xex, maps/, bink/); see README-macos.md for ISO extraction
#   build-pc/macos/halo3 or build-pc/macos/halo3-arm64 must exist (build.sh).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../../.." && pwd)
exe=$repo/build-pc/macos/halo3
if [ "${1:-}" = --arm64 ]; then
  exe=$repo/build-pc/macos/halo3-arm64
  shift
fi
data="${HALO3_DATA:-$HOME/Library/Application Support/halo3}"
export HALO3_DISC=${HALO3_DISC:?set HALO3_DISC to the extracted Halo 3 disc folder}
# Metal argument buffers lift MoltenVK's descriptor limits (the bindless ABI 6 layout needs them).
export MVK_CONFIG_USE_METAL_ARGUMENT_BUFFERS=${MVK_CONFIG_USE_METAL_ARGUMENT_BUFFERS:-1}
export HALO3_SHADER_PACK=${HALO3_SHADER_PACK:-$data/shaders/halo3_shaders_macos.pack}
# --mute / --no-audio (or HALO3_NO_AUDIO=1): no sound.
args=()
for a in "$@"; do
  case $a in --mute|--no-audio) export HALO3_NO_AUDIO=1;; *) args+=("$a");; esac
done
exec "$exe" ${args[@]+"${args[@]}"}
