#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
version_line="$(cat VERSION)"
[[ "$version_line" =~ ^[0-9]+\.[0-9]+\.[0-9]+\+[1-9][0-9]{0,3}$ ]] || { echo 'Invalid VERSION' >&2; exit 2; }
version="${version_line%+*}"
build="${version_line##*+}"
if [[ -n "${WD_BUILD_NUMBER:-}" && "$WD_BUILD_NUMBER" != "$build" ]]; then
    echo 'WD_BUILD_NUMBER conflicts with the shared VERSION file.' >&2
    exit 2
fi
release=false
host_only=false
for option in "$@"; do
    case "$option" in
        --release) release=true ;;
        --host-only) host_only=true ;;
        *) echo "Usage: $0 [--host-only] [--release]" >&2; exit 2 ;;
    esac
done
if $release; then
    : "${WD_TEAM_ID:?Set WD_TEAM_ID to the approved Apple Developer Team ID}"
    if [[ ! "$WD_TEAM_ID" =~ ^[A-Z0-9]{10}$ ]]; then
        echo 'Invalid team ID.' >&2
        exit 2
    fi
    # Never silently fall back to another developer team or an ad hoc build.
    identity="$(security find-identity -v -p codesigning | awk -v team="$WD_TEAM_ID" '
        /"Developer ID Application: / && index($0, "(" team ")\"") { print $2 }')"
    if [[ ! "$identity" =~ ^[a-fA-F0-9]{40}$ ]]; then
        echo 'Expected exactly one valid Developer ID Application identity for this team.' >&2
        exit 1
    fi
fi
prefix="$(brew --prefix)"
build_dir="${WD_BUILD_DIR:-build/dock}"
cmake -S . -B "$build_dir" -DOPENSSL_ROOT_DIR="$(brew --prefix openssl@3)" \
  -DCMAKE_PREFIX_PATH="$prefix" -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DWD_RENDER_TESTS=ON -DWD_UI_TESTS=ON
if $host_only; then
    cmake --build "$build_dir" --target WirelessDockHost wd_display_tests wd-display-probe wd-capture-tests wd-capture-probe wd_wire_test wd_pairing_test wd_tls_test --parallel 6
    ctest --test-dir "$build_dir" --output-on-failure -R 'display|capture|wire|pairing|tls'
else
    cmake --build "$build_dir" --parallel 6
    ctest --test-dir "$build_dir" --output-on-failure
fi
stage="$(mktemp -d "$PWD/build/deploy.XXXXXX")"
echo "Package stage $stage"
mkdir -p dist
app="$stage/Wireless Dock Host.app"
if ! $release; then app="$stage/Wireless Dock Host Dev.app"; fi
# Do not leave a second selectable copy in Launch Services if deployment fails.
trap 'if [[ -d "$app" ]]; then mv "$app" "$app.inactive"; fi' EXIT
ditto "$build_dir/mac-host/WirelessDockHost.app" "$app"
if LC_ALL=C grep -aE -- '--check-handoff|--trial|Handoff suite passed=' "$app/Contents/MacOS/WirelessDockHost" >/dev/null; then
    echo 'Refusing to package the handoff or streaming test harness.' >&2
    exit 1
fi
test "$(plutil -extract CFBundleVersion raw "$app/Contents/Info.plist")" = "$build"
test "$(plutil -extract CFBundleShortVersionString raw "$app/Contents/Info.plist")" = "$version"
if $release; then
    plutil -replace CFBundleIdentifier -string local.wirelessdock.Host "$app/Contents/Info.plist"
    plutil -replace CFBundleURLTypes.0.CFBundleURLSchemes.0 -string local.wirelessdock.host "$app/Contents/Info.plist"
    mkdir -p dist/releases
    out="$PWD/dist/releases/WirelessDock-Host-$version-$build-arm64.dmg"
    if [[ -e "$out" ]]; then echo "Release already exists: $out" >&2; exit 1; fi
else
    plutil -replace CFBundleName -string 'Wireless Dock Host Dev' "$app/Contents/Info.plist"
    test "$(plutil -extract CFBundleIdentifier raw "$app/Contents/Info.plist")" = local.wirelessdock.Host.Development
    dev_dir="${WD_DEV_OUTPUT_DIR:-$PWD/dist/development}"
    mkdir -p "$dev_dir"
    out="$dev_dir/WirelessDock-Host-Dev-arm64.dmg"
