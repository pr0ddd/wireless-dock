<p align="center">
  <img src="docs/wireless-dock.svg" width="100%" alt="Wireless Dock — extend your Mac to your PC’s displays">
</p>
<p align="center">
  <a href="#setup"><strong>Setup</strong></a> &nbsp; · &nbsp;
  <a href="#building-from-source">Build</a> &nbsp; · &nbsp;
  <a href="#performance">Performance</a> &nbsp; · &nbsp;
  <a href="docs/mac-releases.md">Mac releases</a> &nbsp; · &nbsp;
  <a href="LICENSE">GPL v3</a>
</p>

**Wireless Dock** turns monitors attached to a Windows PC into independent
macOS desktops over your local network. Keep the laptop display for your own
workspace, drag a window onto a larger screen, and adjust each monitor from the
Mac menu bar. After pairing, the Windows client runs in the tray.
On each output choose either a streamed Mac desktop or the native Windows
desktop. The editor follows the displays Windows detects.

![Display settings on the Mac with a pending change](windows-client/ui/screenshots/remoteEditor.png)

| Mac host | Local network | Windows agent |
| --- | --- | --- |
| ScreenCaptureKit and VideoToolbox | Paired TLS connections | D3D11VA and DXGI |
| Virtual desktops and per-display encoding | Independent video streams | Hardware decoding and rotation |

## Workspaces

1. Choose **Display Settings…** on the Mac and select a monitor on the map.
   Set **Source** to **Windows** to leave that physical display with the PC.
   Its resolution and orientation follow Windows. The stream settings for the
   Mac return when you switch back. **Release** removes the virtual display.
   **Suspend** retains it without capturing it. Windows on a suspended Mac
   desktop stay there and applications can still open windows on that desktop.
2. Use **Source presets** to change several assignments. **Hybrid** gives
   the first enabled side display to Windows. **Gaming** gives Windows the
   center. **All Windows** works without a video channel. Keep the laptop
   open if you need to return to macOS with no Mac stream.
3. **Save…** stores a named workspace on this Mac with the physical display
   inventory, video, layout and audio settings. Assign Control + Option + a
   digit for immediate recall. **Workspaces** in the Mac menu applies a saved
   layout immediately. In the editor, select a layout and click **Apply**.
   A source change reconnects the media session. **Connect** starts it.
4. For a trusted PC, enable **Paired Mac → Allow Windows control** once in
   the Windows tray. Enable **Control from Mac** for the selected Windows
   display. Grant the Mac host **Accessibility** for exclusive pointer
   control. This is required to cross from the built-in display.
   Move across the edge or use **Focus Windows** and click a Windows
   window to type there. The Mac displays a focus indicator. Return through
   the edge, press Control + Option + Esc or double-tap Esc. The PC can
   release control locally with Ctrl + Alt + F12. Hybrid mode keeps input
   from the PC to the Mac switched off.

![Workspace editor](docs/workspace.png)

### Keyboard, clipboard and files

**Mac input** controls modifier mapping, scrolling and the optional
Control + Option + W shortcut for switching the source under the pointer.
When controlling Windows, Command acts as Win, Option as Alt and Control
as Ctrl by default. Existing custom mappings take precedence.

| Mac keys | Windows action |
|---|---|
| Option + Tab | Switch applications |
| Command + Shift + ← or → | Move the active window to the next monitor |
| Control + C or V | Copy or paste |

Use the first two shortcuts to bring a window out from behind a stream.
Typing stays limited to the selected Windows display. System shortcuts
and elevated windows can intercept input.

Enable **Allow clipboard and files** for this pairing in the Windows tray.
The Mac has separate switches for clipboard sync and file drops.

- Copy text or an image after connecting. On entry into Windows the Mac
  sends its changed clipboard. When you return to the Mac the PC sends a
  clipboard changed during Windows control. Paste with Control + V on Windows
  or Command + V on macOS. The arrows in **Mac input** also send the
  current clipboard on demand.
  Plain text and PNG are supported up to 32 MiB, images up to 24 megapixels.
  Copying files uses the drop target instead. Clipboard contents may be
  private. Disable sync before copying sensitive information.
- Drag one or more local files toward the top of a desktop. Release them
  over **Drop files to Windows** or **Drop files to Mac**. Transfers copy the
  originals into **Downloads/Wireless Dock**. Name collisions receive a
  numeric suffix. Transfers stop on disconnect. Directories, hidden files,
  links and direct drops onto arbitrary remote folders are unsupported.

## Control the desk from the Mac

Click the Wireless Dock icon in the Mac menu bar to see the backlight levels.
Choose **Display Settings…** to edit the layout and streams. Right-click the
icon or click **…** in the panel for the full menu. The Windows
agent stays in the tray. Its settings connection remains available when the
displays are disconnected. **Connect** starts streaming.

