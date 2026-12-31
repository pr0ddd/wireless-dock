#!/usr/bin/env python3
"""Pin the release verification key or sign a checked pair using local OpenSSL 3."""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]
PIN = ROOT / "shared/updates/public-key.hex"
ED25519_SPKI = bytes.fromhex("302a300506032b6570032100")


def public_bytes(openssl, private):
    encoded = subprocess.check_output([openssl, "pkey", "-in", str(private), "-pubout", "-outform", "DER"])
    if not encoded.startswith(ED25519_SPKI) or len(encoded) != len(ED25519_SPKI) + 32:
        raise SystemExit("Expected an Ed25519 signing key.")
    return encoded


def sign(openssl, private, public, folder):
    digest_list = folder / "SHA256SUMS"
    output = folder / "SHA256SUMS.sig"
    if output.exists() or output.is_symlink() or digest_list.is_symlink():
        raise SystemExit("Use a fresh release folder without a previous signature or linked manifest.")
    subprocess.run([sys.executable, str(ROOT / "scripts/check-release.py"), str(folder),
                    "--require-installer", "--require-notices"], check=True)
    version = (ROOT / "VERSION").read_text().strip().replace("+", "-")
    with tarfile.open(folder / f"WirelessDock-source-{version}.tar.gz", "r:gz") as source:
        name = PIN.relative_to(ROOT).as_posix()
        if name not in source.getnames() or source.extractfile(name).read() != PIN.read_bytes():
            raise SystemExit("The release source must contain the same public key as the signer.")
    with tempfile.TemporaryDirectory() as tmp:
        pub = Path(tmp) / "update.der"
        signature = Path(tmp) / "signature"
        pub.write_bytes(public)
        original = hashlib.sha256(digest_list.read_bytes()).digest()
        subprocess.run([openssl, "pkeyutl", "-sign", "-rawin", "-inkey", str(private),
                        "-in", str(digest_list), "-out", str(signature)], check=True)
        subprocess.run([openssl, "pkeyutl", "-verify", "-rawin", "-pubin", "-keyform", "DER",
                        "-inkey", str(pub), "-in", str(digest_list), "-sigfile", str(signature)], check=True)
        if hashlib.sha256(digest_list.read_bytes()).digest() != original or signature.stat().st_size != 64:
            raise SystemExit("The manifest changed or the signature was invalid.")
        with output.open("xb") as f:
            f.write(signature.read_bytes())
    print("Verified SHA256SUMS.sig. Attach it alongside SHA256SUMS.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--key", type=Path, required=True, help="Local Ed25519 key outside the checkout")
    parser.add_argument("--openssl", default=os.environ.get("OPENSSL", "openssl"))
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--pin", action="store_true", help="Write the public verification key once, before building")
    action.add_argument("--sign", type=Path, help="Sign final release files in this folder")
    args = parser.parse_args()
    exe = shutil.which(args.openssl)
    if not exe or not subprocess.check_output([exe, "version"]).startswith(b"OpenSSL 3."):
        parser.error("Use --openssl to select OpenSSL 3.")
    private = args.key.expanduser().resolve(strict=True)
    if private.is_relative_to(ROOT) or (args.sign and private.is_relative_to(args.sign.resolve())):
        parser.error("Keep the private key outside the repository and release assets.")
    if os.name == "posix" and private.stat().st_mode & 0o077:
        parser.error("The private signing file must be readable by the owner only.")
    public = public_bytes(exe, private)
    raw = public[len(ED25519_SPKI):].hex()
    if args.pin:
        with PIN.open("x", encoding="ascii") as output:
            output.write(raw + "\n")
        print("Public verification key pinned. Build both apps from this checkout.")
    else:
        if not PIN.is_file() or PIN.read_text(encoding="ascii").strip() != raw:
            parser.error("The private key does not match the pinned public key.")
        sign(exe, private, public, args.sign.resolve(strict=True))


if __name__ == "__main__":
    main()
