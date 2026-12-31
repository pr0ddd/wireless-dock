// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#import <Foundation/Foundation.h>
#include <wd/displays.hpp>

namespace wd::detail {
struct Device {
    ActiveDisplay active;
    __strong id owner = nil; // ARC releases native display at last reference.
    std::string uuid{}; // Detect ID reuse after sleep or hotplug.
    bool unavailable=false;
};
Device createNative(const DisplaySpec& spec);
bool updateNativeRefresh(Device& device, const DisplaySpec& spec);
bool ownsNativeDisplay(const Device& device);
Device borrowBetterDisplay(const DisplaySpec& spec);
} // namespace wd::detail
