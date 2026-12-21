// SPDX-License-Identifier: GPL-3.0-only
#import <Foundation/Foundation.h>
#include "encoder.hpp"
#include <algorithm>
#include <utility>

namespace wd::capture::detail {
uint64_t clock_us() {
    return CMTimeConvertScale(CMClockGetTime(CMClockGetHostTimeClock()), 1000000,
                              kCMTimeRoundingMethod_RoundTowardZero).value;
}

namespace {
CMVideoCodecType codec_type(Codec codec) {
    switch (codec) {
        case Codec::H264: return kCMVideoCodecType_H264;
        case Codec::HEVC: return kCMVideoCodecType_HEVC;
        case Codec::AV1: return kCMVideoCodecType_AV1;
    }
    return 0;
}

bool keyframe(CMSampleBufferRef sample) {
    auto entries = CMSampleBufferGetSampleAttachmentsArray(sample, false);
    if (!entries || CFArrayGetCount(entries) == 0) return true;
    auto first = static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(entries, 0));
    return CFDictionaryGetValue(first, kCMSampleAttachmentKey_NotSync) != kCFBooleanTrue;
}

bool copy_payload(CMBlockBufferRef block, std::vector<uint8_t>& out) {
    const auto n = CMBlockBufferGetDataLength(block);
    if (n == 0 || n > out.max_size() - out.size()) return false;
    const auto pos = out.size();
    out.resize(pos + n);
    return CMBlockBufferCopyDataBytes(block, 0, n, out.data() + pos) == noErr;
}

// The usual 4-byte NAL length can be rewritten directly in our one output
// buffer. For the other legal widths, expand as we copy from CoreMedia.
bool annex_b(Codec codec, CMFormatDescriptionRef fmt, CMBlockBufferRef block,
             bool key, std::vector<uint8_t>& out) {
    const auto get = codec == Codec::HEVC ? CMVideoFormatDescriptionGetHEVCParameterSetAtIndex
                                          : CMVideoFormatDescriptionGetH264ParameterSetAtIndex;
    size_t count = 0;
    int width = 0;
    if (get(fmt, 0, nullptr, nullptr, &count, &width) != noErr ||
        (width != 1 && width != 2 && width != 4) || count == 0) return false;
    if (key) {
        for (size_t i = 0; i < count; ++i) {
            const uint8_t* p = nullptr;
            size_t n = 0;
            if (get(fmt, i, &p, &n, nullptr, nullptr) != noErr || !p || n == 0) return false;
            out.insert(out.end(), {0, 0, 0, 1});
            out.insert(out.end(), p, p + n);
        }
    }
    auto base = out.size();
    const auto len = CMBlockBufferGetDataLength(block);
    if (len == 0 || (width == 4 && !copy_payload(block, out))) return false;
    for (size_t i = 0; i < len;) {
        if (len - i < size_t(width)) return false;
        uint8_t narrow[2]{};
        if (width != 4 && CMBlockBufferCopyDataBytes(block, i, width, narrow) != noErr)
            return false;
        auto p = width == 4 ? out.data() + base + i : narrow;
        size_t size = 0;
        for (int j = 0; j < width; ++j) size = (size << 8) | p[j];
        i += width;
        if (size == 0 || size > len - i) return false;
        if (width == 4) {
            p[0] = p[1] = p[2] = 0;
            p[3] = 1;
        } else {
            out.insert(out.end(), {0, 0, 0, 1});
            const auto offset = out.size();
            out.resize(offset + size);
            if (CMBlockBufferCopyDataBytes(block, i, size, out.data() + offset) != noErr)
                return false;
        }
        i += size;
    }
    return true;
}

// ISO BMFF AV1 samples carry low-overhead OBUs. Do not send an av1C
// configuration record itself to the decoder.
bool inspect_obus(const uint8_t* p, size_t n, bool& sequence, size_t& delimiter) {
    for (size_t i = 0; i < n;) {
        const auto start = i;
        const auto h = p[i++];
        if ((h & 0x83) != 2) return false; // forbidden, has_size_field, reserved
        const auto type = (h >> 3) & 15;
        if (h & 4) ++i; // extension
        uint64_t size = 0;
        for (int j = 0;; ++j) {
            if (j >= 8 || i >= n) return false;
            const auto b = p[i++];
            size |= uint64_t(b & 127) << (7 * j);
            if (!(b & 128)) break;
        }
        if (size > n - i) return false;
        if (type == 1 && size > 0) sequence = true;
        i += size;
        if (start == 0 && type == 2) delimiter = i;
    }
    return true;
}

bool av1(CMFormatDescriptionRef fmt, CMBlockBufferRef block, bool key, std::vector<uint8_t>& out) {
    if (!copy_payload(block, out)) return false;
    size_t delimiter = 0;
    bool sequence = false;
    if (!inspect_obus(out.data(), out.size(), sequence, delimiter)) return false;
    if (!delimiter) {
        out.insert(out.begin(), {0x12, 0x00});
        delimiter = 2;
    }
    if (!key || sequence) return true;
    auto atoms = (__bridge NSDictionary*)CMFormatDescriptionGetExtension(
        fmt, kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms);
    NSData* conf = atoms[@"av1C"];
    if (![conf isKindOfClass:NSData.class] || conf.length <= 4) return false;
    const auto p = static_cast<const uint8_t*>(conf.bytes);
    size_t ignored = 0;
    if (p[0] != 0x81 || !inspect_obus(p + 4, conf.length - 4, sequence, ignored) || !sequence)
        return false;
    out.insert(out.begin() + delimiter, p + 4, p + conf.length);
    return true;
}

NSArray* rate_limits(uint32_t bps) { return @[@(uint64_t(bps) * 3 / 16), @1]; }
bool valid_bitrate(uint32_t bps) { return bps >= 10000 && bps <= 1000000000; }
} // namespace