- **All displays** edits active Mac streams together. Select **Presets →
  120 FPS · 60 Mbps** for three equal streams at 180 Mbps total, then click
  **Apply**. Selecting a frame rate alone leaves the bitrates unchanged. Use
  **Custom…** for any integer from 24 to 240 FPS or 5 to 200 Mbps.
- **Per display** shows the settings side by side. **Mixed** in the shared
  controls means the individual values differ. Switching views preserves edits.
  Three-display layouts also have presets in left, center, right order. A bitrate
  preset only sets bitrates. The experimental 144 / 240 / 144 FPS preset also
  selects HEVC.
- **Chroma** controls color resolution. Select 4:4:4 for fine colored text with
  HEVC or Automatic. **Scaling** controls the Mac backing resolution. HiDPI 2×
  renders 1920 × 1080 at 3840 × 2160 before downsampling to the stream size.
  Use **Live** on each display to check the running host format. **Statistics**
  shows measured rates and the client decoder. Idle desktops can produce very
  few frames.
- **Apply** saves the active profile after the PC accepts it. **Discard** restores
  the saved values. Bitrate-only updates take effect in the running session.
  Other changes can restart streaming. Changing HiDPI can move windows.
- **Settings** contains codec, audio output, volume, and appearance.

<details>
<summary>Preview per-display controls</summary>

![Individual stream controls](windows-client/ui/screenshots/remoteIndividual.png)

</details>

### Arrangement

Select a display on the map to adjust its resolution and clockwise rotation.
Drag its edges together with a neighbor, or use arrow keys and Shift for
ten-point steps. **Advanced** exposes exact coordinates and physical display
binding. **Reset layout** resets geometry and rotation. **Auto map** clears
manual bindings while keeping geometry. Automatic mapping follows Windows
desktop coordinates, sorted left to right and then top to bottom. A duplicate
assignment blocks **Apply**. The Windows agent remembers each layout and uses
unique monitor serial numbers when available. Check the mapping after changing
cables on identical monitors that report the same serial.

The tested layout has two 1920 × 1080 displays, a portrait 1080 × 1920 display
on the right and a MacBook centered below. For a physical panel turned
counterclockwise while Windows is in landscape, use 90° in Wireless Dock.
The Windows display orientation stays unchanged.

