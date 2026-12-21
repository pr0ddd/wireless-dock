// SPDX-License-Identifier: GPL-3.0-only
// Explicit integration exercise only. Creates virtual screens temporarily.
#include "wd_capture.hpp"
#include <wd/displays.hpp>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <future>
#include <string_view>
#include <thread>

namespace {
int exercise(const std::vector<wd::ActiveDisplay>& displays, bool mixed) {
    using namespace wd::capture;
    if (displays.size() != 3) return 1;
    std::atomic<bool> failed{false};
    std::array<Stream, 3> streams;
    for (size_t i = 0; i < streams.size(); ++i) {
        const auto& d = displays[i];
        Config cfg{d.id, uint32_t(d.spec.width), uint32_t(d.spec.height), uint32_t(d.spec.fps),
                   d.spec.role == "center" ? 60000000u : 30000000u};
        cfg.audio = d.spec.role == "center";
        cfg.yuv444 = mixed && d.spec.role == "right";
        if (mixed && d.spec.role == "left") cfg.codec = Codec::H264;
        std::string err;
        Callbacks callbacks{
            [](const uint8_t*, size_t, uint64_t, bool) {},
            [](const int16_t*, size_t, uint64_t) {},
            [&, i](const std::string& msg) {
                failed = true;
                fprintf(stderr, "Track %zu: %s\n", i, msg.c_str());
            }
        };
        if (!streams[i].start(cfg, std::move(callbacks), err)) {
            fprintf(stderr, "Starting %s: %s\n", d.spec.role.c_str(), err.c_str());
            return 1;
        }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    for (auto& s : streams) s.request_idr();
    std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    for (size_t i = 0; i < streams.size(); ++i) {
        auto s = streams[i].stats();
        const auto& d = displays[i].spec;
        printf("role=%s resolution=%dx%d hw=%d captured=%llu encoded=%llu keyframes=%llu "
               "dropped=%llu audio_frames=%llu\n", d.role.c_str(), d.width, d.height, s.hardware,
               s.captured, s.encoded, s.keyframes, s.dropped, s.audio_frames);
        if (!s.hardware || !s.captured || !s.encoded || s.keyframes < 2 ||
            (d.role == "center") != bool(s.audio_frames)) failed = true;
        streams[i].stop();
    }
    return failed;
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2 || (std::string_view(argv[1]) != "--exercise" &&
                      std::string_view(argv[1]) != "--exercise-mixed")) {
        fprintf(stderr, "wd-capture-layout-test --exercise | --exercise-mixed\n");
        return 2;
    }
    if (!wd::capture::screen_access()) return 77;
    try {
        const auto previous = CGMainDisplayID();
        wd::DisplayManager manager;
        const auto screens = manager.start(wd::homeDisplays());
        auto worker = std::async(std::launch::async, exercise, screens,
                                 std::string_view(argv[1]) == "--exercise-mixed");
        while (worker.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready)
            CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.02, false);
        const auto result = worker.get();
        manager.stop();
        if (CGMainDisplayID() != previous) {
            fprintf(stderr, "Previous primary display changed\n");
            return 1;
        }
        printf("Previous primary display restored\n");
        return result;
    } catch (const std::exception& e) {
        fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
