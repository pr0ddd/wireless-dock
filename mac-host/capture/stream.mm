// SPDX-License-Identifier: GPL-3.0-only
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#include "encoder.hpp"
#include <algorithm>
#include <cmath>
#include <mutex>
#include <utility>

namespace wd::capture::detail {
namespace {
OSType pixel_format(const Config& cfg) {
    return cfg.yuv444 ? kCVPixelFormatType_32BGRA : kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
}

uint64_t sample_time(CMSampleBufferRef sample) {
    auto t = CMSampleBufferGetPresentationTimeStamp(sample);
    if (!CMTIME_IS_NUMERIC(t) || t.value <= 0) return clock_us();
    return CMTimeConvertScale(t, 1000000, kCMTimeRoundingMethod_RoundTowardZero).value;
}

std::string sc_error(const char* operation, NSError* error) {
    return std::string(operation) + (error ? " (" + std::to_string(error.code) + ") " +
        error.localizedDescription.UTF8String : " failed");
}

dispatch_queue_t serial_queue(const char* name) {
    return dispatch_queue_create(name,
        dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0));
}

bool wait_for(dispatch_semaphore_t done, unsigned seconds) {
    return dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, seconds * NSEC_PER_SEC)) == 0;
}

SCDisplay* find_display(uint32_t id, std::string& error) {
    for (int attempt = 0; attempt < 4; ++attempt) {
        auto done = dispatch_semaphore_create(0);
        __block SCDisplay* match = nil;
        __block NSError* result = nil;
        [SCShareableContent getShareableContentExcludingDesktopWindows:NO onScreenWindowsOnly:YES
            completionHandler:^(SCShareableContent* content, NSError* err) {
                result = err;
                for (SCDisplay* display in content.displays) {
                    if (display.displayID == id) { match = display; break; }
                }
                dispatch_semaphore_signal(done);
            }];
        if (!wait_for(done, 5)) {
            error = "ScreenCaptureKit display enumeration timed out";
            return nil;
        }
        if (result) {
            error = sc_error("ScreenCaptureKit display enumeration", result);
            return nil;
        }
        if (match) return match;
        // A newly-created virtual display can appear in CoreGraphics first.
        if (attempt < 3) [NSThread sleepForTimeInterval:0.1 * (attempt + 1)];
    }
    error = "Selected display missing from ScreenCaptureKit";
    return nil;
}
} // namespace

struct Pipeline : std::enable_shared_from_this<Pipeline> {
    Pipeline(Config c, Callbacks cb) : cfg(c), callbacks(std::move(cb)), audioEnabled(c.audio) {}
    ~Pipeline() { if (latest) CVPixelBufferRelease(latest); }

    const Config cfg;
    const Callbacks callbacks;
    Encoder encoder;
    dispatch_queue_t video_queue = serial_queue("dock.sck.video");
    dispatch_queue_t audio_queue = serial_queue("dock.sck.audio");
    std::atomic<bool> stopped{false}, failure{false};
    std::atomic<bool> audioEnabled;
    std::atomic<uint64_t> captured{0}, skipped{0}, capture_us{0}, capture_samples{0}, audio_frames{0};
    std::vector<int16_t> pcm;
    CVPixelBufferRef latest = nullptr;
    uint64_t latest_pts = 0;
    bool pending = false, retry_scheduled = false;
    unsigned retries = 0;

    void fail(std::string why) {
        if (stopped || failure.exchange(true)) return;
        auto self = shared_from_this();
        dispatch_async(video_queue, ^{
            if (!self->stopped && self->callbacks.error) self->callbacks.error(why);
        });
    }

