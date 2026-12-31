# Wireless Dock architecture

Wireless Dock runs one host process on macOS and one client process on Windows.
A single pairing covers the whole desk. Each output assigned to macOS gets an
independent macOS display, capture stream, encoder, video connection, decoder
and presentation window. The displays share one input handler and one audio
stream. A separate settings connection lets the Mac control the PC while
streaming is stopped.

The build targets are `WirelessDockHost` and `WirelessDockClient`. They use
[source subsets of the forks](third_party/README.md) and keep their settings separate from installed
Sunshine and Moonlight applications. See the [build instructions](README.md#building-from-source)
and the [upstream Sunshine build check](docs/upstream-sunshine.md).

## Session ownership

The Windows entry point constructs the native adapters and the
[session controller](windows-client/session_controller.cpp). The controller
owns connection intent, retry deadlines and the current and pending
profiles. [Mac discovery](windows-client/mac_discovery.cpp) maintains the
settings link independently of display presentation. A pending manual start
is cancellable and survives a locked desktop, but not a process restart.
[DesktopSession](windows-client/desktop_session.hpp) combines presentation
and desktop availability to acquire and release the Windows power request.
See [lock and resume checks](docs/windows-desktop.md).

[DisplayOutputs](windows-client/display_outputs.cpp) resolves brightness
commands against the current role, physical device and screen instance.
Audio inventory events and unchanged video bindings do not restart DDC.
The DDC worker reports the active resolution and vertical signal frequency
from QueryDisplayConfig when available, even if a brightness read fails.
A physical mode warning and a stream decoder failure are different events.
No part of this module sets the Windows display mode.

The [Windows display resolver](shared/windows_display.hpp) checks the selected
screen's desktop origin and physical dimensions against a fresh native handle.
The renderer retains the requested screen even if Windows moves a fullscreen
window elsewhere on wake. Window placement, pointer mapping and brightness
use the same resolver. A missing display retains its logical slot until it
returns or the user disconnects. The [recovery state](windows-client/output_recovery.hpp)
rebinds a returning screen even when its dimensions stayed the same.

On the Mac, [WindowsInput](mac-host/windows_input.mm) handles modifier
lifetimes, language switching, fractional scroll accumulation and optional
acceleration. [Control defaults](shared/input/desk_controls.hpp) apply to
both the settings model and the translator. In an active handoff only
changes to sharing permissions renegotiate the exchange. Mac clipboard
shortcuts operate independently of clipboard synchronization.

The PC advertises `panVersion` and `windowMoveVersion` after checking
the desktop and the paired input grant. Both use the current input turn.
Old receivers continue to get conventional wheel and keyboard messages.
See [trackpad measurements and window routing](docs/windows-input.md).

The display inspector binds to a stable role. [All streams](windows-client/ui/StreamSheet.qml)
is the explicit bulk editor. The panel bridge acknowledges a saved profile
after the queued reconciliation has a chance to start. While an update is
running, the editor stays busy. The controller promotes the staged profile
on success and reports a session issue on failure.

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
   capture. `WD_PLAY` marks the end of startup. A live-capable host reports
   unavailable tracks separately in the negotiated rows and statistics.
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
Persistent pressure drops frames and triggers one pending request for a
new keyframe. TLS write notifications signal when the queue drains below
budget. Each track can request a refresh at most once per 120 ms.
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

The [handoff module](shared/pointer_handoff.hpp) tracks one logical
position, the source display, the target and the active turn. Laptop
shortcuts choose the closest edge to the exit point and map relative
height. On return a shared edge takes precedence. The reverse shortcut
only covers the unshared part of that same display edge.
Other Windows displays keep their own adjacent routes.

Each handoff has a turn number. Before sending the entry request, the
host waits for the [control panel](mac-host/focus_panel.mm) to become key
and checks that macOS has placed the host in the foreground. For a streamed
origin the host concurrently waits for ScreenCaptureKit to exclude the cursor. The [host](mac-host/workspace.mm)
queues the first clicks, wheel events and keystrokes at their original
positions. Consecutive movements coalesce while the PC acknowledges
the turn. Cancelling the turn discards the queue.

The [relative pointer](mac-host/relative_pointer.hpp) hides and detaches
the Mac pointer once. No repositioning or synthetic motion is needed on
entry. Its only warp is a deliberate return to the requested Mac location.
See the [design notes and tests](docs/cursor-handoff.md).

The [motion filter](mac-host/pointer_capture.hpp) consumes motion and
drag events during Windows control. Entry from the built-in display
requires this filter and its Accessibility grant. A streamed display
can also use relative panel events with the cursor excluded from video.
Both paths retain fractional motion. Only one path feeds the pointer
during a turn. On return the hidden cursor lands before the panel yields
focus to the previous app.

The Windows [receiver](windows-client/workspace_receiver.hpp) checks the
paired grant, live session, target and active console. The [native
pointer](windows-client/native_pointer.hpp) uses absolute SendInput
motion to address the center of the intended pixel on the Windows desktop.
The receiver waits for a visible cursor at that pixel before confirming
entry. Ordinary typing requires the foreground
window to intersect the controlled display. Alt + Tab and Win + Shift +
Left or Right can reach a covered application. The agent protects its
own stream windows from that shortcut.

On return the receiver releases pressed keys and buttons. If the Windows
pointer still matches the last target, the agent hides it and moves it to
the nearest exposed stream edge. The receiver reports whether parking
succeeded. Without a stream window it leaves the native pointer alone.
The host restores the local pointer on the
matching acknowledgment or after 60 ms. Emergency return, loss of focus
and disconnect release local control immediately. The focus heartbeat
is independent of the session ping.

The host records focus acquisition and the agent records a summary on
release. Neither log includes pointer coordinates or typed keys.

### Clipboard and files

Input and transfers use bounded WD_DESK records on the authenticated
session connection. The settings connection cannot send desktop input.
The [exchange](shared/exchange.cpp) sends changed clipboard data on a
focus transition. The [file target](shared/drop_shelf.cpp) waits for a copyable local
file drag in the top center of the active display. A 270 ms dwell reveals
the target. A release before that point sends nothing. The
[renderer](shared/drop_visual.cpp) can draw the state without animations.
Only an accepted drop enqueues a file. The label resizes around its center over 250 ms. A fast acknowledgment skips the interim sending state, and idle labels have no redraw timer. Receivers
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

On a cold start, an owned virtual display at 4K or larger with a
requested refresh rate above 60 Hz registers at 60 Hz. The host checks
that WindowServer lists the device, applies the requested refresh rate
in place, then verifies the timing and identity. An unavailable mode
is reported for that role. This procedure leaves physical display modes
and saved preferences unchanged.

The host listens for screen additions, removals, primary display, geometry
and mode changes. It coalesces notifications on the main event loop.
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
The fullscreen Windows presenters use a frameless Qt tool window so the
shell does not list a separate task for every output. The setup window
and the optional renderer preview retain regular window behavior.
The tray shows the authenticated address separately from presentation state.
Restart ends the session and releases the process lock before relaunching.
The agent opens a separate TLS connection to the same Mac listener. Both endpoints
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
the save. Bitrate edits use `WD_RATE` on the active session. Changing
the output device replaces only the local audio sink. The Windows agent
does not change the default playback device for other applications.

On a secondary-button release, the Windows receiver acknowledges successful
input submission. An optional sequence number ties the reply to its handoff.
The Mac measures local waiting and the network round trip on one monotonic
clock. The host log records totals of at least 50 ms without coordinates or
key contents. This does not measure recognition of a gesture by macOS or
rendering of a context menu by the Windows application.

### Live updates

The client requests `updatesRequest=1`. Only a host that returns
`updatesVersion=1` enables live negotiation. The request and response
have different names because older hosts echoed unknown request fields.
The host strips server-owned fields before negotiating. A new peer or
an older host still requires a new session for a layout change.

The agent coalesces inventory and profile notifications and reads the
latest applied settings when the previous change completes. The host
skips display configuration for an unchanged healthy layout.
On the existing control socket the agent sends a new `WD_START` and waits
for one `WD_READY` and one `WD_PLAY`. Roles identify streams even when
their position in the array changes. Only the host can mark a row for
reuse. An unchanged encoder keeps its queue and media socket. Its video
records retain the original socket's track number, while control messages
use the new layout index after `WD_PLAY`. A changed output gets a fresh
binding with the new token and certificate checks. Retired callbacks
cannot publish to a replacement stream.

Both peers negotiate input preservation separately with
`inputUpdateRequest` and `inputUpdateVersion`. The client requests
`keepInput` only for compatible input maps. The host checks real display
placement and cursor ownership before returning `inputRetained`. A changed
layout, lost output or older peer takes the normal release and rebind path.
The host waits asynchronously for retired capture work and checks the session
generation before touching displays. Healthy channels can keep processing
packets. Auto keeps the negotiated codec when possible. A replacement decoder
can reuse the presentation window for a compatible change.

Unhealthy video outputs report an issue by role. A failed Mac capture
never grants Windows control. `Retry` submits the current configuration
again. The app does not rewrite user settings to work around a failed mode.
During layout negotiation both endpoints use the setup deadline. Once a
hybrid presentation starts, missing heartbeats time out after 7.5 seconds
on the Mac and 7.8 seconds on the PC. This tolerates a short renegotiation
of the physical network link. The separate pointer deadlines remain 1.8
seconds on Windows and about two seconds on the Mac. A socket close,
explicit disconnect or lock still releases input immediately. Ordinary
sessions retain the 3.5 and 3.8 second heartbeat deadlines.

### Brightness

Windows queries DDC/CI on a worker thread. The editor slider sends a brightness
percentage for the selected, supported output. This takes effect independently
of profile edits.

The Mac menu bar connects on click when the workstation is idle. During a
session the same click opens an AppKit popover. Disconnecting requires an
explicit action inside the panel or menu. The popover builds rows from the applied
inventory and confirms levels through the same paired settings connection.
A [per-output editor](windows-client/ui/brightness_edit.hpp) tracks the
requested percentage independently of the DDC/CI readback. The popover and
settings editor preview the same value. The first update is immediate, the
intermediate writes are grouped at 150 ms, and release flushes the last
target. Each write rechecks the role and hardware binding. While a write is pending, updates on other screens leave that row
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
