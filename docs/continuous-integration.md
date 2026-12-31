# Continuous integration

The [build workflow](../.github/workflows/build.yml) runs for pushes to main, feature and release branches, version tags, pull requests into main and manual dispatch. Jobs use separate hosted machines, read-only repository access and pinned action revisions. Each job has a timeout. Newer runs on the same ref cancel earlier ones.

| Job | Build and test | Output |
| --- | --- | --- |
| macOS 26, Apple silicon | Homebrew Qt, OpenSSL and FFmpeg. CMake, CTest, Control Center extension and packaged app startup check. | Ad hoc development DMG with a separate identity |
| Windows Server 2022, x64 | MSVC 2022, Qt 6.8.1 and the pinned Moonlight SDK. CTest, Qt deployment and checksum-checked Inno Setup 7.1.1. | Test installer EXE and portable ZIP |

Artifacts are named by commit and retained for seven days. The Windows test build shares the application's settings namespace. Use a disposable Windows profile when testing it. The workflow never publishes a release, submits a DMG to Apple or receives a private signing key.

## Local equivalent

On a Mac with the [build dependencies](../BUILD_MACOS.md), run `scripts/build-macos.sh`. On Windows, use the [Windows build prerequisites](../BUILD_WINDOWS.md) and run the test-enabled build from a new checkout.

```powershell
.\scripts\build-windows.ps1 -QtRoot "C:\Qt\6.8.1\msvc2022_64" -FetchDependencies -Generator "Visual Studio 17 2022" -RunTests -Installer -IsccPath "C:\Program Files\Inno Setup 7\ISCC.exe"
```

For a local SDK, replace `-FetchDependencies` with `-DepsRoot` and the path to the verified SDK. The CI-specific wrapper uses the installation prefix provided by the Qt action, sets up Inno in the runner's temporary folder and invokes the same packaging script. Use `actionlint .github/workflows/build.yml` to validate workflow syntax locally.

The [release checklist](RELEASING.md) covers physical monitors, pairing, signing and manual publication. Hosted runner results cannot establish monitor behavior, input latency, notarization or signed update installation.
