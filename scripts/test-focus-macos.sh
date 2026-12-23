#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Interactive regression test. Start in the background like the menu bar host.
set -euo pipefail
cd "$(dirname "$0")/.."
cmake --build build/dock --target wd_focus_panel_test
stage=$(mktemp -d "$PWD/build/focus.XXXXXX")
app="$stage/PanelSmoke.app"
mkdir -p "$app/Contents/MacOS"
cp build/dock/mac-host/wd_focus_panel_test "$app/Contents/MacOS/PanelSmoke"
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
open -gnW --stderr "$stage/result.log" "$app" --args --handoff
mv "$app" "$stage/PanelSmoke.inactive"
cat "$stage/result.log"
grep -q '^before active=0' "$stage/result.log"
grep -q '^focused=1 onSource=1 ' "$stage/result.log"
grep -q '^released=1' "$stage/result.log"
grep -q '^restored=1' "$stage/result.log"
