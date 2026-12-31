// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace wd::capture {
enum class Codec : uint8_t { H264 = 1, HEVC = 2, AV1 = 3 };

struct Config {
    uint32_t display_id = 0; // Current CGDirectDisplayID resolved by the display manager.
    uint32_t width = 1920, height = 1080, fps = 60, bitrate_bps = 30000000;
    Codec codec = Codec::HEVC;
    bool audio = false, cursor = true;
    uint32_t keyframe_interval = 0; // Frames. 0 selects two seconds at nominal fps.
    bool low_latency_rate_control = false; // Request Apple's dedicated encoder. No fallback.
    bool yuv444 = false; // HEVC Main444 only. Explicit opt-in after checking decoder support.
};

// Buffers are borrowed until callback return. PTS uses the host clock in microseconds.
// Video is one Annex B access unit (AV1: low-overhead OBU). Audio is interleaved S16,
// 48 kHz, stereo. Set Config::audio on exactly one stream when audio is enabled.
// Hand off quickly, never throw or call start/stop/set_bitrate/destruct from callbacks. Video,
// audio and error can arrive concurrently. Post errors to the session owner.
struct Callbacks {
    std::function<void(const uint8_t*, size_t, uint64_t pts_us, bool key)> video;
    std::function<void(const int16_t*, size_t stereo_frames, uint64_t pts_us)> audio;
    std::function<void(const std::string&)> error;
};

// Cumulative counters since start. Divide differences by elapsed wall time to obtain rates.
// Latencies are cumulative microseconds. A zero denominator means unavailable.
struct Stats {
    uint64_t captured = 0, encoded = 0, dropped = 0, bytes = 0, keyframes = 0;
    uint64_t capture_us = 0, capture_samples = 0, encode_us = 0, audio_frames = 0;
    uint64_t superseded = 0, encoder_drops = 0;
    bool hardware = false;
};

class Stream {
public:
    Stream();
    ~Stream();
    Stream(const Stream&) = delete;
    Stream& operator=(const Stream&) = delete;

    // One lifecycle owner, normally the session worker. Never prompts for TCC.
    bool start(const Config&, Callbacks, std::string& error);
    void stop();
    void request_idr();
    bool show_cursor(bool visible);
    bool set_audio(bool enabled);
    bool set_bitrate(uint32_t bps);
    Stats stats() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

bool screen_access();
bool hardware_available(Codec, uint32_t width, uint32_t height);
} // namespace wd::capture
