// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "input_state.hpp"
#include <CoreGraphics/CoreGraphics.h>
#include <QElapsedTimer>

namespace wd::input::detail {

// Construction and posting are deliberately separate. Only Host posts events.
class EventFactory final {
public:
    EventFactory();
    ~EventFactory();
    EventFactory(const EventFactory &) = delete;
    EventFactory &operator=(const EventFactory &) = delete;
    CGEventRef create(const Event &, const State &); // caller releases
    void reset();
private:
    CGEventSourceRef source;
    QElapsedTimer clickTimer;
    int previousButton = -1;
    QPoint previousPoint;
    int clicks[5]{};
};

} // namespace wd::input::detail