    // One retained surface serves both as the newest waiting update and
    // as the source for an IDR on an otherwise stationary desktop.
    void send_latest() {
        if (stopped || failure || !latest || !pending) return;
        if (encoder.busy()) {
            if (retry_scheduled) return;
            if (++retries > 500) { fail("VideoToolbox output stalled"); return; }
            retry_scheduled = true;
            auto self = shared_from_this();
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_MSEC), video_queue, ^{
                self->retry_scheduled = false;
                self->send_latest();
            });
            return;
        }
        retries = 0;
        pending = false;
        if (!encoder.submit(latest, latest_pts) && !encoder.failed())
            fail("VideoToolbox rejected a frame");
    }

    void video(CMSampleBufferRef sample) {
        auto metadata = (__bridge NSArray*)CMSampleBufferGetSampleAttachmentsArray(sample, false);
        NSDictionary* info = metadata.firstObject;
        const auto status = [info[SCStreamFrameInfoStatus] integerValue];
        if (status == SCFrameStatusBlank || status == SCFrameStatusSuspended ||
            status == SCFrameStatusStopped) {
            fail("ScreenCaptureKit display blank, suspended or stopped");
            return;
        }
        auto image = CMSampleBufferGetImageBuffer(sample);
        if (!image || (status == SCFrameStatusIdle && latest)) return;
        if (CVPixelBufferGetWidth(image) != cfg.width || CVPixelBufferGetHeight(image) != cfg.height ||
            CVPixelBufferGetPixelFormatType(image) != pixel_format(cfg)) {
            fail("ScreenCaptureKit output geometry or pixel format changed");
            return;
        }
        const auto display_time = [info[SCStreamFrameInfoDisplayTime] unsignedLongLongValue];
        if (display_time) {
            const auto time = CMClockMakeHostTimeFromSystemUnits(display_time);
            auto display_us = CMTimeConvertScale(time, 1000000, kCMTimeRoundingMethod_RoundTowardZero);
            const auto now = clock_us();
            if (CMTIME_IS_NUMERIC(display_us) && display_us.value > 0 && uint64_t(display_us.value) <= now) {
                capture_us += now - display_us.value;
                ++capture_samples;
            }
        }
        ++captured;
        if (pending) ++skipped;
        pending = true;
        if (latest) CVPixelBufferRelease(latest);
        latest = CVPixelBufferRetain(image);
        latest_pts = sample_time(sample);
        send_latest();
    }

    void audio(CMSampleBufferRef sample) {
        const auto frames = CMSampleBufferGetNumSamples(sample);
        if (frames <= 0) return;
        auto fmt = CMSampleBufferGetFormatDescription(sample);
        auto asbd = fmt ? CMAudioFormatDescriptionGetStreamBasicDescription(fmt) : nullptr;
        if (!asbd || asbd->mSampleRate != 48000 || asbd->mChannelsPerFrame != 2 ||
            asbd->mFormatID != kAudioFormatLinearPCM || frames > 48000 ||
            (asbd->mFormatFlags & kAudioFormatFlagIsBigEndian)) {
            fail("Expected 48 kHz stereo system audio");
            return;
        }
        const bool planar = asbd->mFormatFlags & kAudioFormatFlagIsNonInterleaved;
        const bool fp = asbd->mFormatFlags & kAudioFormatFlagIsFloat;
        const unsigned sample_bytes = fp ? sizeof(float) : sizeof(int16_t);
        if (asbd->mBitsPerChannel != sample_bytes * 8 ||
            asbd->mBytesPerFrame != sample_bytes * (planar ? 1 : 2) ||
            (!fp && !(asbd->mFormatFlags & kAudioFormatFlagIsSignedInteger))) {
            fail("Unsupported system audio sample format");
            return;
        }
        alignas(AudioBufferList) uint8_t storage[sizeof(AudioBufferList) + sizeof(AudioBuffer)]{};
        auto list = reinterpret_cast<AudioBufferList*>(storage);
        CMBlockBufferRef retained = nullptr;
        auto result = CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer(
            sample, nullptr, list, sizeof(storage), nullptr, nullptr,
            kCMSampleBufferFlag_AudioBufferList_Assure16ByteAlignment, &retained);
        bool valid = result == noErr && list->mNumberBuffers == (planar ? 2 : 1);
        for (unsigned i = 0; valid && i < list->mNumberBuffers; ++i) {
            auto& channel = list->mBuffers[i];
            valid = channel.mData && channel.mDataByteSize >= frames * asbd->mBytesPerFrame;
        }
        if (valid) {
            pcm.resize(frames * 2);
            for (size_t i = 0; i < pcm.size(); ++i) {
                auto p = list->mBuffers[planar ? i % 2 : 0].mData;
                const auto index = planar ? i / 2 : i;
                if (fp) {
                    const auto value = static_cast<const float*>(p)[index] * 32768.f;
                    pcm[i] = std::isfinite(value) ? int16_t(std::lrintf(std::clamp(value, -32768.f, 32767.f))) : 0;
                } else {
                    pcm[i] = static_cast<const int16_t*>(p)[index];
                }
            }
        }
        if (retained) CFRelease(retained);
        if (!valid) { fail("Invalid ScreenCaptureKit audio buffers"); return; }
        audio_frames += frames;
        callbacks.audio(pcm.data(), frames, sample_time(sample));
    }

    Stats stats() const {
        Stats s = encoder.stats();
        s.captured = captured;
        s.superseded = skipped;
        s.dropped += s.superseded;
        s.capture_us = capture_us;
        s.capture_samples = capture_samples;
        s.audio_frames = audio_frames;
        return s;
    }
};
} // namespace wd::capture::detail

