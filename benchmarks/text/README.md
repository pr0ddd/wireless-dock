# HEVC 4:2:0 and 4:4:4 on small text

On the M4 Pro, **4:4:4 preserved the color of fine strokes better**. Mean
RGB error on syntax-highlighted code fell by 38%. In the same short trial,
4:2:0 produced less error on black text. Ordinary documents are likely to
benefit less from switching formats than small, color-coded text.

[View crops at 1:1](results/text-1x.png) · [4× enlargement](results/text-4x.png) · [Measurements](results/metrics.csv) · [Frame sizes](results/frames.csv) · [ffprobe output](results/ffprobe.json)

![Matching crops from the source and decoded streams for frame four](results/text-1x.png)

View the PNGs at their original size to keep the browser from smoothing
the vertical stripes. The 4× enlargement repeats each pixel in a 4×4 block.
We verified that every pixel in the crops in both images matches the
corresponding source or decoded data.
The source contains both Latin and Cyrillic characters. Keeping the original
test strings allows direct comparison with the archived measurements.

## Results

The table shows mean absolute error per RGB channel on a scale of 0–255
across all four frames. Lower values indicate a closer match to the source.

| Region | HEVC 4:2:0 | HEVC 4:4:4 |
|---|---:|---:|
| Syntax-highlighted code | 13.78 | 8.55 |
| Black text on white | 5.41 | 8.08 |
| Red and blue lines, 1 pixel wide | 68.33 | 3.07 |
| Lines 2 pixels wide | 51.69 | 2.62 |
| Lines 3 pixels wide | 35.35 | 2.93 |

The stripes have nearly equal luma to isolate color detail. In 4:2:0, each
2×2 block shares one pair of chroma samples. When red and blue alternate
every pixel, they average out to purple. For two-pixel lines, the result
depends on how the lines align with the 2×2 grid. In frame four, shown
above, the grid boundaries run through the middle of those lines.

The stripes illustrate an extreme case. Real text also has luma contrast.
On the code sample, luma error (Y′) rose from 5.09 to 7.22 even as colors
moved closer to the original.

**The four frames totaled 352,632 bytes in 4:2:0 and 532,114 bytes in
4:4:4 (+51%).** Both sessions targeted 45 Mbps. VideoToolbox (VT) averages
bitrate over time, so the first keyframe has an outsized effect on such a
short sequence. The 51% increase does not predict long-term network usage.

For the three P-frames, the time from submission to the VT callback ranged
from 3.31 to 3.62 ms for 4:2:0 and from 6.16 to 15.85 ms for 4:4:4.
The sequence included a cold start, and an active session may have competed
for the encoder. This short run cannot establish sustained FPS or end-to-end
latency.

## Bitrate while scrolling

In a [separate run](results/rates.csv), the M4 Pro host encoder received
the same 180 synthetic 1920×1080 frames in each mode. The content scrolled
vertically by 13 pixels per frame and changed pages every 45 frames.
Timestamps corresponded to 90 updates per second. The frame rate hints
sent to VideoToolbox matched the display profile of 240 Hz for 4:4:4 and
144 Hz for 4:2:0.

The test waits for every frame to avoid drops. Submission intervals do
not simulate actual presentation timing. We verified the decoded frame
count, chroma format and stream size.

| Chroma | Target Mbps | Actual Mbps | RGB error, code | RGB error, black text |
|---|---:|---:|---:|---:|
| 4:4:4 | 120 | 36.92 | 1.351 | 0.803 |
| 4:4:4 | 150 | 36.22 | 1.288 | 0.744 |
| 4:4:4 | 180 | 35.32 | 1.254 | 0.711 |
| 4:2:0 | 60 | 60.35 | 11.458 | 0.928 |
| 4:2:0 | 75 | 64.44 | 11.381 | 0.799 |
| 4:2:0 | 90 | 65.26 | 11.355 | 0.748 |

Raising the target from 75 to 90 Mbps and from 150 to 180 Mbps reduced RGB
error on colored code by 0.23% and 2.65%, respectively. Increasing the
bitrate in 4:2:0 made almost no difference to the one-pixel stripes.

These measurements quantify pixel accuracy. They do not establish how
noticeable the differences are. Actual bitrate depends heavily on content
and fell well below some targets in this sample. We ran each setting once
while a regular session was active. The encode times in the CSV include
hardware contention. Choosing a profile calls for longer network tests
under real workloads at matching frame rates.

After building the benchmark, run this command from `benchmarks/text` to
repeat the scrolling test.

```sh
python3 rates.py .build/wd-text-bench > .build/rates.csv
```

## Detailed motion and bitrate selection

