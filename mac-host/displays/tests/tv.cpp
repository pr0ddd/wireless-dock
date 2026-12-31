// SPDX-License-Identifier: GPL-3.0-only
#include "placement.hpp"
#include <QGuiApplication>
#include <QTimer>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
void inspect(const std::vector<wd::ActiveDisplay>& screens, wd::DisplayManager& manager) {
    // Let the virtual display publish its timing before measuring refresh.
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.18, false);
    if (manager.needsUpdate()) throw std::runtime_error("Unexpected change after placement");
    for (const auto& screen : screens) {
        const auto size = CGDisplayBounds(screen.id).size;
        const auto mode = CGDisplayCopyDisplayMode(screen.id);
        const double hz = mode ? CGDisplayModeGetRefreshRate(mode) : 0;
        if (mode) CGDisplayModeRelease(mode);
        std::cout << screen.spec.role << " id=" << screen.id << " " << size.width << "x"
                  << size.height << " pt, " << CGDisplayPixelsWide(screen.id) << "x"
                  << CGDisplayPixelsHigh(screen.id) << " px " << hz << " Hz\n";
        if (screen.spec.role=="display4" && std::abs(hz-screen.spec.fps)>.25)
            throw std::runtime_error("Unexpected TV refresh rate");
    }
}

// The three existing Mac streams must survive every change to the TV.
int exercise4K(bool hybrid) {
    const auto before = wd::detail::snapshot();
    uint32_t online=0;
    if (before.size() != 1 || !before.begin()->second.builtin ||
        CGGetOnlineDisplayList(0,nullptr,&online)!=kCGErrorSuccess || online!=1)
        throw std::runtime_error("Run the 4K check with only the built-in panel active");
    wd::DisplayManager manager;
    std::vector<wd::DisplaySpec> desk{{"left", -1920, 0, 1920, 1080, 120},
                                      {"center", 0, 0, 1920, 1080, 120},
                                      {"right", 1920, 0, 1920, 1080, 120},
                                      {"display4", 3840, 0, 1920, 1080, 60}};
    const auto hd = desk.back();
    const wd::DisplaySpec uhd{"display4", 3840, -540, 3840, 2160, 60};
    if (hybrid) {
        desk.erase(desk.begin());
        desk.back() = uhd;
    }
    const auto first = manager.start(desk);
    inspect(first, manager);
    auto verify = [&](const wd::DisplaySpec& tv) {
        desk.back() = tv;
        const auto screens = manager.update(desk);
        inspect(screens, manager);
        if (screens.size()!=first.size()) throw std::runtime_error("Unexpected screen count");
        for (size_t i=0; i+1<first.size(); ++i)
            if (screens[i].id!=first[i].id)
                throw std::runtime_error("Changing the TV mode replaced another display");
        const auto id = screens.back().id;
        const auto size = CGDisplayBounds(id).size;
        if (size.width != tv.width || size.height != tv.height ||
            CGDisplayPixelsWide(id) != tv.pixelWidth() || CGDisplayPixelsHigh(id) != tv.pixelHeight())
            throw std::runtime_error("Unexpected TV geometry");
    };
    if(!hybrid) verify(uhd);
    auto fast = uhd;
    for (const int hz : {120, 144, 60}) {
        fast.fps = hz;
        verify(fast);
    }
    verify(hd);
    manager.stop();
    desk.back() = uhd;
    if (hybrid) desk.back().fps=120;
    inspect(manager.start(desk), manager);
    manager.stop();
    if (!sameLayout(before, wd::detail::snapshot()))
        throw std::runtime_error("4K check did not restore the built-in panel");
    std::cout << "TV mode changes and restoration verified.\n";
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    const bool hybrid = argc==2 && std::string(argv[1])=="--hybrid-4k";
    if (!hybrid && (argc != 2 || std::string(argv[1]) != "--exercise-4k")) {
        std::cerr << "Usage: wd-tv-probe --exercise-4k | --hybrid-4k\n";
        return 2;
    }
    // Process display notifications on the same event loop as the host.
    QGuiApplication app(argc, argv);
    QTimer::singleShot(50, [&] {
        try {
            app.exit(exercise4K(hybrid));
        } catch (const std::exception& e) {
            std::cerr << e.what() << '\n';
            app.exit(1);
        }
    });
    return app.exec();
}
