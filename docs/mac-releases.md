# macOS releases

Keep the bundle identifier `local.wirelessdock.Host` and the same Apple
Developer team across releases. Switching from an ad hoc build may require
fresh consent for Keychain, Screen Recording and Accessibility. Install the
signed version in Applications after ending the current session.

## Sign

Use the [Mac build prerequisites](../BUILD_MACOS.md) and a valid Developer ID
Application identity in the signing user's Keychain. Set `WD_TEAM_ID` in the
release shell. Increase `WD_BUILD_NUMBER` for each release.

```sh
export WD_TEAM_ID="<your Apple team ID>"
export WD_BUILD_NUMBER=2
scripts/build-macos.sh --release
```

The build checks for one matching identity, signs libraries and frameworks
before the application, enables Hardened Runtime and requests secure timestamps.
It verifies the application and runs an offline panel smoke test. The signed
image goes into `dist/releases`. The installed app stays untouched.

## Notarize

Set `WD_NOTARY_PROFILE` to an existing notarytool Keychain profile, or use
`WD_NOTARY_KEY` for the path to the API key, `WD_NOTARY_KEY_ID` for its ID
and `WD_NOTARY_ISSUER` for a team key's issuer. Keep private keys outside the
checkout. Never paste key contents into scripts or documentation.

```sh
scripts/notarize-macos.sh dist/releases/WirelessDock-Host-0.1.0-2-arm64.dmg
```

This step submits the signed DMG to Apple and waits for acceptance. Repeating
the command with the same image resumes a pending submission using the receipt
in `build/notary`. On acceptance, it staples and validates the ticket, runs
Gatekeeper assessment and writes a checksum for the final DMG.

Before upgrading a working desk, check the app inside the image as well.
Use `codesign --verify --deep --strict` and
`spctl --assess --type execute --verbose=2` on its path. Compare the output
of `codesign -d -r-` with the previous Developer ID build.

[Code signing](https://developer.apple.com/documentation/xcode/creating-distribution-signed-code-for-the-mac/) ·
[Notarization](https://developer.apple.com/documentation/security/customizing-the-notarization-workflow) ·
[Code identity](https://developer.apple.com/documentation/technotes/tn3127-inside-code-signing-requirements)
