# Trackpad and window placement on Windows

## Input routes

The paired receiver advertises capabilities in its control grant. The
Mac sends gesture phases, timing and floating-point movement alongside
the existing wheel values only after the PC confirms support. The
receiver chooses one path per update. A physical wheel, user-selected
wheel mode, older Windows build or unavailable device uses the original
wheel path. The current turn, authorized output and interactive desktop
are checked before input is delivered.

[PrecisionPad](../windows-client/precision_pad.hpp) uses Microsoft's
[gesture-only touchpad device](https://learn.microsoft.com/en-us/windows/win32/input-precisiontouchpad/createsyntheticpointerdevice2).
The device tracks two contacts and cannot generate clicks. AppKit supplies
momentum. Stationary final contact samples end the gesture without adding
a second Windows fling. A timeout ends a gesture whose terminal message
is missing. Display handoff, button presses, disconnect and desktop
changes release the contacts.

## Calibration

The Mac reports an accelerated displacement in points. Windows consumes
physical travel in hundredths of a millimeter and applies its own speed
curve. [PanMotion](../windows-client/pan_motion.hpp) converts the intended
displacement to a physical movement using an inverse approximation.
The low-speed coefficient is 96 / 2540. A quadratic term of 0.0072
fits the measured response on Windows 11 24H2. The origin compensates
for 2.7 mm of contact travel during recognition of a pan that AppKit has
already recognized. It follows the initial direction once per gesture.

An isolated Direct Manipulation viewport received 20 samples per gesture,
with a fixed interval of either 8 or 16 ms. The measurements below are
absolute distances in that viewport, before any application-specific
processing. Sensitivity was 100% and the test supplied no additional
acceleration. A browser or app can apply its own scrolling policy.

| Intended distance | 8 ms | 16 ms |
|---:|---:|---:|
| 10 | 10 | 10 |
| 20 | 20 | 20 |
| 40 | 40 | 40 |
| 80 | 79 | 80 |
| 100 | 99 | 100 |
| 200 | 198 | 199 |
| 300 | 297 | 297 |
| 400 | 395 | 396 |

First movement arrived on update one or two. Four consecutive 100-point
gestures produced equal displacement at each interval. Recheck both
directions, consecutive gestures, momentum, fractional input and wheel
fallback when updating Windows or changing input handling.

## Window placement

Only a click on a Windows output under active Mac control arms
[WindowMover](../windows-client/window_mover.hpp). It samples foreground
changes on the PC for at most three seconds and requires a stable target
for 85 ms. Selection handles the shell, a related app window such as a
profile picker, or a window covered by a stream. Dragging, typing,
switching outputs or leaving control cancels the pending selection.
The manual shortcut directly targets the foreground window.

The PC resolves the destination from the assigned physical monitor and
the actual cursor. It accepts no window handle or target coordinates for
placement from the Mac. Tool windows, owned dialogs, cloaked windows,
desktop surfaces and the receiver's own windows are excluded. The code
uses [WINDOWPLACEMENT workspace coordinates](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-windowplacement),
fits the restored rectangle to the new work area and preserves maximization.
Window titles and contents are never sent to the Mac.
