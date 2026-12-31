// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>

namespace wd::desk {
struct PanMotion {
    double x = 0, y = 0;
    int ms = 0;

    static PanMotion convert(double dx, double dy, int elapsed) {
        if (!std::isfinite(dx) || !std::isfinite(dy)) return {};
        const auto length = std::hypot(dx,dy);
        if (!std::isfinite(length) || length < 1e-8) return {};
        const auto ms = std::clamp(elapsed, 2, 100);
        // AppKit deltas already include acceleration. Invert the measured Direct
        // Manipulation response in DIP/ms before converting to HIMETRIC.
        constexpr double linear = 96./2540., quadratic = .0072;
        const auto speed = std::min(length,600.) / ms;
        const auto travel = 2.*speed*ms / (linear + std::sqrt(linear*linear + 4.*quadratic*speed));
        return {dx/length * travel,dy/length * travel,ms};
    }

    PanMotion origin() const {
        if (!ms) return {};
        // AppKit already recognized the pan. Account for the 2.7 mm Windows
        // recognition distance once, following the first motion vector.
        const auto scale = -270./std::hypot(x,y);
        return {x*scale,y*scale,100};
    }
};
}
