// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "wd_capture.hpp"
#include <CoreGraphics/CoreGraphics.h>
#include <CoreVideo/CoreVideo.h>

namespace wd::capture::detail {
// The RGB transfer curve is independent of the Y'CbCr conversion matrix.
// Both profiles use BT.709 primaries, BT.709 matrix and studio-range Y'CbCr.
struct SdrColor {
    CFStringRef space;
    CFStringRef transfer;

    static SdrColor video709() {
        return {kCGColorSpaceITUR_709, kCVImageBufferTransferFunction_ITU_R_709_2};
    }
    static SdrColor for_codec(Codec codec) {
        // AV1 encoding could not be exercised on M4 Pro. Keep its original profile.
        if (codec == Codec::AV1) return video709();
        return {kCGColorSpaceSRGB, kCVImageBufferTransferFunction_sRGB};
    }

    // Only for test-owned buffers. Do not edit attachments on shared SCK surfaces.
    void tag_pattern(CVPixelBufferRef buffer) const {
        constexpr auto mode = kCVAttachmentMode_ShouldPropagate;
        CVBufferSetAttachment(buffer, kCVImageBufferColorPrimariesKey,
                              kCVImageBufferColorPrimaries_ITU_R_709_2, mode);
        CVBufferSetAttachment(buffer, kCVImageBufferTransferFunctionKey, transfer, mode);
        if (CVPixelBufferGetPixelFormatType(buffer) == kCVPixelFormatType_32BGRA) {
            auto profile = CGColorSpaceCreateWithName(space);
            CVBufferSetAttachment(buffer, kCVImageBufferCGColorSpaceKey, profile, mode);
            CGColorSpaceRelease(profile);
        } else {
            CVBufferSetAttachment(buffer, kCVImageBufferYCbCrMatrixKey,
                                  kCVImageBufferYCbCrMatrix_ITU_R_709_2, mode);
        }
    }
};
} // namespace wd::capture::detail
