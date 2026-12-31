// SPDX-License-Identifier: GPL-3.0-only
// VT pixel buffer presentation adapted from Moonlight's vt_avsamplelayer.mm.
#include "presenter.hpp"

#include <QGuiApplication>
extern "C" {
#define AVMediaType FFmpegAVMediaType
#include <libavutil/frame.h>
#undef AVMediaType
}
#import <Cocoa/Cocoa.h>
#import <VideoToolbox/VideoToolbox.h>
#import <AVFoundation/AVFoundation.h>

namespace wd::render {
bool checkDevice(AVBufferRef*, int codec, QString& backend, QString& error) {
    auto type = codec == 1 ? kCMVideoCodecType_H264 : codec == 2 ? kCMVideoCodecType_HEVC : kCMVideoCodecType_AV1;
    if (!VTIsHardwareDecodeSupported(type)) {
        error = QStringLiteral("VideoToolbox does not support hardware decoding for this codec");
        return false;
    }
    backend = QStringLiteral("VideoToolbox");
    return true;
}

class SamplePresenter final : public Presenter {
    AVSampleBufferDisplayLayer* layer = nil;
    CMVideoFormatDescriptionRef description = nullptr;

public:
    ~SamplePresenter() override {
        [layer removeFromSuperlayer];
        if (description) CFRelease(description);
    }
    Present present(QWindow& window, AVFrame& frame, QString& error) override {
        @autoreleasepool {
            if (QGuiApplication::platformName() != QStringLiteral("cocoa")) {
                error = QStringLiteral("VideoToolbox presentation requires the Qt Cocoa backend");
                return Present::Error;
            }
            if (!layer) {
                NSView* view = (__bridge NSView*)reinterpret_cast<void*>(window.winId());
                view.wantsLayer = YES;
                layer = [[AVSampleBufferDisplayLayer alloc] init];
                layer.frame = view.bounds;
                layer.autoresizingMask = kCALayerWidthSizable | kCALayerHeightSizable;
                layer.videoGravity = AVLayerVideoGravityResizeAspect;
                layer.backgroundColor = NSColor.blackColor.CGColor;
                [view.layer addSublayer:layer];
            }
            id<AVQueuedSampleBufferRendering> renderer;
            NSError* failure = nil;
            if (@available(macOS 14.0, *)) {
                AVSampleBufferVideoRenderer* video = layer.sampleBufferRenderer;
                renderer = video;
                if (video.status == AVQueuedSampleBufferRenderingStatusFailed) failure = video.error;
            } else {
                error = QStringLiteral("Video presentation requires macOS 14 or newer");
                return Present::Error;
            }
            if (failure) {
                error = QStringLiteral("Presentation failed: ") + QString::fromNSString(failure.localizedDescription);
                return Present::Error;
            }
            if (!renderer.readyForMoreMediaData) return Present::Busy;
            auto buffer = reinterpret_cast<CVPixelBufferRef>(frame.data[3]);
            if (!buffer) {
                error = QStringLiteral("Missing VideoToolbox buffer");
                return Present::Error;
            }
            CVBufferRemoveAttachment(buffer, kCVImageBufferPixelAspectRatioKey);
            if (!description || !CMVideoFormatDescriptionMatchesImageBuffer(description, buffer)) {
                if (description) CFRelease(description);
                description = nullptr;
                if (CMVideoFormatDescriptionCreateForImageBuffer(nullptr, buffer, &description) != noErr) {
                    error = QStringLiteral("Invalid VideoToolbox image buffer");
                    return Present::Error;
                }
            }
            CMSampleTimingInfo timing{kCMTimeInvalid, CMClockGetTime(CMClockGetHostTimeClock()), kCMTimeInvalid};
            CMSampleBufferRef sample = nullptr;
            if (CMSampleBufferCreateReadyWithImageBuffer(nullptr, buffer, description, &timing, &sample) != noErr) {
                error = QStringLiteral("Failed to wrap pixel buffer");
                return Present::Error;
            }
            auto entries = CMSampleBufferGetSampleAttachmentsArray(sample, true);
            if (entries && CFArrayGetCount(entries)) {
                auto flags = (CFMutableDictionaryRef)CFArrayGetValueAtIndex(entries, 0);
                CFDictionarySetValue(flags, kCMSampleAttachmentKey_DisplayImmediately, kCFBooleanTrue);
            }
            [renderer enqueueSampleBuffer:sample];
            CFRelease(sample);
            return Present::Done;
        }
    }
};
std::unique_ptr<Presenter> nativePresenter(int) { return std::make_unique<SamplePresenter>(); }
} // namespace wd::render
