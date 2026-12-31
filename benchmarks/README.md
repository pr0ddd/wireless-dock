# Benchmarks on the M4 Pro and RTX 4090

The [Hybrid TV regression checks](hybrid-tv.md) cover virtual 4K modes,
channel continuity during display changes and the separate disconnect crash.

The [frame drop study](drop-analysis.md) measures three simultaneous HEVC
4:4:4 streams at 120 FPS and 60 Mbps each. It uses a different profile
from the bitrate comparison below.

## Four bitrate profiles on three LG monitors

On December 21, 2026, the standard Mac host drove three virtual displays at
144/240/144 Hz. The right display was in portrait orientation, with rotation
handled by the client. The center stream used HEVC 4:4:4 and both side streams
used HEVC 4:2:0. All three displays rendered at 1×.

During a single 90-second session, the Windows client changed the target
bitrates while text and a colorful texture moved across all three desktops.
This trial measured presentation rates and video traffic. Separate synthetic
runs [compared decoded pixels with the source](text/README.md).

| Target Mbps, left / center / right | Total video received, Mbps | Mean FPS, left / center / right | Lowest one-second FPS, center |
|---|---:|---|---:|
| 75 / 150 / 75 | 299.74 | 120.6 / 120.2 / 120.6 | 117.9 |
| 60 / 120 / 60 | 239.75 | 120.2 / 119.9 / 120.3 | 117.0 |
| 45 / 90 / 45 | 179.63 | 120.4 / 119.1 / 120.4 | 103.0 |
| 30 / 60 / 30 | 120.13 | 120.0 / 119.9 / 119.7 | 115.9 |

**45/90/45** cut video traffic by 40% compared with 75/150/75. The center
display dipped to 103 FPS for one interval. During that second the host
reported encoding 119 frames per second, and the client received and presented
103 frames. The client reported no drops or requests for a new IDR frame.
The data does not establish whether the bitrate change caused the dip.

Mean frame rates were similar across profiles. During heavy motion, the host
captured about 200 frames per second on the center display and encoded about
120. When VideoToolbox is busy, the host replaces the pending frame with a
newer one. The `hostDrops` counter includes these replacements and frames
dropped during encoding or transmission. In normal desktop use, the update
rate falls when the image is still.

The comparison uses 16 seconds per profile. It excludes the first 10 seconds
and the first two seconds of each of eight blocks. The side displays used
75, 45, 30, 60, 45, 75, 60 and 30 Mbps in that order. The center target was
twice the side target. The client presented all 23,056 frames it received
during the measured intervals. Over the full 90 seconds it presented 32,431
of 32,439 received frames. All eight replacements occurred in the first
second. There were no timeouts during the run. Application round-trip time
(RTT) stayed at or below 1.4 ms during the measured intervals.

The bitrate figures exclude network overhead and audio. The timing of the
`Present` call does not tell us when the image became visible on the panel.
All-day stability and the cause of earlier timeouts remain unverified.

The [interval data](rate-study.csv) comes from the complete run. The first
attempt was excluded because the test window closed after 25 seconds.

To repeat the study, save targets of 75/150/75 Mbps for the three displays,
then launch the separate `wd_client_benchmark` target with `--connect --rate-study`. The first block starts
after 10 seconds. During that countdown, start the scrolling test on the
active virtual displays on the Mac. Double-click the pattern to close it early.

The test flag leaves the saved profile intact. The client restores the saved
values when measurement ends, after 115 seconds, or when the user applies
settings. Exiting the app stops the test. The next connection uses the saved
profile.

```sh
xcrun clang++ -std=c++17 -O2 -fobjc-arc -framework AppKit -framework QuartzCore \
  -framework CoreGraphics -Imac-host/displays/src -Imac-host/displays/include \
  benchmarks/rate-scene.mm mac-host/displays/src/layout.cpp -o build/rate-scene
build/rate-scene 96
python3 benchmarks/rate-study.py build/rate-study.jsonl build/rate-study.csv
```

Before running the last command, copy the report from
`%LOCALAPPDATA%\WirelessDock\WirelessDockClient\rate-study.jsonl` to the Mac.
The report contains numeric measurements and stream settings. The test records
no images or audio. Save the previous report before starting another run.

## Earlier trials

These trials also ran on December 21, 2026. The [counters](totals.csv) are
session totals. The [intervals](intervals.csv) contain available measurements
for periods of about one second. Display setup, ScreenCaptureKit (SCK) startup
and decoder startup happen at different times. The first interval may count
frames from a slightly different time window. Dividing a total by the nominal
duration therefore gives only an approximate rate.

| Trial | Setup | Left / center / right |
|---|---|---|
| two | 2 active virtual displays, Mac → localhost, 4 s | 247 / 253 decoded |
| three | 3 active virtual displays, Mac → localhost, 5 s | 273 / 252 / 261 decoded |
| win3 | BetterDisplay at 60 Hz → headless Windows client, 7 s | 432 / 408 / 414 decoded |
| screens | BetterDisplay at 60 Hz → three LG monitors, 8 s | 487 / 453 / 462 submitted for presentation |
| native90 | CGVirtualDisplay at 90 Hz, automatic placement, headless Windows client, 6 s | 499 / 491 / 477 decoded |
| native120 | CGVirtualDisplay at 120 Hz, automatic placement, headless Windows client, 6 s | 601 / 484 / 413 decoded |
| placement | Landscape displays at 90 Hz, headless Windows client, 4 s | 341 / 350 / 277 decoded |
| layout | Three landscape displays at 90 Hz → three LG monitors, 9 s | 768 / 756 / 666 submitted for presentation |
| portrait | MacBook as primary, right display at 1080×1920, 90° GPU rotation, three LG monitors, 5 s | 415 / 421 / 412 submitted for presentation |
| reconnect | Reconnected with the same certificate after 1.2 s | Both runs verified without a second PIN |
| desk-hd444 | Center 4:4:4 at 2× HiDPI, sides 4:2:0, three LG monitors, 7 s | 437 / 461 / 347 submitted for presentation |
| desk-one444 | Center 4:4:4 at 1×, sides 4:2:0, three LG monitors, 7 s | 548 / 542 / 507 submitted for presentation |

