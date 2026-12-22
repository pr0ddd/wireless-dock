# Where the missing frames went

The largest source of skips on this desk was the Mac's response to a short
send backlog after a large HEVC keyframe. The other repeatable source was
capture replacement when three displays were moving at once.

We tested an M4 Pro and RTX 4090 over gigabit Ethernet with two 1920 × 1080
displays and one 1080 × 1920 display. Each requested 120 FPS, HEVC 4:4:4,
1× rendering and 60 Mbps. The PC used hardware decoding. All counts below
sum the three streams unless indicated otherwise.

## What happened on the desktop

During 292 seconds of ordinary use, 140 frames exceeded the send budget.
Another 1,093 dependent frames were skipped while waiting for a usable
keyframe. These two counters accounted for 1,233 of 1,309 skips (94.2%).
The other 76 were replaced before encoding. The PC presented all 51,991
received frames. This sample establishes where frames were skipped. It
does not identify the preceding frame for every historical skip.

The per-frame trace showed the mechanism. One left-display keyframe was
875,988 bytes. When the following delta arrived 8.534 ms later, 365,418
encrypted bytes remained in Qt's send queue. The soft threshold for
60 Mbps was 214,285 bytes. Rejecting that delta broke the reference
chain, so the host skipped subsequent frames and asked for another large
keyframe. The threshold used the average target rate even though keyframes
can be much larger than an average frame.

## Controlled comparison

We ran the same 45-second moving scene twice. We compared matching 29-second
windows starting about 6.4 seconds into each scene. The first run crossed
the automatic policy switch later in the scene. Both measured windows used
only one policy each. Both used the same updated recovery scheduler.

| Metric | Immediate cutoff | Bounded burst allowance (build 8) |
| --- | ---: | ---: |
| Encoded payload, decimal MB | 653.6 | 652.5 |
| Keyframes | 84 | 39 |
| Queue crossings directly after a keyframe | 46 of 46 | 35 of 35 |
| Crossings with a TCP retransmit counter increase | 0 of 46 | 0 of 35 |
| Frames rejected at the send queue | 48 | 0 |
| Frames skipped while awaiting a keyframe | 209 | 0 |
| Replaced before encoding | 378 | 368 |
| VideoToolbox drops / handoff drops | 0 / 0 | 0 / 0 |
| PC frames received / decoded / presented | 9,041 / 9,041 / 9,041 | 9,284 / 9,284 / 9,282 |
| Longest interval between arrivals | 127.47 ms | 34.76 ms |
| Mean presented FPS per display | 103.92 | 106.69 |

The Mac sampled its queue before each send. Client counters come from
independently timed one-second reports. Boundary frames can differ. The
arrival interval includes source timing and transport. Presentation counts
successful calls to the graphics API. Neither measures panel latency.
The two PC skips in the second window were decoded frames replaced before
presentation on the portrait display. No decoder recovery occurred.

The TCP counters still showed retransmitted bytes across the full windows
(about 0.30% and 0.32% of transmitted bytes). Sampling the counter from the
keyframe to the first over-budget frame cannot exclude earlier or later
retransmissions. The immediate cutoff was sufficient to create a skip
without a new retransmission in that interval.

### Limits of the fix

The first 35.434 seconds of each run, including scene entry, showed
468 versus 159 send and keyframe-wait skips. Startup generated payloads
up to 2.5 MB. The steady-state result does not cover those transitions.
In ordinary use we observed 18,490 presentations without a skip over 254
seconds of lighter activity, then caught another 16 skips on the left
display in a later interval. A 1,825,987-byte keyframe left 1,697,425
bytes pending after 5.421 ms, above build 8's 1 MiB emergency cutoff.

Build 9 recognizes a single draining keyframe from a previously healthy
queue. It permits small deltas only while the residual decreases, with
the same time and frame bounds and a 2 MiB combined payload guard for
the exception. The [regression test](../tests/backpressure.cpp) exercises
both recorded sequences and negative cases. Replaying a 243-second build
8 trace with 22 crossings, the new rule admitted all four first deltas
that started the 16-skip series. One later sample still exceeded the time
limit. Replay holds the original queue sizes and keyframe requests fixed,
so it cannot predict how the network would drain a changed stream.

## Simultaneous capture load

We varied the number of moving test patterns every 12 seconds without
changing the profile. The center kept scrolling. We sampled eight
one-second reports inside each stage, excluding transitions. Paused
displays could still produce desktop updates.

| Moving patterns | Mean center encode time | Replaced before encoding | Queue and keyframe wait | PC drops |
| ---: | ---: | ---: | ---: | ---: |
| 1 | 9.01 ms | 0 | 0 | 0 |
| 2 | 7.57 ms | 0 | 0 | 0 |
| 3 | 17.86 ms | 125 | 0 | 0 |
| 2 | 7.28 ms | 0 | 0 | 0 |
| 1 | 8.21 ms | 0 | 0 | 0 |

The host permits two outstanding VideoToolbox submissions per stream.
At 120 FPS, two nominal frame intervals span 16.67 ms. If both slots are
busy, the capture queue retries after 1 ms. A newer capture can replace
the waiting surface in the meantime. This is the `preEncode` counter.
During the 29-second bounded run, 344 of 368 replacements fell in reports
with mean encode time over 16.67 ms. VideoToolbox itself reported zero
dropped submissions. The live test does not isolate a particular chip
resource. A separate two-slot versus three-slot synthetic trial had
variable background load and ended early. We excluded it from the
comparison and kept the two-slot limit.

## Repeat the measurement

1. Launch the host with `--trace-queue`. Add `--compare-queue` only for
   an intentional comparison. It enables the immediate cutoff for the
   first 90 seconds from the first traced frame, including reconnects.
   The trace stops after 15 minutes or 32 MiB. The CSV lives under
   `~/Library/Application Support/WirelessDock/WirelessDockHost/`.
2. Launch the paired Windows agent with `--tray --connect --diagnose`.
   The client writes `performance.jsonl` in
   `%LOCALAPPDATA%\WirelessDock\WirelessDockClient` and keeps one previous
   segment. Each segment holds at most 4 MiB. Normal startup uses only
   `--tray`. These diagnostics contain performance metadata, no images.
3. Use the three-display benchmark below on the specified layout. Run
   the 45-second scene once per policy, leaving time for the transition.
   Use `--step` separately to vary the number of animated panels. A
   double-click ends the scene early.

```sh
mkdir -p build
clang++ -O2 -std=c++17 -fobjc-arc -Imac-host/displays/src -Imac-host/displays/include \
  benchmarks/rate-scene.mm mac-host/displays/src/layout.cpp \
  -framework Cocoa -framework QuartzCore -o build/rate-scene
build/rate-scene 45
build/rate-scene --step
```

Summarize one session at a time. Select a half-open interval using
`--start` and `--end` with UTC timestamps such as `2026-12-22T09:22:06Z`.
The CSV reports crossings per policy. The JSONL reports stage counts per
display using the client's sample end times. The host counters in the
JSONL are a second view of the same host events. Never add them to the
CSV totals.

```sh
python3 benchmarks/drop-report.py video-queue-EXAMPLE.csv
python3 benchmarks/drop-report.py performance.jsonl
```
