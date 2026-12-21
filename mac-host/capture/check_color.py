#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check VUI and measure per-channel RGB errors of synthetic macOS color patches."""
import json
from pathlib import Path
import statistics
import subprocess
import sys
import tempfile


def rgb_at(data, x, y, width, height, step):
    # BT.709 studio-range Y'CbCr -> full-range R'G'B', as requested by the
    # Windows D3D11 presenter. This is a reference calculation, not a GPU readback.
    area = width * height
    index = (y // step) * (width // step) + x // step
    luma = (data[y * width + x] - 16) / 219
    cb = (data[area + index] - 128) / 224
    cr = (data[area + area // (step * step) + index] - 128) / 224
    r = luma + 2 * (1 - 0.2126) * cr
    b = luma + 2 * (1 - 0.0722) * cb
    g = (luma - 0.2126 * r - 0.0722 * b) / 0.7152
    return [min(255, max(0, round(v * 255))) for v in (r, g, b)]


def measure(sample, expected_fmt, expected_trc, patches):
    raw = subprocess.check_output([
        'ffprobe', '-v', 'error', '-of', 'json', '-show_entries',
        'stream=width,height,pix_fmt,color_range,color_space,color_transfer,color_primaries', sample,
    ])
    stream = json.loads(raw)['streams'][0]
    required = dict(color_range='tv', color_space='bt709', color_primaries='bt709',
                    color_transfer=expected_trc, pix_fmt=expected_fmt)
    if any(stream.get(key) != value for key, value in required.items()):
        raise SystemExit(f'Unexpected VUI or pixel format in {sample}: {stream}')
    decoded = subprocess.check_output([
        'ffmpeg', '-v', 'error', '-xerror', '-i', sample, '-frames:v', '1',
        '-pix_fmt', expected_fmt, '-f', 'rawvideo', '-',
    ])
    errors = []
    greys = {}
    for x, y, *reference in patches:
        actual = rgb_at(decoded, x, y, stream['width'], stream['height'], 2 if expected_fmt == 'yuv420p' else 1)
        errors.extend(abs(a-b) for a, b in zip(actual, reference))
        if reference[0] == reference[1] == reference[2] and reference[0] in (0, 16, 64, 128, 192, 255):
            greys[reference[0]] = actual
    return dict(vui=stream, patches=len(patches), mean_abs_error=round(statistics.mean(errors), 3),
                max_abs_error=max(errors), grey_rgb=greys)


def report(work, csv):
    patches = [list(map(int, row.split(','))) for row in csv.splitlines()]
    result = {}
    for codec in ('hevc', 'h264', 'hevc444'):
        rows = {}
        for profile, trc in [('video', 'bt709'), ('desktop', 'iec61966-2-1')]:
            sample = work / f'{profile}-{codec}.es'
            rows[profile] = measure(sample, 'yuv444p' if codec == 'hevc444' else 'yuv420p', trc, patches)
        if rows['desktop']['max_abs_error'] > 4 or rows['desktop']['mean_abs_error'] > 1:
            raise SystemExit(f'Unexpected quantization error in {codec}: {rows}')
        result[codec] = rows
    return result


if __name__ == '__main__':
    if len(sys.argv) != 2:
        raise SystemExit('Usage: check_color.py PATH_TO_WD_COLOR_PROBE')
    with tempfile.TemporaryDirectory() as work:
        csv = subprocess.check_output([Path(sys.argv[1]).resolve(), work], text=True)
        print(json.dumps(report(Path(work), csv), indent=2))
