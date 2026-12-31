# External monitor brightness on Windows

`wd_brightness` adjusts the brightness setting on selected physical monitors through Dxva2 and DDC/CI. It leaves Windows color settings, gamma and display positions unchanged. A manual adjustment stays on the monitor after disconnecting. This module does not change the MacBook's built-in display brightness.

## Bind monitors to video tracks

Create one `wd::MonitorBrightness` instance per client on the GUI thread. Pass `setScreens()` a list of device names in video-track order. Use `MonitorBrightness::deviceName(screen)` for each selected screen and an empty entry for any track you want to skip. Call `setScreens({})` when undocking.

The [display resolver](../../shared/windows_display.hpp) uses the [Windows screen origin and Qt scale](https://doc.qt.io/qt-6/highdpi.html#device-independent-screen-geometry) to look up the current `HMONITOR`. It checks the origin and size before accepting the GDI device name. The handle can change on wake even if the screen object survives. A unique current `QScreen::name()` also works. [Qt for Windows](https://github.com/qt/qtbase/blob/6.11/src/plugins/platforms/windows/qwindowsscreen.cpp) may append a number to a model name. The connector number and name are valid for the current inventory.

The module rejects ambiguous names, duplicate assignments, cloned outputs and multiple physical monitors under the same `HMONITOR`. Before each write it rechecks the GDI name, monitor handle and unique [DisplayConfig target path](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-displayconfig_target_device_name). It closes the physical monitor handle after each operation.

DDC/CI commands run sequentially on a Qt worker thread. Adding or removing a screen invalidates the current bindings. Call `setScreens()` again with the updated layout. Rebinding cancels queued operations and discards late notifications. A command already sent to a monitor cannot be recalled.

## Adjust and verify brightness

| API | Behavior |
| --- | --- |
| `adjust(track, +1)` or `adjust(track, -1)` | Changes brightness by about 6% of the hardware range, with a minimum step of one hardware unit. |
| `setPercent(track, percent)` | Maps an integer from 0 to 100 onto the panel's native range. |
| `changed(track, percent)` | Reports the confirmed level after the initial read and after a verified change. |
| `failed(track, why)` | Reports an invalid binding, unsupported control or persistent device error. |

The queue combines rapid key presses and keeps the latest pending slider position. Connect writes to user-driven slider movement so that displaying a `changed` value cannot trigger another write.

The preferred method checks [MC_CAPS_BRIGHTNESS](https://learn.microsoft.com/en-us/windows/win32/api/highlevelmonitorconfigurationapi/nf-highlevelmonitorconfigurationapi-getmonitorcapabilities) and reads the level with `GetMonitorBrightness`. The probe labels this path `method=Dxva2-high`.

If the capability query or brightness read fails, the module queries only the [VCP luminance control, code 0x10](https://learn.microsoft.com/en-us/windows/win32/api/lowlevelmonitorconfigurationapi/nf-lowlevelmonitorconfigurationapi-getvcpfeatureandvcpfeaturereply). This path appears as `method=VCP-0x10`. It requires two consecutive matching replies in up to five attempts. The control type must be `MC_SET_PARAMETER`, the maximum must be between 1 and 65,534, and the current value must be between zero and that maximum. A changed hardware range requires a fresh binding.

For repeated adjustments, a confirmed reading less than two seconds old can serve as the starting value. The module uses the same method for a write, its readback and any restoration. It checks the actual value even after a reported I/O error because the monitor may have accepted the command. Direct VCP writes start after a 65 ms delay on the worker thread. Each absolute target gets at most three write attempts, with a binding check before each attempt and up to three reads to verify the result.

If an operation still fails, the module drops queued changes for that display. It schedules read-only retries after successive delays of 0.4, 0.8, 1.6 and 3.2 seconds. A successful read restores control without reconnecting the streaming session.

## Build and run the probe

Use an x64 Developer PowerShell in an interactive Windows desktop session. Run these commands from this directory with `QTDIR` pointing to your MSVC build of Qt.

```powershell
cmake -S . -B build -G Ninja "-DCMAKE_PREFIX_PATH=$env:QTDIR"
cmake --build build
ctest --test-dir build --output-on-failure
.\build\wd_brightness_probe.exe read-all
```

CTest checks range calculations, cached readings and cancellation of stale notifications without touching monitor hardware. The hardware probe requires Windows.

**Start with `read-all`.** It only reads the connected displays. For each monitor, check its GDI name, Qt name, access method, native range, current value and percentage. Use the exact GDI name from the current inventory for any command that writes brightness.

### Optional hardware checks

The commands below change one physical monitor. Replace `<GDI>` with the selected GDI name. Keep the display connected until verification finishes. A driver failure, unplugged cable or interrupted process can prevent restoration.

| Command | Effect and success criteria |
| --- | --- |
| `wd_brightness_probe.exe roundtrip <GDI>` | Moves one native unit up, or down at maximum brightness. Verifies the change, restores the original level on the same display and reads it back. Check for exit code 0 and `verified=1 restored=1`. |
| `wd_brightness_probe.exe repeat <GDI>` | Requires a verified 0–100 hardware range. Alternates between the current level and its neighbor for 12 writes, checking each one. On failure it attempts to restore the starting value. A successful run reports `verifiedSteps=12 restored=1`. |
| `wd_brightness_probe.exe set <GDI> <new-percent> <expected-percent>` | Sets and verifies the requested level. Both percentages must be integers from 0 to 100. If the initial read fails or differs from the expected percentage, the command leaves the display unchanged. A successful change stays in effect. |

For an error, inspect the output and the process exit code.

| Exit code | Meaning |
| --- | --- |
| 0 | All requested operations passed. |
| 1 | At least one operation or verification failed, or the Qt binding was ambiguous. |
| 2 | Invalid arguments. |
| 3 | No desktop monitors were found or enumeration failed. |
| 4 | The requested GDI name did not select exactly one output. |
| 5 | The initial percentage for `set` could not be confirmed. |
| 6 | `repeat` could not verify a native 0–100 range. |

## Hardware results

On a Windows PC with an RTX 4090, the high-level interface worked on an LG 27GN7. Two LG UltraGear displays required direct VCP 0x10 access. Writing immediately after a read on those panels produced error `0xC0262582`, which prompted the 65 ms delay and bounded retries.

All three LG monitors confirmed a one-unit change and restoration of their original brightness. The left LG also confirmed all 12 steps in the repeat test and returned from 62% to 61%. These results apply to the tested monitors and connections.
