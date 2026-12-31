# Build Wireless Dock Host on macOS

Run the commands below from the `wireless-dock` directory. For a local
build, use `scripts/build-macos.sh`. For a Developer ID build, follow the
[macOS release guide](docs/mac-releases.md) after preparing the source tree.

## Prerequisites

The host has been built on an Apple M4 Pro (arm64) running macOS 27.2.1
with the macOS 27.3 SDK, Apple Clang 21, Homebrew Qt 6.11.1, OpenSSL 3
and FFmpeg 8.

- Install Xcode with the macOS SDK and a compiler that supports C++20 and
  Objective-C++. The host uses Apple frameworks including ScreenCaptureKit,
  CoreGraphics and VideoToolbox. Packaging also uses Xcode's Swift compiler,
  WidgetKit and App Intents metadata extraction. The Control Center extension
  targets macOS 26.3 or later. Select the full Xcode installation for `xcodebuild`.
- Use CMake 3.24 or later, Python 3.9 or later and Homebrew.
- Qt 6.5 or later must include Core, Gui, Widgets, Network, Multimedia, QML,
  Quick and Quick Controls 2. Use `qmake`, `qmlimportscanner` and
  `macdeployqt` from the same Qt installation.
- Provide Expat, OpenSSL 3 and the FFmpeg development libraries `libavcodec`,
  `libavutil` and `libswscale`. The build explicitly selects Homebrew's
  `openssl@3` to match the Qt TLS plugin.

## Prepare the source tree

Clone the repository or extract its source archive. Run the following
commands at the root of that directory. The pinned source subsets in
[third_party](third_party/README.md) are ready to build offline once
the toolchain and system dependencies above are installed.

## Build, test and package

For a local app and disk image, run the packaging script. It configures
CMake, builds the project and runs CTest before packaging the host.

```sh
scripts/build-macos.sh
```

Use `scripts/build-macos.sh --host-only` to build the host and run the
display, capture, wire protocol, pairing and TLS tests. This skips the
client executable and its tests. The host still uses the shared profile editor.

The local build packages **Wireless Dock Host Dev** with an ad hoc signature
in `dist/development/WirelessDock-Host-Dev-arm64.dmg`. This variant has its
own bundle ID, preferences, pairing account and privacy permissions. Pair it
separately on a test setup. It leaves the signed application in place.

For a signed release, `scripts/build-macos.sh --release` requires
`WD_TEAM_ID`, a new build in `VERSION` and a matching Developer ID Application
identity. It writes a versioned DMG under `dist/releases` and leaves the
working app in place. Signing and notarization are separate steps. See
[macOS releases](docs/mac-releases.md) for the signing, submission and
verification commands.

To build and test without creating a disk image, run CMake directly.

```sh
cmake -S . -B build/dock -DOPENSSL_ROOT_DIR="$(brew --prefix openssl@3)" \
  -DCMAKE_PREFIX_PATH="$(brew --prefix)" -DCMAKE_BUILD_TYPE=Release -DWD_RENDER_TESTS=ON
cmake --build build/dock --parallel 6
ctest --test-dir build/dock --output-on-failure
```

For an interactive check of Hybrid input, run
`bash scripts/test-focus-macos.sh` on an unlocked Mac. The test starts
a menu bar process in the background. It takes pointer focus for
250 ms at a time and restores it across four turns in each of three
cases. The editor is initially absent, open behind another app or
closed. On a multi-screen desktop the editor starts on a different
screen from the pointer. The test checks key focus, pointer release,
return to the previously active application and accidental editor
activation without connecting to a PC. It does not test the installed host's
Accessibility grant or the visibility of the cursor on a physical screen.

The optional integration check is a separate app. Quit the host first.
Build with `BUILD_TESTING=ON`. The probe needs its own Screen Recording
and Accessibility grants. Use an open MacBook with its built-in display as primary. Keep
the pointer still. Wait for the desktop to settle after disconnecting any
virtual displays. The test briefly takes focus and restores the cursor.

```sh
cmake --build build/dock --target wd_handoff_probe
open -ngW --stderr "$PWD/build/handoff.log" build/dock/mac-host/wd_handoff_probe.app --args --check-handoff
tail -1 build/handoff.log
```

The probe runs locally without networking or pairing data. It samples a gray 48 × 48 point field filtered to its own windows.
The same panel enters and returns at three heights on both side edges.
A local mouse movement triggers hover before each entry. The five counts
cover the visible control, acquisition, motion replay, settled capture and
release. Diagnostics include focus flags and point differences. Look for
`Handoff suite passed=1` on the last line. The test checks cursor
composition in ScreenCaptureKit and replay through the panel. It cannot
exclude a brief flash between samples or verify physical trackpad input.

