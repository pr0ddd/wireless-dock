// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QPointF>
#include <optional>
#include <algorithm>
#include <cmath>

namespace wd {
struct PointerFocus {
    bool key;
    bool active;
    bool frontmost;
    bool ownsInput() const { return key && active && frontmost; }
};

template<class Device> class RelativePointer {
    Device device;
    bool held = false;
    QPointF origin;
    double displacement = 0;
public:
    RelativePointer() = default;
    RelativePointer(const RelativePointer&) = delete;
    RelativePointer& operator=(const RelativePointer&) = delete;
    ~RelativePointer() { release(); }

    bool active() const { return held; }
    double drift() const { return displacement; }

    bool acquire(PointerFocus focus, QPointF position) {
        if (!focus.ownsInput()) return false;
        if (held) return true;
        if (!device.hide()) return false;
        if (!device.associate(false)) {
            device.show();
            return false;
        }
        held = true;
        origin = position;
        displacement = 0;
        return true;
    }

    void observe(QPointF position) {
        if (!held) return;
        const auto d = position-origin;
        displacement = std::max(displacement, std::hypot(d.x(),d.y()));
    }

    void release(std::optional<QPoint> landing = {}) {
        if (!held) return;
        held = false;
        if (landing) device.land(*landing);
        device.associate(true);
        device.show();
    }
};
}
