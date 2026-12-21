// SPDX-License-Identifier: GPL-3.0-only
// In-memory AppKit objects only. No event tap, native input or permission calls.
#include <wd/brightness.hpp>
#include "brightness_buttons.hpp"
#include "focused_screen.hpp"
#include <limits>
#include <IOKit/hidsystem/ev_keymap.h>
#include <iostream>
#include <stdexcept>
#include <vector>

#define CHECK(test) do { if (!(test)) throw std::runtime_error("Failed: " #test); } while (false)

namespace {
NSEvent *button(unsigned code, unsigned phase, bool repeat = false, NSEventModifierFlags flags = 0,
                short subtype = NX_SUBTYPE_AUX_CONTROL_BUTTONS) {
    const auto value = (code << 16) | (phase << 8) | unsigned(repeat);
    NSEvent *event = [NSEvent otherEventWithType:NSEventTypeSystemDefined location:NSZeroPoint
                                 modifierFlags:flags timestamp:0 windowNumber:0 context:nil
                                       subtype:subtype data1:value data2:0];
    CHECK(event != nil && event.data1 == value);
    return event;
}

void geometry() {
    using wd::input::detail::largestIntersection;
    const std::vector<QRect> areas = {
        {-2124, -1080, 1920, 1080}, {-204, -1080, 1920, 1080},
        {1716, -1496, 1080, 1920}, {0, 0, 1512, 982}
    };
    for (size_t i = 0; i < areas.size(); ++i)
        CHECK(largestIntersection(areas[i], areas) == int(i));
    CHECK(largestIntersection({-375, -700, 200, 500}, areas) == 0);
    CHECK(largestIntersection({-235, -700, 200, 500}, areas) == 1);
    CHECK(largestIntersection({1560, -900, 600, 800}, areas) == 2);
    CHECK(largestIntersection({55, -99, 800, 200}, areas) == 3);
    CHECK(largestIntersection({55, -101, 800, 200}, areas) == 1);
    CHECK(largestIntersection({55, -100, 800, 200}, areas) == 1); // exact tie, first index wins
    CHECK(largestIntersection({55, -99.75, 800, 200}, areas) == 3);
    CHECK(largestIntersection({0, 10, 100, 200}, {{}, areas[3]}) == 1);
    CHECK(largestIntersection({1512, 80, 204, 300}, areas) == -1); // gap, only touches boundaries
    CHECK(largestIntersection({6000, 20, 200, 150}, areas) == -1);
    CHECK(largestIntersection({0, 0, 100, -1}, areas) == -1);
    CHECK(largestIntersection({0, 0, 0, 100}, areas) == -1);
    CHECK(largestIntersection({std::numeric_limits<double>::quiet_NaN(), 0, 12, 12}, areas) == -1);
    CHECK(largestIntersection({0, 0, 100, std::numeric_limits<double>::infinity()}, areas) == -1);
    CHECK(largestIntersection(areas[2], {}) == -1);
    std::vector<QRect> large;
    for (int i = 0; i < 256; ++i) large.emplace_back(i * 512 - 65535, -288, 512, 288);
    large.emplace_back(0, 0, 1512, 982); // built-in is outside the track index space
    CHECK(largestIntersection(large[255], large) == 255);
    CHECK(largestIntersection(large.back(), large) == 256);
    CHECK(wd::input::focusedScreen({}) == -1); // no AX queries or process inspection
}

void verify() {
    using wd::input::detail::BrightnessButtons;
    constexpr int plus = NX_KEYTYPE_BRIGHTNESS_UP;
    constexpr int minus = NX_KEYTYPE_BRIGHTNESS_DOWN;
    BrightnessButtons buttons;
    std::vector<int> steps;
    bool external = true;
    const auto process = [&](NSEvent *event) {
        return buttons.consume(event, [&](int step) {
            steps.push_back(step);
            return external;
        });
    };

    CHECK(!process(nil));
    CHECK(!process(button(plus, NX_KEYDOWN, false, 0, NX_SUBTYPE_AUX_MOUSE_BUTTONS)));
    CHECK(!process(button(NX_KEYTYPE_SOUND_UP, NX_KEYDOWN)));
    CHECK(!process(button(NX_KEYTYPE_PLAY, NX_KEYDOWN)));
    CHECK(!process(button(NX_KEYTYPE_ILLUMINATION_UP, NX_KEYDOWN)));
    CHECK(!process(button(plus, 0)));
    CHECK(!process(button(plus, NX_KEYUP)));
    CHECK(!process(button(minus, NX_KEYDOWN, true)));
    CHECK(steps.empty());

    auto original = button(plus, NX_KEYDOWN);
    CHECK(original.CGEvent != nullptr && CGEventGetType(original.CGEvent) == NX_SYSDEFINED);
    CHECK(process([NSEvent eventWithCGEvent:original.CGEvent]));
    CHECK(process(button(plus, NX_KEYDOWN, true)));
    CHECK(process(button(minus, NX_KEYDOWN)));
    CHECK(process(button(minus, NX_KEYUP)));
    CHECK(process(button(plus, NX_KEYUP, false, NSEventModifierFlagOption)));
    CHECK(!process(button(plus, NX_KEYUP)));
    CHECK(steps == std::vector<int>({1, 1, -1}));
    steps.clear();

    constexpr NSEventModifierFlags modifiers[] = {NSEventModifierFlagOption, NSEventModifierFlagCommand,
        NSEventModifierFlagControl, NSEventModifierFlagShift, NSEventModifierFlagOption | NSEventModifierFlagShift};
    for (auto modifier : modifiers) {
        CHECK(!process(button(plus, NX_KEYDOWN, false, modifier)));
        CHECK(!process(button(plus, NX_KEYDOWN, true)));
        CHECK(!process(button(plus, NX_KEYUP)));
    }
    CHECK(steps.empty());

    CHECK(process(button(minus, NX_KEYDOWN, false, NSEventModifierFlagFunction)));
    CHECK(process(button(minus, NX_KEYDOWN, true, NSEventModifierFlagCommand)));
    CHECK(process(button(minus, NX_KEYUP)));
    CHECK(steps == std::vector<int>({-1}));
    steps.clear();

    external = false;
    CHECK(!process(button(plus, NX_KEYDOWN)));
    external = true;
    CHECK(!process(button(plus, NX_KEYDOWN, true))); // still belongs to macOS
    CHECK(!process(button(plus, NX_KEYUP)));
    CHECK(process(button(minus, NX_KEYDOWN)));
    external = false;
    CHECK(!process(button(minus, NX_KEYDOWN, true))); // relinquish on callback refusal
    CHECK(!process(button(minus, NX_KEYUP)));
    CHECK(steps == std::vector<int>({1, -1, -1}));

    CHECK(!buttons.consume(button(plus, NX_KEYDOWN), {}));
    CHECK(!buttons.consume(button(plus, NX_KEYDOWN), [](int) -> bool { throw std::runtime_error("test"); }));
    CHECK(!process(button(plus, NX_KEYUP)));
    wd::input::BrightnessKeys keys;
    CHECK(!keys.start({})); // rejects an empty callback before checking TCC or installing a tap
    keys.stop();
    keys.stop();
}
} // namespace

int main() {
    @autoreleasepool {
        try {
            geometry();
            verify();
            std::cout << "Brightness system-button handling verified without live interception or posting\n";
            return 0;
        } catch (const std::exception &error) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
}