In the last two trials, all three displays requested 90 Hz. The right display
was in portrait orientation. Bitrate targets were 75/150/75 Mbps. Three windows
showed solid colors with moving stripes. Actual network usage varies with the
content even when the target bitrate stays fixed.

We verified render scales of 1/2/1 and 1/1/1 on the Mac and hardware surfaces
of NV12 / VUYX / NV12 on the PC in both trials. The center screen delivered
81, 82 and 83 FPS in the last three intervals at 1×. During one second with
HiDPI enabled, the side displays dropped to 15 and 14 FPS. Seven seconds per
mode is too short to identify the cause or establish sustained performance
under load. The [text quality comparison](text/README.md) used a separate
synthetic sequence at 45 Mbps.

To repeat these trials, end the regular session first. Replace `YOUR_PC` with
the SSH profile for the Windows machine where you installed the test build.

```sh
python3 scripts/trial.py --layout --ssh YOUR_PC --screens --portrait --desk-rate --duration 7 --444 --hidpi
python3 scripts/trial.py --layout --ssh YOUR_PC --screens --portrait --desk-rate --duration 7 --444
```

All trials used independent displays with moving test windows. Traffic flowed
directly between the computers over the LAN. Automated trials used SSH only
to launch the client and pass the test PIN programmatically. Each trial used
one-time keys. The client received stereo system audio samples. Speaker output
was disabled during testing. The tests saved no desktop content or audio
recordings.

The headless check also compares luma samples from the decoded streams to
verify that they differ. It cannot distinguish three desktops showing the
same wallpaper.

In the last three intervals of the `portrait` trial, each screen submitted
83–85 FPS for presentation. There were drops at startup, including 21 on the
left display. The trial does not establish a sustained limit for other
workloads. DXGI `Present` records submission of a surface for presentation.
We did not measure physical scanout or input-to-photon latency. The UI reports
decode time from the start of the call until it returns a surface, without
waiting for the entire GPU queue to finish.

RTT measures application response time. A separate check with four ICMP
packets to the PC measured 0.824–1.076 ms, averaging 0.998 ms. These trials
did not measure TCP retransmissions or packet loss. The statistics tab shows
a dash for missing measurements. A headless run normally reports zero frames
presented.

[Separate VideoToolbox benchmarks](../mac-host/capture/README.md) compare
three encoders with a single encoder using combined test buffers. They exclude
the LAN. The M4 Pro could not start a hardware AV1 encoder. The
[color test](../mac-host/capture/results/color-checks.json) compares 32
synthetic patches and checks stream parameters. It does not measure the
panel's colorimetric performance. The Mac used the Color LCD profile. On
Windows, no individual ICC profile was assigned to the Generic PnP monitors
we checked. Device profiles were left unchanged. The host negotiates sRGB,
limited-range YUV and a BT.709 matrix. The client uses D3D11 to convert to
full-range sRGB.

## Reproducing the trials

End the regular session and build both sides. On Windows, put the client in
`C:\dev\WirelessDock\build`, its dependencies in `deps` and
`interactive-trial.ps1` in `src\scripts`. Supply a valid SSH profile for
your own machine. The remote desktop must be unlocked.

```sh
python3 scripts/trial.py --layout --portrait --tracks 3 --fps 90 --duration 5 --ssh YOUR_PC --screens
```

This command temporarily creates three displays, shows test patterns on the
Mac and opens three windows on Windows. The trial does not capture input.
Press Esc to end it early. To launch the interactive client, the script
registers a scheduled task for the current user only and removes it in
`finally`.

Without `--screens`, the client checks frames without displaying them.
Without `--ssh`, decoding runs on the Mac. If you omit both `--layout` and
`--native`, three BetterDisplay virtual screens must already be active.
The `--desktop` option streams their actual contents.

To compare runs from this working copy, use `scripts/collect-trials.py`
with logs in `build`. The portable archive excludes raw logs.

## Check the active capture routes

With the three native displays connected, build and run the label tool on
the Mac from the project root.

```sh
clang++ -std=c++17 -fobjc-arc -Imac-host/displays/src -Imac-host/displays/include \
  -framework AppKit -framework CoreGraphics -framework QuartzCore \
  benchmarks/identify.mm mac-host/displays/src/layout.cpp -o build/identify
build/identify
```

For ten seconds, each matching virtual screen displays a nonactivating label.
The MacBook is excluded. Read the labels from left to right on the physical
displays. They should be LEFT, CENTER, RIGHT, each upright. The reference
bars run white, green, black above each name. This tests each route through
capture, encoding, decoding and rotation. The tool does not record any images.
