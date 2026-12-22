// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cstdint>

namespace wd {
class VideoBackpressure {
    std::int64_t firstHighUs = -1;
    std::int64_t drainingKeyBytes = 0;
    unsigned extraFrames = 0;
public:
    static std::int64_t softBytes(std::uint32_t bps) {
        return std::clamp(bps/8/35,131072u,1000000u);
    }

    // Only a keyframe sent from below the soft limit can explain a large
    // residual on the next sample. Never extend an existing grace period.
    void sentKey(std::int64_t bytes) {
        if (firstHighUs < 0) drainingKeyBytes = bytes;
    }

    bool drop(std::int64_t pending, std::uint32_t bps, int fps, std::int64_t nowUs,
              std::int64_t deltaBytes=0) {
        const auto soft = softBytes(bps);
        if (pending <= soft) {
            firstHighUs = -1;
            drainingKeyBytes = 0;
            extraFrames = 0;
            return false;
        }
        // A single large HEVC frame can exceed the bitrate-based threshold
        // even on a fast link. Sending the next delta preserves references.
        // Never block the capture thread or wait for a queue to fill.
        if (firstHighUs < 0) firstHighUs = nowUs;
        const auto graceUs = std::min(16000, 1500000 / std::max(1,fps));
        const auto hard = std::max<std::int64_t>(1024*1024,soft*3);
        // A single keyframe can itself be larger than the normal hard
        // cutoff. Admit small deltas only while the backlog is shrinking.
        const bool draining = pending < drainingKeyBytes && deltaBytes > 0 &&
                              deltaBytes <= soft && pending <= 2*1024*1024 - deltaBytes;
        drainingKeyBytes = draining ? pending : 0;
        if ((pending >= hard && !draining) || nowUs - firstHighUs >= graceUs || extraFrames >= 2) {
            extraFrames = 2; // Stay in recovery until the queue drains.
            return true;
        }
        ++extraFrames;
        return false;
    }
};
}
