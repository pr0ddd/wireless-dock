// SPDX-License-Identifier: GPL-3.0-only
#import <Foundation/Foundation.h>
#include "encoder.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <numeric>
#include <pthread.h>
#include <string_view>
#include <thread>

namespace {
using namespace wd::capture;

// An immutable bank of IOSurfaces is prepared outside the timed interval.
// High-contrast moving glyph-like blocks exercise temporal prediction. This
// isolates encoder throughput, not screen capture, transport, or presentation.
CVPixelBufferRef pattern(const Config& cfg, unsigned screen, unsigned frame) {
    CVPixelBufferRef image = nullptr;
    NSDictionary* attrs = @{(__bridge NSString*)kCVPixelBufferIOSurfacePropertiesKey: @{}};
    auto result = CVPixelBufferCreate(nullptr, cfg.width, cfg.height,
        cfg.yuv444 ? kCVPixelFormatType_444YpCbCr8BiPlanarVideoRange
                   : kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,
        (__bridge CFDictionaryRef)attrs, &image);
    if (result != noErr) return nullptr;
    if (CVPixelBufferLockBaseAddress(image, 0) != noErr) {
        CVPixelBufferRelease(image);
        return nullptr;
    }
    for (unsigned y = 0; y < cfg.height; ++y) {
        auto row = static_cast<uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(image, 0)) +
                   y * CVPixelBufferGetBytesPerRowOfPlane(image, 0);
        for (unsigned x = 0; x < cfg.width; ++x) {
            // In packed mode pre-rotate the portrait test panel clockwise.
            const auto pane = cfg.width == 5760 ? x / 1920 : screen;
            const bool rotate = cfg.width == 5760 && pane == 2;
            const auto u = rotate ? y : x % 1920;
            const auto w = rotate ? 1919 - (x % 1920) : y;
            const auto v = w + frame * 3;
            unsigned seed = (u / 10 + 1) * (v / 24 + pane + 1) * 2654435761u;
            bool line = (v % 24) < 14 && u % 10 < 7 && (seed & (1u << (u % 10 + v % 24)));
            bool overlay = u / 110 == frame && w / 100 == frame % 7;
            row[x] = overlay ? 160 : line ? 226 : uint8_t(24 + pane * 12);
        }
    }
    for (unsigned y = 0; y < CVPixelBufferGetHeightOfPlane(image, 1); ++y) {
        auto row = static_cast<uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(image, 1)) +
                   y * CVPixelBufferGetBytesPerRowOfPlane(image, 1);
        auto bytes = 2 * CVPixelBufferGetWidthOfPlane(image, 1);
        if (cfg.width == 5760) {
            for (unsigned i = 0; i < 3; ++i)
                memset(row + (bytes / 3) * i, 105 + i * 20, bytes / 3);
        } else memset(row, 105 + screen * 20, bytes);
    }
    CVPixelBufferUnlockBaseAddress(image, 0);
    detail::SdrColor::for_codec(cfg.codec).tag_pattern(image);
    return image;
}

struct Track {
    Config cfg;
    detail::Encoder encoder;
    std::array<CVPixelBufferRef, 12> bank{};
    std::vector<uint64_t> us;
    unsigned next = 0, submitted = 0, busy = 0, late = 0;
    FILE* dump = nullptr;
    bool write_error = false;

    ~Track() {
        encoder.finish();
        if (dump) fclose(dump);
        for (auto image : bank) if (image) CVPixelBufferRelease(image);
    }
    bool open(Config settings, unsigned i, std::string_view prefix, unsigned seconds) {
        cfg = settings;
        if (!prefix.empty()) {
            auto path = std::string(prefix) + "-" + std::to_string(i) + ".es";
            dump = fopen(path.c_str(), "wbx");
            if (!dump) { perror(path.c_str()); return false; }
        }
        us.reserve(cfg.fps * seconds);
        encoder.measure_latency = [this](uint64_t t) { us.push_back(t); };
        Callbacks callbacks{};
        callbacks.video = [this](const uint8_t* data, size_t size, uint64_t, bool) {
            if (dump && fwrite(data, 1, size, dump) != size) write_error = true;
        };
        callbacks.error = [i](const std::string& msg) { fprintf(stderr, "track %u: %s\n", i, msg.c_str()); };
        std::string error;
        if (!encoder.open(cfg, std::move(callbacks), error)) {
            fprintf(stderr, "track %u: %s\n", i, error.c_str());
            return false;
        }
        for (unsigned j = 0; j < bank.size(); ++j)
            if (!(bank[j] = pattern(cfg, i, j))) return false;
        return true;
    }

    uint64_t due() const { return (next * 1000000ULL) / cfg.fps; }

