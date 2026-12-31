# Wireless Dock input

One `wd::input::Client` handles every video window in a session. The Mac host
receives a single ordered stream of input events. Moving between monitors keeps
held keys and mouse buttons down. The module uses Qt, Win32 and CoreGraphics
and installs no keyboard or mouse driver.

The code is licensed under GPL-3.0-only. See the [Sunshine license](https://github.com/SunshineStream/Sunshine/blob/2ad5224a79f5c89a9ca064d0c4a75efe81474338/LICENSE)
and [Moonlight Qt license](https://github.com/moonlight-stream/moonlight-qt/blob/55b2e2e8f5c73b51aef77300d597e205bddaceda/LICENSE). In Sunshine `2ad5224a`,
`src/input.cpp` and `src/platform/virtualhid_input.cpp` map macOS pointer motion
through the viewport in `touch_port_t`. In Moonlight Qt `55b2e2e8`, the handlers
in `app/streaming/input/{mouse,keyboard,input}.cpp` map coordinates to the visible
video area of an SDL window, combine consecutive movements and release keys
when the window loses focus. Wireless Dock tracks focus across the whole group.

## Using the MacBook trackpad

With the MacBook below the center monitor, move the pointer to either side of
the laptop screen to reach a side monitor at roughly the same relative height.
Move up to reach the center monitor. The first and last 12 points of each
vertical edge stay available for native corner gestures.

In the original three-LG layout, there are two shortcuts back to the laptop.

- On the right portrait monitor, move left through the free part of the edge
  below the center monitor.
- On the left monitor, move **down** through the bottom edge within 320 points
  of the right corner. The full shared edge with the center monitor stays open.

[EdgeBridge](include/wd/edges.hpp) runs locally on the Mac and works in
view-only mode. On the Qt main thread, call `configure(mac, areas, center)`
with live `CGDisplayBounds` in points. Pass the built-in panel as `mac` and
all streamed displays as `areas`. Pass the center display bounds if available.
The original `configure(mac, left, right, center)` overload is still supported.
An empty laptop rectangle disables the bridge. Update the geometry when the
layout changes and call `stop()` on disconnect.

For stacked or additional displays, the bridge selects the closest eligible
screen on the side where the pointer leaves the laptop. Selection depends on
geometry and the exit point, regardless of track order or role name. Native
crossings take priority. Before moving the pointer, the bridge checks the
current display list, confirms both screen bounds and checks that no display
occupies the next point beyond the edge.

The Mac observes local and global AppKit movement notifications while the
workspace is active. It reads the current pointer position once per event
batch. Coordinates use half-open display bounds, including fractional points
at the right edge and negative positions above the MacBook. The local
shortcut router rejects immediate bounce-back after a warp.

[CGWarpMouseCursorPosition](https://developer.apple.com/documentation/coregraphics/cgwarpmousecursorposition(_:))
moves the cursor without generating input events. The bridge installs no event
tap, requests no keyboard or remote control access and sends no coordinates
to the PC. macOS retains the button state. During a drag, an application may
wait for the next physical movement before updating its window.

## Mac brightness keys

[BrightnessKeys](include/wd/brightness.hpp) is independent of remote input.
After the user opts in, call `start(adjust)` on the main thread during an
active session. Call `stop()` when the user disables the feature or the session
ends. The callback receives `+1` for brighter and `-1` for dimmer. Return
`true` when an external display accepts the step, or `false` to let macOS
handle it. The callback runs synchronously. Keep network waits out of it.

`focusedScreen(areas)` returns the index of the display containing the largest
part of the focused window. Here `areas` must include **all active displays**,
including the built-in panel and unrelated external monitors. Ties go to the
first index. Match the result to a streamed display by its current display ID.
Return `false` for the laptop, an unmanaged display or a result of `-1`.

The function reads the PID of the [frontmost application](https://developer.apple.com/documentation/appkit/nsworkspace/frontmostapplication)
and uses Accessibility to request only its focused window, position and size.
It does not request window titles, a window list or screen contents.
The application and window queries share a 30 ms budget.
`AXUIElementSetMessagingTimeout` applies only to those two objects. The scheduler
and macOS services still affect total callback time. The function returns
`-1` if the active application changes, the window is unavailable, no display
intersects it, a query fails or the budget expires.

`AXIsProcessTrusted()` checks existing Accessibility permission.
`start` returns `false` if permission is missing or macOS cannot create the
[active event filter](https://developer.apple.com/documentation/coregraphics/cgeventtapoptions).
The module never prompts for or changes permissions. If macOS disables the
filter, the module leaves it disabled.

The [CGEventTapCreate](https://developer.apple.com/documentation/coregraphics/cgevent/tapcreate(tap:place:options:eventsofinterest:callback:userinfo:))
mask selects only `NX_SYSDEFINED` events. The handler accepts only
`NX_KEYTYPE_BRIGHTNESS_UP` and `NX_KEYTYPE_BRIGHTNESS_DOWN`. Ordinary keyboard
and mouse events are outside the mask. Presses that begin with Command,
Option, Control or Shift stay with macOS. If the top row defaults to F1–F12,
hold Fn to use the brightness keys. The handler tracks repeats, consumes
the release of a handled button and records no input.

## Integrating remote input

Link the CMake target `wd_input` and include [wd/input.hpp](include/wd/input.hpp).
Process events in order on both ends of each session.

1. Create one `Client` on the GUI thread after `QGuiApplication`. Keep the send
   and local action callbacks alive for the lifetime of the client.
2. Call `Client::setScreens` with one `Screen` per active stream. Each entry
   contains the window, host bounds in CoreGraphics **points**, encoded frame
   size in **pixels** and clockwise presentation rotation. Call
   `Host::setScreens` with the corresponding streamed bounds from the local
   Mac display manager. Only the host's own geometry authorizes pointer
   positions. Refresh both lists when displays change.
3. Call `setActive(true)` only after pairing, control authorization and video
   startup. Leave it off in view-only mode. On the Mac, `Host::permitted()`
   calls [CGPreflightPostEventAccess](https://developer.apple.com/documentation/coregraphics/cgpreflightposteventaccess()).
   The user grants Accessibility permission to the Mac app in System Settings.
   The module does not prompt for it.
4. Send each buffer as a separate `WD_INPUT` message on the shared, ordered
   control channel. Call `Host::handle` only for an authorized session.
   It returns `false` for malformed packets, invalid positions, missing
   permission or failure to create a `CGEvent`.
5. Call `setActive(false)` before closing the channel or destroying the windows.
   On the host, call `releaseAll()` on disconnect, timeout, session end or a
   switch to view-only mode.

When all stream windows lose focus, the client releases capture and sends
`Reset`. Installing `onFocusLost` also keeps input disabled until the next
explicit `setActive(true)`. Focus changes within the session preserve held
keys and buttons.

### Event format

Each event occupies 12 bytes. Absolute positions use the shared Mac desktop
coordinate space. No per-display index is needed in an input event.

| Byte offset | Meaning |
| --- | --- |
| 0 | Version 1 |
| 1 | Kind — 0 reset, 1 absolute, 2 relative, 3 button, 4 wheel, 5 key |
| 2 | Button number or Windows virtual key code |
| 3 | Flags — bit 0 pressed, bit 1 autorepeat |
| 4–7 | X, signed 32-bit integer in network byte order |
| 8–11 | Y, signed 32-bit integer in network byte order |

Relative motion uses points and wheel motion uses pixels. Deltas range from
−32767 to 32767 per axis. Absolute coordinates can span the full layout,
including origins at ±65535. Button codes are 0 for left, 1 for right,
2 for middle and 3 or 4 for the extra buttons.

## Pointer coordinates and DPI

Both platforms use a top-left origin. With mixed Windows scaling,
[Qt can report gaps between displays](https://doc.qt.io/qt-6/highdpi.html#device-independent-screen-geometry).
In Per-Monitor DPI Aware V2 mode the client reads the full desktop `POINT`
with `GetCursorPos`. This avoids the signed 16-bit limit of packed message
coordinates. `ScreenToClient` and `GetClientRect` give the physical position
and size within each window.

The client excludes any bars around the aspect-fitted image. On each axis it
maps the first and last video pixels to the extreme points of the Mac display.
During a drag, Windows can keep mouse capture on the window where the press
began. The pointer position still determines the target display. Crossing a
boundary preserves the button state. A drag outside the video area clamps to
the nearest available point.

### Rotating the video without changing Windows settings

Set `Screen::clockwiseDegrees` to the renderer's rotation of 0, 90, 180 or
270 degrees. If Windows already reports 1080×1920, use 0. For a panel mounted
with its top edge on the left that Windows still reports as 1920×1080, use
90 with a 1080×1920 source.

The client fits the rotated frame into the window, then reverses the rotation
to recover source coordinates. At native size with 90° clockwise rotation,
Windows pixel `(u, v)` maps to portrait point `(v, 1919 − u)`. The top row
of the Windows image forms the physical left edge. With the portrait screen
at `(1920, −416)`, moving one point right from `(1919, 540)` reaches
`(1920, 540)` on the Mac, or pixel `(963, 0)` in the Windows window.

Windows still treats both panels as landscape displays. If any window is
rotated, the active client uses [physical mouse movement](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-rawmouse)
across the entire streamed layout. It initializes a software cursor from the
Windows position after undoing rotation, updates it in CoreGraphics points
and sends **absolute** coordinates. One raw count moves the cursor one point.
Windows pointer acceleration does not apply.

The software cursor and relative motion cross shared edges. A gap or a
corner alone cannot connect two monitors. Motion along a blocked edge
continues until the pointer reaches a shared section. Translating the whole
layout relative to the primary Mac screen preserves these transitions.

The client hides the local arrow across the rotated group. Enable cursor
capture on the Mac. Windows keeps its existing display arrangement and
orientation. The client temporarily [confines the pointer](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-clipcursor)
as it does in relative mode, then removes its restriction on focus loss or
disconnect. Without Raw Input, the inverse mapping still works within each
window, but transitions depend on Windows desktop geometry. This path targets
a mouse with relative reports. Tablets with absolute reports remain untested.

### Relative motion and cursor visibility

Windows relative mode uses foreground [Raw Input](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-rawinputdevice).
The client combines consecutive movements until a 1 ms timer fires or a
button, key or wheel event arrives. The timer interval does not guarantee
latency. If another component of the process has registered the mouse or
registration fails, the client uses differences between pointer positions.
This fallback can stop at screen edges. Local macOS client tests use the same
fallback.

By default, the active window hides the local arrow and the video includes
the Mac cursor. For a local arrow, disable cursor capture on the Mac, call
`setLocalCursor(true)` and use absolute mode with no video rotation. The arrow
shape is fixed. The client does not synchronize cursor shapes or compensate
for independent pointer movement on the Mac. Relative mode always needs the
cursor in the video.

## Keyboard and shortcuts

The client sends physical ANSI key positions. macOS applies its active layout
and shortcuts. Win maps to Command, Alt to Option and Ctrl to Control.
Use `setRemap({{0x14, 0x5b}})` to make Caps Lock an additional Command key
when Windows reserves a Win shortcut. The client receives keyboard events
from stream windows and installs no global keyboard hook.

`setHotkeys` accepts four Qt PortableText sequences in the following order.

| Action | Default shortcut |
| --- | --- |
| `ToggleControl` | Ctrl+Alt+F12 |
| `ToggleConnection` | Ctrl+Alt+F11 |
| `ToggleStats` | Ctrl+Alt+F10 |
| `Settings` | Ctrl+Alt+F9 |

Choose A–Z, a digit or F1–F24 with one or more of Ctrl, Shift and Alt.
On Windows the client uses [RegisterHotKey](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-registerhotkey).
Windows reserves F12 for the debugger, so the client checks F12 and its
modifiers every 16 ms. It may miss a very short press outside the app.
Choose a shortcut without F12 for system registration. `hotkeyErrors()`
lists registration conflicts. Conflicting shortcuts still work in an active
stream window. Global registration is Windows-only.

## Tests

From the `wireless-dock` root, use Qt 6.4 or later for a standalone build.

```sh
cmake -S shared/input -B build/input -DCMAKE_PREFIX_PATH=/opt/homebrew -DBUILD_TESTING=ON
cmake --build build/input --parallel
ctest --test-dir build/input --output-on-failure
```

The following checks passed on macOS arm64 with Qt 6.11.1.

- `wd_input_tests` covers packet encoding and validation, negative coordinates,
  points versus pixels, both scroll axes, drag, reset and repeats. Qt offscreen
  exercises two windows, remapping, shortcuts and focus loss. Rotation tests
  cover all corners, letterboxing, 150% scaling and all 1080 shared edge
  positions in both directions with two desktop origins. Synthetic layouts
  exercise 256 tracks, wide coordinates and movement around a gap.
- `wd_edge_tests` checks the laptop shortcuts, stacked displays and native
  crossings without moving the system cursor.
- `wd_brightness_tests` uses in-memory `NSEvent` and `CGEvent` objects. It
  checks partial overlaps, ties, fractional coordinates and empty regions,
  including track index 255 and a separate built-in panel at index 256.
  It installs no event filter, reads no live windows and changes no brightness.
- `wd_input_cg_tests` creates real CoreGraphics event objects and inspects
  their fields without calling `CGEventPost`. It passed in a graphical session
  and reports a skip when WindowServer is unavailable.

The tests do not type text or move the real cursor. Synthetic display counts
exercise the code paths only. Actual simultaneous streaming capacity depends
on the hardware and operating system. A separate Mac session with Accessibility
permission confirmed brightness changes on the active LG monitor.

### Checks still needed on physical devices

- Cross the top, middle and bottom of the 90° seam in both directions while
  holding a mouse button. Check for a second cursor and verify that Alt+Tab
  and Ctrl+Alt+F12 release pointer confinement.
- Mix 100%, 125% and 150% scaling, change the portrait offset, select text and
  drag a window across three monitors. Test the MacBook trackpad shortcuts
  during a drag and without Accessibility permission.
- Test typing with multiple input languages, Ctrl+Space if assigned to input switching,
  Command+C/V, Control+arrow keys, Mission Control and Spaces.
- Hold a key and a mouse button across Alt+Tab, network loss and client exit.
  Verify pointer release in relative mode.
- Test global shortcuts from another application, registration conflicts,
  Windows handling of Win and Alt, and Raw Input at 1000 Hz or higher.
- Confirm delivery of posted CoreGraphics events with permission granted and
  the transition to view-only mode after revocation. Check brightness key
  compatibility with other display management tools.
