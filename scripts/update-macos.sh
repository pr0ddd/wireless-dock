#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Verify a signed upgrade before replacing the installed host in place.
set -euo pipefail
umask 077
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
if [[ ${1:-} == --restart-after ]]; then
    [[ $# == 4 && $2 =~ ^[1-9][0-9]*$ && $4 == *.app && -d "$4" && ! -L "$4" ]] || exit 2
    for ((attempt=0; attempt<150; attempt++)); do
        if ! kill -0 "$2" 2>/dev/null; then
            result=0
            /bin/bash "$0" "$3" "$4" || result=$?
            open -g "$4"
            exit "$result"
        fi
        sleep 0.2
    done
    exit 1
fi
check=false
if [[ ${1:-} == --check ]]; then check=true; shift; fi
if [[ $# != 2 || ! -f "$1" || "$1" != *.dmg || ! -d "$2" || "$2" != *.app || -L "$2" ]]; then
    echo 'Usage: update-macos.sh [--check] release.dmg "/path/to/Wireless Dock Host.app"' >&2
    exit 2
fi
installed="$(cd "$(dirname "$2")" && pwd -P)/$(basename "$2")"
image="$(cd "$(dirname "$1")" && pwd -P)/$(basename "$1")"
identity='identifier "local.wirelessdock.Host" and anchor apple generic and certificate leaf[field.1.2.840.113635.100.6.1.13] exists'
codesign --verify --deep --strict -R="$identity" "$installed"
team=$(codesign -dv "$installed" 2>&1 | sed -n 's/^TeamIdentifier=//p')
[[ "$team" =~ ^[A-Z0-9]{10}$ ]] || { echo 'Missing Developer ID team.' >&2; exit 1; }
identity="$identity and certificate leaf[subject.OU] = \"$team\""
codesign --verify --strict -R="${identity/Host\"/Host.dmg\"}" "$image"
spctl --assess --type open --context context:primary-signature "$image"
mountdir=$(mktemp -d "${TMPDIR:-/tmp}/wd-check.XXXXXX")
trap 'hdiutil detach -quiet "$mountdir" 2>/dev/null || true; rmdir "$mountdir" 2>/dev/null || true' EXIT
hdiutil attach -quiet -readonly -nobrowse -mountpoint "$mountdir" "$image"
candidate="$mountdir/Wireless Dock Host.app"
[[ -d "$candidate" && ! -L "$candidate" ]]
codesign --verify --deep --strict -R="$identity" "$candidate"
spctl --assess --type execute "$candidate"
requirement() { codesign -d -r- "$1" 2>&1 | sed -n 's/^designated => //p'; }
previous=$(requirement "$installed")
if [[ -z "$previous" || "$previous" != "$(requirement "$candidate")" ]]; then
    echo "The update changes the host's code identity." >&2
    exit 1
fi
version() { plutil -extract CFBundleVersion raw "$1/Contents/Info.plist"; }
old=$(version "$installed")
new=$(version "$candidate")
if ! [[ "$old" =~ ^[1-9][0-9]{0,3}$ && "$new" =~ ^[1-9][0-9]{0,3}$ && "$new" -gt "$old" ]]; then
    echo 'Expected a newer build.' >&2
    exit 1
fi
echo "Verified Wireless Dock Host build $old → $new"
if $check; then exit 0; fi
# Spotlight and widgets may hold a read-only descriptor to a stopped app.
# Only executable mappings count as a running host.
if lsof -a -d txt -t "$installed/Contents/MacOS/WirelessDockHost" >/dev/null; then
    echo 'Quit Wireless Dock Host before installing the update.' >&2
    exit 1
fi
# Keep a rollback copy next to the app without registering a second .app.
work=$(mktemp -d "$(dirname "$installed")/.wireless-dock.XXXXXX")
ditto "$candidate" "$work/update.inactive"
codesign --verify --deep --strict -R="$identity" "$work/update.inactive"
mv "$installed" "$work/previous.inactive"
if ! mv "$work/update.inactive" "$installed"; then
    mv "$work/previous.inactive" "$installed"
    exit 1
fi
echo "Installed $installed"
echo "Previous build saved at $work/previous.inactive"
