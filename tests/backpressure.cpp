// SPDX-License-Identifier: GPL-3.0-only
#include "video_backpressure.hpp"
#include <cstdio>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "pressure test line %d: %s\n", __LINE__, #expr); return 1; } } while(false)

int main() {
    constexpr unsigned bps=60000000;
    constexpr int fps=120;
    using wd::VideoBackpressure;
    VideoBackpressure queue, other;
    const auto limit=VideoBackpressure::softBytes(bps);
    CHECK(limit==214285);
    // Recorded after a 875,988-byte keyframe on one of three HEVC tracks.
    // Skipping this delta invalidated the following dependent frames.
    CHECK(!queue.drop(0,bps,fps,0));
    CHECK(!queue.drop(365418,bps,fps,8534));
    CHECK(!queue.drop(12000,bps,fps,16666));
    CHECK(!queue.drop(300000,bps,fps,25000));
    CHECK(!queue.drop(240000,bps,fps,33333));
    CHECK(queue.drop(235000,bps,fps,41666));
    CHECK(queue.drop(235000,bps,fps,50000));
    CHECK(!other.drop(235000,bps,fps,50000));
    CHECK(!queue.drop(0,bps,fps,58333));
    // A slow frame cadence must not turn a grace interval into a long queue.
    CHECK(!queue.drop(limit+1,bps,30,60000));
    CHECK(queue.drop(limit+1,bps,30,93000));
    CHECK(!queue.drop(limit,bps,fps,94000));
    CHECK(queue.drop(4*1024*1024,bps,fps,95000));
    CHECK(!queue.drop(0,bps,fps,100000));
    // A batch delivered in one event-loop tick still needs a finite bound.
    CHECK(!queue.drop(220000,bps,fps,110000));
    CHECK(!queue.drop(240000,bps,fps,110000));
    CHECK(queue.drop(260000,bps,fps,110000));
    CHECK(!queue.drop(260000,120000000,fps,110001));
    // The time bound applies even before the frame-count limit.
    CHECK(!queue.drop(limit+1,bps,fps,120000));
    CHECK(queue.drop(limit+1,bps,fps,132500));
    CHECK(!queue.drop(limit,bps,fps,133000));
    CHECK(queue.drop(1024*1024,bps,fps,134000));
    // A single large keyframe on a previously empty track. The previous
    // hard cutoff turned this 5.4 ms interval into a chain of IDR requests.
    CHECK(!queue.drop(0,bps,fps,150000));
    queue.sentKey(1825987);
    CHECK(!queue.drop(1697425,bps,fps,155421,156657));
    CHECK(!queue.drop(0,bps,fps,180081,126205));
    CHECK(queue.drop(1600000,bps,fps,184000,120000)); // No stale allowance.
    CHECK(!queue.drop(0,bps,fps,190000));
    queue.sentKey(1825987);
    CHECK(queue.drop(1825987,bps,fps,194000,120000)); // No progress.
    CHECK(!queue.drop(0,bps,fps,200000));
    queue.sentKey(1825987);
    CHECK(queue.drop(1600000,bps,fps,205000,limit+1)); // Another large frame.
    CHECK(!queue.drop(0,bps,fps,210000));
    queue.sentKey(2504800);
    CHECK(queue.drop(2040000,bps,fps,218000,120000)); // Combined size cap.
    CHECK(!queue.drop(0,bps,fps,222000));
    queue.sentKey(1825987);
    CHECK(!queue.drop(1600000,bps,fps,227000,100000));
    CHECK(queue.drop(1650000,bps,fps,234000,100000)); // Queue growing.
    CHECK(!queue.drop(0,bps,fps,240000));
    queue.sentKey(1825987);
    CHECK(!queue.drop(1697425,bps,fps,245000,156657));
    CHECK(!queue.drop(1380000,bps,fps,250000,110000));
    CHECK(queue.drop(1100000,bps,fps,255000,98000)); // Two-frame bound.
    CHECK(!queue.drop(0,bps,fps,260000));
    CHECK(!queue.drop(290000,bps,fps,266000));
    queue.sentKey(1825987); // Already over budget before the keyframe.
    CHECK(queue.drop(1450000,bps,fps,270000,120000));
    CHECK(VideoBackpressure::softBytes(5000000)==131072);
    CHECK(VideoBackpressure::softBytes(400000000)==1000000);
    return 0;
}
