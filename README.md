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

![Display settings on the Mac with a pending change](windows-client/ui/screenshots/remoteEditor.png)

| Mac host | Local network | Windows agent |
| --- | --- | --- |
| ScreenCaptureKit and VideoToolbox | Paired TLS connections | D3D11VA and DXGI |
| Virtual desktops and per-display encoding | Independent video streams | Hardware decoding and rotation |

## Control the desk from the Mac

Open the menu bar display icon and select **Display Settings…**. The Windows
agent stays in the tray. Its settings connection remains available when the
displays are disconnected. **Connect** starts streaming.

- **All displays** edits enabled external displays together. Select **Presets →
  120 FPS · 60 Mbps** for three equal streams at 180 Mbps total, then click
  **Apply**. Selecting a frame rate alone leaves the bitrates unchanged. Use
  **Custom…** for any integer from 24 to 240 FPS or 5 to 200 Mbps.
- **Per display** shows the settings side by side. **Mixed** in the shared
  controls means the individual values differ. Switching views preserves edits.
  In this view the preset lists follow left, center, right order. A bitrate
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
manual bindings while keeping geometry. For a three-monitor Windows desktop,
automatic mapping follows Windows desktop order from left to right. A duplicate
assignment blocks **Apply**.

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

Select a display and move **Brightness** to adjust its backlight immediately.
The slider appears after DDC/CI readback. The confirmed value is independent
of the profile and survives **Discard**. Enable DDC/CI on the display.

**Brightness Keys Follow Focus** uses the display containing most of the
focused window. macOS handles the keys when focus is on the laptop, no window
has focus, or the target lacks support. Each key step is about 6%. On keyboards
configured for function keys, hold Fn. Grant Accessibility to the Mac host for
this feature. Keep **View only** enabled to avoid remote input from the PC.

## Setup

1. Launch **Wireless Dock Host.app** on macOS. Use a consistent install path.
   Grant Screen & System Audio Recording to that copy in Privacy & Security.
   If necessary, drag it from Finder into the screen recording list and relaunch.
   New ad hoc signatures may require fresh consent. See [Mac setup](BUILD_MACOS.md).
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
| Ctrl + Alt + F12 | Switch input control |
| Ctrl + Alt + F11 | Connect or disconnect |
| Ctrl + Alt + F10 | Toggle statistics |
| Ctrl + Alt + F9 | Open display settings |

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

Target frame rates are requests. See [benchmarks](benchmarks/README.md) and
[text tests](benchmarks/text/README.md) for what has been measured. The tested
M4 Pro lacks a hardware AV1 encoder. Sustained frame rates, input-to-photon
latency, lid-closed battery operation, physical speaker output and exact color
matching remain unverified. HDR, adaptive bitrate, clipboard and file transfer
are outside this prototype.

[Mac build](BUILD_MACOS.md) · [Windows build](BUILD_WINDOWS.md) ·
[Architecture](ARCHITECTURE.md) ·
[Roadmap](ROADMAP.md) · [GPL v3](LICENSE)
