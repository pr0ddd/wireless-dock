# Virtual displays on macOS

`wd_displays` creates one independent `CGVirtualDisplay` per display role. The
library uses C++17, Objective-C++, Foundation, CoreGraphics and ColorSync. It
runs without a preview window or an extra display driver. The host starts
[ScreenCaptureKit capture](../capture/README.md) separately after authorization.
Managing displays does not request Screen Recording permission.

## Build and inspect

Run these commands from `wireless-dock` on a Mac with Xcode and CMake 3.20 or
later.

```sh
cmake -S mac-host/displays -B build/displays -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build/displays --parallel
ctest --test-dir build/displays --output-on-failure
build/displays/wd-display-probe
```

The default probe reads the active configuration, checks the signatures of
private Objective-C methods and prepares 1× and 2× descriptors, modes and
settings in memory. It creates no screens. An incompatible private API returns
exit code 77, which CTest reports as a skipped preflight. The layout tests cover
invalid profiles, geometry, display identities, primary screen selection and
restoration by UUID after numeric IDs change.

To inspect three already active BetterDisplay virtual screens without changing
their placement, run `build/displays/wd-display-probe --existing`. This requires
access to the BetterDisplay CLI. Ambiguous or incomplete results cause an error.

### Optional tests that create displays

**macOS may move screens and windows during either test.** Use a test desktop
with the lid open. CTest excludes both commands.

| Command | Behavior |
| --- | --- |
| `build/displays/wd-display-probe --exercise-devices` | Lets WindowServer place new screens. If existing screens move, the probe stops and releases the temporary devices. |
| `build/displays/wd-display-probe --exercise-layout` | Applies a temporary layout. The built-in screen stays primary when active. Otherwise the center screen becomes primary. |

Both tests start with left and center, add right, remove left, then stop. They
check that retained screens keep their IDs and compare the final layout with
the initial snapshot.

## Host integration

Use `add_subdirectory(mac-host/displays)` and link the host against
`wd_displays`. Run all `DisplayManager` operations, including destruction, on the
main thread. Handle `std::runtime_error` at the session boundary.

```cpp
#include <wd/displays.hpp>

wd::DisplayManager displays;
auto specs = wd::homeDisplays();
auto active = displays.start(specs);
// Match active[i].id to SCDisplay.displayID for active[i].spec.role.
// Stop the corresponding capture streams before removing their displays.
displays.stop();
```

### Coordinates and identity

A profile uses logical points relative to the upper-left corner of the streamed
display at `(0, 0)`. Positive Y points down. The home profile provides these
defaults.

| Role | Origin in profile | Logical size | Requested refresh |
| --- | --- | --- | --- |
| `left` | (−1920, 0) | 1920 × 1080 | 60 Hz |
| `center` | (0, 0) | 1920 × 1080 | 120 Hz |
| `right` | (1920, −416) | 1080 × 1920 | 60 Hz |

Each screen must connect to the origin through shared edges of nonzero length.
Overlaps, gaps and corner-only connections are invalid. A subset of the home
profile can retain the center or be rebased to a new origin. The manager
rejects mirrored configurations. HiDPI doubles the backing pixel dimensions
along both axes. The host selects the encoded size separately.

`start` and `update` return actual Quartz origins in the input profile's role
order. Use those origins for input coordinates. Quartz places `(0, 0)` at
the upper-left corner of the macOS primary screen.

- With the built-in panel active, the manager keeps it primary. By default
  it sits directly below the streamed center, aligned horizontally at the
  midpoint. A profile can specify `laptopX` and `laptopY` relative to the
  center when `laptopWidth` and `laptopHeight` match the actual panel.
  The laptop must touch the streamed group without overlapping it. Other
  external screens move together to the right only if they would overlap
  the group.
- With the built-in panel absent, the profile origin becomes primary.
  Other displays attach as a group to the right of the streamed screens.
- `DisplayBackend::NativeAutoPlacement` leaves all placement to WindowServer.
  It performs no placement transactions, including at shutdown.

The role determines the EDID product and serial number independently of
resolution or track order. The manager checks the vendor, product, serial and
UUID of each native device, and rejects duplicate capture sources. Numeric
display IDs are valid only for the current session.

`DisplaySpec::fps` requests a refresh rate. When CoreGraphics reports a rate,
the manager accepts a difference of up to 0.25 Hz. A zero value means unknown.
If `CGDisplayCopyDisplayMode` returns null for an owned screen, the manager
checks the active display list, bounds, `CGDisplayPixelsWide` and
`CGDisplayPixelsHigh`. The refresh rate remains unknown. Measure captured FPS
independently.

### Reconfiguration and cleanup

