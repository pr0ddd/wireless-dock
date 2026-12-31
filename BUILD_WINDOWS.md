# Build Wireless Dock for Windows 11 x64

The Windows client pairs with a Wireless Dock host on macOS. It uses its own executable and profile. Existing Sunshine and Moonlight installations keep their settings, so a separate Sunshine server on the PC can continue streaming games to a TV.

## Prepare the source tree

Run the build commands from the directory that contains `CMakeLists.txt`, `windows-client` and `scripts`. The build requires the Wireless Dock versions of `third_party/sunshine`, `third_party/moonlight-qt` and `third_party/moonlight-common-c`, including the bundled `enet` and `nanors` dependencies of `moonlight-common-c`.

The required fork sources are part of this checkout under `third_party/`. No fork restore or submodule download is required. To move committed code to another machine, run `python3 scripts/source.py` from the repository root and copy the resulting archive.

## Build with a prepared SDK

If the workspace already includes a sibling `deps\env.cmd`, open **Command Prompt** and use the following layout as an example. Adjust the root directory to match your checkout.

```bat
cd /d C:\dev\WirelessDock\src
call ..\deps\env.cmd
powershell.exe -NoProfile -File .\scripts\build-windows.ps1
```

The environment script is local to the prepared workspace. It configures MSVC x64, CMake, Ninja, Qt, OpenSSL, Expat and FFmpeg for the current shell and its child processes. It leaves the system `PATH` unchanged.

## Build on a new PC

Install Visual Studio 2022 Build Tools with **Desktop development with C++** and the Windows SDK, CMake 3.24 or later, Ninja, and an x64 MSVC build of Qt. The tested version is Qt 6.8.1. A compatible newer version should also work. Include Widgets, Network, Multimedia, QML, Quick, Quick Controls 2, the Basic style, Quick Layouts and the OpenSSL plugin at `plugins\tls\qopensslbackend.dll`. Add Qt Test for the UI tests.

Open an **x64 Native Tools Command Prompt for VS 2022** and run the build script with Windows PowerShell 5.1 or later. If your organization restricts PowerShell, follow its approved process for running signed scripts.

```bat
powershell.exe -NoProfile -File .\scripts\build-windows.ps1 -QtRoot C:\Qt\6.8.1\msvc2022_64 -FetchDependencies
```

