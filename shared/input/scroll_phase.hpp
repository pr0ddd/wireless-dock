// SPDX-License-Identifier: GPL-3.0-only
#pragma once

namespace wd::desk {
enum class ScrollPhase { None=0, Began=1, Changed=2, Ended=3, Cancelled=4, Momentum=5, MomentumEnd=6 };

class ScrollGesture {
    bool tracking = false;
public:
    void interrupt() { tracking = false; }
    bool accepts(ScrollPhase phase) {
        switch (phase) {
        case ScrollPhase::Began:
        case ScrollPhase::Changed:
            tracking = true;
            return true;
        case ScrollPhase::Momentum:
        case ScrollPhase::Ended:
            return tracking;
        default:
            interrupt();
            return true;
        }
    }
};
}
