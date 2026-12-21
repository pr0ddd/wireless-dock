// SPDX-License-Identifier: GPL-3.0-only
#include "layout.hpp"
#include "placement.hpp"
#include <algorithm>
#include <climits>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace wd;
using namespace wd::detail;

namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template<class Action>
void expectError(Action action) {
    try { action(); } catch (const std::runtime_error&) { return; }
    throw std::runtime_error("Expected failure");
}

void profiles() {
    auto profile = homeDisplays();
    validateLayout(profile);
    require(profile.size() == 3 && profile[0].role == "left" && profile[1].role == "center" &&
            profile[2].role == "right", "Profile order");
    require(profile[0].x == -1920 && profile[0].fps == 60 &&
            profile[1].x == 0 && profile[1].fps == 120 &&
            profile[2].x == 1920 && profile[2].y == -416 && profile[2].width == 1080 &&
            profile[2].height == 1920 && profile[2].fps == 60, "Home geometry");
    validateLayout({profile[0], profile[1]});
    validateLayout({profile[1], profile[2]});
    validateLayout({profile[1]});
    require(product("left") != product("center") && product("center") != product("right") &&
            product("left") != product("right"), "Each capture source has a distinct product");
    require(product("center") == 0x5702 && product("right") == 0x5703 && product("left") == 0x5701,
            "Model identities stay stable across launches");
    auto portrait = profile[2];
    portrait.hidpi = true;
    validateLayout({profile[1], portrait});
    require(portrait.pixelWidth() == 2160 && portrait.pixelHeight() == 3840 &&
            !sameMode(portrait, profile[2]), "HiDPI mode");
    require(serial(portrait.role) == serial(profile[2].role) &&
            serial(portrait.role) != serial(profile[1].role), "EDID identity");
    auto center = profile[1];
    center.y = 1;
    require(sameMode(center, profile[1]), "Reposition must not recreate display");
    expectError([&] { validateLayout({}); });
    expectError([&] { validateLayout({profile[0], profile[2]}); });
    auto invalid = [&](auto change) {
        auto copy = profile;
        change(copy[0]);
        expectError([&] { validateLayout(copy); });
    };
    invalid([](auto& s) { s.role = "center"; });
    invalid([](auto& s) { s.role = "left\n"; });
    invalid([](auto& s) { s.width = INT_MAX; });
    invalid([](auto& s) { s.height = 0; });
    invalid([](auto& s) { s.fps = -1; });
    invalid([](auto& s) { s.x = INT_MIN; });
    invalid([](auto& s) { ++s.x; }); // overlap
    invalid([](auto& s) { --s.x; }); // gap
    invalid([](auto& s) { s.y = 1080; }); // corner only
    validateLayout({{"a", 0, 0, 800, 600, 60}, {"b", 800, 0, 800, 600, 60},
                    {"c", 800, -600, 800, 600, 60}});
}