    bool report(unsigned i, unsigned seconds) {
        encoder.finish();
        if (dump && fflush(dump)) write_error = true;
        auto s = encoder.stats();
        if (!s.hardware || !s.encoded || us.empty() || write_error || encoder.failed()) return false;
        std::sort(us.begin(), us.end());
        printf("%u,%u,%u,%u,%u,%u,%llu,%u,%u,%llu,%.2f,%.2f,%.3f,%.3f,%.3f,%.3f,%llu\n",
            i, cfg.width, cfg.height, cfg.fps, cfg.bitrate_bps, submitted, s.encoded,
            busy, late, s.dropped, s.encoded / double(seconds), s.bytes * 8e-6 / seconds,
            s.encode_us / (s.encoded * 1000.), us[(us.size()-1)/2] / 1000.,
            us[(us.size()*95-1)/100] / 1000., us[(us.size()*99-1)/100] / 1000., s.keyframes);
        return submitted == s.encoded + s.dropped && submitted + late + busy == cfg.fps * seconds;
    }
};

int bench(std::string_view profile, Codec codec, bool yuv444, unsigned seconds, std::string_view prefix) {
    const bool target = profile == "target";
    const bool office = profile == "90";
    const bool balanced = profile == "balanced";
    const bool packed = profile == "packed90" || profile == "packed120";
    const bool single = profile == "single" || packed;
    if (!target && !office && !balanced && !single && profile != "base") return 2;
    const unsigned count = single ? 1 : 3;
    std::array<Track, 3> tracks;
    for (unsigned i = 0; i < count; ++i) {
        const bool middle = i == 1;
        const unsigned fps = office ? 90 : target ? (middle ? 240 : 144) : (balanced || middle) ? 120 : 60;
        const unsigned mbps = office ? (middle ? 60 : 40) : target ? (middle ? 120 : 60) : balanced ? (middle ? 80 : 50) : (middle ? 60 : 30);
        Config cfg{0, i == 2 ? 1080u : 1920u, i == 2 ? 1920u : 1080u, fps, mbps * 1000000, codec};
        if (packed) cfg = {0, 5760, 1080, profile == "packed90" ? 90u : 120u, 150000000, codec};
        cfg.yuv444 = yuv444;
        if (!tracks[i].open(cfg, i, prefix, seconds)) return 1;
    }
    const auto start = detail::clock_us();
    const auto interval = seconds * 1000000ULL;
    for (;;) {
        auto next = uint64_t(interval);
        for (unsigned i = 0; i < count; ++i) next = std::min(next, tracks[i].due());
        if (next >= interval) break;
        auto now = detail::clock_us();
        if (now < start + next) std::this_thread::sleep_for(std::chrono::microseconds(start + next - now));
        now = detail::clock_us();
        for (unsigned i = 0; i < count; ++i) {
            auto& t = tracks[i];
            if (t.due() + start > now || t.next == t.cfg.fps * seconds) continue;
            const auto idx = unsigned(std::min<uint64_t>(t.cfg.fps * seconds - 1, (now - start) * t.cfg.fps / 1000000));
            if (idx > t.next) { t.late += idx - t.next; t.next = idx; }
            if (t.encoder.busy()) ++t.busy;
            else if (t.encoder.submit(t.bank[t.next % t.bank.size()], detail::clock_us())) ++t.submitted;
            else return 1;
            ++t.next;
        }
    }
    printf("track,width,height,target_fps,target_bps,submitted,encoded,busy_skips,late_skips,vt_drops,"
           "fps,actual_mbps,mean_ms,p50_ms,p95_ms,p99_ms,keyframes\n");
    bool valid = true;
    for (unsigned i = 0; i < count; ++i) valid &= tracks[i].report(i, seconds);
    return !valid;
}
} // namespace

int main(int argc, char** argv) {
    @autoreleasepool {
        if (argc != 4 && argc != 5) {
            fprintf(stderr, "wd-vt-bench base|90|balanced|target|single|packed90|packed120 hevc|hevc444|h264|av1 SECONDS [SYNTHETIC_DUMP_PREFIX]\n");
            return 2;
        }
        std::string_view codec(argv[2]);
        if (codec != "hevc" && codec != "hevc444" && codec != "h264" && codec != "av1") return 2;
        const auto type = (codec == "hevc" || codec == "hevc444") ? Codec::HEVC : codec == "h264" ? Codec::H264 : Codec::AV1;
        unsigned seconds = 0;
        auto end = argv[3] + strlen(argv[3]);
        auto rc = std::from_chars(argv[3], end, seconds);
        if (rc.ec != std::errc{} || rc.ptr != end || seconds < 1 || seconds > 300) return 2;
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
        return bench(argv[1], type, codec == "hevc444", seconds, argc == 5 ? argv[4] : "");
    }
}
