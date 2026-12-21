// SPDX-License-Identifier: GPL-3.0-only
#include "encoder.hpp"
#include <iostream>

using namespace wd::capture;

// Exercise guards before any hardware or screen access.
int main() {
    Config cfg{};
    std::string err;
    Stream s;
    if (s.start(cfg, {}, err) || err.empty() || s.stats().hardware || s.set_bitrate(30000000)) return 1;
    s.request_idr();
    s.stop();
    s.stop();
    const auto rejected = [](Config invalid) {
        detail::Encoder encoder;
        std::string message;
        return !encoder.open(invalid, {}, message) && message == "Invalid encoder configuration" &&
               !encoder.stats().hardware;
    };
    cfg.fps = 0;
    if (!rejected(cfg)) return 1;
    cfg.fps = 60;
    cfg.width = 1919;
    if (!rejected(cfg)) return 1;
    cfg.width = 1920;
    cfg.bitrate_bps = 0;
    if (!rejected(cfg)) return 1;
    cfg.bitrate_bps = 30000000;
    cfg.codec = Codec::H264;
    cfg.yuv444 = true;
    if (!rejected(cfg)) return 1;
    cfg.codec = Codec::HEVC;
    cfg.low_latency_rate_control = true;
    if (!rejected(cfg)) return 1;
    std::cout << "Invalid inputs rejected safely\n";
}
