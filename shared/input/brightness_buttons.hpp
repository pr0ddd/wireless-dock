// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#import <AppKit/NSEvent.h>
#include <functional>

namespace wd::input::detail {

// Only the ownership of the two brightness buttons survives between events.
struct BrightnessButtons {
    bool up = false;
    bool down = false;
    bool consume(NSEvent *event, const std::function<bool(int)> &adjust);
};

} // namespace wd::input::detail
