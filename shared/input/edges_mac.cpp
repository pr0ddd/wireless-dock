// SPDX-License-Identifier: GPL-3.0-only
#include <wd/edges.hpp>
#include "edge_routes.hpp"
#include <CoreGraphics/CoreGraphics.h>
#include <QDebug>
#include <QElapsedTimer>
#include <QTimer>
#include <cmath>

namespace wd::input {
namespace {

// Snapshot only the current position. This never installs an event tap or
// posts a mouse event. Quantize down so a Retina half-point stays on-screen.
std::optional<QPoint> cursorPoint() {
    auto snapshot = CGEventCreate(nullptr);
    if (!snapshot) return {};
    const auto p = CGEventGetLocation(snapshot);
    CFRelease(snapshot);
    if (!std::isfinite(p.x) || !std::isfinite(p.y)) return {};
    return QPoint(int(std::floor(p.x)), int(std::floor(p.y)));
}

// Only inspect all screens on a prospective crossing. Display changes or an
// additional monitor adjacent to the edge must take priority over a shortcut.
bool stillValid(const detail::EdgeJump &jump) {
    uint32_t count = 0;
    if (CGGetActiveDisplayList(0, nullptr, &count) != kCGErrorSuccess || !count) return false;
    std::vector<CGDirectDisplayID> ids(count + 1);
    // One spare entry detects growth during enumeration without truncating the desktop.
    if (CGGetActiveDisplayList(uint32_t(ids.size()), ids.data(), &count) != kCGErrorSuccess ||
        count >= ids.size()) return false;
    bool source = false, destination = false;
    for (uint32_t i = 0; i < count; ++i) {
        const auto bounds = CGDisplayBounds(ids[i]);
        const QRect rect(qRound(bounds.origin.x), qRound(bounds.origin.y),
                         qRound(bounds.size.width), qRound(bounds.size.height));
        if (rect.contains(jump.beyond)) return false;
        source |= rect == jump.source;
        destination |= rect == jump.destination;
    }
    return source && destination;
}
} // namespace

struct EdgeBridge::Impl {
    QTimer timer;
    QElapsedTimer clock;
    detail::EdgeRoutes routes;
    std::optional<QPoint> last;
    qint64 lastMoved = 0;

    Impl() {
        timer.setTimerType(Qt::PreciseTimer);
        QObject::connect(&timer, &QTimer::timeout, &timer, [this] { tick(); });
    }

    void install(detail::EdgeRoutes next) {
        timer.stop();
        routes = std::move(next);
        last.reset();
        lastMoved = 0;
        if (!routes.enabled()) return;
        clock.start();
        timer.start(8);
    }

    void tick() {
        const auto p = cursorPoint();
        if (!p) {
            if (timer.interval() != 250) timer.setInterval(250);
            return;
        }
        const auto now = clock.elapsed();
        if (p != last) lastMoved = now;
        last = p;
        const int interval = now - lastMoved > 350 ? 32 : 8;
        if (timer.interval() != interval) timer.setInterval(interval);

        const auto crossing = routes.sample(*p, now);
        if (!crossing || !stillValid(*crossing)) return;
        // Recheck the position after the geometry query so we cannot redirect
        // a cursor which has already left the edge along a native path.
        if (cursorPoint() != p) return;
        const QPoint target = crossing->target;
        const auto result = CGWarpMouseCursorPosition(CGPointMake(target.x(), target.y()));
        if (result != kCGErrorSuccess) {
            timer.stop();
            qWarning() << "Wireless Dock edge bridge suspended, CGError" << int(result);
        }
    }
};

EdgeBridge::EdgeBridge() : d(std::make_unique<Impl>()) {}
EdgeBridge::~EdgeBridge() = default;

void EdgeBridge::configure(QRect mac, const std::vector<QRect> &areas, QRect center) {
    d->install(detail::EdgeRoutes(mac, areas, center));
}

void EdgeBridge::configure(QRect mac, QRect left, QRect right, QRect center) {
    d->install(detail::EdgeRoutes(mac, left, right, center));
}

void EdgeBridge::stop() {
    d->install({});
}

} // namespace wd::input
