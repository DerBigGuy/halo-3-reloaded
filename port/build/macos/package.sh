#!/usr/bin/env bash
# Assemble a Finder app from the selected macOS build and a matching MoltenVK.
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../../.." && pwd)
minimum_macos=14.4
version=${HALO3_VERSION:-0.1.0}
release=${version#v}
version=${release%%-*}
profile=${HALO3_PLAYTEST_PROFILE:-}
if [[ ! $release =~ ^[0-9]{1,4}\.[0-9]{1,4}\.[0-9]{1,4}(-beta\.[0-9]{1,5})?$ ||
      ( -n $profile && ! $profile =~ ^[a-zA-Z0-9_-]+$ ) ]]; then
    echo "package.sh: invalid release version or playtest profile" >&2
    exit 1
fi
update_repo=${HALO3_UPDATE_REPO:-madebyjordan/halo-3-reloaded}
if [[ ! $version =~ ^[0-9]{1,4}\.[0-9]{1,4}\.[0-9]{1,4}$ ||
      ! $update_repo =~ ^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$ ]]; then
    echo "package.sh: use a numeric HALO3_VERSION (such as 1.2.3) and an owner/repo HALO3_UPDATE_REPO" >&2
    exit 1
fi
architecture=$(uname -m)
case ${1:-} in
  --arm64|--x86_64) architecture=${1#--}; shift ;;
esac
case "$architecture" in
  arm64) game_name=halo3-arm64; odin_target=darwin_arm64 ;;
  x86_64) game_name=halo3; odin_target=darwin_amd64 ;;
  *) echo "package.sh: unsupported architecture $architecture" >&2; exit 1 ;;
esac
destination=${1:?usage: package.sh [--arm64 | --x86_64] /path/to/Halo 3.app or /path/to/Halo 3.dmg}
case "$destination" in
  *.app|*.dmg) ;;
  *) echo "package.sh: destination must end in .app or .dmg" >&2; exit 1 ;;
esac
if [ -e "$destination" ] || [ -L "$destination" ]; then
    echo "package.sh: destination already exists: $destination" >&2
    exit 1
fi

supports_minimum_macos() {
    vtool -arch "$architecture" -show-build "$1" | awk -v target="$minimum_macos" '
        $1 == "cmd" { command = $2; platform = "" }
        $1 == "platform" { platform = $2 }
        command == "LC_BUILD_VERSION" && platform == "MACOS" && $1 == "minos" { version = $2 }
        command == "LC_VERSION_MIN_MACOSX" && $1 == "version" { version = $2 }
        END {
            if (version == "") exit 1
            split(version, minimum, ".")
            split(target, advertised, ".")
            for (i = 1; i <= 3; i++) {
                if (minimum[i] + 0 < advertised[i] + 0) exit 0
                if (minimum[i] + 0 > advertised[i] + 0) exit 1
            }
        }'
}

tool_is_compatible() {
    [ -x "$1" ] && lipo "$1" -verify_arch "$architecture" 2>/dev/null &&
        supports_minimum_macos "$1" 2>/dev/null
}

output=${OUT_DIR:-$repo/build-pc/macos}
tools=${TOOLS_DIR:-$output/tools-$architecture}
if [ -z "${TOOLS_DIR:-}" ] &&
   tool_is_compatible "$output/tools/xex2pe" && tool_is_compatible "$output/tools/shaderpack"; then
    tools=$output/tools
fi
game=$output/$game_name
moltenvk=${MOLTENVK_LIBRARY:-$output/lib/libMoltenVK.dylib}
for binary in "$game" "$moltenvk"; do
    lipo "$binary" -verify_arch "$architecture"
    if ! supports_minimum_macos "$binary"; then
        echo "package.sh: $binary must support macOS $minimum_macos on $architecture" >&2
        exit 1
    fi
done

mkdir -p "$(dirname "$destination")"
staging=$(mktemp -d "$(dirname "$destination")/.halo3-package.XXXXXX")
trap 'rm -r -- "$staging"' EXIT
app=$staging/Halo3.app
contents=$app/Contents
mkdir -p "$contents/MacOS" "$contents/Frameworks" "$contents/Resources/Tools"
mkdir "$contents/Resources/Licenses"
cp "$repo/LICENSE" "$contents/Resources/Licenses/Halo 3.txt"
cp "${MOLTENVK_LICENSE:-$here/licenses/MoltenVK.txt}" "$contents/Resources/Licenses/MoltenVK.txt"
cp "$here/licenses/Odin.txt" "$contents/Resources/Licenses/Odin.txt"
cp "$game" "$contents/MacOS/halo3-game"
cp "$repo/recomplauncher.json" "$contents/Resources/recomplauncher.json"
cp "$moltenvk" "$contents/Frameworks/libMoltenVK.dylib"
for tool in xiso xex2pe shaderpack; do
    bundled_tool=$contents/Resources/Tools/$tool
    if tool_is_compatible "$tools/$tool"; then
        cp "$tools/$tool" "$bundled_tool"
    else
        odin build "$repo/port/tools/$tool" -target:"$odin_target" \
            -minimum-os-version:"$minimum_macos.0" -out:"$bundled_tool" -o:speed
        if ! tool_is_compatible "$bundled_tool"; then
            echo "package.sh: rebuilt $tool must support macOS $minimum_macos on $architecture" >&2
            exit 1
        fi
    fi
