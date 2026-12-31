# Screen capture and hardware encoding on macOS

Each `wd::capture::Stream` owns one ScreenCaptureKit stream and one
VideoToolbox encoder. All display streams run in the same process. The session
manager passes the current `ActiveDisplay.id` from the [display manager](../displays/README.md)
to `Config::display_id` and calls `start` with the requested video settings.
If the session needs system audio, enable `Config::audio` on exactly one stream.
Stop the capture streams before removing their displays.

## Hardware results on M4 Pro

The December 2026 measurements used a Release build on an Apple M4 Pro with
macOS 27.2.1 arm64 and Apple Clang 21.0.0. Hardware probes ran outside the
development sandbox. Inside it, VideoToolbox returned `−12903` for H.264 and
HEVC, and Screen Recording preflight reported no access.

**HEVC and H.264 hardware encoding worked on this Mac.** The
[VideoToolbox probe](results/preflight.txt) confirmed hardware AV1 decoding,
but an AV1 session requiring a hardware encoder failed with `−12908`. This
matches the [M4 Pro specifications](https://support.apple.com/en-ie/121553).
An explicit AV1 request checks the hardware and fails on this system. There is
no software fallback. AV1 output in low-overhead OBU format still needs testing
on a Mac with a compatible hardware encoder.

| Test | Result |
| --- | --- |
| [Primary display and audio, 3 seconds](results/capture-audio.txt) | ScreenCaptureKit supplied 145 frames. The encoder produced 146 HEVC 4:2:0 frames, including a repeat of the latest image for a keyframe request. The bitrate change succeeded. The audio track delivered 144,000 stereo frames. |
| [HEVC 4:4:4 capture](results/capture-444.txt) | BGRA input and HEVC Main444 produced 171 hardware-encoded frames. The encoder checks `hvcC.chroma_format_idc == 3` on each keyframe. |
| [Synthetic bitstreams](results/codec-checks.json) | FFmpeg and ffprobe verified 120 frames each of HEVC Main 4:2:0, HEVC RExt 4:4:4 and H.264 High 4:2:0. All three streams had zero B-frames. |
| [RTX 4090 client](../../benchmarks/README.md) | The center display used a VUYX hardware surface for 4:4:4. Both side displays used NV12 for 4:2:0. |

The audio test measured capture only. Client playback and A/V synchronization
were outside its scope. The GPU surface checks establish the decoded pixel
formats. Measuring physical panel color accuracy requires a colorimeter.

Set `low_latency_rate_control` to request
[Apple's dedicated low-latency mode](https://developer.apple.com/documentation/videotoolbox/kvtvideoencoderspecification_enablelowlatencyratecontrol).
In that mode the tested system failed to confirm hardware acceleration
(`−12900`), so the module refused to stream. All performance measurements
below used the standard hardware encoder with `RealTime` enabled and frame
reordering disabled.

## Build and reproduce the measurements

Run these commands from `wireless-dock/mac-host/capture` with Xcode and CMake
3.20 or later installed. Run each benchmark in isolation to avoid contention
for the hardware encoder.

```sh
cmake -S . -B .build -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0 -DBUILD_TESTING=ON
cmake --build .build --parallel
ctest --test-dir .build --output-on-failure
.build/wd-capture-probe
for profile in 90 packed90 balanced packed120 target base
do
    .build/wd-vt-bench "$profile" hevc 10
done
python3 check_samples.py .build/wd-vt-bench
python3 check_color.py .build/wd-color-probe
```

- With no arguments, `wd-capture-probe` reports hardware availability and
  checks permissions without capturing the screen or showing a permission
  prompt. The `capture-preflight` test can pass even if the encoder is
  unavailable. Inspect `hardware_encoder_verified` for each codec.
  `capture-guards` checks that invalid inputs fail before a session opens.
- `wd-vt-bench` accepts `hevc`, `hevc444`, `h264` or `av1` and a duration
  of 1–300 seconds. A missing hardware encoder is an error. For a short
  1920 × 1080 run, use `.build/wd-vt-bench single hevc 2`. An optional final
  path prefix writes one synthetic elementary stream per track.
- Both Python checks require `ffmpeg` and `ffprobe` on `PATH`. They create
  and decode synthetic streams in a temporary directory. The color probe
  requires `BUILD_TESTING=ON` and hardware HEVC Main444 support.

### Optional tests with real screens

The following commands require Screen Recording permission in advance.
Each captures the current primary display for three seconds, requests a
keyframe and changes the bitrate halfway through. The probes print counters
without storing or transmitting video or audio.

| Command | Input |
| --- | --- |
| `.build/wd-capture-probe --capture` | Primary display, HEVC 4:2:0 |
| `.build/wd-capture-probe --capture-audio` | Primary display, HEVC 4:2:0 and system audio |
| `.build/wd-capture-probe --capture-444` | Primary display, HEVC 4:4:4 |

A combined build with `wd_displays` and `BUILD_TESTING=ON` also provides
`wd-capture-layout-test`. **This test creates three temporary virtual screens
and can change the layout and primary display.** It runs capture on a worker
thread, requests keyframes, checks that only the center track carries audio,
stops the streams and verifies restoration of the original primary display.

- `wd-capture-layout-test --exercise` uses HEVC 4:2:0 on all three screens.
- `wd-capture-layout-test --exercise-mixed` uses H.264 on the left,
  HEVC 4:2:0 in the center and HEVC 4:4:4 on the right.

Both modes are excluded from CTest. The layout test was built but left
unrun in the original module checks to preserve the existing virtual screens.
See the [host trials](../../benchmarks/README.md) for separate network results.

## Desktop color

H.264 and HEVC use SDR sRGB. The host requests `kCGColorSpaceSRGB` in
[ScreenCaptureKit](https://developer.apple.com/documentation/screencapturekit/scstreamconfiguration/colorspacename).
The capture format is video-range NV12 (`420v`) for 4:2:0 and BGRA for HEVC
4:4:4. The NV12 conversion uses the BT.709 matrix.

VideoToolbox signals BT.709 primaries, the
[sRGB transfer function](https://developer.apple.com/documentation/corevideo/kcvimagebuffertransferfunction_srgb)
and the BT.709 matrix, corresponding to VUI values 1 / 13 / 1. The encoded
video range is 16–235 for Y′ and 16–240 for Cb/Cr. The client should expand
that range to RGB 0–255 exactly once with the BT.709 matrix. The
[D3D11 video processor](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/ns-d3d11-d3d11_video_processor_color_space)
in `third_party/moonlight-qt/app/dock/d3d11.cpp` uses this conversion. The unverified AV1
encoder path retains its original BT.709 transfer function.

### Synthetic color check

The [32-patch test](results/color-checks.json) compares two CoreGraphics
conversions of an sRGB chart. The `video` variant requests ITU-R 709 and
`desktop` preserves sRGB. The test generates NV12 using the BT.709 matrix for
4:2:0 or supplies BGRA for 4:4:4, tagging each surface with the corresponding
color metadata. VideoToolbox hardware-encodes one 640 × 320 keyframe per case.

ffprobe checks the VUI and FFmpeg decodes Y′CbCr. The script applies the
inverse matrix, samples the center pixel of each patch and compares its RGB
values with the original chart. Each mean covers 96 channel values in 8-bit
code units.

| Codec | Mean absolute error, BT.709 → sRGB | Maximum error, BT.709 → sRGB |
| --- | --- | --- |
| HEVC 4:2:0 | 5.833 → 0.302 | 13 → 1 |
| H.264 4:2:0 | 5.833 → 0.302 | 13 → 1 |
| HEVC 4:4:4 | 5.885 → 0.292 | 13 → 2 |

For example, the BT.709 conversion mapped gray RGB (16, 16, 16) to
(28, 28, 28). The sRGB path preserved (16, 16, 16).

The chart isolates color conversion and the bitstream. It bypasses live
capture, the Windows client and physical displays. Panel calibration, display
profiles, system conversions, True Tone and HDR can all affect actual colors.
This mode cannot fully reproduce colors outside sRGB. Sampling patch centers
also misses chroma loss at the edges of colored text in 4:2:0.

The profile is selected at startup. It adds no CPU pixel readback or copy
and leaves the frame rate, bitrate and queue limits unchanged. The effect on
ScreenCaptureKit's internal conversion time on a real desktop remains unknown.
The earlier capture and throughput measurements predate the switch to sRGB.

## Encoder throughput

These results measure **HEVC 4:2:0 encoding only**. Each row represents one
10-second run from a cold start. Triples follow left / center / right order.
The independent sessions use 1920 × 1080, 1920 × 1080 and 1080 × 1920
respectively. The two packed runs feed one 5760 × 1080 synthetic image to a
single encoder. They create no combined virtual display.

| Requested FPS | Target Mbps | Encoded FPS | Mean ms | p95 ms | Skips before VT |
| --- | --- | --- | --- | --- | --- |
| [60 / 120 / 60](results/hevc-base.csv) | 30 / 60 / 30 | 59.9 / 119.6 / 59.9 | 3.87 / 5.67 / 9.34 | 5.04 / 8.53 / 12.09 | 1 / 4 / 1 |
| [90 / 90 / 90](results/hevc-90.csv) | 40 / 60 / 40 | 89.8 / 89.8 / 88.8 | 5.79 / 8.52 / 11.31 | 14.51 / 18.04 / 21.18 | 2 / 2 / 12 |
| [120 / 120 / 120](results/hevc-balanced.csv) | 50 / 80 / 50 | 115.3 / 108.1 / 101.0 | 9.65 / 11.98 / 14.20 | 16.74 / 19.08 / 20.87 | 47 / 119 / 190 |
| [144 / 240 / 144](results/hevc-target.csv) | 60 / 120 / 60 | 110.7 / 115.9 / 97.2 | 14.00 / 14.86 / 16.40 | 20.14 / 21.23 / 21.70 | 333 / 1,241 / 468 |
| [Packed 90](results/hevc-packed90.csv) | 150 | 89.8 | 9.22 | 11.67 | 2 |
| [Packed 120](results/hevc-packed120.csv) | 150 | 113.8 | 10.68 | 18.26 | 62 |

### What the benchmark measures

The benchmark prepares 12 IOSurface-backed NV12 frames per track before the
timed interval. Cycling through them moves a high-contrast pattern. For the
packed runs it combines three patterns in advance, rotating the portrait
pattern 90° clockwise. The timing excludes capture, composition, rotation, GPU
readback, transport, decoding and presentation. Packing would also require a
shared frame cadence, client-side separation and decoder support for a width
of 5760 pixels. These results cannot establish an end-to-end latency advantage.
Real desktops change at different rates and can produce very different loads.

The scheduler uses a monotonic clock. For simultaneous deadlines it submits
tracks in display order, which can favor the left screen. Latency runs from
submission to entry into the VideoToolbox output callback. It includes waiting
inside VideoToolbox and excludes Annex B packaging. FPS is the number of frames
delivered after draining the encoder divided by the submission window duration.

The last column adds `busy_skips` (both encoder slots occupied) and `late_skips`
(missed scheduling deadlines). VideoToolbox encoded every accepted frame in
all six runs, with `vt_drops=0`. Live capture also retains the latest surface
while a slot is unavailable. The `actual_mbps` column in each CSV reports the
measured mean compressed bitrate, which can differ from the requested value.

In the [original runs](results/original/hevc-base.csv), the same three patterns were
encoded without the speed preference or the bitrate burst limit. At
60 / 120 / 60, the center averaged 112.9 FPS and 12.16 ms. After requesting
`PrioritizeEncodingSpeedOverQuality` and a one-second `DataRateLimits` budget
of 1.5 times the nominal bitrate, it reached 119.6 FPS and 5.67 ms. The
visual tradeoff needs a client-side comparison. Run-to-run variance and
thermal effects were not measured. The 144 / 240 / 144 target was missed.
The 90 / 90 / 90 run came close to the requested frame counts, with a
right-screen p95 of 21.18 ms.

## Implementation notes

The reference implementation was
[Sunshine 2ad5224a](https://github.com/LizardByte/Sunshine/tree/2ad5224a79f5c89a9ca064d0c4a75efe81474338)
under GPLv3. Its asynchronous path in `src/video.cpp` selects one `disp` from
the first context. `src/platform/macos/sc_capture.mm` uses ScreenCaptureKit
and retains the latest frame. `vt_encoder.mm` uses VideoToolbox directly,
bounds the queue, emits Annex B and rejects AV1. The Wireless Dock module
uses Objective-C++ with ARC, maintains separate bounded queues for each role
and sends compressed data to the session manager independently of any global
display selector. The module is licensed under GPL-3.0-only.

[ScreenCaptureKit](https://developer.apple.com/documentation/screencapturekit/capturing-screen-content-in-macos)
supplies an IOSurface-backed `CVPixelBuffer`. The host passes it directly to
VideoToolbox without reading pixels on the CPU. Apple may perform internal
conversions, especially from BGRA to Main444. Each `SCStream` has a queue
depth of six. At most two frames are in flight to the encoder. Repeated idle
updates are skipped. The latest retained image can satisfy a keyframe request
on a static desktop. There is no dirty-rectangle transport, extra Metal
compositor or HDR path.

The module [requires hardware encoding](https://developer.apple.com/documentation/videotoolbox/kvtvideoencoderspecification_requirehardwareacceleratedvideoencoder)
and checks the encoder's hardware status before sending frames. H.264 and
HEVC keyframes carry SPS and PPS parameter sets. HEVC also carries VPS.
The default keyframe interval is twice the nominal FPS in frames, so an idle
desktop may go longer than two seconds between keyframes. Apple's dedicated
low-latency mode uses an infinite GOP and skips that interval setting.
HEVC Main444 requires `yuv444` and is incompatible with the dedicated mode.

System audio runs on its own serial queue. The host converts PCM to interleaved
48 kHz stereo S16, excludes audio from the current process and leaves the
microphone unused. Both tracks use host-clock timestamps in microseconds.

The video, audio and error callbacks can run concurrently. Buffers remain
valid only until the callback returns. Hand data off promptly, copy anything
needed later, and handle lifecycle operations and bitrate changes outside
callbacks. Read cumulative counters before stopping the stream. Compute rates
from counter deltas. `dropped` combines superseded pending frames with encoder
drops. Capture latency uses valid `SCStreamFrameInfoDisplayTime` samples only.
When `capture_samples` is zero, capture latency is unavailable.
