# Hybrid pointer handoff on macOS

## What broke

Two pointers sometimes moved together when leaving the MacBook over the
Dock. On a streamed display the Mac arrow could appear briefly before
disappearing. During a separate fast-motion test, movement stopped for
roughly 260 ms after repeated cursor warps. Windows applied the received
positions in under 1 ms in both baseline runs.

An input filter can report a fixed event location while the user still
sees a moving arrow. A successful API call or an unchanged coordinate
alone cannot verify a handoff.

## Implementations reviewed

| Project | Observation | Wireless Dock decision |
| --- | --- | --- |
| [Barrier](https://github.com/debauchee/barrier/blob/653e4badeb88f61de901581667d4465d7b1e2d52/src/lib/platform/OSXScreen.mm#L1102) and [Input Leap](https://github.com/input-leap/input-leap/blob/34a34fb20b93113a6b26052cb5a54f9be2327775/src/lib/platform/OSXScreen.mm#L1058) | The Mac server moves the pointer back to the center during remote motion. | Accumulate event deltas, preserving subpixel movement. Never recenter during remote motion. |
| [Lan Mouse](https://github.com/feschber/lan-mouse/blob/4fa628182bd2cd2d69c26fbace1722081758fa70/input-capture/src/macos.rs#L519-L530) | The capture loop holds a hidden cursor near the crossing. It also uses a [private setting](https://github.com/feschber/lan-mouse/blob/4fa628182bd2cd2d69c26fbace1722081758fa70/input-capture/src/macos.rs#L856-L879). | Use public APIs and keep the control surface on the original display. |
| [Deskflow #9963](https://github.com/deskflow/deskflow/pull/9963) | Separates the mouse from the pointer, consumes movement and forwards deltas. [#10225](https://github.com/deskflow/deskflow/issues/10225) and [#10255](https://github.com/deskflow/deskflow/issues/10255) document remaining Dock and visibility problems. | Treat detachment, local hover and stream composition as separate concerns. |
| [Deskflow #10231](https://github.com/deskflow/deskflow/pull/10231) and [#10526](https://github.com/deskflow/deskflow/pull/10526) | The proposed fixes add a transparent guard, a local move to dismiss Dock hover and compensation for delayed warp displacement. Both were open at review. | Reuse the originating panel as the guard. Keep a single owner and match delayed responses to their turn. |

## Local implementation

An AppKit panel can own keyboard focus while another process remains
frontmost. In build 40, all 19 observed handoffs logged an active application
and a key window. A separate observer saw a different foreground process in
all 1,014 samples. This matters because [Quartz pointer control](https://developer.apple.com/library/archive/documentation/GraphicsImaging/Conceptual/QuartzDisplayServicesConceptual/Articles/MouseCursor.html)
requires foreground ownership.

The [focus panel](../mac-host/focus_panel.mm) uses a borderless activating
panel on the original screen. It requests a transition from the previous
application using [AppKit activation](https://developer.apple.com/documentation/appkit/nsrunningapplication/activate%28from:options:%29).
A request can be declined. Key and activation notifications drive the
handoff. The host checks both AppKit state and the actual frontmost process
before acquiring the [relative pointer](../mac-host/relative_pointer.hpp).
On focus loss it releases the pointer. An intentional return yields to the
previous application if the host still owns the foreground.

On a multi-display desktop an open settings window can be selected as
the key window during activation, even when the control panel was just
ordered in front. While borrowing another app's focus, the host excludes
the background editor from key-window selection using Qt's
`WindowDoesNotAcceptFocus`. On return, pointer and button handling
end immediately. The transparent panel stops accepting pointer events.
It leaves the window list when AppKit reports deactivation, then the
editor's original focus policy is restored. Calling
[orderOut](https://developer.apple.com/documentation/appkit/nswindow/orderout%28_%3A%29)
earlier promotes the window behind the panel while the host is still
active. A previously hidden editor stays hidden.

When the paired PC allows input, a movement-only
[session event filter](../mac-host/pointer_capture.hpp) checks the proposed
location before AppKit delivers a hover event to the underlying window.
The outside four points include the observed resize hit area. The filter
only claims outward motion across an enabled Windows boundary. Inside that
band a mostly tangential movement stays on the Mac until it reaches the
last pixel. Clicks, drags and movement away from the boundary pass through.
AppKit activation runs after the filter returns. A move of less than one
point can cross the last pixel while the corresponding raw component
rounds to zero. The router checks the preceding cell for that case and
accepts a one-cell overshoot only next to the previous display in empty space.

[AppKit movement notifications](../shared/input/pointer_observer.mm)
support local routing, drag handling and the fallback path. The router reads the current position in
desktop points. It floors both components before looking up the containing
screen. A motion event also supplies the direction when the cursor is
already against the edge and its coordinate no longer changes. A button
release or drag updates the reference point without crossing the edge.
For example, 3635.984375 belongs to a screen ending just before 3636.
Rounding it to 3636 used to skip the crossing to an adjacent Windows
display. The regression test covers every row of that edge in both
directions.

Entry pairs a single hide with mouse disassociation. The pointer remains
at its initial position throughout remote control. Relative motion drives
only the Windows position. There is no local warp, synthesized hover or
delta correction on entry. The app records the largest local displacement
during the handoff. This value and the ownership flags are diagnostics.
They do not prove physical visibility.

Entering Windows via a MacBook side shortcut does not reserve the
entire return edge. Where two displays touch, the pointer goes to the
neighbor in the layout. With the MacBook below the center monitor,
moving right from the left Windows display leads to the center.

On return the router keeps the exact position while waiting for Windows
to release the pointer. Reversing the gesture can still re-enter Windows.
After release the pointer lands at least 12 points inside the destination
along the crossing axis, clear of the window resize area. The other
coordinate and any longer movement are preserved.

A streamed origin also uses ScreenCaptureKit cursor exclusion. The stream configuration acknowledgment does not guarantee
that the PC has displayed the next frame.

## Ownership and input order

The [handoff state machine](../shared/pointer_handoff.cpp) owns the route
and assigns a new turn to each entry. The [Mac adapter](../mac-host/pointer_controller.mm)
applies the requested actions. A streamed origin waits for cursor exclusion.
The Mac secures local focus concurrently. Both must succeed before the Mac requests Windows control. During
these steps the module coalesces consecutive motion samples and records
the position of each button, wheel and keyboard event. The pending queue
has room for 256 events. Overflow cancels the turn. Cancellation drops
the entire queue so old clicks cannot reach a later session.

The [Windows pointer](../windows-client/native_pointer.hpp) checks the
target pixel and the system cursor's visibility before the receiver
acknowledges entry. The receiver checks at increasing intervals for up to 40 ms if Windows has not finished the move. Only an acknowledgment for
the current turn releases buffered input. A button press at an already
verified position needs no second movement.

Normal return releases the pressed keys and buttons. If the Windows
pointer still matches the last injected position, the agent looks for
an exposed part of a full-screen stream that it owns. The reply carries
the parking result. A delayed cursor update gets up to three further checks,
spaced 4, 8 and 12 ms apart, without moving the Windows pointer again.
Without an owned stream, or if someone moved the
PC mouse independently, the native Windows cursor stays where it is.
An emergency exit always restores Mac control immediately.

When a user turns back before Windows finishes parking, the Mac can
start another turn while keeping the local capture. Once capture has
ended, a new turn waits for AppKit to finish transferring focus.
The next local movement uses the actual pointer position after release.
The [Windows receiver](../windows-client/receiver_turn.hpp) verifies both
the turn number and a local generation for pending callbacks. A new
transport resets the sequence. A layout refresh preserves it.

## Verification

Run the standard tests, the [background launch and signed handoff
checks](../BUILD_MACOS.md#build-test-and-package). The signed check
reuses the panel at three heights on both sides. It compares visible controls to
samples from the hidden pointer location. Movement replay exercises the
panel's delta handling in isolation. It does not involve the PC.
Check the [handoff](../ARCHITECTURE.md#pointer-handoff) from both the laptop and a
streamed screen. Cross slowly over the Dock, then away from it. Move in
continuous circles, drag a window, release and cross back. Check the
following on the physical displays.

- Only the Windows pointer moves during Windows control. The Dock and
  the settings window stay inactive.
- A click hits the visible Windows target. Option + Tab and Command +
  Shift + Return bring a window behind a stream to the selected display.
  Command + Shift + Left or Right still move by one Windows monitor.
- The return follows the layout at the corresponding height.
  The Windows pointer disappears when a view-only stream is available.
- Control + Option + Esc immediately releases input. Test focus loss and
  a disconnect separately.