After wake or a display change, call `needsUpdate()`. If only the built-in
panel appeared or disappeared, `reflowLaptop(active)` can reposition healthy
native displays in place and refresh their coordinates. The host uses this
path when both endpoints support live layout updates.

For a new profile or a larger topology change, stop affected captures, call
`update(specs)` and bind the streams to the returned IDs. The manager reuses
healthy native displays with matching roles and modes. Validation runs before
any devices change. A failure while applying a valid profile triggers cleanup.

The manager verifies positions and primary status after committing a layout.
On undock it releases the screens it owns. If the original UUIDs, logical
sizes and mirroring state still match, it restores the initial positions by
UUID. If the topology has changed, macOS determines the remaining layout.
Individual application windows may stay in new positions.

[CoreGraphics app-scoped transactions](https://developer.apple.com/documentation/coregraphics/cgconfigureoption/forapponly)
last for the lifetime of the process. After a crash, WindowServer handles the
return to the login session's configuration. The manager leaves permanent
display settings and sleep policy unchanged.

## BetterDisplay and other implementations

[BetterDisplay](https://github.com/waydabber/BetterDisplay) is a separately
licensed external application. Its `landing` branch links to releases. Both
integration paths require a running copy with [CLI access](https://betterdisplay.pro/guide/integration/cli-reference/).
The manager uses only `get` queries. The [display record filter](https://betterdisplay.pro/guide/integration/cli-examples/)
prevents a saved virtual screen definition from appearing alongside its active
display record. BetterDisplay retains ownership of its screens and profiles.

- **Read-only discovery.** `wd::existingDisplays()` matches the UUIDs of exactly
  three active BetterDisplay virtual screens against CoreGraphics. It excludes
  built-in and mirrored displays, checks for known modes and 1× or 2× scaling,
  then assigns `left`, `center` and `right` by increasing X, breaking ties by Y.
  Duplicate origins are rejected. The result uses absolute Quartz coordinates.
  Repeat discovery before resuming capture after a display change.
- **Named fallback.** Call `displays.start(specs, wd::DisplayBackend::BetterDisplay)`
  to borrow active screens named `Wireless Dock <role>`. The home profile needs
  `Wireless Dock left`, `Wireless Dock center` and `Wireless Dock right` with
  matching modes. Each name must resolve to one screen. This path can apply a
  temporary CoreGraphics layout.

[DeskPad](https://github.com/Stengo/DeskPad) pairs a virtual display with a
preview window and tracks scaling through AppKit. [vdisplay](https://github.com/pacifistazero/vdisplay)
uses Swift and an Objective-C shim. Version 0.1.1 assigned serial numbers in
creation order. The reviewed `main` branch derived them from names and used
`displayplacer` for layouts. Both projects use the MIT license. Wireless Dock
implements its own runtime checks and layout management. Its HiDPI technique
uses a logical mode and doubled pixel limits, as seen in the
[Chromium tests](https://chromium.googlesource.com/chromium/src/+/HEAD/ui/display/mac/test/virtual_display_util_mac.mm).
This module includes no source files from those projects.

## Verification and limitations

Debug and Release builds passed both tests on macOS 27.2.1 arm64 with Xcode
27.3 and SDK 27.3. The sandbox returned an empty CoreGraphics display list.
Outside it, the primary panel reported 1512 × 982 points, 3024 × 1964 pixels
and 120 Hz. The probe prepared all three descriptors at 1× and 2×.

The read-only probe identified three landscape screens in BetterDisplay 5.4.1.
Each reported 1920 × 1080 points, 3840 × 2160 pixels and 60 Hz. Their origins
were (1512, 0), (3432, 0) and (5352, 0). The built-in primary was excluded.
These are display settings. The probe measures neither capture nor network FPS.

An early native test found that an active display could return a null mode.
During removal, ColorSync could also lose its UUID before CoreGraphics retired
the ID. Cleanup now polls the active ID list. The next `--exercise-devices` run
registered two independent 1920 × 1080 displays. WindowServer inserted them
between the built-in panel and existing virtual screens, so the test stopped
before adding the third. A separate check confirmed that all four original
screens returned to their previous positions, modes and primary status.

The later [network trials](../../benchmarks/README.md) exercised three native
displays. The `portrait` run verified the portrait screen on the right, the
MacBook as primary and restoration of the previous layout. The uninterrupted
2 → 3 → 2 cycle, named fallback, wake and crash recovery still need verification.

[Apple's closed-lid guidance](https://support.apple.com/en-us/102501) assumes
external power, a display, a keyboard and a mouse. A setup using only virtual
displays and remote input needs a separate hardware test. First establish a
stable session with the lid open. On external power, check capture and input
after closing the lid, then test network loss, wake and layout restoration.
If the Mac sleeps, keep the lid open until that configuration is verified.