void placement() {
    Snapshot physical{{"A", {11, CGRectMake(0, 0, 1600, 900), true, false}},
                      {"B", {12, CGRectMake(1600, 100, 800, 600), false, false}}};
    auto screens = physical;
    const auto p = homeDisplays();
    std::vector<ActiveDisplay> devices;
    for (const auto& spec : p) {
        auto id = static_cast<uint32_t>(devices.size() + 50);
        devices.push_back({spec, id});
        screens.emplace(spec.role, Screen{id, CGRectMake(0, 0, spec.width, spec.height), false, false});
    }
    auto laptop=screens;
    laptop.at("A").builtin=true;
    laptop.at("A").bounds=CGRectMake(0,0,1512,982);
    auto extended=arrange(laptop,devices);
    require(extended.at("A").main && !extended.at("center").main, "Laptop stays primary");
    require(CGRectEqualToRect(extended.at("A").bounds,CGRectMake(0,0,1512,982)), "Built-in origin");
    require(CGRectEqualToRect(extended.at("center").bounds,CGRectMake(-204,-1080,1920,1080)), "Centered above laptop");
    require(CGRectEqualToRect(extended.at("left").bounds,CGRectMake(-2124,-1080,1920,1080)), "Left arrangement");
    require(CGRectEqualToRect(extended.at("right").bounds,CGRectMake(1716,-1496,1080,1920)), "Portrait arrangement");
    require(!CGRectIntersectsRect(extended.at("B").bounds,extended.at("right").bounds), "Preserve extra monitor");
    require(sameLayout(extended,arrange(extended,devices)), "Laptop layout idempotent");
    auto open=extended;
    open.erase("B");
    auto closed=open;
    closed.erase("A");
    closed.at("left").main=true; // WindowServer may choose any remaining panel.
    require(onlyLaptopChanged(closed,open), "Lid closed with stable virtual displays");
    auto trio=arrange(closed,devices);
    require(trio.at("center").main && !trio.at("left").main && !trio.at("right").main, "Center takes over");
    require(trio.at("left").bounds.origin.x==-1920 && trio.at("right").bounds.origin.y==-416, "Offsets kept");
    auto reopened=trio;
    reopened["A"]=open.at("A");
    require(onlyLaptopChanged(reopened,trio) && sameLayout(open,arrange(reopened,devices)), "Lid reopens");
    require(!onlyLaptopChanged(closed,extended) && !onlyLaptopChanged(open,open), "Other topology");
    closed.at("right").display++;
    require(!onlyLaptopChanged(closed,open), "Changed stream identity");
    auto moved=devices;
    auto& cs=moved[1].spec;
    cs.laptopWidth=1512;cs.laptopHeight=982;cs.laptopX=110;cs.laptopY=1080;
    require(arrange(laptop,moved).at("center").bounds.origin.x==-110, "Manual laptop position");
    cs.laptopY=1200;
    expectError([&] { arrange(laptop, moved); });
    cs.laptopY=990;
    expectError([&] { arrange(laptop, moved); });
    auto docked = arrange(screens, devices);
    require(docked.at("center").main && !docked.at("A").main, "Main display");
    require(docked.at("A").bounds.origin.x == 3000 && docked.at("A").bounds.origin.y == -416 &&
            docked.at("B").bounds.origin.x == 4600 && docked.at("B").bounds.origin.y == -316,
            "Physical display placement");
    for (const auto& spec : p) {
        const auto& origin = docked.at(spec.role).bounds.origin;
        require(spec.x == origin.x && spec.y == origin.y, "Virtual display placement");
    }
    require(sameLayout(docked, arrange(docked, devices)), "Placement idempotence");
    auto wrong = devices;
    wrong[1].id = wrong[0].id;
    expectError([&] { arrange(screens, wrong); });
    wrong[1].id = 9999;
    expectError([&] { arrange(screens, wrong); });
    wrong = devices;
    wrong[2].spec.width = 16;
    expectError([&] { arrange(screens, wrong); });
    expectError([&] { restore(docked, physical); });
    for (const auto& spec : p) docked.erase(spec.role);
    std::swap(docked.at("A").display, docked.at("B").display);
    require(sameTopology(docked, physical), "UUID match after hotplug");
    auto target = restore(docked, physical);
    require(target.at("A").display == 12 && target.at("A").main && target.at("B").display == 11 &&
            CGRectEqualToRect(physical.at("B").bounds, target.at("B").bounds), "Restore by UUID");
    docked.at("A").mirrored = true;
    expectError([&] { restore(docked, physical); });
    docked.at("A").mirrored = false;
    docked.at("A").bounds.size.width++;
    expectError([&] { restore(docked, physical); });
}

void existingVirtualScreens() {
    Snapshot screens{
        {"built-in", {1, CGRectMake(0, 0, 1512, 982), true, false, true}},
        {"external", {2, CGRectMake(-1280, 0, 1280, 720), false, false}},
        {"z", {23, CGRectMake(1512, 0, 1920, 1080), false, false}},
        {"a", {21, CGRectMake(3432, 0, 1920, 1080), false, false}},
        {"b", {22, CGRectMake(5352, -416, 1080, 1920), false, false}},
    };
    const auto selected = selectVirtual(screens, {"a", "b", "z"});
    require(selected.size() == 3 && selected[0].display == 23 && selected[1].display == 21 &&
            selected[2].display == 22 && selected[2].bounds.origin.y == -416, "Virtual screen allowlist and order");
    expectError([&] { selectVirtual(screens, {}); });
    expectError([&] { selectVirtual(screens, {"built-in"}); });
    expectError([&] { selectVirtual(screens, {"a", "disconnected"}); });
    screens.at("a").mirrored = true;
    expectError([&] { selectVirtual(screens, {"a"}); });
    screens.at("b").bounds.origin.x = screens.at("z").bounds.origin.x;
    expectError([&] { selectVirtual(screens, {"b", "z"}); });
}

void lifecycle() {
    DisplayManager manager;
    manager.stop();
    require(!manager.needsUpdate(), "Idle manager");
    expectError([&] { manager.update(homeDisplays()); });
    expectError([&] { manager.start({}); }); // fails validation before any CG calls
    manager.stop();
    std::thread worker([&] { expectError([&] { manager.needsUpdate(); }); });
    worker.join();
}
} // namespace

int main() {
    try {
        profiles();
        placement();
        existingVirtualScreens();
        lifecycle();
        std::cout << "Layout tests passed. Native API "
                  << (DisplayManager::nativeAvailable() ? "available" : "unavailable") << '\n';
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
