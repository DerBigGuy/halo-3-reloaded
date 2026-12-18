#!/bin/sh
# port/tools/build-tool.sh [--if-stale] TOOL OUT [FLAGS...]: builds one offline tool (xiso, xex2pe, png2ico, datagen,
# stubgen, shaderpack) for this host with clang ($CC, default clang). The tools are C++17 without the C++ standard
# library (common/tool.h), compiled and linked by the C driver, so nothing links a C++ runtime. FLAGS go to the
# compiler (a target, -arch, -mmacosx-version-min, linker flags). shaderpack is its own files and xenos_spirv, and
# links zlib: $ZLIB (a static libz.a) or -lz.
#   --if-stale: do nothing when OUT is newer than every source of the tool
# (port/build/container/build.sh builds the release tools with the same flags.)
set -eu
tools=$(cd "$(dirname "$0")" && pwd)
stale_only=0
if [ "${1:-}" = --if-stale ]; then stale_only=1; shift; fi
tool=${1:?usage: build-tool.sh [--if-stale] TOOL OUT [FLAGS...]}
out=${2:?usage: build-tool.sh [--if-stale] TOOL OUT [FLAGS...]}
shift 2
case $tool in
shaderpack) dirs="$tools/shaderpack $tools/xenos_spirv" ;;
*) dirs="$tools/$tool" ;;
esac
if [ $stale_only = 1 ] && [ -x "$out" ] &&
   [ -z "$(find $dirs "$tools/common" -name '*.cpp' -newer "$out" -o -name '*.h' -newer "$out")" ]; then
  exit 0
fi
srcs=
for d in $dirs; do srcs="$srcs $(ls "$d"/*.cpp)"; done
libs=
if [ "$tool" = shaderpack ]; then libs=${ZLIB:--lz}; fi
# Windows hosts (clang targeting MSVC) have no libm / libpthread to name
if [ "${OS:-}" != Windows_NT ]; then libs="$libs -lm -lpthread"; fi
mkdir -p "$(dirname "$out")"
# shellcheck disable=SC2086 # $CC may carry a target; the source and library lists are word lists
${CC:-clang} -std=c++17 -O2 -fno-exceptions -fno-rtti -ffp-contract=off -Wall -Wextra -Wno-unused-function \
  -Wno-unused-parameter "$@" -o "$out" $srcs $libs
