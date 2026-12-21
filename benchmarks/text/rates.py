#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Measure the production HEVC encoder on synthetic text or terrain, without capture."""
import argparse
import csv
import json
import subprocess as sp
import sys
import tempfile
from pathlib import Path


def encode(exe, path, mode, rate, test):
    stats = sp.check_output([exe, test, path, mode, str(rate)], text=True).strip().split(',')
    if abs(float(stats[0]) - path.stat().st_size * 8 / 2e6) > 0.001:
        raise ValueError('Stream size mismatch')
    return stats


def packets(path, mode):
    probe = json.loads(sp.check_output([
        'ffprobe', '-v', 'error', '-select_streams', 'v:0', '-show_entries',
        'stream=codec_name,profile,width,height,pix_fmt,color_range,color_space,color_transfer,'
        'color_primaries,has_b_frames:packet=size,flags', '-of', 'json', path,
    ]))
    stream = probe['streams'][0]
    required = dict(codec_name='hevc', profile='Rext' if mode == '444' else 'Main',
                    width=1920, height=1080, has_b_frames=0, pix_fmt='yuv' + mode + 'p',
                    color_range='tv', color_space='bt709', color_transfer='iec61966-2-1',
                    color_primaries='bt709')
    if any(stream.get(k) != v for k, v in required.items()):
        raise ValueError(stream)
    frames = probe['packets']
    sizes = [int(f['size']) for f in frames]
    if len(sizes) != 180 or sum(sizes) != path.stat().st_size:
        raise ValueError('Packet count or byte size mismatch')
    return sizes, sum('K' in p['flags'] for p in frames)


def score(exe, path, mode, rate, test, stats):
    sizes, keys = packets(path, mode)
    with sp.Popen(['ffmpeg', '-v', 'error', '-xerror', '-nostdin', '-threads', '2', '-i', path,
                   '-vf', 'scale=in_color_matrix=bt709:in_range=tv:out_range=pc:flags=bilinear+full_chroma_int+accurate_rnd',
                   '-fps_mode', 'passthrough', '-pix_fmt', 'bgra', '-f', 'rawvideo', '-'], stdout=sp.PIPE) as decoder:
        try:
            scores = sp.check_output([exe, 'score-' + test], stdin=decoder.stdout, text=True)
        finally:
            decoder.stdout.close()
        if decoder.wait():
            raise RuntimeError('Decoder failed')
    if test == 'motion':
        actual, p95, crc = stats
        rgb, psnr, luma, luma_psnr, source = scores.strip().split(',')
        if source != crc:
            raise ValueError('The reference and encoder inputs differ')
        return [mode, rate, actual, p95, rgb, psnr, luma, luma_psnr, sum(sizes),
                sorted(sizes)[(len(sizes)*95-1)//100], max(sizes), keys, len(sizes), crc]
    regions = {row[1]: row[3] for row in csv.reader(scores.splitlines())}
    return [mode, rate, *stats, regions['code'], regions['monochrome'], regions['1px']]


def run(exe, directory, test):
    writer = csv.writer(sys.stdout, lineterminator='\n')
    header = ['format', 'target_mbps', 'stream_mbps', 'encoder_p95_ms']
    if test == 'motion':
        rates = [('420', (75, 60, 45, 30)), ('444', (150, 120, 90, 60))]
        header.extend(['rgb_mae', 'rgb_psnr_db', 'luma_mae', 'luma_psnr_db', 'stream_bytes',
                       'frame_p95_bytes', 'frame_max_bytes', 'keyframes', 'frames', 'source_crc32'])
    else:
        rates = [('444', (60, 90, 120, 150, 180)), ('420', (30, 45, 60, 75, 90))]
        header.extend(['code_rgb_mae', 'monochrome_rgb_mae', 'one_pixel_rgb_mae'])
    writer.writerow(header)
    jobs = []
    for mode, targets in rates:
        for rate in targets:
            path = directory / f'{test}-{mode}-{rate}.hevc'
            print(f'Encoding {test} {mode} at {rate} Mbps', file=sys.stderr, flush=True)
            stats = encode(exe, path, mode, rate, test)
            jobs.append((path, mode, rate, stats))
    print('Hardware encoding complete. Decoding and scoring in software.', file=sys.stderr, flush=True)
    if test == 'motion' and len({stats[2] for _, _, _, stats in jobs}) != 1:
        raise ValueError('Reference frames are not identical between runs')
    for path, mode, rate, stats in jobs:
        writer.writerow(score(exe, path, mode, rate, test, stats))
        sys.stdout.flush()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('exe', type=Path)
    parser.add_argument('--motion', action='store_true', help='Use moving terrain instead of scrolling text')
    options = parser.parse_args()
    exe = options.exe.resolve()
    with tempfile.TemporaryDirectory(dir=exe.parent) as work:
        run(exe, Path(work), 'motion' if options.motion else 'scroll')
