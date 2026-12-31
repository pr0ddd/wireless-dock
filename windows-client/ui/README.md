# Wireless Dock display editor

The Qt Quick editor is shared by the Mac menu bar host and the standalone
Windows pairing tool. In normal use the Windows agent runs with `--tray`.
It creates a tray menu without a settings window. See the [user guide](../../README.md)
for daily controls and [benchmarks](../../benchmarks/README.md) for measured rates.

## Editing displays

Select a tile in **Arrangement** or choose a display at the top of the
inspector. It follows the selected role across inventory changes. Stream
controls only appear for an enabled Mac stream. Each frame rate, bitrate,
color or scaling edit targets that display. The footer lists the edited
displays. Use **Apply** to commit the draft or **Discard** to revert it.
Brightness is a live DDC/CI command and does not change the draft.

**All streams…** explicitly edits enabled Mac streams together. **Mixed**
means their current values differ. **Match** copies the selected stream’s
four picture settings. It leaves the source, layout and rotation intact.
**Stream presets** can set a rate pair for every stream. A desk with three
active Mac streams also offers presets in left, center, right order. The
144 / 240 / 144 FPS preset also selects HEVC. A single stream has the
same rate pairs under **Presets…**.

**Color sampling** and **Scaling** are separate. The Mac host publishes each
running stream's format by role. The map shows **Live** labels independently
of pending changes. **Statistics** shows the Windows decoder and measured
performance.

The map edits geometry. Hardware binding is under **Advanced**. Windows
screens are sorted by horizontal position, then vertical position. An
auto-mapped role stays on its own output if another role is reassigned
manually. Duplicate mappings fail validation. Select **Auto map** to clear
manual bindings or finish assigning each role before applying. **Reset
layout** restores geometry while retaining the chosen outputs. Selecting
90° or 270° swaps the dimensions relative to landscape and maintains
neighboring edge attachment.

## Window structure

- `Main.qml` coordinates navigation, the selected role, pending edits and
  connection state. The map and inspector can be used independently of
  vertical scrolling in the other pages.
- `DisplaysPage.qml` lays out `ScreenMap.qml` and `DisplayInspector.qml`.
  `StreamFields.qml` serves both the selected role and the explicit bulk
  editor in `StreamSheet.qml`. `EditorSheets.qml` owns the numeric, profile
  and workspace dialogs.
- `GeneralSettings.qml` contains shared video, audio and appearance settings.
  Saved Mac workspaces can be deleted here. `MacInputSettings.qml` saves
  Mac keyboard, trackpad and sharing preferences immediately, including when
  the PC is offline. `WindowsKeyboard.qml` edits PC shortcuts and remapping.
- `Theme.qml`, `controls/` and `ScrollPane.qml` provide colors, controls and
  keyboard-aware scrolling. All QML files and the singleton declaration
  in `qmldir` are embedded by `wd_ui.qrc`.

## Integration

Use C++17 and Qt 6.5 or later with Widgets, Quick, QML, Quick Controls 2 and
Multimedia. Construct a QApplication and create wd::ui::Panel on the GUI thread.
Deploy Qt Quick Controls Basic with the QML resources. The Windows packaging
script passes this directory to windeployqt.

- `draft()`, `dirty()`, `editedRoles()` and `draftValidation()` describe pending
  edits. `settings()` and `validation()` describe the last applied profile.
- `setRates(target, fps, mbps)` accepts -1 for all enabled Mac streams or a
  single index in the current monitor list. Zero keeps that field unchanged.
  The method converts Mbps to bits per second and updates the draft once.
  `setFormat(target, key, value)` accepts only yuv444 and hidpi.
  `copyStreamSettings(role)` and `setSourcePreset(index)` each produce one
  draft update for a changed group.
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
trips for up to 256 outputs, control preference persistence and the remote
acknowledgment path. These screenshots use test devices and synthetic format
events. They do not measure throughput.

[Inspector](../../docs/media/displays.png) · [Mixed sources](../../docs/media/windows.png) ·
[Three external displays](../../docs/media/studio.png) · [Mac input](../../docs/media/input.png) ·
[Light mode](../../docs/media/light.png)

Build the optional `wd_guide` target with tests enabled, then run it from an
empty output directory. It captures the actual QML panel with a temporary
profile, example displays and simulated readings using the offscreen backend.

The initial design study used Moonlight Qt at 55b2e2e8, including app/main.cpp,
app/gui and app/streaming/streamingpreferences.cpp. Dock profiles are independent
of Moonlight preferences. [GPL v3](../../LICENSE).
