// SPDX-License-Identifier: GPL-3.0-only
#include "edge_routes.hpp"
#include <algorithm>
#include <cmath>

namespace wd::input::detail {
namespace {
constexpr int pad = 12; // leave native corners accessible and land inside the target
constexpr int returnWidth = 320;

bool usable(QRect screen) {
    return screen.width() > 2 * pad && screen.height() > 2 * pad;
}

int heightAt(int y, QRect from, QRect to) {
    const auto fraction = double(y - from.top()) / (from.height() - 1);
    return std::clamp(to.top() + qRound(fraction * (to.height() - 1)),
                      to.top() + pad, to.bottom() - pad);
}
} // namespace

EdgeRoutes::EdgeRoutes(QRect laptop, QRect l, QRect r, QRect c) : mac(laptop), center(c) {
    if (!usable(mac) || mac.intersects(center)) return;
    if (usable(l) && l.right() < mac.left() && !l.intersects(center)) left = l;
    if (usable(r) && r.left() > mac.right() && !r.intersects(center)) right = r;
}

bool EdgeRoutes::enabled() const {
    return !left.isEmpty() || !right.isEmpty();
}

std::optional<EdgeJump> EdgeRoutes::sample(QPoint p, qint64 nowMs) {
    const auto prior = previous;
    const auto gap = nowMs - previousMs;
    previous = p;
    previousMs = nowMs;
    // Ignore wake-ups and stalled event loops. A cursor parked at the edge,
    // a warp, or enabling the bridge must not immediately trigger another jump.
    if (!enabled() || !prior || *prior == p || nowMs < rearmMs || gap < 0 || gap > 100) return {};

    const auto jump = [&](QRect from, QRect to, QPoint outside, QPoint target) -> std::optional<EdgeJump> {
        if (to.isEmpty() || !to.contains(target) || center.contains(outside) ||
            mac.contains(outside) || left.contains(outside) || right.contains(outside)) return {};
        rearmMs = nowMs + 80;
        previous.reset();
        return EdgeJump{from, to, outside, target};
    };

    const int dx = p.x() - prior->x(), dy = p.y() - prior->y();
    const bool horizontal = dx && std::abs(dy) <= 2 * std::abs(dx) + 2;
    const auto awayFromCorners = [&](QRect screen) {
        return p.y() >= screen.top() + pad && p.y() <= screen.bottom() - pad;
    };

    if (horizontal && mac.contains(p) && mac.contains(*prior) && awayFromCorners(mac)) {
        const bool goLeft = dx < 0;
        const auto side = goLeft ? left : right;
        if (side.isEmpty() || p.x() != (goLeft ? mac.left() : mac.right())) return {};
        return jump(mac, side, p + QPoint(goLeft ? -1 : 1, 0),
                    {goLeft ? side.right() - pad : side.left() + pad, heightAt(p.y(), mac, side)});
    }

    // The inner edge of the portrait display is shared with the center up to
    // its bottom. Only the free portion below the center returns to the laptop.
    if (horizontal && dx < 0 && right.contains(p) && right.contains(*prior) &&
        p.x() == right.left() && awayFromCorners(right) &&
        (center.isEmpty() || p.y() > center.bottom() + pad)) {
        return jump(right, mac, p + QPoint(-1, 0), {mac.right() - pad, heightAt(p.y(), right, mac)});
    }

    // The left display has no free inner edge. Descend deliberately through
    // the rightmost part of its bottom edge, never through the center seam.
    if (dy > 0 && dy >= std::abs(dx) && left.contains(p) && left.contains(*prior) &&
        p.y() == left.bottom() && p.x() <= left.right() - pad &&
        p.x() > std::max(left.left() + pad, left.right() - returnWidth)) {
        return jump(left, mac, p + QPoint(0, 1),
                    {mac.left() + left.right() - p.x(), mac.top() + pad});
    }
    return {};
}

} // namespace wd::input::detail
