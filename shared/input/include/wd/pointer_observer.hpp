// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QPointF>
#include <functional>
#include <memory>

namespace wd::input {
// Observe movement while a workspace is active. Always return the original
// event to AppKit. The caller reads the current desktop point on the UI thread.
class PointerObserver {
    struct Impl;
    std::unique_ptr<Impl> d;
public:
    struct Sample {
        QPointF delta;
        bool movement = false;
    };
    using Handler = std::function<void(Sample)>;
    PointerObserver();
    ~PointerObserver();
    void start(Handler changed);
    void stop();
};
}
