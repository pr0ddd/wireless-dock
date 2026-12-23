# Wireless Dock architecture

Wireless Dock runs one host process on macOS and one client process on Windows.
A single pairing covers the whole desk. Each output assigned to macOS gets an
independent macOS display, capture stream, encoder, video connection, decoder
and presentation window. The displays share one input handler and one audio
stream. A separate settings connection lets the Mac control the PC while
streaming is stopped.

The build targets are `WirelessDockHost` and `WirelessDockClient`. They use
code from the local forks and keep their settings separate from installed
Sunshine and Moonlight applications. See the [build instructions](README.md#building-from-source)
and the [upstream Sunshine build check](docs/upstream-sunshine.md).

## Why each display has its own pipeline

The upstream review identified three places where streams would share state.

- [Sunshine](https://github.com/SunshineStream/Sunshine), formerly under
  [LizardByte](https://github.com/LizardByte/Sunshine), handles certificates,
  PIN pairing and `map_id_sess` in `src/nvhttp.cpp`. The RTSP server in
  `src/rtsp.cpp` tracks `launch_event` and active sessions. `SETUP` and
  `ANNOUNCE` negotiate channels and a video format. In `src/stream.cpp`,
  `session_t` uses a shared `broadcast_ctx_t`, UDP/RTP with forward error
  correction (FEC), and ENet control. `src/video.cpp` selects a display and
  creates an encoder session. The capture groups in `src/video_capture_groups.h`
  are keyed by encoder pointer and share display switching. Reusing the same
  encoder backend therefore gives no independent display selection. The Mac
  implementation lives in `src/platform/macos/{display.mm,sc_capture.mm,vt_encoder.mm}`.
- [Moonlight Qt](https://github.com/moonlight-stream/moonlight-qt) creates the
  SDL streaming window in `app/streaming/session.cpp`. Its
  `s_ActiveSessionSemaphore(1)` serializes sessions and `s_ActiveSession`
  routes callbacks to one session. Issues [#1904](https://github.com/moonlight-stream/moonlight-qt/issues/1904),
  [#2082](https://github.com/moonlight-stream/moonlight-qt/issues/2082) and
  [#1050](https://github.com/moonlight-stream/moonlight-qt/issues/1050) cover
  multiple windows, dragging and focus.
- [moonlight-common-c](https://github.com/moonlight-stream/moonlight-common-c)
  keeps `stage`, `StreamConfig`, `RemoteAddr`, ports, `VideoCallbacks` and
  `AudioCallbacks` at process scope in `src/Connection.c`. `ControlStream.c`
  has static ENet peer, thread and queue state. `VideoStream.c` and
  `VideoDepacketizer.c` share frame reception and assembly state. Concurrent
  calls to `LiStartConnection` would interfere. Pairing already has a separate
  `PAIRING_CONTEXT` in `Pairing.c`.

[Sunshine-multi](https://github.com/BYXY01/Sunshine-multi) at `94ea636`
groups captured windows by `session_key` and `appid`, with an optional RTSP
port per group. See its `docs/session_groups.md` and `src/session_group.cpp`.
Wireless Dock needs independent **displays** inside a single authorized session.
The initial review also searched open issue and pull request titles in the
three upstream projects for “multi-monitor”, “multi-display” and “multiple
monitors”. That limited search found no complete Mac-to-Windows implementation.

| Approach | Main trade-off |
| --- | --- |
| Extend RTSP/SDP and RTP to multiple video tracks | Retains UDP/FEC but requires changes to global queues, timers, statistics and callbacks throughout the stack. |
| **Use one session manager with independent pipelines** | Gives each track its own VideoToolbox and FFmpeg contexts while keeping audio, input and pairing shared. Requires a Dock-aware client and host. |
| Isolate single-stream components in worker processes | Reuses existing components but adds interprocess communication, focus coordination and the risk of duplicate input. This remains a fallback. |

## Connections and session lifecycle

The chosen design uses the Gen 7 Sunshine/Moonlight pairing exchange inside
a Dock-specific protocol called **WD01**. Stock Moonlight cannot open a WD01
stream. The transport is in [shared/transport.cpp](shared/transport.cpp).
The wire header and record checks are in the common-c fork under
`src/DockWire.h` and `src/DockWire.c`.

1. **Find the host.** The Mac listens on port 49829 by default. Windows can
   use a configured address or broadcast `WD01?` over IPv4 on Ethernet or
   Wi-Fi. The Mac replies with `WD01!` and its certificate fingerprint.
   Discovery supplies an address hint. Authorization happens over TLS. The
   Dock uses no cloud relay or automatic router port forwarding.
2. **Pair or resume.** Both peers present certificates over TLS 1.3 or later.
   New certificates remain provisional during explicit PIN pairing. The
   client uses common-c's `LiNextPairingStep` and the host uses the Sunshine
   adapter in `src/dock/pairing/server.cpp`. Screen, audio and input access
   stay closed until pairing succeeds. Later connections check the stored
   certificate fingerprints. The [pairing module](shared/pairing/README.md)
   stores private identities in the macOS Keychain or under Windows DPAPI.
3. **Negotiate.** The client sends `WD_START` with the enabled tracks. The
   host checks the layout, screen recording permission and hardware encoder
   support. `WD_READY` returns the negotiated configuration and a fresh
   16-byte session token.
4. **Bind the video tracks.** Each video connection sends `WD_BIND` with
   its track index and the session token. The host checks that the peer
   certificate matches the control connection and that the track is still
   free. Once every video track has bound, the host clears the token and starts
   capture. `WD_PLAY` signals successful startup.
5. **Stream and stop.** Each video track has its own TCP/TLS connection
   with `TCP_NODELAY`. Input, statistics and stereo 48 kHz, 16-bit PCM share
   the session control connection. The center capture requests audio when
   available. Otherwise the first streaming capture supplies audio.
   On teardown the host releases input and stops capture before releasing
   the displays. A recoverable interruption can retain displays for the
   paired client during a configurable grace period of 0–120 seconds.

Each WD01 record has a 24-byte big-endian header. The one-byte track field
can address indices 0–255. The number of simultaneous streams a machine
can sustain depends on its hardware and workload. One video record carries
one access unit of up to 8 MiB. JSON
records for startup, negotiation, statistics and settings allow up to 1 MiB.

Separate TCP connections isolate video backlogs. Retransmission can still
delay later frames on the same connection, especially on Wi-Fi. Each track
checks the pending plain and encrypted bytes before sending a frame. A
single HEVC keyframe can leave more than the soft budget of about 29 ms
at the target bitrate. The host can still send up to two frames during
the next 1.5 frame intervals (at most 16 ms), without adding a timer to
normal delivery. A backlog of at least 1 MiB or three soft budgets,
whichever is larger, normally bypasses that grace period. One large
keyframe sent from below the soft limit can leave a larger residual.
While that residual is shrinking, the same time and frame limits apply
to deltas no larger than the soft budget. The exception requires the
pending bytes plus the delta payload to fit within 2 MiB.
Persistent pressure drops
frames and triggers one pending request for a new keyframe after the queue
drains. Each track can request a refresh at most once per 120 ms.
See the [send queue experiment](benchmarks/drop-analysis.md).

## Mixed workspaces

The physical inventory is stable across source changes. The host derives a
separate [virtual layout](shared/workspace.hpp) from the requested sources.
Native Windows entries keep their track indices for brightness and input.
They have no video socket, encoder, decoder or covering window. Parked
displays remain in the virtual layout for WindowServer to reuse. If releasing
the center disconnects the Mac layout, the remaining surfaces are re-anchored
in a connected row. The logical map still drives edge transitions. The
client verifies explicit workspace support and matching role and source
fields before enabling interaction. Use matching host and client builds.

### Pointer handoff

The [host](mac-host/workspace.mm) tracks one logical position and the entry
display. The laptop shortcut maps relative height between side edges. It
preserves the way back to the laptop even if a streamed desktop normally
shares that edge. Adjacent displays retain the distance travelled past
their shared edge.

Each handoff uses a new turn number. While waiting for Windows to confirm
entry, the host integrates motion and withholds clicks and keys. A late
acknowledgment cannot complete a different turn. An [AppKit control
panel](mac-host/focus_panel.mm) takes both main and key focus before
activation, leaving preferences in the background. The Mac hides the
local pointer and detaches it from the trackpad. The control panel stays
on the originating display. For entry from the laptop, no capture stream
changes. For a streamed origin, the capture worker waits for ScreenCaptureKit
to confirm cursor exclusion on that stream before the handoff. A failed
update releases control locally.

A single tagged local motion over the control panel clears Dock hover.
The host filters this event out of the outbound motion path. See
[the implementation comparison and test plan](docs/cursor-handoff.md).
With Accessibility enabled the
[motion filter](mac-host/pointer_capture.hpp) consumes motion and drag
events during Windows control. Without the filter the panel forwards
relative events directly. Both paths retain fractional motion. Only
one path feeds the pointer during a turn. On return, the host restores
the pointer at the landing point before showing it.

The Windows [receiver](windows-client/workspace_receiver.hpp) checks the
paired grant, live session, target and active console. Absolute SendInput
motion addresses the center of the intended pixel on the Windows desktop.
Windows draws its native cursor. Ordinary typing requires the foreground
window to intersect the controlled display. Alt + Tab and Win + Shift +
Left or Right can reach a covered application. The agent protects its
own stream windows from that shortcut.

On return the receiver releases pressed keys and buttons. If the Windows
pointer still matches the last target, the agent moves it to an exposed
view-only window and hides it there. Without a stream window it leaves
the native pointer alone. The host restores the local pointer on the
matching acknowledgment or after 60 ms. Emergency return, loss of focus
and disconnect release local control immediately. The focus heartbeat
is independent of the session ping.

### Motion diagnostics

Launch both processes with `--trace-pointer` to log one summary per second
during Windows control for up to 15 minutes. Compare the host event count
and longest gap with received packets, position changes and off-target
counts on the agent during continuous motion. Idle time also creates gaps.
The release summary compares successive send and receive intervals without
requiring synchronized clocks. It excludes sender pauses over 80 ms from
the extra delay calculation. These diagnostics omit coordinates and keys.

### Clipboard and files

Input and transfers use bounded WD_DESK records on the authenticated
session connection. The settings connection cannot send desktop input.
The [exchange](shared/exchange.cpp) sends changed clipboard data on a
focus transition. Files are pushed from explicit local drops. Receivers
accept a base name and bytes, never a remote path to read. A per-transfer
ID and byte offset acknowledge each chunk before the next one is sent.
Temporary files are discarded on interruption. No transfer executes or
opens an incoming file. This is a trusted-LAN feature.

## Display mapping, capture and presentation

Windows enumerates `QScreen` outputs in desktop order and remembers layouts
for different sets of displays. Manual bindings use a serial number only
when it uniquely identifies a monitor. The client rejects ambiguous or
duplicate output assignments. The `center` role anchors the streamed group
at (0, 0). Other roles include `left`, `right` and numbered displays.
The Mac assigns each role a distinct virtual display product ID and serial
number and resolves the current CoreGraphics display ID at runtime.

The [display manager](mac-host/displays/README.md) probes the private
`CGVirtualDisplay` API at runtime. The review also covered
[BetterDisplay](https://github.com/waydabber/BetterDisplay),
[DeskPad](https://github.com/Stengo/DeskPad) and
[vdisplay](https://github.com/pacifistazero/vdisplay). BetterDisplay is an
optional, separately installed backend. Dock does not import these apps'
settings.

When the MacBook display is active, it stays primary. The host translates
the group coordinates into Quartz coordinates. With `liveLayout` enabled,
the native backend can handle the built-in panel appearing or disappearing
without recreating the virtual screens. It verifies each device's identity
and mode, reapplies placement, and reports the new center offset and panel
dimensions in `WD_STATS.layout`. The client updates absolute input mapping
and the editor. Other topology changes can require session recovery. Optional
trackpad edge transitions operate only during an authorized session with
Dock-managed native displays and the built-in panel as primary.

[ScreenCaptureKit and VideoToolbox](mac-host/capture/README.md) handle capture
and hardware encoding. The codec is selected for the session. Frame rate,
bitrate, chroma and scaling are per track. Automatic selection prefers HEVC
and can use H.264 when HEVC is unavailable. An explicit AV1 request requires
a hardware encoder. The [M4 Pro probe](mac-host/capture/results/preflight.txt)
confirmed hardware AV1 decoding but could not create an AV1 hardware encoder.
There is no software encoding fallback.

- `yuv444` requests HEVC 4:4:4. The host checks the encoded format and the
  client checks the hardware decode surface.
- `hidpi` doubles the width and height of the macOS backing surface.
  ScreenCaptureKit scales it to the requested stream resolution. Logical
  display dimensions and input coordinates stay the same.
- Both flags default to false for older profiles. When either is requested,
  the client requires `textModesVersion=1` in `WD_READY`. The editor shows
  the running host format separately from pending changes.

On Windows, each track has a hardware decoder and a fullscreen window.
D3D11 handles rotation, accounting for an output that Windows already treats
as portrait. The same transform is used for input. The client marks windows
as fullscreen for Explorer. In interactive mode, companion windows keep
priority while the stream has focus. View-only sessions can start with
Windows in the background. Their windows stay above the taskbar until the
user hides or disconnects them. The client checks for a taskbar covering
an edge and hides the Windows pointer only over a stream window.
It leaves Explorer settings unchanged.

## Mac editor and Windows tray agent

After pairing, `--tray` starts the Windows client without an editor window.
It opens a separate TLS connection to the same Mac listener. Both endpoints
check the paired certificate. After the `panel-v1` handshake, this connection
carries only heartbeats and `WD_PANEL` messages. It can stay open with video
disconnected. **Connect** starts a separate streaming session and verifies
the peer again. Revoking trust on the host closes both connections.

Windows owns the active profile. The [panel bridge](shared/panel_bridge.cpp)
sends the Mac the profile name, display geometry, video and audio options,
physical outputs and brightness readings. Host addresses, local shortcuts
and input permissions stay on the PC. Before saving, the PC checks the
revision, allowed fields, device bindings and layout. Brightness changes
leave the revision unchanged. The Mac keeps its draft until the PC confirms
the save. Bitrate-only edits use `WD_RATE` on the active session. Changes to
the display configuration can restart streaming.

### Brightness

Windows queries DDC/CI on a worker thread. The editor slider sends a brightness
percentage for the selected, supported output. This takes effect independently
of profile edits.

The Mac menu bar uses an AppKit popover. It builds rows from the applied
inventory and confirms levels through the same paired settings connection.
It checks the role and bound Windows output again when the user releases the
slider. While a write is pending, updates on other screens leave that row
alone. A timeout restores the last confirmed reading.

The sandboxed WidgetKit extension offers a **Monitor Brightness** button in
Control Center. Its App Intent opens a fixed URL in its containing app.
The host only accepts the exact brightness link for its own bundle ID.
The link can reveal the panel but cannot adjust a backlight, start a stream
or provide credentials. The extension has no network or Keychain permissions
for the paired session. Developer ID and development builds use separate URL
schemes and extension identifiers.

Mac brightness keys require a separate opt-in and an authorized stream.
The peers negotiate `brightnessRequest` in `WD_START` and `brightnessVersion`
in `WD_READY`. The client reports one byte per track in
`WD_BRIGHTNESS_STATE`, with values 0–100 or 255 for an unavailable output.
The host uses the focused window's position and size to identify the display.
`WD_BRIGHTNESS_STEP` carries only the track index and step direction.
The interface exposes brightness only. It accepts no arbitrary Virtual
Control Panel (VCP) codes.
Remote keyboard and mouse injection have a separate permission check.

### Reading the statistics

Each track's `WD_STATS` includes the send rate `tx` and cumulative
`dropSources` counters for capture replacement, encoder drops, handoff,
send backlog and waiting for a keyframe. The client compares successive
reports and separately counts decoder queue drops and presentation
replacements. A full local send queue does not establish network packet
loss. The client reports measured round-trip time and leaves packet loss
and end-to-end latency unavailable. The per-interval `pressure` fields
record the peak pending bytes, budget, number of frames over budget and
refresh requests. A threshold crossing alone no longer counts as a drop.

## Licensing

The three upstream repositories include the GNU GPL v3. Dock changes use
`GPL-3.0-only`. Preserve source and copyright notices. Before distributing
a build, prepare the corresponding source and license texts and review the
specific Qt, OpenSSL, FFmpeg and codec components included in that build.
Wireless Dock does not bundle BetterDisplay binaries.
