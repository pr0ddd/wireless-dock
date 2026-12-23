# Roadmap

## Next hardware checks

- **Input and focus** · With Accessibility enabled, test a physical mouse
  drag between landscape and portrait displays, English and Russian keyboard
  layouts, the Windows key, Alt+Tab and F9–F12. The input tests cover
  coordinate transforms, rotations and event construction.
- **A full day of use** · Compare 60 / 120 / 60 FPS with 90 FPS on all
  displays during development, web browsing and video playback. Use the
  per-stage counters to investigate startup drops on the left display.
  Check for stutter, audio drift and playback through the selected speakers.
- **Recovery** · Repeat the powered lid test across extended sleep, changes
  in power source and network interruptions. Unplug physical displays and
  check whether application windows return to their previous locations.
  Test recovery after an unexpected exit and the connection prompt on
  returning to the home network.
- **Image quality and latency** · Measure input-to-photon latency with a
  high-speed camera. Run a longer scrolling test with HEVC 4:4:4 and measure
  color accuracy with a colorimeter.

## Engineering priorities

- Compare independent TLS streams with authenticated UDP and forward error
  correction on unstable networks. Use the results to guide adaptive bitrate.
- Verify that macOS retains permissions between successive Developer ID
  releases. Sign the Windows installer and review third-party licenses.
- Test multiple paired computers, native folder drops, transfer progress
  and resume. Measure control latency during sustained file transfers.
