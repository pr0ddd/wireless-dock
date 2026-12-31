// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <functional>
#include <optional>
#include <utility>

namespace wd {
class DesktopSession final {
public:
    struct Start { bool manual; };
    explicit DesktopSession(std::function<void(bool)> requestPower = {})
        : requestPower(std::move(requestPower)) {}
    DesktopSession(const DesktopSession&) = delete;
    DesktopSession& operator=(const DesktopSession&) = delete;
    ~DesktopSession() { stop(); }

    bool available() const { return ready; }
    bool pending() const { return deferred.has_value(); }
    bool requestStart(bool manual) {
        if (ready) return true;
        if (!deferred || manual) deferred = Start{manual};
        return false;
    }
    std::optional<Start> setAvailable(bool value) {
        if (ready == value) return {};
        ready = value;
        updatePower();
        return ready ? std::exchange(deferred, std::nullopt) : std::nullopt;
    }
    void setPresenting(bool value) {
        presenting = value;
        updatePower();
    }
    void stop() {
        deferred.reset();
        setPresenting(false);
    }
private:
    void updatePower() {
        const bool required = ready && presenting;
        if (requested == required) return;
        requested = required;
        if (requestPower) requestPower(required);
    }
    std::function<void(bool)> requestPower;
    bool ready = true;
    bool presenting = false;
    bool requested = false;
    std::optional<Start> deferred;
};
}
