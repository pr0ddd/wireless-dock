// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QRect>
#include <memory>
#include <vector>

namespace wd::input {

#ifdef Q_OS_MACOS
// Use on the Qt main thread while the local user controls the Mac.
// Pass all streamed CGDisplayBounds in points, excluding the built-in panel.
class EdgeBridge final {
public:
    EdgeBridge();
    ~EdgeBridge();
    void configure(QRect mac, const std::vector<QRect> &areas, QRect center = {});
    void configure(QRect mac, QRect left, QRect right, QRect center);
    void stop();
private:
    struct Impl;
    std::unique_ptr<Impl> d;
};
#endif

} // namespace wd::input
