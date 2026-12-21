// SPDX-License-Identifier: GPL-3.0-only
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#include "encoder.hpp"
#include <cstdio>
#include <cstring>
#include <thread>
#include <chrono>

namespace {
using namespace wd::capture;

// Enumerate supported profile names. Separately test an actual 4:4:4 input
// through the default hardware profile. The input format alone proves nothing
// about the encoded bitstream, so inspect the hvcC chroma_format_idc as well.
void probe_chroma() {
    VTCompressionSessionRef session = nullptr;
    NSDictionary* spec = @{(__bridge NSString*)kVTVideoEncoderSpecification_RequireHardwareAcceleratedVideoEncoder: @YES};
    OSStatus status = VTCompressionSessionCreate(nullptr, 1920, 1080, kCMVideoCodecType_HEVC,
        (__bridge CFDictionaryRef)spec, nullptr, nullptr, nullptr, nullptr, &session);
    if (status != noErr) {
        printf("hevc_probe_444 create_status=%d\n", status);
        return;
    }
    CFDictionaryRef supported = nullptr;
    if (VTSessionCopySupportedPropertyDictionary(session, &supported) == noErr && supported) {
        NSDictionary* props = (__bridge NSDictionary*)supported;
        NSDictionary* profiles = props[(__bridge NSString*)kVTCompressionPropertyKey_ProfileLevel];
        NSArray* values = profiles[(__bridge NSString*)kVTPropertySupportedValueListKey];
        if (values) printf("hevc_profiles=%s\n", [values componentsJoinedByString:@","].UTF8String);
        CFRelease(supported);
    }
    NSDictionary* attributes = @{(__bridge NSString*)kCVPixelBufferIOSurfacePropertiesKey: @{}};
    CVPixelBufferRef image = nullptr;
    status = CVPixelBufferCreate(nullptr, 1920, 1080, kCVPixelFormatType_444YpCbCr8BiPlanarVideoRange,
                                 (__bridge CFDictionaryRef)attributes, &image);
    __block int chroma = -1;
    __block OSStatus output = -1;
    if (status == noErr) status = CVPixelBufferLockBaseAddress(image, 0);
    if (status == noErr) {
        for (size_t i = 0; i < CVPixelBufferGetPlaneCount(image); ++i) {
            memset(CVPixelBufferGetBaseAddressOfPlane(image, i), 128,
                   CVPixelBufferGetHeightOfPlane(image, i) * CVPixelBufferGetBytesPerRowOfPlane(image, i));
        }
        CVPixelBufferUnlockBaseAddress(image, 0);
        detail::SdrColor::for_codec(Codec::HEVC).tag_pattern(image);
        status = VTCompressionSessionEncodeFrameWithOutputHandler(
            session, image, kCMTimeZero, kCMTimeInvalid, nullptr, nullptr,
            ^(OSStatus result, VTEncodeInfoFlags, CMSampleBufferRef sample) {
                output = result;
                if (result != noErr || !sample) return;
                auto format = CMSampleBufferGetFormatDescription(sample);
                NSDictionary* atoms = (__bridge NSDictionary*)CMFormatDescriptionGetExtension(
                    format, kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms);
                NSData* record = atoms[@"hvcC"];
                if (record.length > 16) chroma = static_cast<const uint8_t*>(record.bytes)[16] & 3;
            });
        VTCompressionSessionCompleteFrames(session, kCMTimeInvalid);
    }
    printf("hevc_probe_444 input=444v status=%d output_status=%d hvcC_chroma_format_idc=%d\n",
           status, output, chroma);
    if (image) CVPixelBufferRelease(image);
    VTCompressionSessionInvalidate(session);
    CFRelease(session);
}

int capture(bool audio, bool yuv444) {
    if (!screen_access()) {
        fprintf(stderr, "Screen Recording permission unavailable. No capture attempted.\n");
        return 2;
    }
    Config cfg{};
    cfg.display_id = CGMainDisplayID();
    cfg.audio = audio;
    cfg.yuv444 = yuv444;
    Stream stream;
    std::atomic<bool> failed{false};
    std::string err;
    Callbacks cb{
        [](const uint8_t*, size_t, uint64_t, bool) {},
        [](const int16_t*, size_t, uint64_t) {},
        [&](const std::string& msg) { failed = true; fprintf(stderr, "%s\n", msg.c_str()); }
    };
    if (!stream.start(cfg, std::move(cb), err)) {
        fprintf(stderr, "%s\n", err.c_str());
        return 2;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    const auto changed = stream.set_bitrate(28000000);
    stream.request_idr();
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    auto s = stream.stats();
    stream.stop();
    printf("screen=main codec=HEVC yuv444=%d hardware=%d bitrate_change=%d captured=%llu encoded=%llu "
           "dropped=%llu keyframes=%llu audio_frames=%llu capture_us_sum=%llu capture_samples=%llu "
           "encode_us_sum=%llu bytes=%llu\n", cfg.yuv444, s.hardware, changed, s.captured, s.encoded,
           s.dropped, s.keyframes, s.audio_frames, s.capture_us, s.capture_samples, s.encode_us, s.bytes);
    return failed || !s.hardware || !s.captured || !s.encoded || s.keyframes < 2 ||
           (audio && !s.audio_frames) || !changed;
}
} // namespace

int main(int argc, char** argv) {
    @autoreleasepool {
        if (argc == 2 && (!strcmp(argv[1], "--capture") || !strcmp(argv[1], "--capture-audio") || !strcmp(argv[1], "--capture-444"))) {
            return capture(!strcmp(argv[1], "--capture-audio"), !strcmp(argv[1], "--capture-444"));
        }
        if (argc != 1) {
            fprintf(stderr, "Usage: wd-capture-probe [--capture | --capture-audio | --capture-444]\n");
            return 2;
        }
        printf("screen_access=%d hardware_AV1_decode=%d\n", screen_access(),
               VTIsHardwareDecodeSupported(kCMVideoCodecType_AV1));
        for (auto codec : {Codec::AV1, Codec::HEVC, Codec::H264}) {
            for (bool llrc : {false, true}) {
                detail::Encoder enc;
                std::string err;
                Config c{};
                c.codec = codec;
                c.low_latency_rate_control = llrc;
                auto ok = enc.open(c, {}, err);
                auto name = codec == Codec::AV1 ? "AV1" : codec == Codec::HEVC ? "HEVC" : "H264";
                printf("codec=%s llrc=%d hardware_encoder_verified=%d%s%s\n",
                       name, llrc, ok, ok ? "" : " error=", err.c_str());
            }
        }
        probe_chroma();
        return 0;
    }
}
