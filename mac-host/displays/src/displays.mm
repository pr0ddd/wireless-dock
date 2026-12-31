// SPDX-License-Identifier: GPL-3.0-only
#include "device.hpp"
#include "placement.hpp"
#include "layout.hpp"
#include "registration.hpp"
#import <ColorSync/ColorSync.h>
#import <CoreGraphics/CoreGraphics.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <dlfcn.h>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <utility>

namespace wd {
namespace {
using detail::Device;
using detail::Snapshot;
using detail::snapshot;
using namespace std::chrono_literals;

void mainThread() {
    if (![NSThread isMainThread]) throw std::runtime_error("Manage displays on the main thread");
}

void check(CGError result, const char* operation) {
    if (result != kCGErrorSuccess)
        throw std::runtime_error(std::string(operation) + " failed, CGError " + std::to_string(result));
}

// WindowServer registers and retires displays asynchronously. Bound every wait,
// including cleanup, so recovery never loops forever on a removed display.
template<class Predicate>
bool waitFor(Predicate ready, std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!ready()) {
        const auto remaining = std::chrono::duration<double>(deadline - std::chrono::steady_clock::now());
        if (remaining.count() <= 0) return false;
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, remaining.count(), true);
    }
    return true;
}

template<class Predicate>
void await(Predicate ready, const std::string& failure) {
    if (!waitFor(ready, 2s)) throw std::runtime_error(failure);
}

std::string uuid(CGDirectDisplayID display) {
    CFUUIDRef value = CGDisplayCreateUUIDFromDisplayID(display);
    if (!value) throw std::runtime_error("Cannot identify active display");
    NSString* key = CFBridgingRelease(CFUUIDCreateString(nullptr, value));
    CFRelease(value);
    return key.UTF8String;
}

std::vector<CGDirectDisplayID> activeIds() {
    uint32_t count = 0;
    check(CGGetActiveDisplayList(0, nullptr, &count), "Count active displays");
    std::vector<CGDirectDisplayID> ids(count + 1);
    check(CGGetActiveDisplayList(static_cast<uint32_t>(ids.size()), ids.data(), &count), "List active displays");
    if (count == ids.size()) throw std::runtime_error("Display topology changed while enumerating");
    ids.resize(count);
    return ids;
}
} // namespace

detail::Snapshot detail::snapshot() {
    Snapshot result;
    for (auto id : activeIds()) {
        Screen screen{id, CGDisplayBounds(id), CGDisplayIsMain(id) != 0,
                      CGDisplayIsInMirrorSet(id) != 0, CGDisplayIsBuiltin(id) != 0};
        if (!result.emplace(uuid(id), screen).second)
            throw std::runtime_error("Cannot safely identify displays with duplicate UUIDs");
    }
    return result;
}

