# SPDX-License-Identifier: GPL-3.0-only
"""Summarize one host CSV or client JSONL in a half-open UTC window."""
import argparse
import csv
import datetime as dt
import json
from collections import Counter, defaultdict
from pathlib import Path


def millis(value):
    stamp = dt.datetime.fromisoformat(value.replace("Z", "+00:00"))
    if stamp.tzinfo is None:
        raise ValueError("Include the UTC offset or Z in timestamps")
    return round(stamp.timestamp() * 1000)


def host(file, start, end):
    groups = defaultdict(Counter)
    previous = {}
    for row in csv.DictReader(file):
        track = row["track"]
        prior = previous.get(track)
        previous[track] = row
        if not start <= int(row["utcMs"]) < end:
            continue
        mode = "strict" if int(row["strict"]) else "bounded"
        counts = groups[mode]
        counts["encoded"] += 1
        counts["keys"] += int(row["key"])
        counts["sendQueue"] += int(row["skip"]) == 1
        counts["keyWait"] += int(row["skip"]) == 2
        above = int(row["pending"]) > int(row["budget"])
        counts["overBudget"] += above
        if not above or not prior or int(prior["pending"]) > int(prior["budget"]):
            continue
        counts["crossings"] += 1
        counts["afterKey"] += int(prior["key"]) and not int(prior["skip"])
        valid = (int(row["tcpValid"]) and int(prior["tcpValid"]) and
                 int(row["tx"]) >= int(prior["tx"]) and
                 int(row["retransmit"]) >= int(prior["retransmit"]))
        if valid:
            counts["tcpComparisons"] += 1
            counts["tcpRetriesAtCrossing"] += int(row["retransmit"]) > int(prior["retransmit"])
    return groups


def client(file, start, end):
    groups = defaultdict(Counter)
    for line in file:
        report = json.loads(line)
        if not start <= millis(report["time"]) < end:
            continue
        for track in report["tracks"]:
            counts = groups[track["role"]]
            counts["samples"] += 1
            counts.update(track["hostDropSources"])
            for key in ("rx", "decoded", "rendered", "drops", "queue", "wait",
                        "recover", "beforeGui", "beforePresent", "busy"):
                counts[key] += track[key]
            counts["maxArrivalGapMs"] = max(counts["maxArrivalGapMs"], track["gapMs"])
    return groups


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("--start", type=millis, default=0)
    parser.add_argument("--end", type=millis, default=float("inf"))
    args = parser.parse_args()
    if args.start >= args.end:
        parser.error("--end must be later than --start")
    reader = host if args.trace.suffix == ".csv" else client
    with args.trace.open(encoding="utf-8") as file:
        # A live trace may end in an incomplete write.
        groups = reader((line for line in file if line.endswith("\n")), args.start, args.end)
    if not groups:
        parser.error("No complete samples in the selected window")
    print(json.dumps(groups, indent=2, sort_keys=True))


if __name__ == "__main__":
    main()