For a bandwidth-saving trial, start with **45/90/45 Mbps**. Compared with
75/150/75, the estimated combined bitrate fell by 40% during complex motion
and about 22% while scrolling text. On the center display, mean RGB error
for colored code rose from 1.29 to 1.47 on a 0–255 scale.

Of the lower-bitrate profiles, 60/120/60 preserved the most detail. It
saved only 4.5% on text. Both are candidates for testing at the workstation.
The benchmark leaves session settings unchanged.

| Target Mbps, left / center / right | Motion, total Mbps | Scrolling, total Mbps | Motion RGB PSNR, side / center, dB | p95 frame size, side / center, kB |
|---|---:|---:|---:|---:|
| 75 / 150 / 75 | 299.81 | 165.10 | 33.00 / 36.02 | 123 / 239 |
| 60 / 120 / 60 | 239.78 | 157.62 | 32.67 / 35.47 | 104 / 198 |
| 45 / 90 / 45 | 179.80 | 128.48 | 32.27 / 34.82 | 83 / 155 |
| 30 / 60 / 30 | 119.93 | 94.73 | 31.68 / 34.04 | 59 / 114 |

The totals combine separate measurements of one HEVC 4:2:0 side stream
and one HEVC 4:4:4 center stream, counting the side stream twice. All runs
used 1920×1080. The estimate excludes live networking, three concurrent
streams, portrait orientation and protocol overhead. One kB is 1,000 bytes.

The [eight motion runs](results/motion.csv) and [scrolling test](results/rates.csv)
used the same 90 FPS timestamps and VT frame rate hints of 144 and 240 Hz.
A synthetic camera moves, rotates and zooms over colorful terrain. The
generator builds the texture once from eight scales of noise. Each run
used one hardware VT session to encode 180 frames, including one keyframe.
The source BGRA checksum matched across all eight runs and the reference
frames rendered again for scoring.

ffprobe verified the HEVC format, color metadata, frame count and frame
sizes. Bitrate is based on the Annex B stream size for two seconds of video.
Frame preparation time is excluded from that duration.

FFmpeg decoded each stream to RGB, expanding video range using BT.709.
The comparison covers all 373,248,000 pixels. MAE is the mean absolute
error. PSNR equals `10 log₁₀(255² / MSE)`, where MSE is the mean squared
error over the entire sequence. Higher PSNR indicates more accurate pixel
reconstruction.

The CSV also includes luma (Y′) metrics, maximum frame size and p95 encode
time. The 95th percentile is the 171st of 180 values in ascending order.
The two-second synthetic test does not measure perceptual differences,
sustained FPS or display latency.

```sh
python3 rates.py .build/wd-text-bench --motion > .build/motion.csv
.build/wd-text-bench sample-motion .build/sample.png
```

## Test setup and reproduction

The four-frame test ran on December 21, 2026, on a MacBook Pro with an
Apple M4 Pro running macOS 27.2.1. CoreText and CoreGraphics rendered the
test in memory. Each 1920×1080 frame contained twelve regions with varying
font sizes, a frame number and a shift of a few pixels. Both sessions used
the same four sRGB source buffers. The test excluded the user's desktop,
application windows and monitor settings.

- Both sessions used the same [Encoder](../../mac-host/capture/encoder.mm)
  with hardware acceleration required. They ran sequentially, each encoding
  one I-frame and three P-frames. Timestamps and the frame rate hint were
  set for 90 Hz.
- The 4:2:0 path used synthetic NV12 420v input with a BT.709 matrix and
  chroma averaged over each 2×2 block. The 4:4:4 path used BGRA input with
  conversion in VT. These are the two input paths used by the app.
  ScreenCaptureKit's actual conversion algorithm may differ.
- ffprobe confirmed HEVC Main yuv420p and HEVC RExt yuv444p, each with
  four frames and no B-frames. Both streams used video range, BT.709 matrix
  and primaries, and the IEC 61966-2-1 (sRGB) transfer function. FFmpeg 8.0
  decoded and expanded the video range to RGB with bilinear chroma
  interpolation. Windows drivers may reconstruct chroma differently. The
  test excluded NVDEC, presentation on the LG monitors and physical panel
  color measurements.
- Text measurements include source pixels that differ from the background by
  more than eight levels in at least one channel. Line measurements include
  every pixel inside each striped rectangle. The CSV reports Y′ error
  separately, calculated from output RGB using BT.709 coefficients.

To repeat the test in a separate directory, run the following commands
from this directory on a Mac with Xcode, CMake, Python 3 and FFmpeg in
`PATH`.

```sh
cmake -S . -B .build -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0
cmake --build .build --parallel 2
python3 run.py .build/wd-text-bench .build/repeat
```

The test removes temporary source and decoded buffers after the run. It
keeps the PNGs, metrics, stream parameters and per-frame sizes. The program
uses no ScreenCaptureKit APIs and creates no virtual displays.