fi
plugins="$(qmake -query QT_INSTALL_PLUGINS)"
extra=()
for plugin in platforms/libqcocoa.dylib platforms/libqoffscreen.dylib \
              tls/libqopensslbackend.dylib styles/libqmacstyle.dylib \
              multimedia/libdarwinmediaplugin.dylib; do
    target="$app/Contents/PlugIns/$plugin"
    mkdir -p "$(dirname "$target")"
    cp -L "$plugins/$plugin" "$target"
    extra+=("-executable=$target")
done
qmlRoot="$(qmake -query QT_INSTALL_QML)"
scanner="$(qmake -query QT_INSTALL_LIBEXECS)/qmlimportscanner"
# A recursive deployment of QtQuick also copies every unrelated style, e.g.
# Material and Fluent. Scan the QRC source directory, then copy only the
# resolved modules. Put native code in PlugIns, as macdeployqt does.
python3 - "$scanner" "$PWD/windows-client/ui" "$qmlRoot" "$app/Contents" <<'PYQML'
import json, os, pathlib, shutil, subprocess, sys
scanner, source, imports, content = sys.argv[1:]
content = pathlib.Path(content)
modules = json.loads(subprocess.check_output([scanner, '-rootPath', source, '-importPath', imports]))
for item in modules:
    if item.get('type') != 'module':
        continue
    if not item.get('path') or not item.get('relativePath'):
        sys.exit(f"Unresolved QML import {item['name']}")
    src = pathlib.Path(item['path'])
    dest = content/'Resources/qml'/item['relativePath']
    dest.mkdir(parents=True, exist_ok=True)
    for file in src.iterdir():
        if file.is_file() and (file.name == 'qmldir' or file.suffix in ('.qml', '.js', '.mjs')):
            shutil.copyfile(file, dest/file.name)
    if item.get('plugin'):
        name = f"lib{item['plugin']}.dylib"
        plugin = content/'PlugIns/quick'/name
        plugin.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(src/name, plugin)
        if not (dest/name).is_symlink():
            (dest/name).symlink_to(os.path.relpath(plugin, dest))
