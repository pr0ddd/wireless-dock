// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QRect>
#include <optional>

namespace wd::input::detail {

struct EdgeJump {
    QRect source;
    QRect destination;
    QPoint beyond; // first point beyond the source edge, must be unoccupied
    QPoint target;
};

// Pure routing logic. No integration with the window server or remote input.
class EdgeRoutes final {
public:
    EdgeRoutes(QRect mac = {}, QRect left = {}, QRect right = {}, QRect center = {});
    bool enabled() const;
    std::optional<EdgeJump> sample(QPoint position, qint64 nowMs);
private:
    QRect mac, left, right, center;
    std::optional<QPoint> previous;
    qint64 previousMs = 0;
    qint64 rearmMs = 0;
};

} // namespace wd::input::detail