`-FetchDependencies` downloads `Windows-x64.zip` from the [Moonlight v26 dependency release](https://github.com/moonlight-stream/moonlight-qt-deps/releases/tag/v26). Before extraction, the script checks the archive against the pinned SHA-256 digest `7fc1af71c1bf1bc04ea2824c19f2f9dadb38c46d0c3a00593809794071d11696`.

Save the `msvc-x64` path printed after `Verified Moonlight SDK`. On subsequent builds, pass that path with `-DepsRoot` in place of `-FetchDependencies`. The SDK contains headers in `include`, MSVC import libraries in `lib` and runtime DLLs in `bin`. The script reads `QTDIR` and `WD_DEPS` when you omit `-QtRoot` and `-DepsRoot`.

### Build and package locations

The script builds the Release configuration of `WirelessDockClient` with tests disabled by default. Pass `-RunTests` to build and run the test suite before packaging, as in [continuous integration](docs/continuous-integration.md). Use a new `-BuildDir` when changing the generator, Qt version or SDK to avoid reusing incompatible CMake cache entries.

| Generator | Default executable |
| --- | --- |
| Ninja (default) | `build\win\windows-client\WirelessDockClient.exe` |
| `-Generator "Visual Studio 17 2022"` | `build\win\windows-client\Release\WirelessDockClient.exe` |

To package an existing build, pass `-ClientExe` with the path to `WirelessDockClient.exe`. The packaging step still requires Qt and the dependency SDK.

Each run creates a timestamped directory under `dist\windows-x64`. It contains the `WirelessDockClient` folder and `WirelessDockClient-<version>-<build>-x64.zip`. Use `-OutputDir` to change the base directory. The script prints the ZIP's SHA-256 digest.

**Copy the entire client folder.** [windeployqt](https://doc.qt.io/qt-6/windows-deployment.html) scans `windows-client\ui` for QML imports and packages the Qt Quick modules, Windows platform plugin and TLS plugin. The script adds the decoding and pairing DLLs. Qt Multimedia can require its own FFmpeg DLLs alongside Moonlight's `avcodec-63.dll`. Keep both sets if their ABI versions differ.

The package uses the system graphics stack. It omits the Windows SDK shader compilers, the software OpenGL fallback and QML debugging plugins. Use a fresh staging directory to avoid carrying over files from older packages.

A PC without the development tools may need the [Microsoft Visual C++ Redistributable for x64](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist). The package does not install this runtime.

## Optional per-user installer

Use [Inno Setup 7](https://jrsoftware.org/inno-setup/downloads) for the native x64 installer. Pass `-Installer` and the path to `ISCC.exe`. This example uses a prepared command prompt and a previously built Ninja executable.

```bat
powershell.exe -NoProfile -File .\scripts\build-windows.ps1 -ClientExe .\build\win\windows-client\WirelessDockClient.exe -Installer -IsccPath "C:\Program Files\Inno Setup 7\ISCC.exe"
```

The script places `WirelessDockSetup-<version>-<build>-x64.exe` beside the ZIP and prints its SHA-256 digest. The [installer script](scripts/wireless-dock.iss) uses [per-user installation](https://jrsoftware.org/ishelp/topic_setup_privilegesrequired.htm) and defaults to `%LOCALAPPDATA%\Programs\Wireless Dock`. It adds a Start menu entry. The desktop shortcut, sign-in shortcut, automatic connection and launch after installation are optional. The installer leaves services and network rules unchanged.

To package the exact portable build again, verify the ZIP against `SHA256SUMS`, extract it into an empty folder and run the following from the source root with Inno Setup 7 on `PATH`. Use the version and build from `VERSION`.

```powershell
$stage = (Resolve-Path .\WirelessDockClient).Path
$version, $build = (Get-Content .\VERSION -Raw).Trim().Split('+')
ISCC.exe "/DStageDir=$stage" "/DOutDir=$PWD" "/DAppVersion=$version" "/DBuildNumber=$build" .\scripts\wireless-dock.iss
```

Uninstalling preserves the profile and DPAPI-protected identity. To revoke trust, unpair the devices in the client and on the Mac. Before distributing an installer, review the notices and licenses for Qt, FFmpeg, dav1d, OpenSSL and Expat, provide the complete corresponding source code and sign the package.

## Pair the client and start the tray agent

1. Launch the packaged client without arguments in an interactive Windows desktop session. Leave the host field empty for UDP discovery on the local subnet, or enter the Mac's LAN address. The default port is 49829 for both TCP/TLS and UDP discovery. Leave UPnP and router port forwarding off.
2. Select the displays, connect and enter the PIN shown by Windows on the Mac. Start with HEVC. The client can reconnect with its paired identity after the initial setup.
3. For background operation, quit the interactive client and run `WirelessDockClient.exe --tray`. The agent opens the settings connection to the paired Mac and waits for a request to stream. Add `--connect` to explicitly request a one-time start. This consumes the first authenticated settings connection within the normal startup deadline. A later reconnection leaves the session idle. The tray menu shows the paired endpoint and connection state, **Permissions**, **Restart Wireless Dock** and **Quit**. It offers **Disconnect displays** during a session and **Cancel connection** during startup. The Windows QML editor stays unloaded in tray mode.

To start the agent at sign-in, run the following command from the source root in PowerShell. Use the actual path to the packaged executable.

```powershell
.\scripts\windows-login.ps1 -ClientExe 'C:\path\to\WirelessDockClient.exe'
```

The script creates and verifies `Wireless Dock.lnk` in the current user's Startup folder with the argument `--tray`. Add `-Connect` to connect automatically or `-Connect:$false` to disable autoconnect. Omitting the flag preserves an existing shortcut’s choice. Run it again with the new executable path after moving the package. To disable startup, open `shell:startup` and remove that shortcut. The script requires no elevation and creates no service, scheduled task or firewall rule.

## Verify the build

### Automated tests and decoder checks

Use a separate build directory. In a prepared x64 command prompt, set `QTDIR` to the Qt prefix and `WD_DEPS` to the verified SDK directory if the environment script has not already done so.

```bat
set "PATH=%WD_DEPS%\bin;%QTDIR%\bin;%PATH%"
cmake -S . -B build\win-tests -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DWD_RENDER_TESTS=ON "-DCMAKE_PREFIX_PATH=%QTDIR%;%WD_DEPS%" "-DOPENSSL_ROOT_DIR=%WD_DEPS%" "-DWD_FFMPEG_ROOT=%WD_DEPS%"
cmake --build build\win-tests --parallel 4
ctest --test-dir build\win-tests --output-on-failure
build\win-tests\third_party\moonlight-qt\app\dock\wd_render_test.exe
build\win-tests\third_party\moonlight-qt\app\dock\wd_render_test.exe --hevc
```

The pairing and TLS tests use temporary identities and loopback connections. Both decoder commands run without windows. Use `--show` only in an interactive desktop session. Look for `D3D11VA`, the NVIDIA adapter name and `hardware true` on each track.

The first decoder command uses H.264, HEVC and AV1 test frames. The second runs three HEVC decoders. These checks cover Windows decoding. Streaming AV1 from a Mac also requires a hardware AV1 encoder on the host.

### Interactive checks

- Extract the portable ZIP into a clean folder and launch the client from a normal Windows shell without the SDK on `PATH`. Check the packaged DLLs and plugins.
- Start with two displays, then add a third. Check each window's monitor assignment, the portrait screen's negative Y coordinate, mixed DPI scaling, cross-screen dragging, multiple keyboard layouts, audio playback and frame delivery to unfocused windows. Verify that only one audio stream plays.
- Check that only the tray icon is present and the stream windows never appear in Alt+Tab. Check every taskbar while streaming, after Alt+Tab and after returning to the Mac. Test unplugging and reconnecting a monitor during a session. An idle client should stay idle when the display inventory changes.
- Check the default shortcuts. **Ctrl+Alt+F12** switches control, **Ctrl+Alt+F11** connects or disconnects, **Ctrl+Alt+F10** opens statistics and **Ctrl+Alt+F9** opens settings.
- Verify reconnection without another PIN, recovery after a short network interruption, release of input control on disconnect and revocation of trust. See the [monitor brightness guide](windows-client/brightness/README.md) for separate DDC/CI checks.
- Record the driver and Qt versions, network conditions, per-track measurements, failures and successful checks in a local test log. Exclude PINs, keys and desktop images.

### Isolated development client

Configure a separate build directory with `-DWD_DEVELOPMENT_CLIENT=ON`
to test against Wireless Dock Host Dev. This client uses its own pairing,
permissions and settings under WirelessDockClientDev. It shares the instance
lock with the regular client. Quit the active client before testing.
The default build continues to use the original profile.

### Desktop, input and diagnostics

See [Windows desktop lifecycle](docs/windows-desktop.md) for queued starts,
unlock recovery and power checks. To troubleshoot a monitor warning, compare
the role and GDI device in the local client log with the **Display signal**
entry from Windows. This is the reported video timing when a binding is
checked. A connected target does not prove that the panel shows a picture.

With `BUILD_TESTING=ON`, build `wd_client_trial` for the two-machine test
driver and `wd_client_benchmark` for rate studies. The distributable client
does not include these entry points.

## Recorded Windows checks, December 21, 2026

The original Windows build used MSVC 19.44, Windows SDK 10.0.26100.0, CMake 3.31.6, Ninja 1.12.1, Qt 6.8.1 and Moonlight SDK v26. The checks confirmed Qt TLS with OpenSSL 3.5.10, Expat 2.11.0 and D3D11VA device creation.

On an NVIDIA GeForce RTX 4090, both decoder commands passed. Each track decoded one 720p fixture in hardware and deliberately discarded one frame sent before the first IDR. These headless checks did not measure sustained presentation rate, latency or image quality.

Windows PowerShell 5.1 parsed the script. Packaging an existing client with `-ClientExe` and `windeployqt` produced a ZIP whose extracted executable matched the original SHA-256 digest. The TLS and D3D11VA checks and the mixed-codec test passed with `PATH` restricted to the extracted package and system directories. An incomplete `--trial` command returned the expected exit code 2.

### Installer verification for build 52

Inno Setup 7.1.1 packaged the same 159 files as the portable ZIP. All 159 installed files matched the ZIP by SHA-256. An isolated setup with redirected shortcut folders exercised sign-in with and without automatic connection, removal of optional shortcuts and uninstall. On a paired PC, the installed tray agent reconnected and presented two displays using hardware decoding. See the [benchmarks](benchmarks/README.md) for earlier session and display tests.
