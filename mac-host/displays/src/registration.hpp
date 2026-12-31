// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <wd/displays.hpp>
#include <algorithm>
#include <stdexcept>

namespace wd::detail {
template<class Device, class Create, class Verify, class Refresh>
void registerNative(Device& device, const DisplaySpec& target, Create create, Verify verify, Refresh refresh) {
    auto initial = target;
    if (target.fps > 60 && std::max(target.width, target.height) >= 3840 &&
        std::min(target.width, target.height) >= 2160) initial.fps = 60;
    device = create(initial);
    if (initial.fps == target.fps) return verify(device, false);

    verify(device, false);
    const auto id = device.active.id;
    const auto identity = device.uuid;
    if (!device.owner || !id || identity.empty() || !refresh(device, target))
        throw std::runtime_error("Cannot switch " + target.role + " to " + std::to_string(target.fps) +
                                 " Hz after registration at 60 Hz");
    device.active.spec = target;
    verify(device, true);
    if (device.active.id != id || device.uuid != identity || !device.owner)
        throw std::runtime_error("Virtual display changed while setting refresh rate for " + target.role);
}
} // namespace wd::detail
