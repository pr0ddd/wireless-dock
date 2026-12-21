// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QRect>
#include <memory>

namespace wd::input {

#ifdef Q_OS_MACOS
// Use on the Qt main thread while the local user controls the Mac.
// All four bounds are live CGDisplayBounds in points. Empty side disables that route.
class EdgeBridge final {
public:
    EdgeBridge();
    ~EdgeBridge();
    void configure(QRect mac, QRect left, QRect right, QRect center);
    void stop();
private:
    struct Impl;
    std::unique_ptr<Impl> d;
};
#endif

} // namespace wd::input