Encoder::~Encoder() { finish(); }

bool Encoder::open(const Config& cfg, Callbacks cb, std::string& error) {
    return open(cfg, std::move(cb), error, SdrColor::for_codec(cfg.codec));
}

bool Encoder::open(const Config& cfg, Callbacks cb, std::string& error, SdrColor color) {
    @autoreleasepool {
        error.clear();
        if (session_ || !codec_type(cfg.codec) || !cfg.width || !cfg.height ||
            cfg.width > 16384 || cfg.height > 16384 || (cfg.width | cfg.height) & 1 ||
            cfg.fps == 0 || cfg.fps > 1000 || !valid_bitrate(cfg.bitrate_bps) ||
            cfg.keyframe_interval > INT32_MAX || (cfg.yuv444 &&
                (cfg.codec != Codec::HEVC || cfg.low_latency_rate_control))) {
            error = "Invalid encoder configuration";
            return false;
        }
        config_ = cfg;
        callbacks_ = std::move(cb);
        auto spec = [NSMutableDictionary dictionary];
        spec[(__bridge NSString*)kVTVideoEncoderSpecification_RequireHardwareAcceleratedVideoEncoder] = @YES;
        if (cfg.low_latency_rate_control)
            spec[(__bridge NSString*)kVTVideoEncoderSpecification_EnableLowLatencyRateControl] = @YES;
        auto status = VTCompressionSessionCreate(
            nullptr, cfg.width, cfg.height, codec_type(cfg.codec), (__bridge CFDictionaryRef)spec,
            nullptr, nullptr, nullptr, nullptr, &session_);
        if (status != noErr || !session_) {
            error = "Hardware VTCompressionSessionCreate failed, OSStatus " + std::to_string(status);
            return false;
        }
        auto require = [&](CFStringRef key, CFTypeRef value) {
            auto result = VTSessionSetProperty(session_, key, value);
            if (result == noErr) return true;
            error = std::string(((__bridge NSString*)key).UTF8String) +
                    " rejected by hardware encoder, OSStatus " + std::to_string(result);
            return false;
        };
        if (!require(kVTCompressionPropertyKey_RealTime, kCFBooleanTrue) ||
            !require(kVTCompressionPropertyKey_AllowFrameReordering, kCFBooleanFalse) ||
            !require(kVTCompressionPropertyKey_AverageBitRate, (__bridge CFNumberRef)@(cfg.bitrate_bps)) ||
            !require(kVTCompressionPropertyKey_ExpectedFrameRate, (__bridge CFNumberRef)@(cfg.fps)))
            return false;
        if (!cfg.low_latency_rate_control) {
            auto interval = cfg.keyframe_interval ? cfg.keyframe_interval : cfg.fps * 2;
            if (!require(kVTCompressionPropertyKey_MaxKeyFrameInterval, (__bridge CFNumberRef)@(interval)))
                return false;
            // Some Apple Silicon encoders advertise Main444 through the property dictionary
            // despite there being no corresponding constant in the current SDK.
            const auto profile = cfg.yuv444 ? CFSTR("HEVC_Main444_AutoLevel")
                : cfg.codec == Codec::HEVC ? kVTProfileLevel_HEVC_Main_AutoLevel
                                           : kVTProfileLevel_H264_High_AutoLevel;
            if (cfg.codec != Codec::AV1 && !require(kVTCompressionPropertyKey_ProfileLevel, profile))
                return false;
        }
        if (!cfg.low_latency_rate_control) {
            // Avoid long rate-control bursts without imposing CBR on idle desktops.
            // DataRateLimits is expressed in bytes per interval, here 1.5x for one second.
            rate_limit_ = VTSessionSetProperty(session_, kVTCompressionPropertyKey_DataRateLimits,
                (__bridge CFArrayRef)rate_limits(cfg.bitrate_bps)) == noErr;
            VTSessionSetProperty(session_, kVTCompressionPropertyKey_PrioritizeEncodingSpeedOverQuality,
                                 kCFBooleanTrue);
        }
        // Optional hints. Never rely on MaxFrameDelayCount as the queue bound.
        VTSessionSetProperty(session_, kVTCompressionPropertyKey_AllowOpenGOP, kCFBooleanFalse);
        VTSessionSetProperty(session_, kVTCompressionPropertyKey_MaxFrameDelayCount, (__bridge CFNumberRef)@1);
        // Preserve the capture transfer curve in the elementary stream VUI.
        if (!require(kVTCompressionPropertyKey_ColorPrimaries, kCVImageBufferColorPrimaries_ITU_R_709_2) ||
            !require(kVTCompressionPropertyKey_TransferFunction, color.transfer) ||
            !require(kVTCompressionPropertyKey_YCbCrMatrix, kCVImageBufferYCbCrMatrix_ITU_R_709_2))
            return false;
        status = VTCompressionSessionPrepareToEncodeFrames(session_);
        if (status != noErr) {
            error = "VTCompressionSessionPrepareToEncodeFrames failed, OSStatus " + std::to_string(status);
            return false;
        }
        CFTypeRef value = nullptr;
        status = VTSessionCopyProperty(session_, kVTCompressionPropertyKey_UsingHardwareAcceleratedVideoEncoder,
                                       nullptr, &value);
        const bool hw = status == noErr && value && CFEqual(value, kCFBooleanTrue);
        if (value) CFRelease(value);
        if (!hw) {
            error = "VideoToolbox did not confirm hardware encoding, OSStatus " + std::to_string(status);
            return false;
        }
        hardware_ = true;
        bytes_.reserve(256 * 1024);
        return true;
    }
}

