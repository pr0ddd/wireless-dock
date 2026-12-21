#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check synthetic Annex B output. Never contacts ScreenCaptureKit."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def verify(prefix, bench):
    report = {}
    for mode, name, pix_fmt in (
        ("hevc", "hevc", "yuv420p"),
        ("hevc444", "hevc", "yuv444p"),
        ("h264", "h264", "yuv420p"),
    ):
        base = prefix / mode
        sample = str(base) + "-0.es"
        if bench:
            subprocess.run([bench, "single", mode, "2", base], stdout=sys.stderr, check=True)
        subprocess.run(["ffmpeg", "-v", "error", "-xerror", "-i", sample, "-f", "null", "-"], check=True)
        info = subprocess.check_output([
            "ffprobe", "-v", "error", "-count_frames", "-select_streams", "v:0",
            "-show_entries", "stream=codec_name,profile,width,height,has_b_frames,pix_fmt,nb_read_frames",
            "-of", "json", sample,
        ])
        stream = json.loads(info)["streams"][0]
        if (stream["codec_name"] != name or stream["pix_fmt"] != pix_fmt or stream["width"] != 1920
                or stream["height"] != 1080 or stream["has_b_frames"] != 0
                or int(stream["nb_read_frames"]) < 2):
            raise SystemExit(f"Unexpected {mode} stream {stream}")
        report[mode] = stream
    return report


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("Usage: check_samples.py PATH_TO_WD_VT_BENCH")
    with tempfile.TemporaryDirectory() as work:
        print(json.dumps(verify(Path(work), Path(sys.argv[1]).resolve()), indent=2))
