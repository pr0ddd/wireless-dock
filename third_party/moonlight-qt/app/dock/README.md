# Wireless Dock renderer for Moonlight Qt

The standalone CMake target `wd_render` provides one `wd::render::Video` per
logical display and one `wd::render::Audio` per session. The standard qmake
client keeps its settings. See [wd_render.hpp](wd_render.hpp) for the API.

## Design

At Moonlight Qt revision `55b2e2e8`, [Session](https://github.com/moonlight-stream/moonlight-qt/blob/55b2e2e8f5c73b51aef77300d597e205bddaceda/app/streaming/session.cpp) uses
`s_ActiveSession`, `s_ActiveSessionSemaphore(1)`, a single SDL window and a
shared callback table. A second session would wait for the first to end.
Wireless Dock isolates the FFmpeg decoder contexts instead. Its format
selection, low-latency options, single hardware decoder thread and extra
surfaces follow [Moonlight's FFmpeg implementation](https://github.com/moonlight-stream/moonlight-qt/blob/55b2e2e8f5c73b51aef77300d597e205bddaceda/app/streaming/video/ffmpeg.cpp).
The Mac presenter adapts the CVPixelBuffer path in
[vt_avsamplelayer.mm](https://github.com/moonlight-stream/moonlight-qt/blob/55b2e2e8f5c73b51aef77300d597e205bddaceda/app/streaming/video/ffmpeg-renderers/vt_avsamplelayer.mm).
The code and samples are part of Moonlight Qt under [GNU GPL v3](../../LICENSE).
Keep the notices and corresponding source with distributions and review
the licenses of the Qt and FFmpeg binaries being shipped.

Each output has its own AVCodecContext, decode thread, bounded queue of
complete access units and a replaceable pending frame. Overflow clears
stale data and emits `requestIdr()` for that track. The client skips dependent
frames until a keyframe arrives. A newly decoded frame can replace an older
frame that is waiting for the GUI thread. All outputs share that thread, so
a UI stall can delay every window. There is no independent vblank correction.

Windows preserve aspect ratio and use black bars outside the image. Losing
focus leaves the decoder running. Closing a window or removing its display
signals an error to the session owner, which releases input and rebuilds the
session. Interactive windows follow foreground focus. In view-only mode the
streams cover the taskbar without taking focus and hide the local pointer
over their own surfaces. Ctrl+Alt+F12 hides or restores the group.

- **Windows** uses [D3D11VA](https://ffmpeg.org/ffmpeg.html#Advanced-options)
  with NVIDIA vendor selection and adapter checks. The D3D11 video processor
  consumes [decoder surfaces](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11videodevice-createvideoprocessorinputview).
  Each output uses a flip-discard swap chain. [Present](https://learn.microsoft.com/en-us/windows/win32/api/dxgi/nf-dxgi-idxgiswapchain-present)
  uses interval zero and DO_NOT_WAIT. If the driver is busy, the presenter
  retries with the latest frame. This path requires no direct CUDA or NVDEC SDK calls.
- **macOS 14 and later** checks
  [VTIsHardwareDecodeSupported](https://developer.apple.com/documentation/videotoolbox/vtishardwaredecodesupported(_:))
  and sends VideoToolbox pixel buffers to AVSampleBufferDisplayLayer without
  copying them to CPU memory.
- **Headless diagnostics** use [av_hwframe_transfer_data](https://ffmpeg.org/doxygen/trunk/hw_decode_8c-example.html)
  for a SHA-256 digest of a 64 × 64 luma sample. This path targets 8-bit SDR.
- **Audio** uses [QAudioSink](https://doc.qt.io/qt-6/qaudiosink.html) with
  stereo 48 kHz s16le PCM. Select the output by QAudioDevice ID, set volume
  between 0 and 1, or mute it. The requested backend buffer is 16 ms. Actual
  buffering depends on the device. A separate 30 ms queue drops old samples
  on overflow. There is no A/V drift correction. Silence tests cannot establish
  audio quality or latency.

## Integration

Use `add_subdirectory(moonlight-qt/app/dock)` and link against `wd_render`.
Construct the objects and call `start`, `submit`, `stop`, `window` and `stats`
on the GUI thread. A headless test can use QCoreApplication. Submit an owning
QByteArray with timestamps in microseconds. Codec IDs 1 and 2 accept Annex B
H.264 and HEVC with parameter sets on keyframes. ID 3 accepts low-overhead
AV1 OBUs. Attach input handling to the QWindow returned by `window()`.
Set `previewGeometry` in Qt logical coordinates for single-screen tests.
Otherwise each window fills its QScreen.

The counters `received`, `bytes`, `decoded`, `rendered` and `dropped` are
cumulative. Divide changes by the measured interval for frame and bit rates.
A successful first submission of each unique frame increments `rendered`.
Repainting an exposed window does not double count. Drops can occur in the
decode queue, during recovery, while waiting for a keyframe or when a newer
frame replaces one awaiting display. These counts do not measure packet loss.
The latest CPU call durations appear in `decodeMs` and `renderMs`, with −1
for an unavailable measurement. They exclude asynchronous GPU completion and
panel latency. Use `stats().decoded` for the count, since the windowed signal
`decoded(ptsUs)` announces the latest ready frame. The hardware flag requires
a verified surface format and hardware context.

### Windows rotation and color

`VideoConfig.clockwiseDegrees` accepts 0, 90, 180 and 270. A panel turned
counterclockwise while Windows still reports 1920 × 1080 needs a 1080 × 1920
stream and 90° clockwise presentation. If Windows already reports portrait,
use 0°. [D3D11 rotation](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11videocontext-videoprocessorsetstreamrotation)
uses the source rectangle before rotation and the destination after rotation.
Unsupported hardware reports an error.

The first frame selects a stable SDR profile per track. Untagged video defaults
to limited-range BT.709. Explicit full-range and BT.601 tags take precedence.
VideoProcessorBlt converts YCbCr to RGB, scales and rotates in one call with
driver auto-processing disabled. The processor and swap chain agree on
[full-range sRGB](https://learn.microsoft.com/en-us/windows/win32/api/dxgicommon/ne-dxgicommon-dxgi_color_space_type)
(`DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709`). The client checks this at creation
and resize and expects an sRGB source from the Mac. Compare panels in sRGB mode
at similar luminance and a D65 white point. Metadata alone cannot calibrate
panels. Validate color and rotation on the target driver.

## Build and test

Use CMake 3.21+, Qt 6.5+ Core, Gui and Multimedia, and shared FFmpeg avcodec,
avutil and swscale libraries. The macOS arm64 test used SDK 27.3, Apple Clang
21, Qt 6.11.1 and FFmpeg 8.0. From `app/dock` on an Apple Silicon Mac with Homebrew, run

```sh
cmake -S . -B /tmp/wd-render -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/opt/homebrew
cmake --build /tmp/wd-render --parallel 4
ctest --test-dir /tmp/wd-render --output-on-failure
/tmp/wd-render/wd_render_test --software
/tmp/wd-render/wd_render_test
```

Running without options requires VideoToolbox. Software AV1 requires libdav1d.
The `--hevc` mode opens three HEVC instances. The test uses
[Moonlight's 720p frames](https://github.com/moonlight-stream/moonlight-qt/blob/55b2e2e8f5c73b51aef77300d597e205bddaceda/app/streaming/video/ffmpeg_videosamples.cpp) to verify
IDR requests, timestamp routing, counters, hardware status and restart.
Set `-DWD_RENDER_TESTS=ON` when building tests from the parent project.

On Windows, use x64 MSVC, Qt Multimedia and FFmpeg with D3D11VA and H.264,
HEVC and AV1 decoders. In Developer PowerShell, point QT_ROOT and FFMPEG_ROOT
at the respective SDK directories containing bin, include and lib. FFmpeg needs
MSVC import libraries.

```powershell
$env:PATH = "$env:QT_ROOT\bin;$env:FFMPEG_ROOT\bin;$env:PATH"
cmake -S . -B build-render -A x64 "-DCMAKE_PREFIX_PATH=$env:QT_ROOT" "-DWD_FFMPEG_ROOT=$env:FFMPEG_ROOT"
cmake --build build-render --config Release --parallel
ctest --test-dir build-render -C Release --output-on-failure
.\build-render\Release\wd_render_test.exe
.\build-render\Release\wd_render_test.exe --hevc
```

Check the hardware track names for D3D11VA and NVIDIA. Driver and profile
support determine whether the decoder accepts HEVC and AV1.

## Replay three HEVC streams

The Mac capture benchmark generates synthetic moving frames without accessing
a desktop. Use a fresh file prefix. From `app/dock`, run

```sh
cmake -S ../../../../mac-host/capture -B /tmp/wd-bench -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/wd-bench --target wd-vt-bench --parallel 3
/tmp/wd-bench/wd-vt-bench base hevc 3 /tmp/wd-bench/base
/tmp/wd-render/wd_render_replay /tmp/wd-bench/base
/tmp/wd-render/wd_render_replay /tmp/wd-bench/base --preview --silent-audio
```

For Windows, copy base-0.es, base-1.es and base-2.es together and pass the
path prefix `base`. Use `--preview` for three small windows or `--show` for
fullscreen windows in QGuiApplication screen order. Replay does not resolve
roles. The `--silent-audio` flag sends muted zero samples to the default device
and preserves system volume. Check inactive windows, Alt+Tab, mixed DPI,
portrait rotation, pointer visibility and recovery after display removal.

### Local Mac run on 21 December 2026

Headless replay decoded all three files and produced 178, 354 and 178 distinct
luma samples. A separate run used preview windows and silent audio. Frames
arrived at nominal rates of 60, 120 and 60 FPS. Timings include startup. This
file replay excludes the network.

| Display | Size | Submitted | Decoded | Presented | Drops | Decode p50 / p95, ms |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Left | 1920×1080 | 178 | 178 | 178 | 0 | 3.11 / 4.61 |
| Center | 1920×1080 | 354 | 354 | 351 | 3 | 2.57 / 4.37 |
| Right | 1080×1920 | 178 | 178 | 177 | 1 | 3.40 / 5.18 |

Preview timing used GUI notifications, with 178, 354 and 178 notifications.
The audio buffer reported no local drops. A separate software run overflowed
the input queues and requested IDRs. File playback has no feedback path to
the encoder, so that run lost frames.

Two CTest cases passed in Release and with AddressSanitizer and
UndefinedBehaviorSanitizer. VideoToolbox and software luma samples matched
on individual 720p H.264, HEVC and AV1 frames. AV1 decoder support says
nothing about hardware AV1 encoding. This replay used the Mac only.
