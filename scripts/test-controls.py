# SPDX-License-Identifier: GPL-3.0-only
"""Run the real brightness intent in a sandbox and check the AppKit popover.

Run from an interactive macOS session after building wd_quick_test.
The receiver uses synthetic monitors and has no access to the live session.
"""
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tempfile
import time

root = Path(__file__).resolve().parents[1]
receiver = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else root / 'build/dock/mac-host/wd_quick_test'
controls = root / 'mac-host/controls'
identifier = 'local.wirelessdock.ControlsTest'


def bundle(path, name, suffix=''):
    files = path / 'Contents'
    (files / 'MacOS').mkdir(parents=True)
    (files / 'Resources').mkdir()
    info = dict(CFBundleIdentifier=identifier + suffix, CFBundleExecutable=name,
                CFBundleName=name, LSUIElement=True, CFBundleVersion='1',
                CFBundlePackageType='XPC!' if suffix else 'APPL')
    if suffix:
        info['NSExtension'] = dict(NSExtensionPointIdentifier='com.apple.widgetkit-extension')
    else:
        info['CFBundleURLTypes'] = [dict(CFBundleURLSchemes=[identifier.lower()])]
    (files / 'Info.plist').write_bytes(plistlib.dumps(info))
    return files / 'MacOS' / name


with tempfile.TemporaryDirectory(dir=root / 'build') as directory:
    work = Path(directory)
    app = work / 'Wireless Dock Controls Test.app'
    extension = app / 'Contents/PlugIns/DockControls.appex'
    shutil.copy2(receiver, bundle(app, 'LinkReceiver'))
    sender = bundle(extension, 'LinkSender', '.Brightness')
    source = work / 'Test.swift'
    source.write_text('''
import AppIntents
import Foundation

@main struct Check {
    @MainActor static func main() async {
        do { _ = try await ShowBrightness().perform() }
        catch { print(error); exit(1) }
    }
}
''')
    subprocess.run(['xcrun', 'swiftc', '-application-extension', '-parse-as-library',
                    '-target', 'arm64-apple-macos26.3', '-DWD_CONTROL_LINK_TEST',
                    source, controls / 'Controls.swift', '-o', sender], check=True)
    subprocess.run(['codesign', '--sign', '-', '--entitlements',
                    controls / 'Controls.entitlements', '--force', extension], check=True)
    subprocess.run(['codesign', '--sign', '-', '--force', app], check=True)
    subprocess.run([sender], check=True, timeout=15)
    for _ in range(100):
        result = work / 'link-result.txt'
        if result.exists() and result.read_text() == 'shown':
            print('Sandboxed ShowBrightness opened the AppKit panel')
            break
        time.sleep(0.1)
    else:
        sys.exit('No popover received the Control Center action')
