#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Interactive regression test. Start in the background like the menu bar host.
set -euo pipefail
cd "$(dirname "$0")/.."
build_dir="${WD_BUILD_DIR:-build/dock}"
cmake --build "$build_dir" --target wd_focus_panel_test
stage=$(mktemp -d "$PWD/build/focus.XXXXXX")
app="$stage/PanelSmoke.app"
mkdir -p "$app/Contents/MacOS"
trap 'if [[ -d "$app" ]]; then mv "$app" "$stage/PanelSmoke.inactive"; fi' EXIT
cp "$build_dir/mac-host/wd_focus_panel_test" "$app/Contents/MacOS/PanelSmoke"
cat > "$app/Contents/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
  <key>CFBundleExecutable</key><string>PanelSmoke</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleIdentifier</key><string>local.wirelessdock.PanelSmoke</string>
  <key>LSUIElement</key><true/>
</dict></plist>
PLIST
codesign --force -s - "$app"
for mode in repeat editor closed; do
    log="$stage/$mode.log"
    open -gnW --stderr "$log" "$app" --args "--handoff-$mode"
    cat "$log"
    for line in 'before active=0' 'focused=1 onSource=1 foreground=1 sameApp=0' 'released=1' 'restored=1'; do
        [[ $(grep -cFx "$line" "$log") == 4 ]]
    done
    if [[ "$mode" != repeat ]]; then
        visible=0
        if [[ "$mode" == editor ]]; then visible=1; fi
        [[ $(grep -cFx "editorVisible=$visible promotions=0" "$log") == 4 ]]
    fi
    grep -qx 'handoff passed' "$log"
done
