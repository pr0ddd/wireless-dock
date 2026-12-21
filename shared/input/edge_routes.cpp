// SPDX-License-Identifier: GPL-3.0-only
#include "edge_routes.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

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

EdgeRoutes::EdgeRoutes(QRect laptop, QRect l, QRect r, QRect c)
    : EdgeRoutes(laptop, std::vector<QRect>{l.right() < laptop.left() ? l : QRect{},
                                             r.left() > laptop.right() ? r : QRect{}}, c) {}

EdgeRoutes::EdgeRoutes(QRect laptop, const std::vector<QRect> &screens, QRect c)
    : mac(laptop), center(c), occupied(screens) {
    if (!usable(mac) || mac.intersects(center)) return;
    for (const auto &screen : screens) {
        if (usable(screen) && !screen.intersects(center) &&
            (screen.right() < mac.left() || screen.left() > mac.right()))
            sides.push_back(screen);
    }
}

bool EdgeRoutes::enabled() const {
    return !sides.empty();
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
            mac.contains(outside) || std::any_of(occupied.begin(), occupied.end(),
                [outside](QRect area) { return area.contains(outside); })) return {};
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
        if (p.x() != (goLeft ? mac.left() : mac.right())) return {};
        // Track order and role names need not match physical placement.
        // On stacked layouts use the screen nearest this exact exit point.
        QRect side;
        auto best = std::numeric_limits<qint64>::max();
        for (const auto &screen : sides) {
            if (goLeft != (screen.right() < mac.left())) continue;
            const qint64 dx = p.x() - (goLeft ? screen.right() : screen.left());
            const qint64 dy = p.y() - std::clamp(p.y(), screen.top(), screen.bottom());
            const auto distance = dx * dx + dy * dy;
            if (distance < best || (distance == best && screen.top() < side.top())) {
                best = distance;
                side = screen;
            }
        }
        if (side.isEmpty()) return {};
        return jump(mac, side, p + QPoint(goLeft ? -1 : 1, 0),
                    {goLeft ? side.right() - pad : side.left() + pad, heightAt(p.y(), mac, side)});
    }

    for (const auto &side : sides) {
        if (!side.contains(p) || !side.contains(*prior)) continue;
        // The portrait panel shares its inner edge with the center. Only
        // return through a free portion below the center panel.
        if (side.left() > mac.right() && horizontal && dx < 0 && p.x() == side.left() &&
            awayFromCorners(side) && (center.isEmpty() || p.y() > center.bottom() + pad)) {
            return jump(side, mac, p + QPoint(-1, 0), {mac.right() - pad, heightAt(p.y(), side, mac)});
        }
        // Descend through the rightmost part of a free left panel bottom edge.
        if (side.right() < mac.left() && dy > 0 && dy >= std::abs(dx) && p.y() == side.bottom() &&
            p.x() <= side.right() - pad && p.x() > std::max(side.left() + pad, side.right() - returnWidth)) {
            return jump(side, mac, p + QPoint(0, 1),
                        {mac.left() + side.right() - p.x(), mac.top() + pad});
        }
    }
    return {};
}

} // namespace wd::input::detail
