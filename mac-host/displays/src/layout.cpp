// SPDX-License-Identifier: GPL-3.0-only
#include "layout.hpp"
#include <algorithm>
#include <charconv>
#include <limits>
#include <string_view>
#include <set>
#include <stdexcept>

namespace wd {

std::vector<DisplaySpec> homeDisplays() {
    return {{"left", -1920, 0, 1920, 1080, 60},
            {"center", 0, 0, 1920, 1080, 120},
            {"right", 1920, -416, 1080, 1920, 60}};
}

// A recreated virtual display can be confused with a sibling during capture
// even when their CGDirectDisplayIDs and serials differ. Reserve consecutive
// EDID products for every canonical role, independent of track index or mode.
std::uint32_t detail::product(const std::string& role) {
    if (role == "left") return 0x5701;
    if (role == "center") return 0x5702;
    if (role == "right") return 0x5703;
    constexpr std::string_view prefix = "display";
    constexpr unsigned maxOrdinal = std::numeric_limits<std::uint8_t>::max() + 1u;
    if (role.size() > prefix.size() && role.compare(0, prefix.size(), prefix) == 0 &&
        role[prefix.size()] != '0') {
        unsigned ordinal{};
        const auto end = role.data() + role.size();
        const auto parsed = std::from_chars(role.data() + prefix.size(), end, ordinal);
        if (parsed.ec == std::errc{} && parsed.ptr == end && ordinal >= 4 && ordinal <= maxOrdinal)
            return 0x5700u + ordinal;
    }
    // Preserve legacy application-defined identities outside the canonical range.
    return 0x6000u | (serial(role) & 0x0fffu);
}

std::uint32_t detail::serial(const std::string& role) {
    // Stable EDID serial across runs, independent of order and resolution.
    std::uint32_t hash = 2166136261u;
    for (unsigned char c : role) hash = (hash ^ c) * 16777619u;
    return hash ? hash : 1;
}

bool detail::sameMode(const DisplaySpec& a, const DisplaySpec& b) {
    return a.width == b.width && a.height == b.height && a.fps == b.fps && a.hidpi == b.hidpi;
}

// Input was validated as a complete desk. If a failed tile was the origin
// or the only bridge, compact only the live geometry. Never edit the profile.
void detail::arrangeSurvivors(std::vector<DisplaySpec>& screens) {
    if (screens.empty()) return;
    auto origin = std::find_if(screens.begin(), screens.end(), [](const auto& s) {
        return s.x == 0 && s.y == 0;
    });
    if (origin != screens.end()) {
        try { validateLayout(screens); return; }
        catch (const std::runtime_error&) {} // removed bridge
    } else origin = screens.begin();
    std::vector<DisplaySpec*> ordered;
    for (auto& s : screens) ordered.push_back(&s);
    std::stable_sort(ordered.begin(), ordered.end(), [](const auto* a, const auto* b) {
        return a->x < b->x;
    });
    int x = 0;
    for (auto* s : ordered) {
        s->x = x;
        s->y = 0;
        s->laptopWidth = s->laptopHeight = 0;
        x += s->width;
    }
    const int offset = origin->x;
    for (auto& s : screens) s.x -= offset;
    validateLayout(screens);
}

void validateLayout(const std::vector<DisplaySpec>& specs) {
    if (specs.empty()) throw std::runtime_error("Empty display layout");
    std::set<std::uint32_t> serials;
    std::size_t primary = specs.size();
    constexpr char allowed[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-";
    for (std::size_t i = 0; i < specs.size(); ++i) {
        const auto& s = specs[i];
        if (s.role.empty() || s.role.size() > 64 || s.role.find_first_not_of(allowed) != std::string::npos)
            throw std::runtime_error("Invalid display role");
        if (!serials.insert(detail::serial(s.role)).second)
            throw std::runtime_error("Duplicate role or serial for " + s.role);
        if (s.x == 0 && s.y == 0) primary = i;
        // Bound all arithmetic before computing edges or HiDPI pixel sizes.
        if (s.x < -65535 || s.y < -65535 || s.x > 65535 || s.y > 65535 ||
            s.width <= 0 || s.width > 16384 || s.height <= 0 || s.height > 16384 ||
            s.fps < 1 || s.fps > 1000)
            throw std::runtime_error("Invalid display geometry or refresh rate for " + s.role);
    }
    if (primary == specs.size()) throw std::runtime_error("A display at (0,0) is required");

    // WindowServer can adjust gapped or overlapping layouts silently. Require
    // a path of shared edges from each screen to the primary, excluding corners.
    std::vector<bool> reached(specs.size());
    std::vector<std::size_t> queue{primary};
    reached[primary] = true;
    for (std::size_t head = 0; head < queue.size(); ++head) {
        const auto& a = specs[queue[head]];
        for (std::size_t i = 0; i < specs.size(); ++i) {
            if (i == queue[head]) continue;
            const auto& b = specs[i];
            int x = std::min(a.x + a.width, b.x + b.width) - std::max(a.x, b.x);
            int y = std::min(a.y + a.height, b.y + b.height) - std::max(a.y, b.y);
            if (x > 0 && y > 0) throw std::runtime_error("Displays overlap: " + a.role + " and " + b.role);
            if (!reached[i] && ((x == 0 && y > 0) || (y == 0 && x > 0))) {
                queue.push_back(i);
                reached[i] = true;
            }
        }
    }
    if (queue.size() != specs.size()) throw std::runtime_error("Display layout has gaps");
}

} // namespace wd
