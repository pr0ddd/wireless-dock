// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>

namespace wd::desk {
class WindowLaunch {
public:
    using Id = std::uintptr_t;
    using Millis = std::int64_t;
    enum class Action { Wait, Move, Stop };

    void press(Id foreground, Id owner, bool launcher) {
        *this = {};
        previous = foreground;
        clicked = owner;
        fromShell = launcher;
        pressed = owner != 0;
    }
    bool release(Millis now) {
        if (!pressed) return false;
        pressed = false;
        deadline = now + 3000;
        return true;
    }
    Action observe(Millis now, Id focus, bool eligible, bool onDestination,
                   bool related, bool behindStream) {
        if (now >= deadline) return Action::Stop;
        if (focus && focus != previous) changed = true;
        if (!focus || (!changed && focus!=clicked) || !eligible || onDestination ||
            !(fromShell || related || behindStream)) {
            candidate = 0;
            return Action::Wait;
        }
        if (focus != candidate) {
            candidate = focus;
            since = now;
        }
        if (now - since < 85) return Action::Wait;
        deadline = 0;
        return Action::Move;
    }
private:
    Id previous = 0, clicked = 0, candidate = 0;
    Millis deadline = 0, since = 0;
    bool pressed = false, changed = false, fromShell = false;
};
}
