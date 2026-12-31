# Updates

The first build with this feature is 0.1.1+53. Install it manually on both computers once it is released. Build 52 has no updater.

## On your desk

- **Mac.** Option-right-click the Wireless Dock icon or use **…** in the brightness panel. Choose **Updates**.
- **Windows.** Right-click the tray icon and choose **Updates**. This is available in both setup and tray mode.
- Select **Check for Updates…** for an immediate check. **Check daily on GitHub** controls periodic checks. Installed builds check after a one-minute startup delay and then at most once per day. The portable client and the isolated Mac development host default to manual checks.
- With a verification key and the installed build, enable **Download updates automatically** to stage a verified package when the desk is idle. Leave this option off to download on demand. A check can run during a session. No background check restarts an app.
- Apply or discard pending settings, disconnect the displays, and choose **Install and Restart…**. Confirm on each computer separately. Windows must be unlocked. Pairing and sign-in preferences are retained.

The Mac development app, portable Windows client and builds without a verification key offer the GitHub release page for installation. An unsigned manifest never enables in-app installation. If the signatures or package digests disagree, the app stops and reports a verification error.

## What is verified

Each app reads the [latest stable release](https://api.github.com/repos/pr0ddd/wireless-dock/releases/latest) from the project. The parser checks the release owner and path, numeric version, increasing build number, exact platform filenames, asset sizes, digest metadata and upload status. Both the arm64 DMG and x64 setup EXE must be present in one release. An incomplete pair cannot start a managed update.

The release manager signs the exact bytes of `SHA256SUMS` with an offline Ed25519 key. Both apps use OpenSSL 3 to verify the detached `SHA256SUMS.sig` using the public key built into the app. Each signed manifest must match both platform assets. The release page supplies the data and the installed application supplies the trust anchor.

Each device downloads only its own installer. The client checks the length and SHA-256 digest while writing a temporary file and commits only a complete match. It checks the file again before launch. The Mac update helper additionally verifies Gatekeeper acceptance, Developer ID team, designated requirement and build number, keeps an inactive backup and relaunches the host. Windows setup waits for the running instance to exit, preserves optional shortcuts and restarts the previous tray or editor mode. The updater signature is independent of Windows Authenticode.

## Before the first managed release

Pick a local, access-controlled folder outside the repository and all release directories. Keep an encrypted backup of the private key offline. Use OpenSSL 3 and a strong passphrase entered at the terminal. The following example is a one-time operation on the maintainer's Mac.

```sh
export OPENSSL="$(brew --prefix openssl@3)/bin/openssl"
umask 077
mkdir -p "$HOME/.wireless-dock-signing"
key="$HOME/.wireless-dock-signing/updates.pem"
test ! -e "$key" && "$OPENSSL" genpkey -algorithm ED25519 -aes-256-cbc -out "$key"
python3 scripts/sign-updates.py --key "$key" --pin
```

Review and commit only `shared/updates/public-key.hex`. Build both apps from that revision. The private key stays off GitHub, out of the checkout and out of CI. Never substitute a test key for the production pin. Replacing the pin alone cannot update existing installations. Loss of the signing key requires a manually verified new installation.

## For each managed release

1. Bump both the public version and the build in `VERSION`. Finish the [paired release checks](RELEASING.md). Use a production DMG signed and notarized by Apple, the final installer and portable ZIP, a source export containing the public pin and the matching notices.
2. On the maintainer's machine, sign the final kit. The command reruns package verification, regenerates the checksum list and verifies the detached signature. It refuses to overwrite an existing signature.

```sh
export OPENSSL="$(brew --prefix openssl@3)/bin/openssl"
python3 scripts/sign-updates.py --key "$HOME/.wireless-dock-signing/updates.pem" --sign dist/kit
(cd dist/kit && shasum -a 256 -c SHA256SUMS)
```

3. Attach all seven files to the same GitHub release. The signature is a separate 64-byte file. It is not listed inside the file it signs. Publish the release as latest only after checking every download and both platform updates on a test pair.

CI produces development artifacts only. Protect the signing key and review the exact code, build outputs and dependency notices before signing.