@interface WDCaptureOutput : NSObject<SCStreamDelegate, SCStreamOutput> {
@public
    std::weak_ptr<wd::capture::detail::Pipeline> pipe;
}
@end

@implementation WDCaptureOutput
- (void)stream:(SCStream*)stream didStopWithError:(NSError*)error {
    if (auto p = pipe.lock()) p->fail(wd::capture::detail::sc_error("SCStream", error));
}
- (void)stream:(SCStream*)stream didOutputSampleBuffer:(CMSampleBufferRef)sample
        ofType:(SCStreamOutputType)type {
    @autoreleasepool {
        auto p = pipe.lock();
        if (!p || p->stopped || p->failure || !sample || !CMSampleBufferIsValid(sample)) return;
        if (type == SCStreamOutputTypeScreen) p->video(sample);
        if (type == SCStreamOutputTypeAudio && p->audioEnabled) p->audio(sample);
    }
}
@end

namespace wd::capture {
using detail::Pipeline;

bool screen_access() { return CGPreflightScreenCaptureAccess(); }

struct Stream::Impl {
    mutable std::mutex guard;
    std::shared_ptr<Pipeline> pipeline;
    SCStream* stream = nil;
    SCStreamConfiguration* configuration = nil;
    WDCaptureOutput* output = nil;
    bool audioAttached = false;

    std::shared_ptr<Pipeline> current() const {
        std::lock_guard lock(guard);
        return pipeline;
    }

    bool begin(const Config& cfg, Callbacks cb, std::string& error) {
        if (!cfg.display_id || !cb.video || (cfg.audio && !cb.audio)) {
            error = "A live display and the enabled track callbacks are required";
            return false;
        }
        if (!screen_access()) {
            error = "Screen Recording permission required. Enable it for the host and restart it.";
            return false;
        }
        SCDisplay* display = detail::find_display(cfg.display_id, error);
        if (!display) return false;
        auto p = std::make_shared<Pipeline>(cfg, std::move(cb));
        std::weak_ptr<Pipeline> weak = p;
        Callbacks encoder_callbacks{p->callbacks.video, {}, [weak](const std::string& message) {
            if (auto owner = weak.lock()) owner->fail(message);
        }};
        const auto color = detail::SdrColor::for_codec(cfg.codec);
        if (!p->encoder.open(cfg, std::move(encoder_callbacks), error, color)) return false;
        {
            std::lock_guard lock(guard);
            pipeline = p;
        }
        SCContentFilter* filter = [[SCContentFilter alloc] initWithDisplay:display excludingWindows:@[]];
        SCStreamConfiguration* settings = [SCStreamConfiguration new];
        settings.width = cfg.width;
        settings.height = cfg.height;
        settings.showsCursor = cfg.cursor;
        settings.minimumFrameInterval = CMTimeMake(1, cfg.fps);
        settings.queueDepth = 6;
        settings.pixelFormat = detail::pixel_format(cfg);
        settings.colorSpaceName = color.space;
        if (!cfg.yuv444) settings.colorMatrix = kCVImageBufferYCbCrMatrix_ITU_R_709_2;
        if (@available(macOS 14, *)) {
            settings.captureResolution = SCCaptureResolutionBest;
            settings.preservesAspectRatio = YES;
        }
        settings.capturesAudio = cfg.audio;
        settings.sampleRate = 48000;
        settings.channelCount = 2;
        settings.excludesCurrentProcessAudio = YES;
        configuration = settings;
        output = [WDCaptureOutput new];
        output->pipe = p;
        stream = [[SCStream alloc] initWithFilter:filter configuration:settings delegate:output];
        NSError* err = nil;
        if (![stream addStreamOutput:output type:SCStreamOutputTypeScreen
                  sampleHandlerQueue:p->video_queue error:&err] ||
            (cfg.audio && ![stream addStreamOutput:output type:SCStreamOutputTypeAudio
                  sampleHandlerQueue:p->audio_queue error:&err])) {
            error = detail::sc_error("SCStream add output", err);
            return false;
        }
        audioAttached = cfg.audio;
        auto done = dispatch_semaphore_create(0);
        __block NSError* result = nil;
        SCStream* started = stream;
        [started startCaptureWithCompletionHandler:^(NSError* start_error) {
            result = start_error;
            auto owner = weak.lock();
            if (!start_error && (!owner || owner->stopped)) [started stopCaptureWithCompletionHandler:nil];
            dispatch_semaphore_signal(done);
        }];
        if (!detail::wait_for(done, 5)) {
            error = "ScreenCaptureKit start timed out";
            return false;
        }
        if (result) {
            error = detail::sc_error("SCStream start", result);
            return false;
        }
        return true;
    }