bool Encoder::bitrate(uint32_t bps) {
    @autoreleasepool {
        if (!session_ || failed() || !valid_bitrate(bps)) return false;
        auto settings = [NSMutableDictionary dictionary];
        settings[(__bridge NSString*)kVTCompressionPropertyKey_AverageBitRate] = @(bps);
        if (rate_limit_) settings[(__bridge NSString*)kVTCompressionPropertyKey_DataRateLimits] = rate_limits(bps);
        return VTSessionSetProperties(session_, (__bridge CFDictionaryRef)settings) == noErr;
    }
}

void Encoder::fail(const std::string& message) {
    if (!failed_.exchange(true) && callbacks_.error) callbacks_.error(message);
}

bool Encoder::submit(CVPixelBufferRef image, uint64_t pts_us) {
    if (!session_ || failed() || busy()) return false;
    const bool key = force_.exchange(false);
    pts_us = std::max(last_pts_ + 1, pts_us);
    last_pts_ = pts_us;
    static NSDictionary* const force = @{(__bridge NSString*)kVTEncodeFrameOptionKey_ForceKeyFrame: @YES};
    ++in_flight_;
    auto start = clock_us();
    auto result = VTCompressionSessionEncodeFrameWithOutputHandler(
        session_, image, CMTimeMake(pts_us, 1000000), kCMTimeInvalid,
        key ? (__bridge CFDictionaryRef)force : nullptr, nullptr,
        ^(OSStatus status, VTEncodeInfoFlags flags, CMSampleBufferRef sample) {
            @autoreleasepool {
                this->output(status, flags, sample, pts_us, start, key);
                --this->in_flight_;
            }
        });
    if (result != noErr) {
        --in_flight_;
        fail("VideoToolbox frame submission failed, OSStatus " + std::to_string(result));
        return false;
    }
    return true;
}

