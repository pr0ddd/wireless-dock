// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <QRect>
#include <functional>
#include <memory>
#include <vector>

namespace wd::input {

#ifdef Q_OS_MACOS
// Include the built-in display. Returns the index with the greatest focused
// window area in CG points, or -1 when focus cannot be resolved promptly.
int focusedScreen(const std::vector<QRect> &areas);

// Use on the main thread. Start only for a user-enabled, active session.
// The callback must return immediately. Return true to consume a step or
// false to leave it to macOS. Always stop on consent withdrawal or disconnect.
class BrightnessKeys final {
public:
    BrightnessKeys() = default;
    BrightnessKeys(const BrightnessKeys &) = delete;
    BrightnessKeys &operator=(const BrightnessKeys &) = delete;
    ~BrightnessKeys();

    bool start(std::function<bool(int step)> adjust); // +1 brighter, -1 dimmer
    void stop();

private:
    struct Impl;
    std::shared_ptr<Impl> d;
};
#endif

} // namespace wd::input