PYQML
for plugin in "$app"/Contents/PlugIns/quick/*.dylib; do extra+=("-executable=$plugin"); done
printf '[Paths]\nPlugins=PlugIns\nQmlImports=Resources/qml\n' >"$app/Contents/Resources/qt.conf"
macdeployqt "$app" -no-plugins -libpath="$prefix/lib" -always-overwrite -no-strip -no-codesign "${extra[@]}"
python3 - "$app" <<'PYVERIFY'
import os, pathlib, re, subprocess, sys
content = pathlib.Path(sys.argv[1]).resolve() / 'Contents'
frameworks = content / 'Frameworks'
for part in content.rglob('*'):
    if part.is_symlink():
        if not part.resolve(strict=True).is_relative_to(content):
            sys.exit(f'External link in bundle: {part}')
        continue
    if not part.is_file() or not (part.suffix == '.dylib' or part.parent.name in ('A', 'MacOS')):
        continue
    commands = subprocess.check_output(['otool', '-l', part], text=True)
    # Homebrew frameworks can retain both an absolute LC_ID_DYLIB and
    # LC_RPATHs that reach outside the app. Make every non-system edge local.
    edit = []
    if part.is_relative_to(frameworks):
        edit += ['-id', '@rpath/' + str(part.relative_to(frameworks))]
    for block in commands.split('Load command ')[1:]:
        kind = re.search(r'\bcmd (LC_\w+)', block).group(1)
        if kind == 'LC_RPATH':
            path = re.search(r'\bpath (.+) \(offset', block).group(1)
            if path != '@executable_path/../Frameworks':
                edit += ['-delete_rpath', path]
        elif 'DYLIB' in kind and kind != 'LC_ID_DYLIB':
            dep = re.search(r'\bname (.+) \(offset', block).group(1)
            if dep.startswith(('/usr/lib/', '/System/Library/')):
                continue
            if dep.startswith('@rpath/'):
                target = frameworks / dep[len('@rpath/'):]
                edit += ['-change', dep, '@loader_path/' + os.path.relpath(target, part.parent)]
            elif dep.startswith('@loader_path/'):
                target = part.parent / dep[len('@loader_path/'):]
            elif dep.startswith('@executable_path/'):
                target = content / 'MacOS' / dep[len('@executable_path/'):]
            else:
                sys.exit(f'Undeployed {part.name}: {dep}')
            if not target.is_file() or not target.resolve().is_relative_to(content):
                sys.exit(f'Missing dependency of {part.name}: {dep}')
    if edit:
        subprocess.run(['install_name_tool', *edit, str(part)],check=True)
PYVERIFY
test -e "$app/Contents/PlugIns/tls/libqopensslbackend.dylib"
for module in QtQuick QtQuick/Window QtQuick/Layouts QtQuick/Controls/Basic; do
    test -f "$app/Contents/Resources/qml/$module/qmldir"
done
scripts/build-controls.sh "$app"
install -m 644 scripts/update-macos.sh "$app/Contents/Resources/update-macos.sh"
controls="$app/Contents/PlugIns/DockControls.appex"
if $release; then
    codesign --force --options runtime --timestamp --entitlements mac-host/controls/Controls.entitlements --sign "$identity" "$controls"
    # Sign leaf Mach-O files first, then framework bundles, then the host.
    # The Qt runtime and its plugins must pass library validation as one team.
    sign_code() {
        codesign --force --options runtime --timestamp --sign "$identity" "$1"
    }
    while IFS= read -r -d '' library; do
        sign_code "$library"
    done < <(find "$app/Contents/Frameworks" "$app/Contents/PlugIns" -type f -name '*.dylib' -print0)
    for framework in "$app"/Contents/Frameworks/*.framework; do
        sign_code "$framework"
    done
    sign_code "$app"
    codesign --verify --strict -R="identifier \"local.wirelessdock.Host\" and anchor apple generic and certificate leaf[subject.OU] = \"$WD_TEAM_ID\" and certificate leaf[field.1.2.840.113635.100.6.1.13] exists" "$app"
else
    codesign --force --deep --sign - --timestamp=none "$app"
    codesign --force --sign - --entitlements mac-host/controls/Controls.entitlements --timestamp=none "$controls"
    codesign --force --sign - --timestamp=none "$app"
fi
codesign --verify --deep --strict "$app"
plutil -lint "$app/Contents/Info.plist"
# Check the signed, staged app before the DMG is created. This mode never
# starts the host, accesses credentials or requests system permissions.
(
    unset QT_DEBUG_PLUGINS QT_PLUGIN_PATH QT_QPA_PLATFORM_PLUGIN_PATH QML_IMPORT_PATH QML2_IMPORT_PATH
    unset DYLD_FRAMEWORK_PATH DYLD_LIBRARY_PATH DYLD_FALLBACK_FRAMEWORK_PATH DYLD_FALLBACK_LIBRARY_PATH
    export PATH=/usr/bin:/bin QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software
    export QML_DISABLE_DISK_CACHE=1 DYLD_PRINT_LIBRARIES=1 QML_IMPORT_TRACE=1
    "$app/Contents/MacOS/WirelessDockHost" --check-panel
) > "$stage/panel.log" 2>&1 || { tail -40 "$stage/panel.log"; exit 1; }
if $release; then
    grep -Fq 'Host variant WirelessDockHost host' "$stage/panel.log"
else
    grep -Fq 'Host variant WirelessDockHostDev host-development' "$stage/panel.log"
fi
if grep -E '/(opt/homebrew|usr/local)/(Cellar|opt|lib|share/qt)/' "$stage/panel.log"; then
    echo 'Profile editor used a dependency outside the app.' >&2
    exit 1
fi
mv "$stage/panel.log" "$stage.panel.log"
ln -s /Applications "$stage/Applications"
cp LICENSE "$stage/LICENSE.txt"
cp -R licenses "$stage/licenses"
image="$stage.dmg"
hdiutil create -quiet -volname 'Wireless Dock' -fs HFS+ -srcfolder "$stage" -format UDZO "$image"
if $release; then
    codesign --timestamp --sign "$identity" --identifier local.wirelessdock.Host.dmg "$image"
    codesign --verify --strict "$image"
fi
hdiutil verify "$image"
if $release; then
    # An existing release is immutable except for stapling its own ticket.
    ln "$image" "$out"
    unlink "$image"
else
    mv "$image" "$out"
fi
echo "The working application was left in place."
mv "$app" "$app.inactive"
echo "DMG $out"
