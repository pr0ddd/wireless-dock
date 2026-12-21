# Wireless Dock display editor

The Qt Quick editor is shared by the Mac menu bar host and the standalone
Windows pairing tool. In normal use the Windows agent runs with `--tray`.
It creates a tray menu without a settings window. See the [user guide](../../README.md)
for daily controls and [test results](../../benchmarks/README.md) for measured rates.

## Editing

**All displays** changes a single property on each enabled external display.
**Per display** shows one row per Windows output. The selected tile in
Arrangement never changes the scope of a stream
setting. Choosing a common FPS or bitrate does not alter the other property.
Presets are explicit actions. The menu in the shared view sets a pair of values,
and the individual view offers asymmetric presets on three-display layouts.

**Chroma** and **Scaling** are separate. The Mac host publishes each running
stream's format by role on startup and clears it on teardown. This drives
the **Live** labels independently of pending changes. The statistics tab shows
the Windows decoder and measured performance.

The map edits geometry. Hardware binding is under **Advanced**. Windows screens
are sorted by horizontal position, then vertical position. An auto-mapped role stays on its
own output if another role is reassigned manually. Duplicate mappings fail
validation. Select **Auto map** to clear manual bindings, or finish assigning
each role before applying. **Reset layout** restores geometry while retaining
the chosen outputs. Selecting 90° or 270° swaps the dimensions relative to
landscape and maintains neighboring edge attachment.

## Integration

Use C++17 and Qt 6.5 or later with Widgets, Quick, QML, Quick Controls 2 and
Multimedia. Construct a QApplication and create wd::ui::Panel on the GUI thread.
Deploy Qt Quick Controls Basic with the QML resources. The Windows packaging
script passes this directory to windeployqt.

- `draft()`, `dirty()` and `draftValidation()` describe pending edits.
  `settings()` and `validation()` describe the last applied profile.
- `setRates(target, fps, mbps)` accepts -1 for all enabled external displays
  or a single index in the current monitor list. Zero keeps that field unchanged. The method
  converts Mbps to bits per second and updates the draft once.
  `setFormat(target, key, value)` accepts only yuv444 and hidpi.
- `apply()` saves a local profile or submits a remote draft. Remote submission
  completes only after the agent acknowledges it. `discard()` restores the
  previous state and requests a fresh snapshot. The PC validates the media
  fields and preserves local keyboard, pairing, network and input preferences.
- `setMacSize(width, height)` updates the local laptop tile in points. Zero
  dimensions represent a closed lid. The laptop has no streaming controls.
- `setBrightness(role, percent)` supplies DDC/CI readback for the current
  connection. Negative values hide the slider. `brightnessRequested` requests
  a write immediately, outside of the draft. Disconnecting clears readback.

## Test

Run in this directory with the path to your Qt installation.

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH=/opt/homebrew
cmake --build build
ctest --test-dir build --output-on-failure
```

The tests use temporary preferences and the offscreen Qt platform. Set
`WD_UI_SCREENSHOTS=1` for screenshots. The multidisplay test skips if the
platform plugin lacks support for three virtual test screens. The tests cover
group edits, individual values, presets, cancellation, layout, rotation,
binding conflicts, simulated brightness and live format updates, local
profile migration, inventory changes from one to four displays, data round
trips for up to 256 outputs and the remote acknowledgment path. These screenshots use
test devices and synthetic format events. They do not measure throughput.

[All displays](screenshots/remoteEditor.png) · [Per display](screenshots/remoteIndividual.png) ·
[Four displays](screenshots/remoteFour.png) ·
[Light mode](screenshots/threeLight.png)

The initial design study used Moonlight Qt at 55b2e2e8, including app/main.cpp,
app/gui and app/streaming/streamingpreferences.cpp. Dock profiles are independent
of Moonlight preferences. [GPL v3](../../LICENSE).
