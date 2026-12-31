# Hybrid TV regression checks

Tested on December 29, 2026 with a MacBook and the signed build 36.
The [manual checks](../BUILD_MACOS.md#optional-4k-and-live-update-checks)
run locally, independently of the paired Windows desktop.

## What failed

* **Virtual desktop.** WindowServer could advertise the requested 4K mode
  while choosing 1080p. It could also register the display as an independent
  output outside the desktop. In the latter case an app-only extension
  succeeded, then disappeared after placement. The host now uses a session
  extension for the owned virtual output and app-only mode and placement.
* **Changing a setting.** The client used to stop the session for most
  settings. The updated peers reconcile by role on the existing connection.
  The loopback test injects failures at registration, capture and presentation.
  It also removes a middle monitor twice, changes the TV's role and restores
  the original arrangement without replacing either unaffected stream.
* **Disconnect.** The macOS crash report identified a read of
  `QSslSocket::isEncrypted()` from `Link::read()`. Removing displays serviced
  native events while a receive callback was on the stack. The nested
  dispatch test detected early destruction with the old close path. The
  revised path finishes the read before disposing of the socket.
* **Crossing to Windows.** The rightmost observed x coordinate was
  3635.984375 points. Rounding it to 3636 put the cursor outside its source
  display. The router now floors the coordinates for hit testing and uses
  fractional movement for direction. Both the four-output and three-output
  tests cover each row on the 1080-point boundary.

## Display and media checks

The three 1080p virtual displays kept their original CoreGraphics IDs at
120 Hz. The fourth display retained one ID across 4K refresh changes from
60 to 120 to 144 and back to 60 Hz. Switching resolution could replace the
fourth ID. Cleanup restored the original single-screen arrangement.

The signed host encoded HEVC 4:2:0 and a local hardware decoder received
the video over loopback. The last observation in each phase is shown
below. Counts are frames decoded during one reporting interval. The test
asserts continuity and channel reuse, not sustained FPS.

| Fourth output | Left | Center | Right | TV | Video channels replaced |
|---|---:|---:|---:|---:|---|
| Native Windows | 85 | 62 | 59 | — | Initial three |
| 4K, 60 Hz | 57 | 55 | 54 | 48 | TV added |
| 4K, 120 Hz | 57 | 54 | 51 | 53 | TV |
| 4K, 144 Hz | 54 | 54 | 53 | 53 | TV |
| Enable audio | 53 | 52 | 52 | 56 | None |
| Native Windows again | 92 | 88 | 78 | — | TV removed |

The three neighboring media ports remained constant and the control
connection opened once. The receiver got audio samples. The test ended
with `Undocked`, `Stopped` and a normal process exit.

In the separate paired session, Windows enumerated two LG monitors and
the 4K TV. The two stream windows covered the LGs and left the TV on
Windows. The RTX 4090 reported hardware decoding and presentation of
HEVC 4:4:4 on both streams. The saved four-output profile was unchanged.
This check does not measure sound at the speakers or the hardware
refresh rate of the TV.

## Network interruptions

Five earlier session timeouts followed system network events. The first
followed Wi-Fi link loss. Four followed Ethernet link loss, with the
affected link returning in about three seconds. A separate transition
from wired networking to Wi-Fi missed eight consecutive one-second probes
while streaming to Windows was off. The observations cannot distinguish
the physical cable, Ethernet adapter or switch port. Keep these events
separate from the disconnect crash and settings changes when diagnosing
future sessions.

### Wi-Fi latency after the update

The Mac then used Wi-Fi and the PC used Ethernet. Two probes started on
the Mac together, sending one echo request per second to the router and to
the PC. [The paired observations](hybrid-rtt.csv) include a send-time
difference estimated by subtracting each reported round trip from its
response timestamp. The median estimated difference was 2.73 ms.

| Path | Replies | Median RTT | 95th percentile | Maximum | RTT above 100 ms |
|---|---:|---:|---:|---:|---:|
| Mac to router | 310/310 | 3.29 ms | 137.54 ms | 294.63 ms | 19 |
| Mac to PC | 310/310 | 3.16 ms | 139.02 ms | 285.03 ms | 19 |

All 19 spikes occurred in the same pairs. The median absolute difference
between the two round trips was 0.49 ms. A separate set of 200 Windows
requests to the same router during the trial received 200 replies, all
reported as 0 ms at whole-millisecond resolution. This points to the common
path from the Mac to the router. These measurements do not identify a
specific radio, driver or access point problem, and they cannot attribute
an individual video frame drop.
