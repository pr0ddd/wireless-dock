#!/usr/bin/env python3
"""Archive committed files without history, host paths or account metadata."""
import argparse
import gzip
import io
from pathlib import Path
import subprocess
import tarfile

ROOT = Path(__file__).resolve().parents[1]


def git(*args):
    return subprocess.check_output(["git", *args], cwd=ROOT)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=ROOT / "dist/WirelessDock-source.tar.gz")
    parser.add_argument("--index", action="store_true", help="package the staged tree for local checks")
    args = parser.parse_args()
    if not args.index and git("status", "--porcelain"):
        parser.error("Use a clean checkout for release archives.")
    tree = git("write-tree") if args.index else git("rev-parse", "HEAD^{tree}")
    archive = git("archive", "--format=tar", tree.decode().strip())
    files = []
    with tarfile.open(fileobj=io.BytesIO(archive)) as source:
        for item in source:
            if item.isdir():
                continue
            path = Path(item.name)
            if (not item.isfile() or path.is_absolute() or ".." in path.parts
                    or path.suffix.lower() in {".bundle", ".key", ".p8", ".pem", ".pfx", ".p12", ".log"}
                    or path.name in {"PROGRESS.md", ".env", ".DS_Store"}):
                parser.error(f"Review excluded file: {item.name}")
            data = source.extractfile(item).read()
            clean = tarfile.TarInfo(item.name)
            clean.mode = 0o755 if item.mode & 0o111 else 0o644
            clean.mtime = 946684800  # 2000-01-01 UTC, representable in Windows ZIP files.
            clean.size = len(data)
            files.append((clean, data))
    args.output.parent.mkdir(exist_ok=True, parents=True)
    with args.output.open("wb") as stream, gzip.GzipFile(filename="", mode="wb", fileobj=stream, mtime=0) as compressed:
        with tarfile.open(mode="w", fileobj=compressed) as out:
            for info, data in files:
                out.addfile(info, io.BytesIO(data))
    print(f"{len(files)} source files exported to {args.output.name}")


if __name__ == "__main__":
    main()
