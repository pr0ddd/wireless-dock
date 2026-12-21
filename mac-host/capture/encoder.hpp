// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "sdr.hpp"
#include <CoreMedia/CoreMedia.h>
#include <CoreVideo/CoreVideo.h>
#include <VideoToolbox/VideoToolbox.h>
#include <atomic>
#include <vector>

namespace wd::capture::detail {
uint64_t clock_us();

// One serial submission queue per encoder. VideoToolbox callbacks run on its
// output queue, in decode order. Disable frame reordering for presentation order.
class Encoder {
public:
    Encoder() = default;
    Encoder(const Encoder&) = delete;
    Encoder& operator=(const Encoder&) = delete;
    ~Encoder();
    bool open(const Config&, Callbacks, std::string& error);
    bool open(const Config&, Callbacks, std::string& error, SdrColor);
    bool submit(CVPixelBufferRef image, uint64_t pts_us);
    void request_idr() { force_.store(true); }
    bool bitrate(uint32_t bps);
    void finish();
    Stats stats() const;
    bool busy() const { return in_flight_.load() >= 2; }
    bool failed() const { return failed_.load(); }
    std::function<void(uint64_t)> measure_latency; // Set before submission, invoked on VT output.

private:
    void fail(const std::string&);
    void output(OSStatus, VTEncodeInfoFlags, CMSampleBufferRef,
                uint64_t pts_us, uint64_t start_us, bool requested);

    VTCompressionSessionRef session_ = nullptr;
    Config config_{};
    Callbacks callbacks_{};
    std::vector<uint8_t> bytes_;
    std::atomic<bool> force_{true}, failed_{false}, hardware_{false};
    std::atomic<unsigned> in_flight_{0};
    std::atomic<uint64_t> encoded_{0}, dropped_{0}, total_bytes_{0}, keyframes_{0}, encode_us_{0};
    bool rate_limit_ = false;
    uint64_t last_pts_ = 0;
    uint64_t last_delivered_ = 0;
};
} // namespace wd::capture::detail