void Encoder::output(OSStatus status, VTEncodeInfoFlags flags, CMSampleBufferRef sample,
                     uint64_t pts_us, uint64_t start_us, bool requested) {
    const auto elapsed = clock_us() - start_us;
    if (failed()) return;
    if (status != noErr) {
        fail("VideoToolbox output failed, OSStatus " + std::to_string(status));
        return;
    }
    if (!sample || (flags & kVTEncodeInfo_FrameDropped)) {
        ++dropped_;
        request_idr();
        return;
    }
    auto fmt = CMSampleBufferGetFormatDescription(sample);
    auto block = CMSampleBufferGetDataBuffer(sample);
    if (!fmt || !block || CMFormatDescriptionGetMediaSubType(fmt) != codec_type(config_.codec) ||
        pts_us <= last_delivered_) {
        fail("Invalid or reordered VideoToolbox sample");
        return;
    }
    const bool key = keyframe(sample);
    if (requested && !key) request_idr();
    if (key && config_.yuv444) {
        NSDictionary* atoms = (__bridge NSDictionary*)CMFormatDescriptionGetExtension(
            fmt, kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms);
        NSData* record = atoms[@"hvcC"];
        if (![record isKindOfClass:NSData.class] || record.length <= 16 ||
            (static_cast<const uint8_t*>(record.bytes)[16] & 3) != 3) {
            fail("HEVC output sample is not verified 4:4:4");
            return;
        }
    }
    bytes_.clear();
    if (!(config_.codec == Codec::AV1 ? av1(fmt, block, key, bytes_)
                                      : annex_b(config_.codec, fmt, block, key, bytes_))) {
        fail("VideoToolbox bitstream cannot be delivered as a self-contained access unit");
        return;
    }
    last_delivered_ = pts_us;
    encode_us_ += elapsed;
    if (measure_latency) measure_latency(elapsed);
    total_bytes_ += bytes_.size();
    if (key) ++keyframes_;
    ++encoded_;
    if (callbacks_.video) callbacks_.video(bytes_.data(), bytes_.size(), pts_us, key);
}

Stats Encoder::stats() const {
    Stats s{};
    s.encoded = encoded_;
    s.encoder_drops = dropped_;
    s.dropped = s.encoder_drops;
    s.bytes = total_bytes_;
    s.keyframes = keyframes_;
    s.encode_us = encode_us_;
    s.hardware = hardware_;
    return s;
}

void Encoder::finish() {
    if (!session_) return;
    VTCompressionSessionCompleteFrames(session_, kCMTimeInvalid);
    VTCompressionSessionInvalidate(session_);
    CFRelease(session_);
    session_ = nullptr;
}
} // namespace wd::capture::detail

bool wd::capture::hardware_available(Codec codec, uint32_t width, uint32_t height) {
    detail::Encoder encoder;
    std::string error;
    return encoder.open({0, width, height, 60, 30000000, codec}, {}, error);
}