done
# Use the tools' contents before package signing adds its own signatures.
shader_tools_id=$(/usr/bin/shasum -a 256 "$contents/Resources/Tools/shaderpack" "$contents/Resources/Tools/xex2pe" |
    awk '{print $1}' | /usr/bin/shasum -a 256 | awk '{print $1}')
clang -arch "$architecture" -mmacosx-version-min="$minimum_macos" -O2 \
      "$repo/port/tools/extract-odst-dlc/extract_odst_dlc.c" -o "$contents/Resources/Tools/extract-odst-dlc"
clang -arch "$architecture" -mmacosx-version-min="$minimum_macos" -O2 -fobjc-arc -framework AppKit \
      -framework UniformTypeIdentifiers -framework Security -I"$repo/port/shaders" \
      "$here/launcher.m" "$here/update.m" -o "$contents/MacOS/Halo3Launcher"

# Use the same artwork as the Windows and Linux packages.
icon_svg=$repo/port/packaging/halo3.svg
icon_png=$staging/halo3.png
iconset=$staging/Halo3.iconset
mkdir "$iconset"
if ! sips -s format png "$icon_svg" --out "$icon_png" >/dev/null 2>&1; then
    if ! command -v rsvg-convert >/dev/null; then
        echo "package.sh: SVG conversion requires librsvg on this macOS version (brew install librsvg)" >&2
        exit 1
    fi
    rsvg-convert -w 1024 -h 1024 "$icon_svg" -o "$icon_png"
fi
for size in 16 32 128 256 512; do
    sips -z "$size" "$size" "$icon_png" --out "$iconset/icon_${size}x${size}.png" >/dev/null
    retina_size=$((size * 2))
    sips -z "$retina_size" "$retina_size" "$icon_png" --out "$iconset/icon_${size}x${size}@2x.png" >/dev/null
done
iconutil -c icns "$iconset" -o "$contents/Resources/Halo3.icns"

cp "$here/Info.plist" "$contents/Info.plist"
plist=/usr/libexec/PlistBuddy
"$plist" -c 'Add :CFBundleExecutable string Halo3Launcher' "$contents/Info.plist"
"$plist" -c 'Add :CFBundleIconFile string Halo3.icns' "$contents/Info.plist"
"$plist" -c 'Add :CFBundlePackageType string APPL' "$contents/Info.plist"
"$plist" -c "Add :CFBundleShortVersionString string $version" "$contents/Info.plist"
"$plist" -c "Add :CFBundleVersion string $version" "$contents/Info.plist"
if [[ $release != "$version" ]]; then
    "$plist" -c "Add :Halo3ReleaseVersion string v$release" "$contents/Info.plist"
fi
if [[ -n $profile ]]; then
    "$plist" -c "Add :Halo3PlaytestProfile string $profile" "$contents/Info.plist"
fi
"$plist" -c "Add :Halo3Architecture string $architecture" "$contents/Info.plist"
"$plist" -c "Add :Halo3SetupProtocol integer 1" "$contents/Info.plist"
"$plist" -c "Add :Halo3ShaderToolsID string $shader_tools_id" "$contents/Info.plist"
"$plist" -c "Add :Halo3UpdateRepository string $update_repo" "$contents/Info.plist"
"$plist" -c "Add :LSMinimumSystemVersion string $minimum_macos" "$contents/Info.plist"
"$plist" -c 'Add :NSHighResolutionCapable bool true' "$contents/Info.plist"
if [ -n "${HALO3_PIPELINE_KEYS:-}" ]; then
    keys_name=$(basename "$HALO3_PIPELINE_KEYS")
    case "$keys_name" in
      pipeline_keys.abi6.????????.bin) cp "$HALO3_PIPELINE_KEYS" "$contents/Resources/$keys_name" ;;
      *) echo "package.sh: expected an ABI 6 pipeline key file" >&2; exit 1 ;;
    esac
fi

identity=${SIGN_IDENTITY:--}
sign=(codesign --force --sign "$identity")
if [ "$identity" != - ]; then
    sign+=(--timestamp)
fi
sign_executable=("${sign[@]}")
if [ "$identity" != - ]; then
    sign_executable+=(--options runtime)
fi
"${sign[@]}" "$contents/Frameworks/libMoltenVK.dylib"
for tool in "$contents/Resources/Tools/"*; do
    "${sign_executable[@]}" "$tool"
done
"${sign_executable[@]}" --entitlements "$here/entitlements.plist" "$contents/MacOS/halo3-game"
"${sign_executable[@]}" "$app"
codesign --verify --deep --strict "$app"
case "$destination" in
  *.app) mv "$app" "$destination" ;;
  *.dmg)
    image_root=$staging/image
    mkdir "$image_root"
    mv "$app" "$image_root/Halo 3.app"
    ln -s /Applications "$image_root/Applications"
    disk_image="$staging/Halo 3.dmg"
    hdiutil create -quiet -volname "Halo 3" -fs HFS+ -format UDZO -srcfolder "$image_root" "$disk_image"
    if [ "$identity" != - ]; then
        "${sign[@]}" --identifier io.github.madebyjordan.halo3.diskimage "$disk_image"
    fi
    mv "$disk_image" "$destination"
    ;;
esac
echo "package.sh: $destination"
