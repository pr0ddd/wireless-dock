# macOS releases

Keep the bundle identifier `local.wirelessdock.Host` and the same Apple
Developer team across releases. Switching from an ad hoc build may require
fresh consent for Keychain, Screen Recording and Accessibility. Install the
signed version in Applications after ending the current session.
Replace the installed copy in place on subsequent updates. Keep the
development app in a separate location. Its bundle ID, Keychain account
and trusted devices are independent of the signed host.

## Sign

Use the [Mac build prerequisites](../BUILD_MACOS.md) and a valid Developer ID
Application identity in the signing user's Keychain. Set `WD_TEAM_ID` in the
release shell. Increment the build after the plus sign in the shared `VERSION` file for each release.

```sh
export WD_TEAM_ID="<your Apple team ID>"
scripts/build-macos.sh --release
```

The build checks for one matching identity, signs libraries and frameworks
and the sandboxed DockControls extension before the application, enables
Hardened Runtime and requests secure timestamps.
It verifies the application and runs an offline panel smoke test. The signed
image goes into `dist/releases`. The installed app stays untouched.

## Notarize

Set `WD_NOTARY_PROFILE` to an existing notarytool Keychain profile, or use
`WD_NOTARY_KEY` for the path to the API key, `WD_NOTARY_KEY_ID` for its ID
and `WD_NOTARY_ISSUER` for a team key's issuer. Keep private keys outside the
checkout. Never paste key contents into scripts or documentation.

```sh
scripts/notarize-macos.sh dist/releases/WirelessDock-Host-0.1.0-52-arm64.dmg
```

This step submits the signed DMG to Apple and waits for acceptance. Repeating
the command with the same image resumes a pending submission using the receipt
in `build/notary`. On acceptance, it staples and validates the ticket, runs
Gatekeeper assessment and writes a checksum for the final DMG.

Before upgrading a working desk, check the app inside the image as well.
Use `codesign --verify --deep --strict` and
`spctl --assess --type execute --verbose=2` on its path. Compare the output
of `codesign -d -r-` with the previous Developer ID build. The same
[designated requirement](https://developer.apple.com/library/archive/documentation/Security/Conceptual/CodeSigningGuide/AboutCS/AboutCS.html)
lets the system recognize successive releases as the same app.
The packaging test checks the account name and settings namespace without
accessing credentials. Test the actual upgrade on a paired machine before
assuming that existing privacy approvals will carry over.

## Update in place

For an existing Developer ID installation, run a preflight with the current
host still open. Use the actual path of the installed app.

```sh
image=dist/releases/WirelessDock-Host-0.1.0-52-arm64.dmg
host="/Applications/Wireless Dock Host.app"
scripts/update-macos.sh --check "$image" "$host"
```

After a successful check, disconnect the displays and quit the host.

```sh
scripts/update-macos.sh "$image" "$host"
open "$host"
```

The script verifies the DMG, Gatekeeper assessment, app signature, team,
designated requirement and build number. It prints the rollback path and
leaves pairing records and macOS permissions untouched. A first installation
or a migration from an ad hoc build uses the signed DMG directly.

[Code signing](https://developer.apple.com/documentation/xcode/creating-distribution-signed-code-for-the-mac/) ·
[Notarization](https://developer.apple.com/documentation/security/customizing-the-notarization-workflow) ·
[Code identity](https://developer.apple.com/documentation/technotes/tn3127-inside-code-signing-requirements)
