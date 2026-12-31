// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <wd/displays.hpp>

namespace wd::detail {
constexpr std::uint32_t dockVendor = 0x5C8B;
std::uint32_t product(const std::string& role);
std::uint32_t serial(const std::string& role);
bool sameMode(const DisplaySpec& a, const DisplaySpec& b);
void arrangeSurvivors(std::vector<DisplaySpec>& screens);
} // namespace wd::detail
