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
| [Barrier](https://github.com/debauchee/barrier/blob/653e4badeb88f61de901581667d4465d7b1e2d52/src/lib/platform/OSXScreen.mm#L1102) and [Input Leap](https://github.com/input-leap/input-leap/blob/34a34fb20b93113a6b26052cb5a54f9be2327775/src/lib/platform/OSXScreen.mm#L1058) | The Mac server moves the pointer back to the center during remote motion. | Accumulate event deltas, preserving subpixel movement. Only correct an actual drift. |
| [Lan Mouse](https://github.com/feschber/lan-mouse/blob/4fa628182bd2cd2d69c26fbace1722081758fa70/input-capture/src/macos.rs#L519-L530) | The capture loop holds a hidden cursor near the crossing. It also uses a [private setting](https://github.com/feschber/lan-mouse/blob/4fa628182bd2cd2d69c26fbace1722081758fa70/input-capture/src/macos.rs#L856-L879). | Use public APIs and keep the origin separate from the hidden location. |
| [Deskflow #9963](https://github.com/deskflow/deskflow/pull/9963) | Separates the mouse from the pointer, consumes movement and forwards deltas. [#10225](https://github.com/deskflow/deskflow/issues/10225) and [#10255](https://github.com/deskflow/deskflow/issues/10255) document remaining Dock and visibility problems. | Treat detachment, local hover and stream composition as separate concerns. |
| [Deskflow #10231](https://github.com/deskflow/deskflow/pull/10231) and [#10526](https://github.com/deskflow/deskflow/pull/10526) | The proposed fixes add a transparent guard, a local move to dismiss Dock hover and compensation for delayed warp displacement. Both were open at review. | Reuse the originating panel as the guard. Keep a single owner and match delayed responses to their turn. |

## Local implementation

[Apple's warp API](https://developer.apple.com/documentation/coregraphics/cgwarpmousecursorposition%28_%3A%29)
changes the location without generating a mouse event. After leaving the
edge, the host sends one local move to its transparent panel. The event has
zero movement, a marker and the host process ID. It cannot generate a Windows
click. The host refreshes the hidden cursor after the transition and
removes the motion filter on return.

The control surface remains on the original display. The laptop shortcut
does not depend on any other virtual display. For a streamed origin the
host waits for the capture configuration to suppress the cursor. This
completion does not guarantee that the PC has displayed the next frame.

## Verification

Run the standard tests and the [interactive launch test](../BUILD_MACOS.md).
Use [motion diagnostics](../ARCHITECTURE.md#motion-diagnostics) on both sides
for a physical test. Check each direction from both the laptop and a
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

In a trace, `hover=1/1` means the host posted its local move and the
control panel received it. A rising `repins` count means the local pointer
moved away from the hidden location. Neither value proves visibility.