namespace {
void requireExtended(const Snapshot& screens) {
    for (const auto& entry : screens)
        if (entry.second.mirrored)
            throw std::runtime_error("Mirrored display detected. Use extended displays before docking.");
}

bool isListed(CGDirectDisplayID id) {
    auto ids = activeIds();
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

bool hasNativeIdentity(const ActiveDisplay& target) {
    return CGDisplayVendorNumber(target.id) == detail::dockVendor &&
           CGDisplayModelNumber(target.id) == detail::product(target.spec.role) &&
           CGDisplaySerialNumber(target.id) == detail::serial(target.spec.role);
}

// WindowServer can register an owned virtual output yet keep it out of the
// desktop (IndependentOutput). A mode transaction alone cannot activate it.
// Only an explicit setup of a newly owned device may rejoin it, never a
// background poll, a borrowed screen or a physical display.
bool rejoinDesktop(const Device& device) {
    const auto& d = device.active;
    if (CGDisplayIsOnline(d.id) || CGDisplayIsBuiltin(d.id) ||
        CGDisplayIsInMirrorSet(d.id) || !detail::ownsNativeDisplay(device)) return false;
    if (CGDisplayVendorNumber(d.id) && !hasNativeIdentity(d)) return false;
    using Configure = CGError (*)(CGDisplayConfigRef, CGDirectDisplayID, bool);
    static auto configure = reinterpret_cast<Configure>(dlsym(RTLD_DEFAULT, "SLSConfigureDisplayIndependentOutput"));
    if (!configure) throw std::runtime_error("Unable to extend the desktop. Check macOS Displays");
    CGDisplayConfigRef txn = nullptr;
    check(CGBeginDisplayConfiguration(&txn), "Begin extending desktop");
    const auto err = configure(txn, d.id, false);
    if (err != kCGErrorSuccess) {
        CGCancelDisplayConfiguration(txn);
        check(err, "Extend desktop to virtual output");
    }
    // An app-only change to IndependentOutput can be undone by the next
    // placement transaction. Extend this owned output for the login session.
    // It lives only as long as its CGVirtualDisplay. Modes and placement
    // stay app-scoped and we never commit a permanent configuration.
    check(CGCompleteDisplayConfiguration(txn, kCGConfigureForSession), "Commit extended desktop");
    NSLog(@"Wireless Dock: requested desktop extension for %s", d.spec.role.c_str());
    return true;
}

bool matchesSpec(CGDisplayModeRef mode, const DisplaySpec& s) {
    const auto hz = CGDisplayModeGetRefreshRate(mode);
    return CGDisplayModeGetWidth(mode) == static_cast<size_t>(s.width) &&
           CGDisplayModeGetHeight(mode) == static_cast<size_t>(s.height) &&
           CGDisplayModeGetPixelWidth(mode) == static_cast<size_t>(s.pixelWidth()) &&
           CGDisplayModeGetPixelHeight(mode) == static_cast<size_t>(s.pixelHeight()) &&
           (hz == 0 || std::abs(hz - s.fps) <= .25);
}

bool modeMatches(const Device& device, double* reportedHz = nullptr) {
    const auto& target = device.active;
    const auto& s = target.spec;
    if (!isListed(target.id)) return false;
    auto mode = CGDisplayCopyDisplayMode(target.id);
    // CGDisplayCopyDisplayMode can be null on native virtual screens, even
    // with an active WindowServer surface. For screens we own, verify
    // geometry directly after applySettings. Refresh remains unknown.
    if (!mode) {
        if (reportedHz) *reportedHz = 0;
        auto size = CGDisplayBounds(target.id).size;
        return device.owner && size.width == s.width && size.height == s.height &&
               CGDisplayPixelsWide(target.id) == static_cast<size_t>(s.pixelWidth()) &&
               CGDisplayPixelsHigh(target.id) == static_cast<size_t>(s.pixelHeight());
    }
    if (reportedHz) *reportedHz = CGDisplayModeGetRefreshRate(mode);
    const bool matches = matchesSpec(mode, s);
    CGDisplayModeRelease(mode);
    return matches;
}

// applySettings advertises a mode. WindowServer can still select a different
// default (e.g. 1080p on a 4K display). Only change our own virtual screen.
bool selectNativeMode(const Device& device, bool requireTiming) {
    const auto& target = device.active;
    const auto id = target.id;
    if (!detail::ownsNativeDisplay(device) || !isListed(id) || !hasNativeIdentity(target) ||
        CGDisplayIsBuiltin(id) || CGDisplayIsInMirrorSet(id)) return false;

    NSDictionary* options = @{(__bridge NSString*)kCGDisplayShowDuplicateLowResolutionModes: @YES};
    NSArray* modes = CFBridgingRelease(CGDisplayCopyAllDisplayModes(id, (__bridge CFDictionaryRef)options));
    NSObject* selected = nil; // Keep the chosen mode alive beyond enumeration.
    for (NSObject* item in modes) {
        auto candidate = (__bridge CGDisplayModeRef)item;
        if (!matchesSpec(candidate, target.spec) ||
            (requireTiming && CGDisplayModeGetRefreshRate(candidate) == 0)) continue;
        selected = item;
        if (CGDisplayModeGetRefreshRate(candidate) != 0) break;
    }
    if (!selected) return false;

    CGDisplayConfigRef transaction = nullptr;
    check(CGBeginDisplayConfiguration(&transaction), "Begin mode selection");
    const auto err = CGConfigureDisplayWithDisplayMode(transaction, id, (__bridge CGDisplayModeRef)selected, nullptr);
    if (err != kCGErrorSuccess) {
        CGCancelDisplayConfiguration(transaction);
        check(err, "Select virtual display mode");
    }
    check(CGCompleteDisplayConfiguration(transaction, kCGConfigureForAppOnly), "Commit virtual display mode");
    return true;
}

std::string modeDescription(const ActiveDisplay& target) {
    std::ostringstream result;
    const auto& s = target.spec;
    result << s.role << ", requested " << s.width << 'x' << s.height
           << " pt, " << s.pixelWidth() << 'x' << s.pixelHeight() << " px, " << s.fps
           << " Hz, active=" << CGDisplayIsActive(target.id)
           << ", online=" << CGDisplayIsOnline(target.id) << ", mirror=" << CGDisplayIsInMirrorSet(target.id);
    auto size = CGDisplayBounds(target.id).size;
    result << ", listed=" << isListed(target.id) << ", bounds=" << size.width << 'x' << size.height
           << ", pixels=" << CGDisplayPixelsWide(target.id) << 'x' << CGDisplayPixelsHigh(target.id);
    auto mode = CGDisplayCopyDisplayMode(target.id);
    if (mode) {
        result << ", mode " << CGDisplayModeGetWidth(mode) << 'x' << CGDisplayModeGetHeight(mode)
               << " pt, " << CGDisplayModeGetPixelWidth(mode) << 'x' << CGDisplayModeGetPixelHeight(mode)
               << " px, " << CGDisplayModeGetRefreshRate(mode) << " Hz";
        CGDisplayModeRelease(mode);
    }
    return result.str();
}

void confirmMode(Device& d, bool requireTiming = false) {
    bool selected = false;
    double reportedHz = 0;
    const auto matched = [&] {
        return modeMatches(d, &reportedHz) && (!requireTiming || reportedHz > 0);
    };
    try {
        // Control Center may still be publishing the initial desktop configuration.
        // Only a new, unlisted virtual output can request an extension, exactly once.
        if (d.owner && d.uuid.empty() && !isListed(d.active.id) &&
            !waitFor([&] { return isListed(d.active.id); }, 1500ms)) {
            rejoinDesktop(d);
        }
        await([&] {
            if (matched()) return true;
            if (!d.owner || selected || !isListed(d.active.id)) return false;
            selected = selectNativeMode(d, requireTiming);
            return selected && matched();
        }, "Requested mode unavailable");
    } catch (const std::runtime_error& e) {
        throw std::runtime_error(std::string(e.what()) + " for " + modeDescription(d.active));
    }
    if (d.owner && !hasNativeIdentity(d.active))
        throw std::runtime_error("Unexpected virtual display identity for " + d.active.spec.role);
    d.uuid = uuid(d.active.id);
}

bool promoteRefresh(Device& device, const DisplaySpec& requested) {
    const auto& active = device.active;
    if (!detail::ownsNativeDisplay(device) || !isListed(active.id) || !hasNativeIdentity(active) ||
        CGDisplayIsBuiltin(active.id) || CGDisplayIsInMirrorSet(active.id) || uuid(active.id) != device.uuid)
        return false;
    return detail::updateNativeRefresh(device, requested);
}

void applyLayout(const Snapshot& now, const Snapshot& desired) {
    if (sameLayout(now, desired)) return;
    if (!sameTopology(now, desired)) throw std::runtime_error("Display topology changed before placement");
    requireExtended(now);
    CGDisplayConfigRef transaction = nullptr;
    check(CGBeginDisplayConfiguration(&transaction), "Begin display placement");
    for (const auto& [key, screen] : desired) {
        auto p = screen.bounds.origin;
        auto err = CGConfigureDisplayOrigin(transaction, screen.display,
                                             static_cast<int32_t>(p.x), static_cast<int32_t>(p.y));
        if (err != kCGErrorSuccess) {
            CGCancelDisplayConfiguration(transaction);
            check(err, "Place display");
        }
    }
    // Never persist to the user's display settings. WindowServer also reverts
    // app-scoped changes at process exit if the app dies before explicit stop.
    check(CGCompleteDisplayConfiguration(transaction, kCGConfigureForAppOnly), "Commit display placement");
    try {
        await([&] { return sameLayout(snapshot(), desired); }, "WindowServer did not apply the requested layout");
    } catch (const std::exception&) {
        auto actual = snapshot();
        for (const auto& [key, expected] : desired) {
            if (!actual.count(key)) continue;
            const auto& got=actual.at(key);
            NSLog(@"Expected origin %.0f,%.0f primary %d, observed %.0f,%.0f primary %d",
                  expected.bounds.origin.x,expected.bounds.origin.y,expected.main,
                  got.bounds.origin.x,got.bounds.origin.y,got.main);
        }
        throw;
    }
}

void release(std::vector<Device>& devices) {
    std::vector<CGDirectDisplayID> removed;
    for (const auto& device : devices)
        if (device.owner) removed.push_back(device.active.id);
    devices.clear();
    // ColorSync can drop a retired display's UUID before CoreGraphics
    // removes the ID. Re-enumerate active IDs without dereferencing stale IDs.
    await([&] {
        return std::none_of(removed.begin(), removed.end(), isListed);
    }, "WindowServer has not removed retired virtual displays");
}
} // namespace

std::pair<int,int> builtInSize() {
    for(auto id:activeIds()) if(CGDisplayIsBuiltin(id)){
        auto size=CGDisplayBounds(id).size;
        return {int(size.width),int(size.height)};
    }
    return {0,0};
}

ActiveDisplay existingDockCenter() {
    ActiveDisplay center{};
    for(auto id:activeIds()){
        if(CGDisplayIsBuiltin(id) || CGDisplayIsInMirrorSet(id) ||
           CGDisplayVendorNumber(id)!=detail::dockVendor || CGDisplayModelNumber(id)!=detail::product("center") ||
           CGDisplaySerialNumber(id)!=detail::serial("center")) continue;
        if(center.id) throw std::runtime_error("Ambiguous Wireless Dock center");
        const auto r=CGDisplayBounds(id);
        const auto mode=CGDisplayCopyDisplayMode(id);
        if(!mode) throw std::runtime_error("Unconfirmed center display mode");
        auto hz=CGDisplayModeGetRefreshRate(mode);
        bool high=CGDisplayModeGetPixelWidth(mode)==2*r.size.width && CGDisplayModeGetPixelHeight(mode)==2*r.size.height;
        CGDisplayModeRelease(mode);
        center={{"center",int(r.origin.x),int(r.origin.y),int(r.size.width),int(r.size.height),int(std::lround(hz)),high},id};
    }
    if(!center.id) throw std::runtime_error("Active Wireless Dock center not found");
    return center;
}

struct DisplayManager::State {
    DisplayBackend backend;
    std::vector<Device> devices;
    Snapshot before, applied;
};

DisplayManager::DisplayManager() = default;
DisplayManager::~DisplayManager() {
    try { stop(); } catch (const std::exception& e) { NSLog(@"Wireless Dock display cleanup: %s", e.what()); }
}

std::vector<ActiveDisplay> DisplayManager::start(const std::vector<DisplaySpec>& specs, DisplayBackend backend,
                                                DisplayIssues* issues) {
    mainThread();
    if (state_) throw std::runtime_error("Display session already active");
    validateLayout(specs);
    if (backend != DisplayBackend::BetterDisplay && !nativeAvailable())
        throw std::runtime_error("Incompatible CGVirtualDisplay API. Try the BetterDisplay backend.");
    @autoreleasepool {
        auto fresh = std::make_unique<State>();
        fresh->backend = backend;
        fresh->before = snapshot();
        requireExtended(fresh->before);
        state_ = std::move(fresh);
        return update(specs, issues);
    }
}

bool DisplayManager::needsUpdate() const {
    mainThread();
    if (!state_) return false;
    @autoreleasepool {
        return !sameLayout(snapshot(), state_->applied) ||
               std::any_of(state_->devices.begin(), state_->devices.end(),
                           [](const Device& d) { return !d.unavailable && !modeMatches(d); });
    }
}

bool DisplayManager::observe(std::vector<ActiveDisplay>& screens) {
    mainThread();
    if (!state_ || state_->backend != DisplayBackend::Native || screens.size() != state_->devices.size())
        return false;
    const auto now = snapshot();
    for (size_t i = 0; i < screens.size(); ++i) {
        auto& d = state_->devices[i];
        auto& active = screens[i];
        const auto match = now.find(d.uuid);
        if (d.unavailable || !d.owner || match == now.end() || match->second.mirrored ||
            match->second.display != d.active.id || !hasNativeIdentity(d.active) || !modeMatches(d)) {
            d.unavailable = true;
            active.id = 0;
            continue;
        }
        active.spec.x = int(match->second.bounds.origin.x);
        active.spec.y = int(match->second.bounds.origin.y);
    }
    state_->applied = now;
    return true;
}

bool DisplayManager::reflowLaptop(std::vector<ActiveDisplay>& screens) {
    mainThread();
    if(!state_ || state_->backend!=DisplayBackend::Native) return false;
    const auto now=snapshot();
    if(!detail::onlyLaptopChanged(now,state_->applied)) return false;
    std::vector<ActiveDisplay> active;
    for(const auto& device:state_->devices){
        if(device.unavailable || !device.owner || !modeMatches(device) || uuid(device.active.id)!=device.uuid) return false;
        // The device retains the profile position relative to the center LG.
        active.push_back(device.active);
    }
    const auto desired=arrange(now,active);
    applyLayout(now,desired);
    for(size_t i=0;i<active.size();++i){
        auto p=desired.at(state_->devices[i].uuid).bounds.origin;
        active[i].spec.x=int(p.x);
        active[i].spec.y=int(p.y);
    }
    state_->applied=desired;
    screens=std::move(active);
    return true;
}

std::vector<ActiveDisplay> DisplayManager::update(const std::vector<DisplaySpec>& specs, DisplayIssues* issues) {
    mainThread();
    if (!state_) throw std::runtime_error("No display session");
    validateLayout(specs);
    if (issues) issues->clear();
    try {
        @autoreleasepool {
            auto& devices = state_->devices;
            // Keep the new set in state_ so cleanup also covers partial creation.
            std::vector<Device> old = std::move(devices);
            devices.clear();
            devices.resize(specs.size());
            if (state_->backend != DisplayBackend::BetterDisplay) {
                for (std::size_t i = 0; i < specs.size(); ++i) {
                    auto found = std::find_if(old.begin(), old.end(), [&](const Device& prior) {
                        return prior.owner && prior.active.spec.role == specs[i].role &&
                               modeMatches(prior) && prior.uuid == uuid(prior.active.id);
                    });
                    if (found != old.end() && (detail::sameMode(found->active.spec, specs[i]) ||
                                               detail::updateNativeRefresh(*found, specs[i]))) {
                        devices[i] = *found;
                        devices[i].unavailable = false;
                        devices[i].active.spec = specs[i];
                        found->owner = nil;
                    }
                }
            }
            release(old);

            std::vector<ActiveDisplay> active;
            for (std::size_t i = 0; i < specs.size(); ++i) {
                auto& d = devices[i];
                try {
                    if (!d.owner && state_->backend != DisplayBackend::BetterDisplay) {
                        detail::registerNative(d, specs[i], detail::createNative, confirmMode, promoteRefresh);
                    } else {
                        if (!d.owner) d = detail::borrowBetterDisplay(specs[i]);
                        confirmMode(d);
                    }
                    active.push_back(d.active);
                } catch (const std::runtime_error& error) {
                    if (!issues || state_->backend != DisplayBackend::Native) throw;
                    issues->emplace(specs[i].role, error.what());
                    std::vector<Device> failed{std::move(d)};
                    d = {};
                    release(failed);
                }
            }
            if (issues && !issues->empty()) {
                devices.erase(std::remove_if(devices.begin(), devices.end(),
                    [](const auto& device) { return !device.owner; }), devices.end());
                if (active.empty()) {
                    stop();
                    return {};
                }
                std::vector<DisplaySpec> layout;
                for (const auto& a : active) layout.push_back(a.spec);
                detail::arrangeSurvivors(layout);
                for (size_t i = 0; i < layout.size(); ++i)
                    devices[i].active.spec = active[i].spec = layout[i];
            }
            const auto now = snapshot();
            requireExtended(now);
            std::set<CGDirectDisplayID> assigned;
            for (const auto& d : devices) {
                if (!assigned.insert(d.active.id).second)
                    throw std::runtime_error("Duplicate display capture source");
                auto match = now.find(d.uuid);
                if (match == now.end() || match->second.display != d.active.id)
                    throw std::runtime_error("Display identity changed during setup");
            }
            if (state_->backend == DisplayBackend::NativeAutoPlacement) {
                // In this mode a caller wants WindowServer's actual coordinates,
                // never the profile's desired positions. No placement transaction.
                for (std::size_t i = 0; i < devices.size(); ++i) {
                    auto origin = now.at(devices[i].uuid).bounds.origin;
                    active[i].spec.x = static_cast<int>(origin.x);
                    active[i].spec.y = static_cast<int>(origin.y);
                }
                state_->applied = now;
                return active;
            }
            // WindowServer can insert new displays in the middle of the original
            // desk. Build the offset of external screens from the pre-dock snapshot,
            // not the intermediate one containing gaps left by those insertions.
            auto baseline = now;
            for (const auto& [key, previous] : state_->before) {
                auto it=baseline.find(key);
                if (it!=baseline.end() && CGSizeEqualToSize(it->second.bounds.size,previous.bounds.size))
                    it->second.bounds.origin=previous.bounds.origin;
            }
            const auto desired = arrange(baseline, active);
            applyLayout(now, desired);
            for (std::size_t i=0;i<active.size();++i) {
                auto p=desired.at(devices[i].uuid).bounds.origin;
                active[i].spec.x=static_cast<int>(p.x);
                active[i].spec.y=static_cast<int>(p.y);
            }
            state_->applied = desired;
            return active;
        }
    } catch (...) {
        try { stop(); } catch (const std::exception& e) { NSLog(@"Wireless Dock rollback: %s", e.what()); }
        throw;
    }
}

void DisplayManager::stop() {
    if (!state_) return;
    mainThread();
    @autoreleasepool {
        auto session = std::move(state_);
        release(session->devices);
        if (session->backend == DisplayBackend::NativeAutoPlacement) return;
        auto current = snapshot();
        if (!sameTopology(current, session->before)) {
            NSLog(@"Wireless Dock: display topology changed, leaving placement to macOS");
            return;
        }
        applyLayout(current, restore(current, session->before));
    }
}
} // namespace wd
