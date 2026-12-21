// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QRect>
#include <optional>
#include <vector>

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
    EdgeRoutes(QRect mac, const std::vector<QRect> &screens, QRect center);
    bool enabled() const;
    std::optional<EdgeJump> sample(QPoint position, qint64 nowMs);
private:
    QRect mac, center;
    std::vector<QRect> occupied, sides;
    std::optional<QPoint> previous;
    qint64 previousMs = 0;
    qint64 rearmMs = 0;
};

} // namespace wd::input::detail
