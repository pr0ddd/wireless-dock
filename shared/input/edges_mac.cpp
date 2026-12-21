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
    CGDirectDisplayID ids[32]{};
    uint32_t count = 0;
    if (CGGetActiveDisplayList(32, ids, &count) != kCGErrorSuccess || count >= 32) return false;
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

void EdgeBridge::configure(QRect mac, QRect left, QRect right, QRect center) {
    stop();
    d->routes = detail::EdgeRoutes(mac, left, right, center);
    if (!d->routes.enabled()) return;
    d->clock.start();
    d->timer.start(8);
}

void EdgeBridge::stop() {
    d->timer.stop();
    d->routes = {};
    d->last.reset();
    d->lastMoved = 0;
}

} // namespace wd::input
