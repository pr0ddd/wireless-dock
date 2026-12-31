# Windows desktop availability and power

The paired Windows agent runs in the signed-in user's session. Its settings
connection can stay online while Windows is locked. Display presentation and
input require an interactive console desktop. The agent cannot sign in, unlock
Windows or control the lock screen.

## What happens during a transition

| State | Connect command | Input and power |
| --- | --- | --- |
| Before sign-in, agent offline | With one paired PC, the Mac waits up to five minutes after a user request. A second click cancels | No presentation, input or power request |
| Settings link only | Starts the selected profile | No request to keep displays on |
| Windows locked | Queues one start in memory. Cancel removes it | No Windows control or power request |
| Unlock with a queued start | Refreshes the inventory and validates the current profile before starting | Presentation acquires the power request |
| Lock during an active session | Keeps the connection when available | Releases local input ownership and both power requests |
| Return to an active session | Checks outputs and requests fresh input bindings | Reacquires power if the session is still presenting |
| Released presentation, disconnect or exit | Disconnect and exit also cancel a pending start | Releases power |

The [Mac panel bridge](../shared/panel_bridge.cpp) consumes a pending request
once, on the first valid settings snapshot from the same paired PC. A change
of trust, expiry, cancellation or quitting the host clears the request.
An automatic recovery after connection loss keeps its original deadline
through a lock. A new explicit connection request can still wait for unlock.
Starting a host without a user request leaves the session idle.

The [Windows adapter](../windows-client/windows_desktop.cpp) subscribes to
[session changes](https://learn.microsoft.com/en-us/windows/win32/termserv/wm-wtssession-change)
and checks that the default input desktop is accessible in the active console
session. Unlock can precede desktop readiness. A retry with backoff covers
that gap and startup before notification registration succeeds.

When a validated connection starts while the console displays are off,
the agent requests a single display wake before negotiating the streams.
This lets Windows enumerate the outputs before full-screen playback.

The [session state](../windows-client/desktop_session.hpp) requests power only
while the desktop is available and the client is presenting. Windows receives
both [display and system requests](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-powersetrequest).
The fallback uses [thread execution state](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-setthreadexecutionstate).
Neither changes the power plan. Manual sleep, screen locking, device policy
and monitor firmware can still interrupt a session.

## Checks on a paired Mac and PC

Use an interactive Windows console with `WirelessDockClient.exe --tray`. For
pointer checks, configure one Windows output and allow control for the paired
Mac. Keep the two machines awake until the power test. Start with the settings
link online and the displays disconnected.

1. **Cancel before unlock.** Lock Windows, click Connect on the Mac and check
   for “Waiting for Windows to unlock…”. Cancel on the Mac. Unlock Windows
   locally. The agent should stay idle.
2. **Connect once.** Repeat without cancelling. Unlock Windows. Expect one
   connection using the current inventory, or a specific profile error if
   the displays cannot be mapped. Disconnect, then lock and unlock again.
   The previous request must not replay.
3. **Restore input.** While controlling the Windows display from the Mac,
   lock Windows locally. The pointer should return to the Mac. Unlock Windows,
   cross the same edge again and verify motion, typing, clicking and release
   of modifiers. Repeat while changing one display's frame rate. A late update
   acknowledgment must not leave the workspace disabled.
4. **Disconnect during lock.** Lock during a live session. Disconnect from
   the Mac and unlock Windows. Expect no presentation, reconnect or stale
   input. If the machine slept and the network was lost, check the configured
   reconnect grace period separately.
5. **Observe idle power.** Compare [`powercfg /requests`](https://learn.microsoft.com/en-us/windows-hardware/design/device-experiences/powercfg-command-line-options#requests)
   before connecting, during presentation and after disconnecting. Look for
   the Wireless Dock process under DISPLAY and SYSTEM only during presentation.
   Use the existing display timeout. Work on the Mac without generating local
   PC input for longer than that timeout. The screens should remain on. After
   disconnecting, confirm normal idle behavior with no other active requests.
   If Windows locks sooner by policy, the test has reached the lock case.

The client logs desktop transitions under
`%LOCALAPPDATA%\WirelessDock\WirelessDockClient\client.log` in UTC. Compare
them with display inventory and signal-mode entries. A physical monitor's
“Out of range” warning requires a separate check of its output mode. The
stream's frame rate alone cannot establish that mode.

The portable `desktop_session` test covers queuing, cancellation, duplicate
notifications, power lifetime and shutdown. It cannot verify delivery of
Windows messages, the physical display or OS power policy.
