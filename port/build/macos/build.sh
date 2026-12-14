#!/usr/bin/env bash
# port/build/macos/build.sh: builds the Halo 3 PC port for macOS (x86_64; runs natively on Intel, under Rosetta 2 on
# Apple silicon) -> build-pc/macos/halo3.
#
# The game code needs the MS C++ ABI and a 4-byte long (the decompiled Xbox code), which clang only offers for
# windows-msvc triples, whose object format cannot be Mach-O: units compile to LLVM IR for x86_64-pc-windows-msvc-elf,
# ir2macho.py retargets the IR, and clang lowers it to Mach-O (compile_unit.sh). The repository must be on a
# case-sensitive volume: the SDK include forwarders (PPCIntrinsics.h / ppcintrinsics.h) collide on a case-insensitive
# one (hdiutil create -type SPARSEBUNDLE -fs "Case-sensitive APFS" -size 60g -volname halo3-src ...).
#
# usage: port/build/macos/build.sh [JOBS]      CLEAN=1 rebuilds everything
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../../.." && pwd)
jobs=${1:-$(sysctl -n hw.ncpu)}
out=${OUT_DIR:-$repo/build-pc/macos}
min=14.4
tgt=x86_64-apple-macos$min
cd "$repo"
probe=$(mktemp -d "$repo/.casecheck.XXXXXX"); touch "$probe/a" "$probe/A"; n=$(ls "$probe" | wc -l); rm -rf "$probe"
if [ "$n" -ne 2 ]; then
  echo "build.sh: $repo is on a case-insensitive volume; use a case-sensitive APFS image (see the header)" >&2
  exit 1
fi
mkdir -p "$out"
out=$(cd "$out" && pwd -P)
obj=$out/obj
if [ "${CLEAN:-}" = 1 ]; then
  rm -rf "$obj"
  rm -f "$out/halo3" "$out/halo3.tmp"
fi
mkdir -p "$obj"/{game,rt,data,gpu,extra}

stale_deps=$(python3 "$here/stale.py" "$obj")
stale() {
  local src=$1 o=$2
  [[ -n ${FORCE:-} || ! -f $o || ! -f ${o%.o}.d || $src -nt $o || $here/build.sh -nt $o ||
     $'\n'$stale_deps$'\n' == *$'\n'"$o"$'\n'* ]]
}
stale_game() {
  local src=$1 o=$2
  stale "$src" "$o" ||
    [[ ! -f ${o%.o}.raw || $here/compile_unit.sh -nt $o || $here/ir2macho.py -nt $o ||
       $here/game-renames.txt -nt $o || port/sdk/runtime/ms_libc_linux64.map -nt $o ]]
}

# 1. Game, SDK and probe-extra units (MS ABI -> IR -> Mach-O).
game_sources() {
  find tu -name '*.cpp' -print0 | sort -z
  local src
  for src in port/sdk/*/*.cpp; do
    case $src in port/sdk/d3d/vulkan_*.cpp|port/sdk/d3d/gpu_*.cpp|port/sdk/d3d/xenos_*.cpp|port/sdk/d3d/d3d12_*.cpp) continue ;; esac
    printf '%s\0' "$src"
  done
}
replaced_units=$(cat port/build/sdk-replaced-units.txt)
link_objects=()
todo=()
while IFS= read -r -d '' src; do
  o=$obj/game/${src//\//_}.o
  if stale_game "$src" "$o"; then todo+=("$src"); fi
  if [[ $'\n'$replaced_units$'\n' != *$'\n'"$src"$'\n'* ]]; then link_objects+=("$o"); fi
done < <(game_sources)
if [ "${#todo[@]}" -gt 0 ]; then
  printf '%s\0' "${todo[@]}" | xargs -0 -P "$jobs" -n 1 "$here/compile_unit.sh" "$repo" "$obj/game"
fi
for src in port/probe/extra/*.cpp; do
  o=$obj/extra/${src//\//_}.o
  if stale_game "$src" "$o"; then "$here/compile_unit.sh" "$repo" "$obj/extra" "$src"; fi
  link_objects+=("$o")
done

# 2. Host code: the runtime (C and Objective-C), data conversion and the renderer, for the native ABI.
host_c=(-fms-extensions -fno-builtin -include "$repo/port/sdk/runtime/port_abi.h" -DHALO3_64BIT=1 -mstackrealign -Wall -Wextra -Werror -O2)
host_cpp=(-std=gnu++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -include "$repo/port/sdk/runtime/port_abi.h" -DHALO3_64BIT=1 -mstackrealign -Iinclude -O2)
host_jobs=()
add() {
  local kind=$1 src=$2 o=$obj/$3/${2//\//_}.o
  host_jobs+=("$kind|$src|$o")
  link_objects+=("$o")
}
for f in port/sdk/*/*.c; do
  case $f in *_windows.c|*_linux.c) continue ;; esac
  add c "$f" rt