    void end() {
        std::shared_ptr<Pipeline> p;
        {
            std::lock_guard lock(guard);
            p = std::move(pipeline);
        }
        if (!p) return;
        p->stopped = true;
        if (stream) {
            auto done = dispatch_semaphore_create(0);
            [stream stopCaptureWithCompletionHandler:^(NSError*) { dispatch_semaphore_signal(done); }];
            detail::wait_for(done, 1);
            [stream removeStreamOutput:output type:SCStreamOutputTypeScreen error:nil];
            if (audioAttached) [stream removeStreamOutput:output type:SCStreamOutputTypeAudio error:nil];
        }
        dispatch_sync(p->video_queue, ^{});
        if (audioAttached) dispatch_sync(p->audio_queue, ^{});
        audioAttached = false;
        p->encoder.finish();
        stream = nil;
        configuration = nil;
        output = nil;
    }
};

Stream::Stream() : impl_(std::make_unique<Impl>()) {}
Stream::~Stream() { stop(); }

bool Stream::start(const Config& cfg, Callbacks callbacks, std::string& error) {
    @autoreleasepool {
        impl_->end();
        error.clear();
        if (impl_->begin(cfg, std::move(callbacks), error)) return true;
        impl_->end();
        return false;
    }
}

void Stream::stop() {
    @autoreleasepool { impl_->end(); }
}

Stats Stream::stats() const {
    auto p = impl_->current();
    return p ? p->stats() : Stats{};
}

void Stream::request_idr() {
    auto p = impl_->current();
    if (p) dispatch_async(p->video_queue, ^{
        if (p->stopped || p->failure) return;
        p->encoder.request_idr();
        if (p->latest) {
            p->pending = true;
            p->latest_pts = detail::clock_us();
            p->send_latest();
        }
    });
}

bool Stream::show_cursor(bool visible) {
    // Serialize updates on the lifecycle worker. Never move a physical
    // cursor onto a stream whose hide request is still in flight.
    auto p = impl_->current();
    if (!p || p->stopped || !impl_->configuration || !impl_->stream) return false;
    if (!p->cfg.cursor) return true;
    auto done = dispatch_semaphore_create(0);
    __block bool applied = false;
    impl_->configuration.showsCursor = visible;
    [impl_->stream updateConfiguration:impl_->configuration completionHandler:^(NSError* error) {
        if (error) NSLog(@"Wireless Dock cursor configuration failed (%ld)", (long)error.code);
        applied = !error;
        dispatch_semaphore_signal(done);
    }];
    return detail::wait_for(done, 1) && applied && !p->stopped;
}

bool Stream::set_audio(bool enabled) {
    // Called on the same lifecycle queue as cursor changes and stop().
    // Keep the output attached while muted. Stop capture at the source
    // and close the callback gate before requesting the configuration.
    auto p = impl_->current();
    if (!p || p->stopped || !impl_->stream || (enabled && !p->callbacks.audio)) return false;
    if (enabled && !impl_->audioAttached) {
        if (![impl_->stream addStreamOutput:impl_->output type:SCStreamOutputTypeAudio
                        sampleHandlerQueue:p->audio_queue error:nil]) return false;
        impl_->audioAttached = true;
    }
    p->audioEnabled = false;
    auto done = dispatch_semaphore_create(0);
    __block bool applied = false;
    impl_->configuration.capturesAudio = enabled;
    [impl_->stream updateConfiguration:impl_->configuration completionHandler:^(NSError* error) {
        applied = !error;
        dispatch_semaphore_signal(done);
    }];
    if (!detail::wait_for(done, 2) || !applied || p->stopped) return false;
    p->audioEnabled = enabled;
    return true;
}

bool Stream::set_bitrate(uint32_t bps) {
    auto p = impl_->current();
    if (!p) return false;
    __block bool result = false;
    dispatch_sync(p->video_queue, ^{
        if (!p->stopped && !p->failure) result = p->encoder.bitrate(bps);
    });
    return result;
}
} // namespace wd::capture
