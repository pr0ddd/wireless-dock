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

A request to [activate an app](https://developer.apple.com/documentation/appkit/nsapplication/activate%28%29)
can be denied. Requiring global activation caused missed crossings. The
host uses a borderless nonactivating panel and checks its key focus.
It does not raise settings or show a banner. On the built-in display
the host also requires the Accessibility motion filter. [Quartz cursor
detachment](https://developer.apple.com/documentation/coregraphics/cgassociatemouseandmousecursorposition%28_%3A%29)
must succeed. Test on a real Mac because foreground ownership can affect
the result.

The host hides the pointer before moving it under the guard on the
originating screen. On the built-in display the next workspace poll
renews hiding after the local hover event, and the first motion renews it
once more. Each successful hide is balanced at the return location.
No show request occurs during the handoff.
[Warping](https://developer.apple.com/documentation/coregraphics/cgwarpmousecursorposition%28_%3A%29)
does not generate a move event. A separate local event with zero deltas
and a process-specific tag tells the old hover target about the move.
It is excluded from Windows input.

The regression case starts at the left edge of a 1512-point laptop.
A known displacement of 1511 points followed by a six-point movement
left can arrive as +1505. The host recovers −6. It examines up to four
nonzero samples after a large relocation and compensates once, only when
the residual length is less than one third of the known displacement.
This bounded heuristic preserves queued small movements and ignores
relocations shorter than 64 points. A genuine swipe very close to the
known displacement during that short interval remains ambiguous.

A streamed origin uses ScreenCaptureKit cursor exclusion instead of a
relocation. The stream configuration acknowledgment does not guarantee
that the PC has displayed the next frame.

## Verification

Run the standard tests, the [background launch and signed handoff
checks](../BUILD_MACOS.md#build-test-and-package). The signed check
reuses the panel for three crossings. It compares visible controls to
samples from the hidden pointer location. Movement replay exercises the
panel's delta handling in isolation. It does not involve the PC.
Check the [handoff](../ARCHITECTURE.md#pointer-handoff) from both the laptop and a
streamed screen. Cross slowly over the Dock, then away from it. Move in
continuous circles, drag a window, release and cross back. Check the
following on the physical displays.

- Only the Windows pointer moves during Windows control. The Dock and
  the settings window stay inactive.
- A click hits the visible Windows target. Option + Tab and Command +
  Shift + Left or Right can recover a window behind a stream.
- The return reaches the originating edge at the corresponding height.
  The Windows pointer disappears when a view-only stream is available.
- Control + Option + Esc immediately releases input. Test focus loss and
  a disconnect separately.
