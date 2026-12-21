// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <wd/displays.hpp>
#include <CoreGraphics/CoreGraphics.h>
#include <map>
#include <set>

namespace wd::detail {
struct Screen {
    CGDirectDisplayID display;
    CGRect bounds;
    bool main;
    bool mirrored;
    bool builtin = false;
};

using Snapshot = std::map<std::string, Screen>; // ColorSync UUID -> current screen

Snapshot snapshot();
std::vector<Screen> selectVirtual(const Snapshot& now, const std::set<std::string>& allowed);
void prepareNative(const std::vector<DisplaySpec>& specs);
bool sameTopology(const Snapshot& observed, const Snapshot& expected);
bool sameLayout(const Snapshot& observed, const Snapshot& expected);
bool onlyLaptopChanged(const Snapshot& observed, const Snapshot& expected);
Snapshot arrange(const Snapshot& now, const std::vector<ActiveDisplay>& devices);
Snapshot restore(const Snapshot& now, const Snapshot& before);
} // namespace wd::detail
