#!/usr/bin/env bash
# This script is for an ephemeral GitHub-hosted Mac. Local builds use release.py.
set -euo pipefail
[[ $RUNNER_OS == macOS && $GITHUB_ACTIONS == true && $RUNNER_ENVIRONMENT == github-hosted ]]
umask 077
work=$(mktemp -d "$RUNNER_TEMP/halo-mac.XXXXXX")
mount="$work/source"
keychain="$work/signing.keychain-db"
cleanup() {
    if [[ -f $keychain ]]; then security delete-keychain "$keychain"; fi
    if [[ -d $mount ]]; then hdiutil detach "$mount" -quiet || true; fi
    rm -f -- "$work/app.p12" "$work/notary.p8"
}
trap cleanup EXIT

args=(game --output "$RUNNER_TEMP/mac-release" --tag "$GAME_TAG" --jobs 3 --fetch-moltenvk)
if [[ "$DISTRIBUTE" == true ]]; then
    : "${SIGN_IDENTITY:?Define MACOS_SIGN_IDENTITY in the macos-release environment}"
    : "${MAC_CERTIFICATE_P12_BASE64:?Missing the Developer ID Application certificate}"
    : "${MAC_CERTIFICATE_PASSWORD:?Missing the certificate password}"
    : "${MAC_NOTARY_KEY_BASE64:?Missing the App Store Connect key}"
    : "${MAC_NOTARY_KEY_ID:?Missing the App Store Connect key ID}"
    : "${MAC_NOTARY_ISSUER_ID:?Missing the App Store Connect issuer ID}"
    printf '%s' "$MAC_CERTIFICATE_P12_BASE64" | base64 -D > "$work/app.p12"
    printf '%s' "$MAC_NOTARY_KEY_BASE64" | base64 -D > "$work/notary.p8"
    unset MAC_CERTIFICATE_P12_BASE64 MAC_NOTARY_KEY_BASE64
    pass=$(openssl rand -hex 24)
    security create-keychain -p "$pass" "$keychain"
    security set-keychain-settings -lut 21600 "$keychain"
    security unlock-keychain -p "$pass" "$keychain"
    security import "$work/app.p12" -P "$MAC_CERTIFICATE_PASSWORD" -T /usr/bin/codesign -k "$keychain"
    unset MAC_CERTIFICATE_PASSWORD
    rm -f -- "$work/app.p12"
    security set-key-partition-list -S apple-tool:,apple:,codesign: -s -k "$pass" "$keychain" >/dev/null
    unset pass
    security list-keychains -d user -s "$keychain" "$HOME/Library/Keychains/login.keychain-db"
    export MAC_NOTARY_KEY_FILE="$work/notary.p8"
    args+=(--notarize)
fi

umask 022
# Compile the game sources on a case-sensitive volume.
mkdir "$mount"
hdiutil create -quiet -size 50g -type SPARSEBUNDLE -fs 'Case-sensitive APFS' \
    -volname HaloMacBuild "$work/source.sparsebundle"
hdiutil attach -quiet -nobrowse -mountpoint "$mount" "$work/source.sparsebundle"
git archive --format=tar HEAD | tar -xf - -C "$mount"
cd "$mount"
python3 port/build/macos/release.py "${args[@]}"
cd "$GITHUB_WORKSPACE"
