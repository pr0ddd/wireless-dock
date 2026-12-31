# Preparing a paired release

Use one tag per public version. For example, `VERSION` containing `0.1.0+52`
produces the public tag `v0.1.0` and build number 52. A replacement public
release gets a new patch version. Both applications and DockControls must
be built from the same commit.

For managed updates, [pin the public verification key](updates.md#before-the-first-managed-release)
before building either app. The private key stays outside the checkout.

## Local checks

1. Review the complete source tree, reachable history, author addresses, notices, and all image and video frames. Exclude private keys, paired profiles, local logs, system screenshots and unpublished development history. Use a GitHub noreply commit address.
2. Run the tests on both platforms. Build the [Mac host](../BUILD_MACOS.md) and [Windows client](../BUILD_WINDOWS.md) from clean trees. Verify a real pair, permission prompts, lock and unlock, monitor hot-plug, cursor handoff, restart from the tray, per-display brightness, and transfers in both directions. Check the Windows taskbar and Alt+Tab.
3. For public binaries, inventory every bundled module, plugin, DLL and framework. Include its required notices, licenses and matching source or compliant source access. Record exact versions, configuration flags, patches and build scripts. Check the actual Qt and FFmpeg configurations. Follow [GNU GPL v3 sections 5 and 6](https://spdx.org/licenses/GPL-3.0-only.html), [Qt licensing guidance](https://www.qt.io/development/open-source-lgpl-obligations) and [FFmpeg distribution guidance](https://ffmpeg.org/legal.html). The source export covers this checkout. Third-party runtime source must be handled separately.
4. Review the public signer identity before signing. Complete the [macOS release checks](mac-releases.md), including notarization and stapling. Inspect Windows product metadata, publisher, icons and package contents. Do not distribute development images.
5. Test the [Windows installer](../BUILD_WINDOWS.md#optional-per-user-installer) in an isolated profile. Compare the installed payload with the extracted ZIP by SHA-256. Check each startup option and uninstall. Put the final DMG, installer EXE, portable ZIP and `WirelessDock-Notices-<version>-<build>.zip` in a fresh directory. From a clean checkout run the commands below. The checker uses Python 3 and `7zz` to read the property lists inside the DMG without launching either app.

```sh
python3 scripts/source.py --output dist/kit/WirelessDock-source-0.1.0-52.tar.gz
python3 scripts/check-release.py dist/kit --require-installer --require-notices
(cd dist/kit && shasum -a 256 -c SHA256SUMS)
```

The checker verifies package layout and versions, rejects excluded graphics and
debug components and compares Windows DLL and executable hashes against
`runtime-files.csv` in the notices archive. It cannot certify signing,
distribution rights or hardware behavior. For an isolated rehearsal only,
use `--development` with a versioned `WirelessDock-Host-Dev-0.1.0-52-arm64.dmg`.
Normal verification rejects that build.

## GitHub Releases

After approval, follow the [GitHub release workflow](https://docs.github.com/en/repositories/releasing-projects-on-github/managing-releases-in-a-repository).
For managed updates, [sign the finished checksum list](updates.md#for-each-managed-release)
and attach the detached `SHA256SUMS.sig` to the same release. Select the reviewed commit, create the matching tag, and use the
[release notes](releases/0.1.0.md). Pin setup and guide links to the reviewed
revision. Attach the applications, project source, notices and checksums.
Provide access to the matching dependency sources alongside the downloads.
Check the downloads, checksums and links as a user would. Keep unfinished
releases in draft. None of the local scripts creates a tag, pushes, or publishes.
