// SPDX-License-Identifier: GPL-3.0-only
#include "placement.hpp"
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
void printDisplay(CGDirectDisplayID id, const std::string& role) {
    const auto rect = CGDisplayBounds(id);
    auto mode = CGDisplayCopyDisplayMode(id);

    std::cout << role << (CGDisplayIsMain(id) ? " primary" : "")
              << " at (" << rect.origin.x << ',' << rect.origin.y << ") "
              << rect.size.width << 'x' << rect.size.height << " pt, ";
    if (!mode) {
        std::cout << CGDisplayPixelsWide(id) << 'x' << CGDisplayPixelsHigh(id)
                  << " reported by CGDisplayPixels, refresh rate unavailable\n";
        return;
    }
    std::cout << CGDisplayModeGetPixelWidth(mode) << 'x' << CGDisplayModeGetPixelHeight(mode) << " px, ";
    double hz = CGDisplayModeGetRefreshRate(mode);
    if (hz) std::cout << hz << " Hz";
    else std::cout << "refresh rate unavailable";
    std::cout << '\n';
    CGDisplayModeRelease(mode);
}

void inspect(const std::vector<wd::ActiveDisplay>& screens, wd::DisplayManager& manager) {
    for (const auto& display : screens) printDisplay(display.id, display.spec.role);
    if (manager.needsUpdate()) throw std::runtime_error("Unexpected change after placement");
}

int run(bool exercise, bool autoPlacement) {
    auto before = wd::detail::snapshot();
    std::cout << "Active screens: " << before.size() << '\n';
    for (const auto& entry : before) printDisplay(entry.second.display, "existing");
    const auto profile = wd::homeDisplays();
    if (!wd::DisplayManager::nativeAvailable()) {
        std::cerr << "Native virtual display API unavailable. Consider the BetterDisplay backend.\n";
        return exercise ? 1 : 77;
    }
    wd::detail::prepareNative(profile);
    auto hidpi = profile;
    for (auto& s : hidpi) s.hidpi = true;
    wd::detail::prepareNative(hidpi);
    std::cout << "Native API and 1x/2x descriptors prepared. No screens created by preflight.\n";
    if (!exercise) return 0;

    std::cout << (autoPlacement ? "WindowServer placement" : "Applying temporary layout")
              << ", 2 -> 3 -> 2 displays" << std::endl;
    wd::DisplayManager manager;
    auto verify = [&](const std::vector<wd::ActiveDisplay>& screens) {
        inspect(screens, manager);
        if (!autoPlacement) return;
        auto current = wd::detail::snapshot();
        wd::detail::Snapshot original;
        for (const auto& entry : before) original.emplace(entry.first, current.at(entry.first));
        if (!sameLayout(before, original))
            throw std::runtime_error("Previous screens changed during device test");
    };
    auto backend = autoPlacement ? wd::DisplayBackend::NativeAutoPlacement : wd::DisplayBackend::Native;
    const auto first = manager.start({profile[0], profile[1]}, backend);
    verify(first);
    const auto all = manager.update(profile);
    verify(all);
    const auto last = manager.update({profile[1], profile[2]});
    verify(last);
    if (first.at(0).id != all.at(0).id || first.at(1).id != all.at(1).id ||
        all.at(1).id != last.at(0).id || all.at(2).id != last.at(1).id)
        throw std::runtime_error("Display IDs unexpectedly changed on an unchanged screen");
    std::cout << "Retained displays kept their IDs.\n";
    manager.stop();
    auto after = wd::detail::snapshot();
    if (!sameTopology(after, before) || !sameLayout(after, restore(after, before)))
        throw std::runtime_error("Display restore did not match previous layout");
    std::cout << "Previous layout verified.\n";
    return 0;
}
} // namespace

int main(int argc, char** argv) {
    bool exercise = argc == 2 && std::string_view(argv[1]) == "--exercise-layout";
    bool devices = argc == 2 && std::string_view(argv[1]) == "--exercise-devices";
    bool existing = argc == 2 && std::string_view(argv[1]) == "--existing";
    if (argc != 1 && !exercise && !existing && !devices) {
        std::cerr << "Usage: wd-display-probe [--exercise-layout|--exercise-devices|--existing]\n";
        return 2;
    }
    try {
        if (existing) {
            for (const auto& display : wd::existingDisplays()) printDisplay(display.id, display.spec.role);
            return 0;
        }
        return run(exercise || devices, devices);
    }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
