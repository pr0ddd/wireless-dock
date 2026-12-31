// SPDX-License-Identifier: GPL-3.0-only
#include "layout.hpp"
#include "placement.hpp"
#include "registration.hpp"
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

void numberedDisplays() {
    std::set<std::uint32_t> products, serials;
    std::vector<DisplaySpec> layout;
    for (unsigned n = 1; n <= 256; ++n) {
        const std::string role = n == 1 ? "left" : n == 2 ? "center" : n == 3 ? "right" :
                                 "display" + std::to_string(n);
        require(product(role) == 0x5700u + n && products.insert(product(role)).second,
                "Distinct, role-stable model numbers through display256");
        require(serials.insert(serial(role)).second, "Stable serial collision");
        const int index = int(n) - 1;
        layout.push_back({role, (index % 16 - 1) * 1024, (index / 16) * 768, 1024, 768, 60});
    }
    validateLayout(layout);
    std::reverse(layout.begin(), layout.end());
    validateLayout(layout);
    require(product(layout.front().role) == 0x5800, "Last role survives track reordering");
    require(!products.count(product("display04")) && !products.count(product("display9extra")),
            "Legacy role cannot alias a numbered model");

    std::vector<DisplaySpec> wide{{"center", 0, 0, 16383, 360, 60}};
    for (int i = 1; i <= 4; ++i) {
        wide.push_back({"display" + std::to_string(3 + i), i * 16384 - 1, 0, 16384, 360, 60});
    }
    validateLayout(wide); // rightmost origin +65535
    for (auto& s : wide) s.x -= 65535;
    validateLayout(wide); // leftmost origin -65535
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
    // A laptop may sit several screens away from the external origin.
    auto distant = devices;
    auto& anchor = distant[1].spec;
    anchor.laptopWidth = 1512;
    anchor.laptopHeight = 982;
    anchor.laptopX = 0;
    anchor.laptopY = 1080 + 16384;
    auto tower = laptop;
    tower.emplace("display4", Screen{80, CGRectMake(0, 0, 1920, 16384), false, false});
    distant.push_back({{"display4", 0, 1080, 1920, 16384, 60}, 80});
    auto placed = arrange(tower, distant);
    require(placed.at("display4").bounds.origin.y == -16384 &&
            placed.at("center").bounds.origin.y == -17464, "Distant built-in anchor");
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

void partialDesk() {
    auto screens = homeDisplays();
    const DisplaySpec tv{"display4",3840,-540,3840,2160,144};
    screens.push_back(tv);
    screens.erase(screens.begin()+2);
    arrangeSurvivors(screens);
    validateLayout(screens);
    require(screens[2].x==1920 && screens[1].x==0, "Survive a missing bridge");
    screens.erase(screens.begin()+1);
    arrangeSurvivors(screens);
    validateLayout(screens);
    require(screens.front().x==0 && screens[1].x==1920, "Survive unavailable origin");
    screens=homeDisplays();
    screens.pop_back();
    arrangeSurvivors(screens);
    require(screens.front().x==-1920 && screens[1].x==0,"Keep valid placement");
    screens.clear();
    arrangeSurvivors(screens);
}

void nativeRegistration() {
    const DisplaySpec target{"display4", 3840, -540, 3840, 2160, 120};
    struct Output {
        ActiveDisplay active{};
        bool owner = true;
        std::string uuid;
    } device;
    std::vector<int> verified;
    int registrations = 0, promotions = 0;
    auto create = [&](const DisplaySpec& spec) {
        ++registrations;
        return Output{{spec, 42}, true, {}};
    };
    auto verify = [&](Output& output, bool requireTiming) {
        const auto& spec = output.active.spec;
        if (output.uuid.empty() && spec.width == 3840 && spec.height == 2160 && spec.fps > 60)
            throw std::runtime_error("Unlisted on cold start");
        require(requireTiming == !output.uuid.empty(), "Require reported timing at final verification");
        output.uuid = "own-output";
        verified.push_back(spec.fps);
    };
    auto promote = [&](Output& output, const DisplaySpec& requested) {
        ++promotions;
        auto initial = requested;
        initial.fps = 60;
        require(output.active.spec == initial && output.uuid == "own-output", "Retain the registered geometry");
        return true;
    };
    registerNative(device, target, create, verify, promote);
    require(verified == std::vector<int>({60,120}) && registrations == 1 && promotions == 1 &&
            device.active.spec == target && device.active.id == 42 && target.fps == 120,
            "Cold 4K start must publish the requested mode on one owned display");
    for (auto direct : {DisplaySpec{"center",0,0,1920,1080,120}, DisplaySpec{"right",1920,0,1080,1920,120},
                        DisplaySpec{"display4",3840,-540,3840,2160,60}, DisplaySpec{"left",-1920,0,1920,1080,120,true}}) {
        verified.clear();
        registerNative(device, direct, create, verify, promote);
        require(verified == std::vector<int>{direct.fps} && promotions == 1 && device.active.spec == direct,
                "Do not stage unrelated modes");
    }
    DisplaySpec portrait{"right",1920,-416,2160,3840,144};
    verified.clear();
    registerNative(device, portrait, create, verify, promote);
    require(verified == std::vector<int>({60,144}) && device.active.spec == portrait,
            "Registration follows geometry regardless of role and orientation");

    const int accepted = promotions;
    expectError([&] {
        registerNative(device, target, create, [](Output&, bool) {
            throw std::runtime_error("Initial registration rejected");
        }, promote);
    });
    expectError([&] {
        registerNative(device, target, [&](const auto& spec) {
            auto output = create(spec);
            output.owner = false;
            return output;
        }, verify, promote);
    });
    expectError([&] {
        registerNative(device, target, create, [](Output&, bool) {}, promote);
    });
    require(promotions == accepted, "Never retime unregistered, foreign or unidentified displays");
    expectError([&] {
        registerNative(device, target, create, verify, [](Output&, const auto&) { return false; });
    });
    expectError([&] {
        registerNative(device, target, create, [&](Output& output, bool requireTiming) {
            if (requireTiming) throw std::runtime_error("Only 60 Hz available");
            verify(output, false);
        }, promote);
    });
    for (bool changeID : {true,false}) {
        expectError([&] {
            registerNative(device, target, create, [&](Output& output, bool requireTiming) {
                verify(output, requireTiming);
                if (!requireTiming) return;
                if (changeID) ++output.active.id;
                else output.uuid = "replacement";
            }, promote);
        });
    }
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
    screens.at("b").bounds.origin = CGPointMake(screens.at("z").bounds.origin.x, -1920);
    const auto stacked = selectVirtual(screens, {"b", "z"});
    require(stacked.size() == 2 && stacked[0].display == 22 && stacked[1].display == 23,
            "Same-column BetterDisplay screens use vertical order");
    screens.at("b").bounds.origin = screens.at("z").bounds.origin;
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
        numberedDisplays();
        nativeRegistration();
        partialDesk();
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
