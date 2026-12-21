#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Run the four-frame macOS text test and validate HEVC streams before comparing."""
from pathlib import Path
import csv
import json
import subprocess
import sys
import tempfile


def decode(directory, mode):
    source = directory / (mode + ".hevc")
    probe = subprocess.check_output([
        "ffprobe", "-v", "error", "-select_streams", "v:0", "-count_frames",
        "-show_entries", "stream=codec_name,profile,pix_fmt,width,height,color_range,color_space,"
                         "color_transfer,color_primaries,has_b_frames,nb_read_frames",
        "-of", "json", source,
    ])
    stream = json.loads(probe)["streams"][0]
    expected = dict(codec_name="hevc", profile="Main" if mode == "420" else "Rext",
                    width=1920, height=1080, has_b_frames=0, nb_read_frames="4",
                    pix_fmt=f"yuv{mode}p", color_range="tv", color_space="bt709",
                    color_transfer="iec61966-2-1", color_primaries="bt709")
    if any(stream.get(key) != value for key, value in expected.items()):
        raise SystemExit(f"Unexpected {mode} HEVC parameters: {stream}")
    subprocess.run([
        "ffmpeg", "-threads", "2", "-v", "error", "-nostdin", "-xerror", "-i", source,
        "-vf", "scale=in_color_matrix=bt709:in_range=tv:out_range=pc:flags=bilinear+full_chroma_int+accurate_rnd",
        "-pix_fmt", "bgra", "-f", "rawvideo", "-y", directory / (mode + ".bgra"),
    ], check=True)
    return stream


def compare(exe, directory, output):
    output.mkdir(exist_ok=True)
    rows = (directory / "frames.csv").read_text()
    frames = list(csv.DictReader(rows.splitlines()))
    streams = {}
    for mode in ("420", "444"):
        streams[mode] = decode(directory, mode)
        samples = [f for f in frames if f["format"] == mode]
        if len(samples) != 4 or sum(int(f["bytes"]) for f in samples) != (directory / (mode + ".hevc")).stat().st_size:
            raise SystemExit(f"Frame size mismatch for {mode}")
    metrics = subprocess.check_output([exe, "report", directory, output], text=True)
    (output / "ffprobe.json").write_text(json.dumps(streams, indent=2) + "\n")
    (output / "frames.csv").write_text(rows)
    (output / "metrics.csv").write_text(metrics)
    print(rows + metrics)


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit("Usage: run.py PATH_TO_WD_TEXT_BENCH OUTPUT_DIR")
    exe = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory() as work:
        directory = Path(work)
        with (directory / "frames.csv").open("w") as log:
            subprocess.run([exe, "encode", directory], stdout=log, check=True)
        compare(exe, directory, Path(sys.argv[2]))
