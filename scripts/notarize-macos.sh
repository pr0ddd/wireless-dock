#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# An explicit release step. The build script never submits code to Apple.
set -euo pipefail
umask 077
if [[ $# != 1 || ! -f "$1" || "$1" != *.dmg ]]; then
    echo "Usage: $0 signed-release.dmg" >&2
    exit 2
fi
image="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
cd "$(dirname "$0")/.."
if [[ ! "${WD_TEAM_ID:-}" =~ ^[A-Z0-9]{10}$ ]]; then
    echo 'Set WD_TEAM_ID to the approved Apple Developer Team ID.' >&2
    exit 2
fi
codesign --verify --strict -R="identifier \"local.wirelessdock.Host.dmg\" and anchor apple generic and certificate leaf[subject.OU] = \"$WD_TEAM_ID\" and certificate leaf[field.1.2.840.113635.100.6.1.13] exists" "$image"
hdiutil verify -quiet "$image"
if xcrun stapler validate "$image" >/dev/null 2>&1; then
    echo 'Ticket already attached.'
else
    if [[ -n "${WD_NOTARY_PROFILE:-}" ]]; then
        auth=(--keychain-profile "$WD_NOTARY_PROFILE")
    else
        : "${WD_NOTARY_KEY:?Specify an App Store Connect key file outside the repository}"
        : "${WD_NOTARY_KEY_ID:?Specify the App Store Connect Key ID}"
        [[ -r "$WD_NOTARY_KEY" && -f "$WD_NOTARY_KEY" ]] || { echo 'Cannot read signing API key.' >&2; exit 2; }
        auth=(--key "$WD_NOTARY_KEY" --key-id "$WD_NOTARY_KEY_ID")
        if [[ -n "${WD_NOTARY_ISSUER:-}" ]]; then
            auth+=(--issuer "$WD_NOTARY_ISSUER")
        fi
    fi
    digest="$(shasum -a 256 < "$image" | awk '{print $1}')"
    mkdir -p build/notary
    receipt="build/notary/$digest.json"
    if [[ ! -s "$receipt" ]]; then
        echo 'Submitting the signed disk image to Apple…'
        xcrun notarytool submit "$image" "${auth[@]}" --no-wait --output-format json > "$receipt.tmp"
        plutil -extract id raw "$receipt.tmp" >/dev/null
        mv "$receipt.tmp" "$receipt"
    fi
    submission="$(plutil -extract id raw "$receipt")"
    echo "Apple submission $submission"
    if ! xcrun notarytool wait "$submission" "${auth[@]}" --timeout 15m --output-format json > "$receipt.status"; then
        echo 'Check the submission with notarytool info. Run this command again to resume.' >&2
        exit 1
    fi
    status="$(plutil -extract status raw "$receipt.status")"
    echo "Notarization $status"
    if [[ "$status" != Accepted ]]; then
        echo 'No ticket attached. Inspect the submission using notarytool log.' >&2
        exit 1
    fi
    [[ "$(shasum -a 256 < "$image" | awk '{print $1}')" == "$digest" ]] || { echo 'DMG changed during notarization.' >&2; exit 1; }
    xcrun stapler staple "$image"
    xcrun stapler validate "$image"
fi
codesign --verify --strict "$image"
hdiutil verify -quiet "$image"
spctl --assess --type open --context context:primary-signature --verbose=2 "$image"
(
    cd "$(dirname "$image")"
    name="$(basename "$image")"
    shasum -a 256 "$name" > "$name.sha256"
    shasum -a 256 -c "$name.sha256"
)