done
for f in port/sdk/*/*_macos.m; do add m "$f" rt; done
for f in port/data/*.cpp; do add cpp "$f" data; done
for f in port/shaders/*.cpp port/sdk/d3d/vulkan_*.cpp port/sdk/d3d/gpu_*.cpp port/sdk/d3d/xenos_*.cpp port/sdk/d3d/d3d12_*.cpp; do
  [ -f "$f" ] && add cpp "$f" gpu
done
build_host() {
  local kind src o dep
  IFS='|' read -r kind src o <<<"$1"
  stale "$src" "$o" || return 0
  dep=${o%.o}.d
  local compile=(--target="$tgt" -MD -MF "$dep.tmp" -MT deps -c "$src" -o "$o.tmp")
  case $kind in
    c)
      local c_standard=()
      if [ "$src" = port/sdk/runtime/hd_font.c ]; then c_standard=(-std=c23); fi # #embed
      clang "${host_c[@]}" ${c_standard[@]+"${c_standard[@]}"} "${compile[@]}" ;;
    m)   clang -x objective-c -fobjc-arc "${host_c[@]}" "${compile[@]}" ;;
    cpp) clang++ "${host_cpp[@]}" "${compile[@]}" ;;
  esac || { echo "FAIL $src" >&2; return 1; }
  rm -f "$dep" && mv -f "$o.tmp" "$o" && mv -f "$dep.tmp" "$dep"
}
host_pids=()
wait_host_batch() {
  local pid result=0
  for pid in ${host_pids[@]+"${host_pids[@]}"}; do
    wait "$pid" || result=1
  done
  host_pids=()
  return "$result"
}
for j in "${host_jobs[@]}"; do
  build_host "$j" &
  host_pids+=("$!")
  if [ "${#host_pids[@]}" -ge "$jobs" ]; then wait_host_batch; fi
done
wait_host_batch

# 3. Link. The runtime entry's constructor must run before the game's static constructors.
cat > "$obj/no_stubs.c" <<'EOC'
#include "runtime/port_runtime.h"
const port_poisoned_datum port_poison_table[1] = { { 0, 0, 0 } };
const __SIZE_TYPE__ port_poison_count = 0;
EOC
clang --target=$tgt -c "$obj/no_stubs.c" -I"$repo/port/sdk" -o "$obj/no_stubs.o"
entry=$obj/rt/port_sdk_runtime_entry_macos.c.o
response_arg() {
  local arg=${1//\\/\\\\}
  printf '"%s"\n' "${arg//\"/\\\"}"
}
{
  response_arg "$entry"
  while IFS= read -r o; do
    if [ "$o" != "$entry" ]; then response_arg "$o"; fi
  done < <(printf '%s\n' "${link_objects[@]}" "$obj/no_stubs.o" | sort)
} > "$obj/objects.txt"
frameworks=(-framework AppKit -framework Foundation -framework QuartzCore -framework Metal -framework CoreAudio -framework AudioToolbox
  -framework AVFoundation -framework CoreFoundation -framework GameController -framework CoreHaptics -framework IOKit
  -framework Carbon -framework CoreGraphics -framework SystemConfiguration -framework Security)
flags=(--target=$tgt -Wl,-pagezero_size,0x1000 -Wl,-no_pie -Wl,-no_deduplicate -Wl,-w -g)
flags+=(-Xlinker -sectcreate -Xlinker __TEXT -Xlinker __info_plist -Xlinker "$here/Info.plist")
link() { clang "${flags[@]}" -o "$1" @"$obj/objects.txt" "${frameworks[@]}" -lc++ ${LINK_EXTRA:-}; }
lowering() {  # re-lower an object's retained IR with its weak list
  local o=$1 base weak
  base=${o%.o}; weak=$obj/weak/$(basename "$o").txt
  python3 -I "$here/ir2macho.py" "$base.raw" "$base.ll" --weak "$weak" "$repo/port/sdk/runtime/ms_libc_linux64.map" "$here/game-renames.txt" \
    && clang --target=$tgt -c -x ir "$base.ll" -o "$o.tmp" && mv -f "$o.tmp" "$o" && rm -f "$base.ll"
}
for attempt in 1 2 3 4 5; do
  if link "$out/halo3.tmp" > "$obj/link.log" 2>&1; then
    codesign --force --sign - --entitlements "$here/entitlements.plist" "$out/halo3.tmp"
    mv -f "$out/halo3.tmp" "$out/halo3"
    echo "build.sh: $out/halo3"; exit 0
  fi
  progress=0
  if grep -q "^duplicate symbol" "$obj/link.log"; then
    # Duplicate definitions: the Linux link allows them (--allow-multiple-definition) and binds the first; make every
    # later one weak.
    duplicates=$(python3 "$here/dups.py" "$obj/link.log" "$obj/weak" "$obj/objects.txt")
    while IFS= read -r o && [ -n "$o" ]; do
      lowering "$o" && progress=1
    done <<<"$duplicates"
  fi
  [ $progress = 1 ] || break
done
sed -n '1,80p' "$obj/link.log" >&2
echo "build.sh: link failed (see $obj/link.log)" >&2
exit 1
