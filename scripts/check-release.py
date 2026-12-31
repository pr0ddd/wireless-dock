#!/usr/bin/env python3
"""Check a local Mac/Windows kit and write SHA256SUMS. No uploads."""
import argparse
import csv
import hashlib
import io
from pathlib import Path
import plistlib
import re
import struct
import subprocess
import tarfile
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def verify_mac(image, product, build, dev):
    name = "Wireless Dock Host Dev.app" if dev else "Wireless Dock Host.app"
    bundle = "local.wirelessdock.Host" + (".Development" if dev else "")
    base = f"Wireless Dock/{name}/Contents"
    identifiers = {
        f"{base}/Info.plist": bundle,
        f"{base}/PlugIns/DockControls.appex/Contents/Info.plist": bundle + ".Brightness",
    }
    with tempfile.TemporaryDirectory() as out:
        subprocess.run(["7zz", "x", "-bd", f"-o{out}", str(image), *identifiers],
                       stdout=subprocess.DEVNULL, check=True)
        for part, identifier in identifiers.items():
            path = Path(out, part)
            require(path.is_file() and not path.is_symlink(), f"Missing {part}")
            with path.open("rb") as stream:
                info = plistlib.load(stream)
            require(info.get("CFBundleIdentifier") == identifier, "Wrong Mac bundle variant")
            require(info.get("CFBundleShortVersionString") == product and
                    str(info.get("CFBundleVersion")) == build, f"Version mismatch in {part}")


def verify_windows(archive, product, build):
    with zipfile.ZipFile(archive) as kit:
        files = {path.replace(chr(92), "/"): path for path in kit.namelist()}
        require(len({p.casefold() for p in files}) == len(kit.namelist()), "Duplicate Windows entries")
        excluded = {"d3dcompiler_47.dll", "dxcompiler.dll", "dxil.dll", "opengl32sw.dll"}
        for path in files:
            require(path.startswith("WirelessDockClient/") and ".." not in path.split("/"),
                    "Unexpected ZIP layout")
            parts = path.casefold().split("/")
            require(parts[-1] not in excluded and "qmltooling" not in parts
                    and not parts[-1].startswith("qmldbg_"), f"Unexpected deployment item: {path}")
        for part in ("LICENSE.txt", "licenses/NOTICE.txt", "windows-login.ps1",
                     "platforms/qwindows.dll", "tls/qopensslbackend.dll",
                     "WirelessDockClient.exe"):
            require("WirelessDockClient/" + part in files, f"Missing {part}")
        require(kit.testzip() is None, "Damaged Windows ZIP")
        data = kit.read(files["WirelessDockClient/WirelessDockClient.exe"])
        runtime = {path: hashlib.sha256(kit.read(raw)).hexdigest() for path, raw in files.items()
                   if path.lower().endswith((".exe", ".dll"))}
    verify_executable(data, product, build, "client")
    return runtime


def verify_executable(data, product, build, label):
    require(len(data) >= 64 and data.startswith(b"MZ"), f"Invalid Windows {label}")
    offset, = struct.unpack_from("<I", data, 0x3c)
    require(data[offset:offset + 6] == b"PE\0\0\x64\x86", f"Expected x64 Windows {label}")
    header = struct.pack("<II", 0xFEEF04BD, 0x00010000)
    require(data.count(header) == 1 and data.index(header) + 24 <= len(data),
            f"Missing or ambiguous Windows {label} version block")
    major, minor, patch = map(int, product.split("."))
    expected = ((major << 16) | minor, (patch << 16) | int(build))
    versions = struct.unpack_from("<4I", data, data.index(header) + len(header))
    require(versions == expected + expected and
            f"{product}+{build}".encode("utf-16-le") in data, f"Windows {label} version mismatch")


def verify_source(archive, version):
    with tarfile.open(archive, "r:gz") as source:
        for entry in source:
            path = Path(entry.name)
            require(entry.isfile() and not path.is_absolute() and ".." not in path.parts
                    and ".git" not in path.parts and not entry.uname and not entry.gname
                    and not entry.uid and not entry.gid and path.suffix != ".bundle",
                    f"Unexpected metadata or path in source archive: {entry.name}")
        require(source.extractfile("VERSION").read().decode().strip() == version,
                "Source version mismatch")
        for required in ("LICENSE", "CMakeLists.txt", "third_party/README.md",
                         "windows-client/version.rc.in", "mac-host/Info.plist.in"):
            require(required in source.getnames(), f"Missing {required} in source")


def verify_notices(archive, windows_runtime):
    with zipfile.ZipFile(archive) as notices:
        paths = notices.namelist()
        require(len(set(paths)) == len(paths), "Duplicate notices entries")
        for path in paths:
            require(path.startswith("WirelessDock-Notices/") and ".." not in path.split("/")
                    and "\\" not in path, "Unexpected notices layout")
        for name in ("README.md", "LICENSE.txt", "sources.csv", "runtime-files.csv"):
            require("WirelessDock-Notices/" + name in paths, f"Missing {name} in notices")
        require(notices.testzip() is None, "Damaged notices ZIP")
        with notices.open("WirelessDock-Notices/runtime-files.csv") as data:
            inventory = csv.DictReader(io.TextIOWrapper(data, encoding="utf-8-sig", newline=""))
            records = [row for row in inventory if row["Platform"] == "Windows"]
            hashes = {row["Packaged file"]: row["SHA256"] for row in records}
            require(len(records) == len(hashes) and hashes == windows_runtime,
                    "Windows binaries do not match the notices inventory")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--development", action="store_true", help="accept only the separate local Dev host")
    parser.add_argument("--require-installer", action="store_true", help="require the x64 setup EXE")
    parser.add_argument("--require-notices", action="store_true", help="require the runtime notices ZIP")
    options = parser.parse_args()
    version = (ROOT / "VERSION").read_text().strip()
    require(re.fullmatch(r"\d+\.\d+\.\d+\+[1-9]\d{0,3}", version), "Invalid VERSION")
    product, build = version.split("+")
    folder = options.directory.resolve()
    stem = f"{product}-{build}"
    variant = "Dev-" if options.development else ""
    mac = folder / f"WirelessDock-Host-{variant}{stem}-arm64.dmg"
    windows = folder / f"WirelessDockClient-{stem}-x64.zip"
    setup = folder / f"WirelessDockSetup-{stem}-x64.exe"
    notices = folder / f"WirelessDock-Notices-{stem}.zip"
    source = folder / f"WirelessDock-source-{stem}.tar.gz"
    parts = (mac, windows, source)
    if options.require_installer or setup.exists():
        parts += (setup,)
    if options.require_notices or notices.exists():
        parts += (notices,)
    for part in parts:
        require(part.is_file() and not part.is_symlink(), f"Missing regular file {part.name}")
    verify_source(source, version)
    windows_runtime = verify_windows(windows, product, build)
    if setup in parts:
        verify_executable(setup.read_bytes(), product, build, "installer")
        print(f"Matched Windows installer {version} (x64).")
    if notices in parts:
        verify_notices(notices, windows_runtime)
    verify_mac(mac, product, build, options.development)
    sums = "".join(f"{hashlib.sha256(part.read_bytes()).hexdigest()}  {part.name}\n" for part in parts)
    (folder / "SHA256SUMS").write_bytes(sums.encode("ascii"))
    print(f"Matched {version} across host, extension, Windows client and source.")
    if options.development:
        print("Development image. Keep this kit local.")


if __name__ == "__main__":
    main()