**Move Pointer Across MacBook Edges** enables direct horizontal movement
between the MacBook and both side displays. Return from the left display near
its lower-right corner, or from the right display below the center panel.
The outermost 12 points are reserved for system actions. The MacBook is
primary with the lid open. In a powered lid-close test on an M4 Pro, the
center display became primary until the lid reopened. The host leaves power
settings unchanged. See [Apple's external display guidance](https://support.apple.com/en-us/102501).

### Brightness

Click the menu bar icon to adjust any connected monitor in one panel.
Each slider sends one hardware command when released. The percentage turns
back to the normal label color after the monitor responds. A dash means
the current output has no confirmed brightness value. Check DDC/CI in the
monitor's on-screen menu. The editor's **Brightness** slider uses the same
hardware control. Changes survive **Discard** and require no Accessibility access.

On macOS 26.3 or later, open **Control Center → Edit Controls**, search for
**Wireless Dock**, and add **Monitor Brightness**. This control opens the
same panel. The built-in macOS Display sliders can remain disabled for
virtual displays. Only Wireless Dock communicates with the physical monitors.

**Brightness Keys Follow Focus** uses the display containing most of the
focused window. macOS handles the keys when focus is on the laptop, no window
has focus, or the target lacks support. Each key step is about 6%. On keyboards
configured for function keys, hold Fn. Grant Accessibility to the Mac host for
this feature. Keep **View only** enabled to avoid remote input from the PC.

## Setup

1. Install the signed **Wireless Dock Host.app** on macOS. Right-click the
   Wireless Dock menu bar icon and choose
   **Screen Recording…** in the menu bar and approve the system request.
   Relaunch if prompted. See [Mac setup](BUILD_MACOS.md).
2. On Windows, extract the complete ZIP and run **WirelessDockClient.exe**
   without arguments for initial pairing. In **Settings**, leave the host blank
   for discovery or enter the Mac's IPv4 address or hostname. Arrange displays,
   select a preset such as 90 FPS, then apply and connect.
3. Enter the PC's PIN on the Mac. Subsequent sessions use the paired identity.
   The host menu can forget all clients. Use the Windows editor to forget a Mac,
   switch hosts, manage profiles or edit shortcuts.
4. For everyday use, start the paired agent with
   `WirelessDockClient.exe --tray`. The [Windows login shortcut](BUILD_WINDOWS.md)
   starts the agent at sign-in without starting a stream. Use the Mac to connect.

| Windows shortcut | Action |
| --- | --- |
| Ctrl + Alt + F12 | Hide or restore the streams and release or resume input |
| Ctrl + Alt + F11 | Connect or disconnect |
| Ctrl + Alt + F10 | Toggle statistics |
| Ctrl + Alt + F9 | Open display settings |

In **View only**, the streams stay above the Windows taskbar even when
started remotely. Press **Ctrl + Alt + F12** on the PC to return to Windows
without ending the session.

The optional **Ask when Mac appears** prompt belongs to the standalone Windows
editor. It checks Ethernet and Wi-Fi every four seconds, verifies the paired
certificate on connection, and waits for 20 seconds of absence before offering
again after a decline. There is no SSID filter. The tray agent skips the prompt.
Brief interruptions can recover within the grace period (15 seconds by
default). Manual disconnect stops reconnection.

## Building from source

This checkout carries the changes to Sunshine, Moonlight Qt and Moonlight
Common C as small Git bundles. Restore and verify them in a fresh checkout.

```sh
python3 scripts/forks.py restore
python3 scripts/forks.py verify
```

**macOS** · Install the Apple toolchain and Homebrew dependencies from the
[Mac build guide](BUILD_MACOS.md). Run `scripts/build-macos.sh` for local
development. See [signed releases](docs/mac-releases.md) for distribution.

**Windows** · Open an x64 Visual Studio developer shell with Qt 6.8 and Ninja.
Follow the [Windows build guide](BUILD_WINDOWS.md) to prepare the Moonlight SDK
and package the tray agent.

## Performance

### Reading Statistics

Follow a frame through **capture → encode → sent → receive → render**.
**Sent** counts frames accepted by the Mac's transport. Each computer samples
its own clock, so compare several intervals. A static desktop may send few frames.

**Drops** shows separate Mac and PC totals for the current stream.
The number in parentheses is the change since the preceding report. Only
stages with a nonzero total appear.

| Counter | Where a frame was skipped |
| --- | --- |
| Mac · pre-encode / VideoToolbox | A newer capture replaced a pending frame, or the encoder dropped it |
| Mac · handoff / send queue | Encoded frames accumulated before delivery to the network thread or in the outgoing queue |
| Mac or PC · keyframe wait | A dependent frame arrived before the next usable keyframe |
| PC · decode queue / recovery | The queue discarded frames, or the decoder had to recover |
| PC · replaced | A newer decoded frame replaced one waiting for presentation |

A growing send queue can indicate congestion. It does not measure packet loss.
Check the negotiated Ethernet speed on both ends and compare link events with
session timeouts before changing the bitrate. A large keyframe can briefly
exceed the send budget even on a gigabit link. The
[drop analysis](benchmarks/drop-analysis.md) shows how to distinguish
these bursts from capture replacement and presentation delays.

### Measurements

A 90-second moving desktop test on an M4 Pro and RTX 4090 used two landscape
Full HD panels and a portrait panel. The center used HEVC 4:4:4 and the sides
used 4:2:0. Each row represents a different interval of the run.

| Target Mbps, left / center / right | Measured total | Rendered FPS, left / center / right |
| --- | ---: | --- |
| 45 / 90 / 45 | 179.6 Mbps | 120.4 / 119.1 / 120.4 |
| 60 / 120 / 60 | 239.8 Mbps | 120.2 / 119.9 / 120.3 |
| 75 / 150 / 75 | 299.7 Mbps | 120.6 / 120.2 / 120.6 |

[Test conditions](benchmarks/README.md) · [Raw samples](benchmarks/rate-study.csv) · [Text quality](benchmarks/text/README.md)

## Prototype limits

Use matching Wireless Dock builds on a trusted LAN. Keep WD01 ports private.
The forks have independent identities and settings from regular Sunshine and
Moonlight. BetterDisplay is optional.

The WD01 protocol uses a one-byte track index. The editor and protocol tests
cover up to 256 tracks. The physical test setup had three external displays.
Available encoders, display resources and bandwidth determine practical capacity.

Target frame rates are requests. See [benchmarks](benchmarks/README.md) and
[text tests](benchmarks/text/README.md) for what has been measured. The tested
M4 Pro lacks a hardware AV1 encoder. Sustained frame rates, input-to-photon
latency, lid-closed battery operation, physical speaker output and exact color
matching remain unverified. HDR and adaptive bitrate are outside this prototype.

[Mac build](BUILD_MACOS.md) · [Windows build](BUILD_WINDOWS.md) ·
[Architecture](ARCHITECTURE.md) ·
[Roadmap](ROADMAP.md) · [GPL v3](LICENSE)
