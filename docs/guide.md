# Using Wireless Dock

[Overview](../README.md) · [Watch the 23-second demo](../README.md#demo)

## Setup

Use matching builds on a trusted LAN. The packaged host requires Apple silicon and
macOS 27.2 or later. Use Windows 11 x64 with hardware video decoding and
the [Visual C++ x64 runtime](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist).

1. Install the signed **Wireless Dock Host.app** on macOS. Option-right-click the
   Wireless Dock menu bar icon and choose
   **Screen Recording…** in the menu bar and approve the system request.
   Relaunch if prompted. See [Mac setup](../BUILD_MACOS.md).
2. On Windows, run **WirelessDockSetup** from the [same release](https://github.com/pr0ddd/wireless-dock/releases/latest).
   Choose your [sign-in options](#start-when-you-sign-in), then open **Wireless Dock**
   from the Start menu. For a portable setup, extract the complete ZIP and run
   **WirelessDockClient.exe**. Under **General**, leave the host blank
   for discovery or enter the Mac's IPv4 address or hostname. Arrange displays,
   select a preset such as 90 FPS, then apply and connect.
3. Enter the PC's PIN on the Mac. Subsequent sessions use the paired identity.
   The host menu can forget all clients. Use the Windows editor to forget a Mac,
   switch hosts, manage profiles or edit shortcuts.
4. To switch to background operation immediately after pairing, choose **Quit**
   in the tray and run the **Wireless Dock** shortcut in `shell:startup` if you
   enabled it. Otherwise run `WirelessDockClient.exe --tray` from the client
   directory. Add `--connect` for one automatic connection attempt at launch.

Click the Windows tray icon to see the current connection and the address
of the paired Mac. **Mac available** means settings can be edited without
streaming. **Connected** means a session is active. **Permissions** controls
input and file access for this pairing. **Restart Wireless Dock** relaunches
the agent and requests a connection if the session was active or starting.
**Quit** ends the agent. To pair a different Mac, quit the agent and run
the executable without arguments.

### Start when you sign in

**Windows installer.** Select **Start Wireless Dock in the tray when I sign in**.
Also select **Connect to the paired Mac automatically** to start streaming
when the Mac becomes available during startup. Both options are off by default
on first install. To change them, quit the tray agent and run setup again.
If you used the portable version, select the same options to point your
existing sign-in shortcut at the installed client.

**Portable ZIP.** In the extracted client directory, open PowerShell and run
the included helper. This applies only to the current Windows user.

```powershell
.\windows-login.ps1 -ClientExe .\WirelessDockClient.exe -Connect
```

Use `-Connect:$false` for an idle tray after login. To remove the shortcut,
open `shell:startup` and delete **Wireless Dock**. On the Mac select
**Open at login** in the full menu. The automatic connection needs a
signed-in Windows desktop and the paired host available during startup.

### Update or uninstall

Starting with build 53, open **Updates** in the full Mac menu or Windows tray.
See [update options and verification](updates.md). Build 52 requires a manual
upgrade on each computer.

Quit the Windows client from the tray before running the new setup EXE.
Windows keeps your settings and pairing in your user profile. To remove the
installed app, open **Settings → Apps → Installed apps → Wireless Dock → Uninstall**.
To revoke pairing as well, forget the Mac in the Windows editor and the PC on
the Mac before uninstalling. See the [Mac update guide](mac-releases.md#update-in-place).

### Additional Windows shortcuts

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
   **Connect** starts the session. With both apps updated, you can switch a
   display between Windows and macOS while the other screens keep streaming.
4. For a trusted PC, enable **Permissions → Allow Windows control** once in
   the Windows tray. Enable **Control from Mac** for the selected Windows
   display. Grant the Mac host **Accessibility** for exclusive pointer
   control. This is required to cross from the built-in display.
   Move across the edge or use **Focus Windows** and click a Windows
   window to type there. Return through
   the edge, press Control + Option + Esc or double-tap Esc. The PC can
   release control locally with Ctrl + Alt + F12. Hybrid mode keeps input
   from the PC to the Mac switched off.

![Windows source with the control and focus options](media/windows.png)

### Keyboard, clipboard and files

![Keyboard, scroll and sharing controls](media/input.png)

**Mac input** controls modifier mapping, scrolling and the optional
Control + Option + W shortcut for switching the source under the pointer.
When controlling Windows, Command acts as Win, Option as Alt and Control
as Ctrl by default. The Mac clipboard shortcuts have a separate switch.
Turn it off to use the chosen modifier mapping for every key.

| Mac keys | Windows action |
|---|---|
| Option + Tab | Switch applications |
| Command + Shift + ← or → | Move the active window to the next monitor |
| Command + Shift + Return | Bring the active window to the Windows display under the pointer |
| Command + C, X or V | Copy, cut or paste in Windows |
| Globe/Fn tap or Control + Space | Switch the Windows input language with Win + Space |

To recover a window behind a Mac stream, move to the Windows display
where you want it, select the app with Option + Tab, then press
Command + Shift + Return. The arrow shortcut follows the physical Windows
layout, including displays covered by Mac streams.

**Mac input → Window placement** controls this shortcut and **Open windows
where I click**. The latter follows an app launch or profile selection on
the Windows display controlled from the Mac. It can bring a newly focused
app out from behind a stream. It also handles a profile picker opening an
app on another Windows display. Keep the pointer on the intended display
while the app starts. The check lasts up to three seconds after a click.
Older Windows agents keep their original keyboard mapping.

Typing stays limited to the selected Windows display. System shortcuts
and elevated windows can intercept input. Choose either language shortcut,
both or neither. macOS can reserve Globe before the app receives it.

Choose a scrolling mode, sensitivity and acceleration in **Mac input**.
**Precision Touchpad** sends two-finger gestures on supported Windows 11
systems. **Smooth wheel** accumulates fractional motion and serves as the
fallback on older systems. **Wheel steps** helps programs that ignore
partial wheel increments. A physical wheel keeps its normal increments.

Enable **Allow clipboard and files** for this pairing in the Windows tray.
The Mac has separate switches for clipboard sync and file drops.

- Copy text or an image after connecting. On entry into Windows the Mac
  sends its changed clipboard. When you return to the Mac the PC sends a
  clipboard changed during Windows control. Use Command + V on either desktop with the default settings. The arrows in **Mac input** also send the
  current clipboard on demand.
  Plain text and PNG are supported up to 32 MiB, images up to 24 megapixels.
  Copying files uses the drop target instead. Clipboard contents may be
  private. Disable sync before copying sensitive information.
- Drag one or more local files to the **top center** of the current desktop.
  Pause for about a quarter second just below the menu bar, then release them
  over **To Windows** or **To Mac**. Transfers copy the
  originals into **Downloads/Wireless Dock**. Name collisions receive a
  numeric suffix. Transfers stop on disconnect. Directories, hidden files,
  links and direct drops onto arbitrary remote folders are unsupported.

## Control the desk from the Mac

Click the Wireless Dock icon in the Mac menu bar to connect. Once connected,
click the same icon to adjust brightness or choose **Disconnect**.
Right-click or Control-click for **Display Settings…**.
Option-right-click or choose **…** in the brightness panel to
open the full menu, including **Workspaces** and **Quit**. The Windows agent
stays in the tray and keeps the settings connection available while the
displays are disconnected.

When the paired Windows agent is running but Windows is locked, clicking
Connect queues the request until unlock. Click Cancel to withdraw it.
If the PC has restarted and its agent is still offline, a Mac with one
paired PC can wait up to five minutes for it. Click the menu bar icon once
or choose **Connect**, then sign in to Windows. Click again to cancel.
The host drops the request if pairing changes or it quits. The Windows
sign-in screen remains local to the PC.
While presenting, the agent requests that Windows keep the displays awake.
This does not change the power plan or prevent manual lock and sleep.
See [Windows desktop lifecycle](windows-desktop.md).

- Select a display on the map. Frame rate, bitrate, color sampling and
  scaling apply to that Mac stream. The brightness slider is immediate.
  **Custom…** accepts integer rates of 24–240 FPS and 5–200 Mbps.
- A Windows source has no video stream. The physical refresh rate is shown
  under the display name. Choose a new rate in **Windows Settings → System
  → Display → Advanced display**. A saved Mac FPS setting takes effect
  when the source switches back to macOS.
- **All streams…** explicitly edits enabled Mac streams together. Use
  **Match** to copy stream settings or choose **Stream presets**.
  The Windows displays retain their own settings.
- **Color sampling** controls color resolution. Select 4:4:4 for fine colored text with
  HEVC or Automatic. **Scaling** controls the Mac backing resolution. HiDPI 2×
  renders 1920 × 1080 at 3840 × 2160 before downsampling to the stream size.
  Use **Live** on each display to check the running host format. **Statistics**
  shows measured rates and the client decoder. Idle desktops can produce very
  few frames.
- **Apply** saves the active profile after the PC accepts it. **Discard** restores
  the saved values. Volume, PC audio output and bitrate changes keep video
  running. A new resolution, frame rate or chroma setting replaces the affected
  video stream. Changing the session codec affects every Mac stream.
  Resizing a virtual display or changing HiDPI can move windows.
- **Unavailable** identifies an output that could not start. Check its
  settings, then choose **Retry** to attempt it again without disconnecting
  the other screens. The saved profile keeps the requested settings.
- **General → Audio** controls a single system audio stream. Select a PC
  playback device or **System default**. A disconnected HDMI device can
  return without a video restart.

<details>
<summary>Preview per-display controls</summary>

![Video options for one Mac stream](media/displays.png)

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

**Mac input → Use MacBook side edges** enables direct horizontal movement
from the MacBook to a side display. A shared edge always leads to the
neighbor shown in the layout. For example, move right from the left Windows
display to reach the center display, then down to reach the MacBook. An
unshared part of the return edge can lead straight back to the laptop.
The MacBook is
primary with the lid open. In a powered lid-close test on an M4 Pro, the
center display became primary until the lid reopened. The host leaves power
settings unchanged. See [Apple's external display guidance](https://support.apple.com/en-us/102501).

### Brightness

While connected, click the menu bar icon to adjust the monitors in one panel.
The percentage follows the slider. During a drag, the first change goes out
immediately. Later changes are grouped at roughly 150 ms intervals for that
monitor. Release sends the final value if needed. If the hardware never
confirms the change, the control returns to the last known reading. **Unavailable** means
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
[drop analysis](../benchmarks/drop-analysis.md) shows how to distinguish
these bursts from capture replacement and presentation delays.

### Measurements

An earlier 90-second moving desktop test on an M4 Pro and RTX 4090 used two landscape
Full HD panels and a portrait panel. The center used HEVC 4:4:4 and the sides
used 4:2:0. Each row represents a different interval of the run.

| Target Mbps, left / center / right | Measured total | Rendered FPS, left / center / right |
| --- | ---: | --- |
| 45 / 90 / 45 | 179.6 Mbps | 120.4 / 119.1 / 120.4 |
| 60 / 120 / 60 | 239.8 Mbps | 120.2 / 119.9 / 120.3 |
| 75 / 150 / 75 | 299.7 Mbps | 120.6 / 120.2 / 120.6 |

[Test conditions](../benchmarks/README.md) · [Raw samples](../benchmarks/rate-study.csv) · [Text quality](../benchmarks/text/README.md)

## What to expect

Use matching Wireless Dock builds on a trusted LAN. Keep WD01 ports private.
The forks have independent identities and settings from regular Sunshine and
Moonlight. BetterDisplay is optional.

The WD01 protocol uses a one-byte track index. The editor and protocol tests
cover up to 256 tracks. The physical test setup had three external displays.
Available encoders, display resources and bandwidth determine practical capacity.

Target frame rates are requests. See [benchmarks](../benchmarks/README.md) and
[text tests](../benchmarks/text/README.md) for what has been measured. The tested
M4 Pro lacks a hardware AV1 encoder. Sustained frame rates, input-to-photon
latency, lid-closed battery operation, physical speaker output and exact color
matching remain unverified. HDR and adaptive bitrate are outside this prototype.

[Mac build](../BUILD_MACOS.md) · [Windows build](../BUILD_WINDOWS.md) ·
[Architecture](../ARCHITECTURE.md) ·
[Roadmap](../ROADMAP.md) · [GPL v3](../LICENSE)
