# Security and privacy

Use Wireless Dock only on a trusted local network. The Mac listens on port
49829. Discovery uses UDP. Streaming and settings use separate paired TLS
connections. Keep this port off the public internet.

- Approve pairing only when you can verify the PIN on the intended PC. The
  Mac stores its identity in Keychain. Windows uses a per-user identity protected by DPAPI.
- Keep **View only** enabled on the Mac unless you explicitly want PC input on the Mac. Allow Accessibility only for features you use.
- Windows control and sharing are separate permissions in the PC tray. A
  paired computer with input access can interact with your signed-in desktop.
  Turn off clipboard sync before copying sensitive information.
- Received files are copied into **Downloads/Wireless Dock**. Inspect them before opening.
- To revoke access, choose **Forget all clients** in the Mac menu or **Forget Mac** in the Windows setup app.

## Update checks

Starting with build 53, installed builds request the latest release metadata
from GitHub over HTTPS. Disable periodic requests in **Updates → Check daily
on GitHub**. A request exposes the connection's public IP and a generic
Wireless Dock user agent to GitHub. It carries no pairing or clipboard data.
Automatic package downloads are opt-in. The [update process](docs/updates.md)
requires a detached signature and checks both platform hashes. The user
confirms installation on each device.

## Reporting a problem

For a security report, use **Security → Report a vulnerability** on the
repository if available. If the private channel is unavailable, ask for a
private contact without posting technical details publicly. For routine bugs
include the versions, OS and minimal reproduction steps. Remove usernames,
addresses, serial numbers, PINs and desktop contents from anything you share.
Never attach pairing files, private keys or complete diagnostic directories.
