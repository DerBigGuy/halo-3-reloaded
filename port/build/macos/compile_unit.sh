#!/usr/bin/env bash
# compile_unit.sh <repo> <outdir> <unit.cpp>: game unit -> Mach-O via retargeted IR (see ir2macho.py).
set -u
repo=$1; out=$2; unit=$3
cd "$repo"
P=port
name=$(echo "$unit" | tr / _)
flags=(-fno-strict-aliasing -fwrapv -fno-delete-null-pointer-checks -ftrivial-auto-var-init=zero
  -fms-extensions -fms-compatibility -fms-compatibility-version=14 -fno-builtin -nobuiltininc
  -Wno-everything -ferror-limit=0 -fno-caret-diagnostics -fno-rtti -fno-exceptions -fmax-type-align=4
  -include $P/sdk/include/port_game_compat.h -include $P/sdk/include/port_seh.h
  -D_M_PPC=1 -D_M_PPCBE -D_XBOX -DXBOX -DNDEBUG -D_WIN32 -D_Complex=_cplx_arg "-D__stdcall=" "-D_stdcall=" "-D__forceinline=inline"
  -D_STATIC_CPPLIB -DPORT_ZERO_XDK=1 "-DPORT_XDK_CRT_INTRIN_H=\"$repo/$P/sdk/xbox-api/include/intrin.h\"" -DHALO3_64BIT=1 -DPORT_MACOS=1
  -I$P/sdk/include -Iinclude -isystem $P/sdk/xdk-compat/include/xbox -isystem metadata/judge-inputs -isystem $P/sdk/xbox-api/include)
arch=${PORT_MACOS_GAME_ARCH:-x86_64}
case $arch in
  x86_64)
    guest=x86_64-pc-windows-msvc-elf
    flags+=(-msse2 -mfpmath=sse -U_M_X64 -U_M_AMD64 -U_M_IX86 -U__x86_64__ -U__i386__
      -U_X86_ -U__SSE__ -U__SSE2__ -U__MMX__) ;;
  arm64)
    guest=aarch64-pc-windows-msvc
    # SSE2 packed narrowing and unsigned i32 casts do not follow its scalar rules.
    flags+=(-DPORT_MACOS_ARM64=1 -ffp-contract=off -fno-vectorize -fno-slp-vectorize) ;;
  *)
    echo "compile_unit.sh: unsupported architecture: $arch" >&2
    exit 2 ;;
esac
# Per-unit flags from the unit's `// @flags` line (/TC = C, /J = unsigned char).
uflags=$(grep -m1 '^// @flags' "$unit" || true)
lang=(-x c++); [[ $uflags =~ \ /TC( |$) ]] && lang=(-x c)
[[ $uflags =~ \ /J( |$) ]] && flags+=(-funsigned-char)
case $unit in port/sdk/*|port/probe/*) flags+=(-include $P/sdk/runtime/port_abi.h -iquote "$repo/port/sdk" -iquote "$(dirname "$unit")");; esac
opt=${OPT:--O2}
base=$out/$name
clang --target="$guest" "${flags[@]}" $opt "${lang[@]}" -MD -MF "$base.d.tmp" -MT deps \
  -S -emit-llvm "$unit" -o "$base.raw.tmp" 2>"$base.err" \
  && python3 -I "$repo/$P/build/macos/ir2macho.py" "$base.raw.tmp" "$base.ll" ${WEAK:+--weak "$WEAK"} "$repo/$P/sdk/runtime/ms_libc_linux64.map" "$repo/$P/build/macos/game-renames.txt" \
  && clang --target="$arch-apple-macos14.4" -c -x ir "$base.ll" -o "$base.o.tmp" 2>>"$base.err" \
  && rm -f "$base.d" "$base.ll" "$base.err" \
  && mv -f "$base.raw.tmp" "$base.raw" \
  && mv -f "$base.o.tmp" "$base.o" \
  && mv -f "$base.d.tmp" "$base.d" \
  || { echo "FAIL $unit" >&2; exit 1; }
