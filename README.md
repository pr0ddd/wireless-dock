[![Wireless Dock. A MacBook, an extended Mac display and a Windows display side by side](docs/media/desk.jpg)](#demo)

<p align="center">
  <a href="#demo"><strong>Watch the 23-second demo</strong></a> &nbsp; · &nbsp;
  <a href="docs/guide.md">User guide</a> &nbsp; · &nbsp;
  <a href="https://github.com/pr0ddd/wireless-dock/releases">Releases</a> &nbsp; · &nbsp;
  <a href="#building-from-source">Build</a> &nbsp; · &nbsp;
  <a href="https://github.com/pr0ddd/wireless-dock/releases"><img src="https://img.shields.io/endpoint?url=https://raw.githubusercontent.com/pr0ddd/wireless-dock/badges/downloads.json" alt="Installer downloads" title="macOS DMG and Windows setup EXE downloads across all releases" align="middle" /></a>
</p>

**Wireless Dock** lets a MacBook use the monitors already connected to a Windows PC.
Choose which screens extend macOS and which keep Windows. Move between the two
computers with the MacBook keyboard and trackpad. The cables stay in place.

## Demo

https://github.com/user-attachments/assets/fc5e32ba-2059-4f7f-97ce-e743b4e7870f

## Set up your desk

The packaged host requires **macOS 27.2 or later on Apple silicon**. The client
requires **Windows 11 x64**, hardware video decoding and the
[Visual C++ x64 runtime](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist).
Use a trusted local network. Start with wired Ethernet when using multiple screens.
The host and client include the parts of Sunshine and Moonlight they need.

1. **On the Mac**, open the [host DMG](https://github.com/pr0ddd/wireless-dock/releases/latest), install Wireless Dock Host and allow screen recording. Reopen the app if prompted.
2. **On the PC**, run the [Windows setup EXE](https://github.com/pr0ddd/wireless-dock/releases/latest). Choose [automatic connection at sign-in](docs/guide.md#start-when-you-sign-in) if desired. A portable ZIP is also available.
3. **Pair once.** Open **Wireless Dock** from the Windows Start menu, choose **Connect** and enter the PIN displayed on the PC into the prompt on the Mac.
4. **Back on the Mac**, right-click the menu bar icon. Select a display, choose **macOS** or **Windows** under **Source**, then click **Apply** and **Connect**.

[First connection and permissions](docs/guide.md#setup) · [Automatic startup](docs/guide.md#start-when-you-sign-in) · [Windows lock and resume](docs/windows-desktop.md)

## Choose a source for each monitor

In this example, the laptop and two landscape monitors run macOS. The vertical
display stays on Windows. The selected center screen uses a 120 FPS target and
60 Mbps. Change its settings individually or use **All streams…** for a group.

[![Three monitors and a MacBook in the Wireless Dock settings editor](docs/media/studio.png)](docs/media/studio.png)

[Two screens](docs/media/displays.png) · [Windows controls](docs/media/windows.png) · [Light appearance](docs/media/light.png) · [Trackpad and keyboard](docs/media/input.png)

| What you want to do | Where to start |
| --- | --- |
| Move the pointer into Windows | Enable **Permissions → Allow Windows control** in the PC tray and **Control from Mac** on the display. Allow Accessibility on the Mac. |
| Bring a hidden Windows window here | Select it with **Option + Tab**, then press **Command + Shift + Return** on the destination display. |
| Change a monitor’s brightness | Click the connected Mac menu bar icon. DDC/CI support is required. |
| Copy text, images or files | Enable sharing on both devices. For files, pause at the top center of the screen and release on the destination label. |
| Get back to the Mac | Cross the shared edge, press **Control + Option + Esc** or double-tap **Esc**. |

[Workspaces and shortcuts](docs/guide.md#workspaces) · [Brightness](docs/guide.md#brightness) · [File sharing](docs/guide.md#keyboard-clipboard-and-files)

## Before you install

This is an early release. Test a single display first. The native host uses the
private macOS virtual display API. A system update can affect compatibility.
Windows must be signed in and unlocked for input. The app cannot enter a
password or PIN at the Windows sign-in screen.

Keep port 49829 on the trusted LAN. Grant input and clipboard access only to a
paired computer you control. [Privacy and reporting](SECURITY.md)

## Building from source

The checkout includes [the source subsets of all three forks](third_party/README.md).
Build both applications from the same revision. [VERSION](VERSION) supplies the
product version and build number for Windows, macOS and the Control Center extension.

[macOS build](BUILD_MACOS.md) · [Windows build](BUILD_WINDOWS.md) · [Architecture](ARCHITECTURE.md) · [Benchmarks](benchmarks/README.md) · [Contributing](CONTRIBUTING.md)

## License

Wireless Dock code is licensed under [GPL-3.0-only](LICENSE). Upstream code
retains its own notices and permissions. See [source credits](third_party/README.md)
and [runtime notices](licenses/NOTICE.txt).
