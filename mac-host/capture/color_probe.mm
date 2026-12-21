// SPDX-License-Identifier: GPL-3.0-only
// Synthetic patches only. No stream, screen enumeration, TCC checks or windows.
#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#include "encoder.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <utility>

namespace {
using namespace wd::capture;

// Rows of neutral greys, primaries, secondaries, skin tones and desktop-like accents.
using RGB = std::array<uint8_t, 3>;
constexpr RGB patches[] = {
    {0,0,0},{4,4,4},{8,8,8},{12,12,12},{16,16,16},{24,24,24},{32,32,32},{48,48,48},
    {64,64,64},{96,96,96},{128,128,128},{160,160,160},{192,192,192},{224,224,224},{245,245,245},{255,255,255},
    {255,0,0},{0,255,0},{0,0,255},{255,255,0},{0,255,255},{255,0,255},{188,138,110},{115,82,68},
    {20,27,40},{45,65,108},{80,133,234},{224,99,81},{100,192,122},{160,126,185},{249,151,72},{232,234,242}
};
constexpr unsigned width = 640, height = 320, cell = 80;
constexpr unsigned columns = width / cell;

CVPixelBufferRef chart(detail::SdrColor color, bool bgra) {
    auto srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    auto dest = CGColorSpaceCreateWithName(color.space);
    std::array<RGB, std::size(patches)> values{};
    for (size_t i = 0; i < values.size(); ++i) {
        const auto& c = patches[i];
        const CGFloat rgba[] = {c[0]/255., c[1]/255., c[2]/255., 1};
        auto src = CGColorCreate(srgb, rgba);
        auto matched = CGColorCreateCopyByMatchingToColorSpace(dest, kCGRenderingIntentRelativeColorimetric,
                                                               src, nullptr);
        if (!matched) {
            CGColorRelease(src);
            CGColorSpaceRelease(dest);
            CGColorSpaceRelease(srgb);
            return nullptr;
        }
        auto v = CGColorGetComponents(matched);
        for (int j = 0; j < 3; ++j) values[i][j] = std::clamp(std::lround(255 * v[j]), 0L, 255L);
        CGColorRelease(matched);
        CGColorRelease(src);
    }
    CGColorSpaceRelease(srgb);
    CGColorSpaceRelease(dest);

    NSDictionary* attrs = @{(__bridge NSString*)kCVPixelBufferIOSurfacePropertiesKey: @{}};
    CVPixelBufferRef buffer = nullptr;
    auto format = bgra ? kCVPixelFormatType_32BGRA : kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
    if (CVPixelBufferCreate(nullptr, width, height, format, (__bridge CFDictionaryRef)attrs, &buffer)
        != kCVReturnSuccess || CVPixelBufferLockBaseAddress(buffer, 0) != kCVReturnSuccess) {
        if (buffer) CVPixelBufferRelease(buffer);
        return nullptr;
    }
    color.tag_pattern(buffer);
    for (unsigned y = 0; y < height; ++y) {
        auto row = bgra ? static_cast<uint8_t*>(CVPixelBufferGetBaseAddress(buffer)) +
                            y * CVPixelBufferGetBytesPerRow(buffer)
                        : static_cast<uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(buffer, 0)) +
                            y * CVPixelBufferGetBytesPerRowOfPlane(buffer, 0);
        auto uv = bgra ? nullptr : static_cast<uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(buffer, 1)) +
                                    y/2 * CVPixelBufferGetBytesPerRowOfPlane(buffer, 1);
        for (unsigned x = 0; x < width; ++x) {
            auto c = values[(y / cell) * columns + x / cell];
            if (bgra) {
                for (int j = 0; j < 3; ++j) row[4*x + j] = c[2-j];
                row[4*x + 3] = 255;
            } else {
                const double yp = .2126 * c[0] + .7152 * c[1] + .0722 * c[2];
                row[x] = std::lround(16 + 219 * yp / 255.);
                if (!(x%2 || y%2)) {
                    uv[x] = std::lround(128 + 112 * (c[2] - yp) / (255. * (1 - .0722)));
                    uv[x+1] = std::lround(128 + 112 * (c[0] - yp) / (255. * (1 - .2126)));
                }
            }
        }
    }
    CVPixelBufferUnlockBaseAddress(buffer, 0);
    return buffer;
}

bool encode(bool legacy, Codec codec, bool bgra, const std::string& path) {
    Config cfg{0, width, height, 60, 12000000, codec};
    cfg.yuv444 = bgra;
    const auto color = legacy ? detail::SdrColor::video709() : detail::SdrColor::for_codec(codec);
    auto image = chart(color, bgra);
    if (!image) return false;
    detail::Encoder encoder;
    std::vector<uint8_t> unit;
    Callbacks cb{};
    cb.video = [&](const uint8_t* data, size_t size, uint64_t, bool key) {
        if (key) unit.assign(data, data + size);
    };
    cb.error = [](const std::string& err) { fprintf(stderr, "%s\n", err.c_str()); };
    std::string error;
    const bool submitted = encoder.open(cfg, std::move(cb), error, color) &&
                           encoder.submit(image, detail::clock_us());
    encoder.finish();
    CVPixelBufferRelease(image);
    if (!submitted || !encoder.stats().hardware || unit.empty()) {
        fprintf(stderr, "%s: %s\n", path.c_str(), error.c_str());
        return false;
    }
    auto file = fopen(path.c_str(), "wbx");
    if (!file) return false;
    bool ok = fwrite(unit.data(), 1, unit.size(), file) == unit.size();
    return fclose(file) == 0 && ok;
}
} // namespace

int main(int argc, char** argv) {
    @autoreleasepool {
        if (argc != 2) return 2;
        for (size_t i = 0; i < std::size(patches); ++i) {
            const auto& p = patches[i];
            printf("%zu,%zu,%d,%d,%d\n", (i%columns)*cell+cell/2,(i/columns)*cell+cell/2,p[0],p[1],p[2]);
        }
        for (bool legacy : {true, false}) {
            auto color = legacy ? detail::SdrColor::video709() : detail::SdrColor::for_codec(Codec::HEVC);
            SCStreamConfiguration* settings = [SCStreamConfiguration new];
            settings.colorSpaceName = color.space;
            settings.colorMatrix = kCVImageBufferYCbCrMatrix_ITU_R_709_2;
            if (!CFEqual(settings.colorSpaceName, legacy ? kCGColorSpaceITUR_709 : kCGColorSpaceSRGB) ||
                !CFEqual(settings.colorMatrix, kCVImageBufferYCbCrMatrix_ITU_R_709_2)) return 1;
            auto prefix = std::string(argv[1]) + (legacy ? "/video-" : "/desktop-");
            if (!encode(legacy, Codec::HEVC, false, prefix+"hevc.es") ||
                !encode(legacy, Codec::HEVC, true, prefix+"hevc444.es") ||
                !encode(legacy, Codec::H264, false, prefix+"h264.es")) return 1;
        }
    }
}