### Optional 4K and live update checks

Disconnect the session and quit the host first. Both checks require the
built-in panel as the sole active display. They create temporary virtual
screens and can move application windows.

```sh
cmake --build build/dock --target wd-tv-probe wd_live_probe
build/dock/mac-host/displays/wd-tv-probe --exercise-4k
build/dock/wd_live_probe --exercise-live "$PWD/dist/Wireless Dock Host.app/Contents/MacOS/WirelessDockHost"
```

The display check compares the reported geometry, refresh rate and
neighboring display IDs. The media check launches the signed, authorized
host on loopback with ephemeral pairing and a local test decoder. It
changes a fourth desktop from a native Windows role to 4K at 60, 120 and
144 Hz, enables audio and returns to Windows. It verifies the other
three video sockets remain open and deliver decoded frames. It does
not measure the physical TV panel's refresh rate or certify sustained
frame rates at those settings. Hardware checks run separately from CTest.

Build the [Windows client package](BUILD_WINDOWS.md) on Windows.
The [upstream Sunshine build report](docs/upstream-sunshine.md) covers
a separate build of the original Sunshine target.

## How the Mac app packages the Windows profile editor

Qt embeds `Main.qml` and `ScreenMap.qml` as resources through
[`wd_ui.qrc`](windows-client/ui/wd_ui.qrc). The packaging script scans
`windows-client/ui` for QML imports. It copies the required Qt Quick,
Controls Basic, Layouts and Window modules to `Contents/Resources/qml`
and their native plugins to `Contents/PlugIns/quick`. The bundle also
includes the Cocoa platform plugin, Qt Network, the OpenSSL TLS backend
and the Darwin plugin for Qt Multimedia.

Before creating the DMG, the script checks library paths and signatures,
then runs `--check-panel` in the signed app. This test opens the editor
offscreen with software rendering. It starts neither the streaming server
nor the video encoder. The log in `build/deploy.*.panel.log` shows where
Qt loaded QML modules and libraries. Packaging stops if the log shows
dependencies loading from Homebrew.

To verify a release on another Mac, launch it from Finder and use the menu
bar to open the editor. With a paired PC connected, confirm that you can
save and reload a profile.

## Permissions and logs

The signed host uses `local.wirelessdock.Host`. The development bundle
and its ad hoc disk image use `local.wirelessdock.Host.Development`.
Run only one host at a time. A launch from Terminal may inherit permissions
from the launching process, so check the installed app from Finder as well.

Option-right-click the menu bar icon or click **…** in the brightness panel.
Choose **Screen Recording…** in the host menu to request access. Select
**Accessibility…** to enable brightness keys or remote input. These prompts
require local confirmation. Granting Accessibility preserves **View only**.
For a stale permission left over from an older ad hoc build, see Apple's guide to
[resetting a specific service and bundle ID](https://developer.apple.com/documentation/xcode/resetting-access-to-protected-resources-in-macos)
and approve the new request yourself.

The host writes UTC timestamps, permission status, the connected PC's address
and disconnect reasons to
`~/Library/Application Support/WirelessDock/WirelessDockHost/host.log`.
Preferences live in QSettings. The host keeps its [pairing identity](shared/pairing/README.md)
in Keychain. A signing change may trigger a new Keychain prompt. Check that
the signed Wireless Dock Host is requesting its own local identity. To
remember that choice for this app and item, select
[Always Allow](https://support.apple.com/guide/mac-help/kychn002/mac)
in the macOS prompt. Keep private keys and pairing PINs out of logs.

Keep the same bundle identifier and Apple Developer team across releases.
Never change the signature of a running host during a session.

## Diagnostic commands

For an end-to-end check of the brightness control, run these commands from
a logged-in Mac after configuring CMake with testing enabled. The test
packages an isolated receiver with synthetic monitor values, signs a
sandboxed copy of the Swift action locally and checks that its URL opens
the AppKit popover. It does not connect to a PC or change a backlight.

```sh
cmake --build build/dock --target wd_quick_test
python3 scripts/test-controls.py
```

```sh
build/dock/mac-host/displays/wd-display-probe
build/dock/mac-host/capture/wd-capture-probe
cmake --build build/dock --target wd_host_trial wd_client_trial
python3 scripts/trial.py --help
```

The default probes do not create displays. End any active session before
running full streaming trials. See the [benchmark guide](benchmarks/README.md)
for examples and test conditions.
