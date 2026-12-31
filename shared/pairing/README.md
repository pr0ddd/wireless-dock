# Wireless Dock pairing

The [fork sources](../../third_party/README.md) are included in this checkout.

The Windows client displays a four-digit PIN. Enter it on the Mac to authorize
the PC. One pairing covers all displays in the session. On later connections,
both endpoints check the saved certificate fingerprints.

The client uses the GameStream Gen 7 functions `LiAllocatePairingContext`
and `LiNextPairingStep` from `third_party/moonlight-common-c/src/Pairing.c`.
The server adapter in `third_party/sunshine/src/dock/pairing/server.cpp` follows the
pairing sequence in Sunshine's `nvhttp.cpp`.
The pairing target compiles Sunshine's `crypto.cpp`
directly. The three upstream repositories include GPLv3 license texts.
The Wireless Dock adapter files use `GPL-3.0-only`.

## Protocol

Both endpoints use [QSslSocket](https://doc.qt.io/qt-6/qsslsocket.html)
with the OpenSSL backend. Select `openssl` before creating any TLS objects.
The [transport](../transport.cpp) requires TLS 1.3 or later and asks both
peers to present a certificate. An unfamiliar certificate is provisional
during a manual pairing request. It grants no access to the display,
remote input or profile settings.

The endpoints exchange the query parameters of five `/pair` requests and
their XML responses over one bidirectional TLS connection. Wireless Dock
uses its own message framing, so both endpoints must run Wireless Dock.
The client selects Gen 7 explicitly and skips `/serverinfo`.

The exchange derives a key from the PIN and a random salt. Each side
issues a challenge, signs its own secret and verifies the peer's response.
The server checks the client certificate against the current TLS connection.
The client checks the server certificate before sending its challenge and
again when Moonlight emits the final `pairchallenge` request. The server
keeps the handshake state only for the lifetime of that connection.

## Local identities and trust

`loadIdentity("host")` and `loadIdentity("client")` return separate
`Identity` objects containing `cert` and `key`. Sunshine generates a
self-signed certificate and an RSA-3072 key when the account has no
identity. If the stored identity cannot be read or validated, startup
fails. The application preserves the existing record.

- On macOS, the [Keychain](https://developer.apple.com/documentation/security/adding-a-password-to-the-keychain)
  service is `org.wirelessdock.identity.v1`. The account name is the argument
  passed to `loadIdentity`. The signed Mac host uses `host`. Development builds
  use `host-development` and separate settings. The host checks for an existing
  instance before requesting its identity. Reconnecting individual displays
  does not read the Keychain again.
- On Windows, [DPAPI](https://learn.microsoft.com/en-us/windows/win32/api/dpapi/nf-dpapi-cryptprotectdata)
  protects the identity for the current user. The encrypted files are in
  the `identities` subdirectory of `QStandardPaths::AppLocalDataLocation`.
- The session managers store trusted peers' SHA-256 certificate fingerprints
  separately in QSettings under `trusted`. The host keeps a list of PCs.
  The client stores one host fingerprint. Automatic reconnection requires
  a previously trusted peer.

## Calling the pairing API

1. Call `generatePin()` on the client and keep the result as a string to
   preserve leading zeros. Use a fresh PIN for each attempt.
2. Create one `wd::pairing::Client` and one `wd::pairing::Server` on their
   respective endpoints. Pass each its local identity, the current socket's
   `peerCertificate()` and the PIN.
3. Call `Client::next()` without arguments to get the first request.
   Send each `Step::message` to the other endpoint and pass it to that
   endpoint's `next()`.
4. Only record a peer as trusted when the local step returns
   `Step::paired == true`. The server must still send its final nonempty
   message. The client finishes with an empty message.
5. On an exception, close the connection and discard both pairing contexts.
   Start a new attempt with a new PIN. Never log the PIN or handshake payloads.

The host (`third_party/sunshine/src/dock/host.cpp`) and
client (`third_party/moonlight-qt/app/dock/session/client.cpp`) session managers
handle timeouts, concurrent requests, retry limits, authorization, reconnection
and revocation. The host allows one control connection at a time, gives the
user 90 seconds to enter the PIN and spaces new pairing attempts at least
five seconds apart.

## Test on macOS

Run these commands from the `wireless-dock` root after preparing the
[build tree](../../BUILD_MACOS.md). The standalone target needs CMake 3.21+,
Qt 6.4+ with the OpenSSL plugin, OpenSSL 3, Expat, a C++20 compiler and the
included ENet and nanors sources.

```sh
cmake -S shared/pairing -B build/pairing -DCMAKE_BUILD_TYPE=Release \
  -DOPENSSL_ROOT_DIR="$(brew --prefix openssl@3)" -DBUILD_TESTING=ON
cmake --build build/pairing --parallel 4
ctest --test-dir build/pairing --output-on-failure
```

The [library tests](test.cpp) passed on arm64 with Qt 6.11.1 and OpenSSL
3.6.4 in Release and in Debug with AddressSanitizer and UndefinedBehaviorSanitizer.
They cover complete handshakes, including a PIN with leading zeros, and
rejection of incorrect PINs, malformed fields, repeated or out-of-order
messages, invalid signatures and mismatched certificates.

These tests use ephemeral identities and exchange messages in memory.
They open no sockets and leave system credential stores untouched.
The [loopback TLS test](../../tests/tls.cpp) exercises the network transport.
Verify Keychain and DPAPI persistence separately by restarting the installed
applications and reconnecting without a new PIN.
