#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
set -euo pipefail
cd "$(dirname "$0")/.."
app="$1"
plist="$app/Contents/Info.plist"
identifier="$(plutil -extract CFBundleIdentifier raw "$plist")"
out="$PWD/build/controls/$identifier"
version="$(plutil -extract CFBundleShortVersionString raw "$plist")"
build="$(plutil -extract CFBundleVersion raw "$plist")"
xcodebuild -project mac-host/controls/DockControls.xcodeproj -target DockControls -configuration Release \
    -sdk macosx ARCHS=arm64 ONLY_ACTIVE_ARCH=YES CODE_SIGNING_ALLOWED=NO \
    SYMROOT="$out/products" OBJROOT="$out/objects" \
    PRODUCT_BUNDLE_IDENTIFIER="$identifier.Brightness" MARKETING_VERSION="$version" \
    CURRENT_PROJECT_VERSION="$build" GCC_GENERATE_DEBUGGING_SYMBOLS=NO DEBUG_INFORMATION_FORMAT=dwarf build
extension="$out/products/Release/DockControls.appex"
test -x "$extension/Contents/MacOS/DockControls"
test -s "$extension/Contents/Resources/Metadata.appintents/extract.actionsdata"
test "$(plutil -extract CFBundleIdentifier raw "$extension/Contents/Info.plist")" = "$identifier.Brightness"
test "$(plutil -extract CFBundleVersion raw "$extension/Contents/Info.plist")" = "$build"
test "$(plutil -extract CFBundleURLTypes.0.CFBundleURLSchemes.0 raw "$plist")" = "$(echo "$identifier" | tr '[:upper:]' '[:lower:]')"
test "$(plutil -extract CFBundleShortVersionString raw "$extension/Contents/Info.plist")" = "$version"
ditto "$extension" "$app/Contents/PlugIns/DockControls.appex"
xcrun strip -S -x "$app/Contents/PlugIns/DockControls.appex/Contents/MacOS/DockControls"
