#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Verify a completed series, export only numeric counters and role names."""
from pathlib import Path
import csv
import json
import statistics
import sys

ORDER = [75, 45, 30, 60, 45, 75, 60, 30]
ROLES = ['left', 'center', 'right']
FIELDS = ('target capture encode rx decoded rendered bytes hostDrops drops queue wait '
          'replace recover busy idr encMs jitter').split()


def samples(path):
    rows = [json.loads(line) for line in path.read_text().splitlines() if line.strip()]
    if len(rows) != 90:
        raise ValueError(f'Incomplete study: {len(rows)} of 90 intervals')
    for i, sample in enumerate(rows):
        block = i // 10 - 1
        rate = 75 if block < 0 else ORDER[block]
        include = block >= 0 and i % 10 >= 2
        if (sample['sample'], sample['block'], sample['include']) != (i, block, include):
            raise ValueError(f'Unexpected study sequence at {i}')
        if len(sample['tracks']) != 3 or not 0 < sample['seconds'] < 4:
            raise ValueError(f'Invalid sample duration or track count at {i}')
        for track, role in zip(sample['tracks'], ROLES):
            if track['role'] != role or track['target'] != rate * (2 if role == 'center' else 1):
                raise ValueError(f'Unexpected rate or screen at {i}')
            if include and (not track['hardware'] or track['format'] != ('vuyx' if role == 'center' else 'nv12')):
                raise ValueError(f'Unexpected hardware format on {role} at {i}')
            if track['drops'] != sum(track[k] for k in ('queue', 'wait', 'replace', 'recover')):
                raise ValueError(f'Inconsistent decoder counters on {role} at {i}')
            yield dict(sample=i, block=block, include=int(include), side=rate, role=role,
                       **{k: sample[k] for k in ('seconds', 'rtt', 'peakRtt', 'pingGapMs')},
                       **{k: track[k] for k in FIELDS})


def summarize(rows):
    for rate in sorted(set(ORDER), reverse=True):
        current = [r for r in rows if r['side']==rate and r['include']]
        seconds = sum(r['seconds'] for r in current if r['role']=='center')
        print(f'{rate}/{rate*2}/{rate}  {seconds:.2f} s  {sum(r["bytes"] for r in current)*8e-6/seconds:.2f} Mbps'
              f'  RTT max {max(r["peakRtt"] for r in current):.2f} ms  ping gap {max(r["pingGapMs"] for r in current):.1f} ms')
        for role in ROLES:
            part = [r for r in current if r['role']==role]
            fps = [r['rendered']/r['seconds'] for r in part]
            counts = {k:sum(r[k] for r in part) for k in ['rendered','rx','hostDrops','drops','queue','wait','replace','busy','idr']}
            passes = [round(statistics.mean(r['rendered']/r['seconds'] for r in part if r['block']==b),1)
                      for b in sorted({r['block'] for r in part})]
            print(f'  {role:6}  mean {counts["rendered"]/seconds:.1f}  min {min(fps):.1f}  runs {passes}  {counts}')


if __name__ == '__main__':
    rows = list(samples(Path(sys.argv[1])))
    summarize(rows)
    if len(sys.argv)>2:
        with Path(sys.argv[2]).open('w', newline='') as f:
            writer = csv.DictWriter(f, fieldnames=list(rows[0]), lineterminator='\n')
            writer.writeheader()
            writer.writerows(rows)
