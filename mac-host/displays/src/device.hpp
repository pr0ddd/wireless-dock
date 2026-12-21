// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#import <Foundation/Foundation.h>
#include <wd/displays.hpp>

namespace wd::detail {
struct Device {
    ActiveDisplay active;
    __strong id owner = nil; // ARC releases native display at last reference.
    std::string uuid{}; // Detect ID reuse after sleep or hotplug.
};
Device createNative(const DisplaySpec& spec);
Device borrowBetterDisplay(const DisplaySpec& spec);
} // namespace wd::detail
