// SPDX-License-Identifier: GPL-3.0-only
#include "device.hpp"
#include "placement.hpp"
#include <chrono>
#include <cmath>
#include <set>
#include <stdexcept>
#include <thread>

namespace wd {
namespace {
// Limit this optional provider to read-only CLI calls. Match UUIDs to current
// CG IDs, so a recently recycled display ID cannot select a physical monitor.
std::set<std::string> virtualUuids(const std::string& role = {}) {
    @autoreleasepool {
        NSTask* query = [[NSTask alloc] init];
        query.executableURL = [NSURL fileURLWithPath:@"/Applications/BetterDisplay.app/Contents/MacOS/BetterDisplay"];
        NSMutableArray* args = [@[@"get", @"-type=VirtualScreen", @"-objectType=display",
                                    @"-identifier=UUID"] mutableCopy];
        if (!role.empty()) [args addObject:[NSString stringWithFormat:@"-name=Wireless Dock %s", role.c_str()]];
        query.arguments = args;
        NSPipe* pipe = [NSPipe pipe];
        query.standardOutput = pipe;
        query.standardError = [NSFileHandle fileHandleWithNullDevice];
        NSError* error = nil;
        if (![query launchAndReturnError:&error])
            throw std::runtime_error("Cannot start BetterDisplay CLI. Check app installation and CLI access.");
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (query.running) {
            if (std::chrono::steady_clock::now() >= deadline) {
                [query terminate];
                throw std::runtime_error("BetterDisplay query timed out");
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }

        NSData* data = [pipe.fileHandleForReading readDataToEndOfFile];
        NSString* reply = [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
        if (query.terminationStatus || !reply.length)
            throw std::runtime_error("BetterDisplay returned no active virtual screens. Check CLI access.");
        std::set<std::string> ids;
        for (NSString* entry in [reply componentsSeparatedByString:@","]) {
            NSString* item = [entry stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
            NSUUID* uuid = [[NSUUID alloc] initWithUUIDString:item];
            if (!uuid || !ids.emplace(uuid.UUIDString.UTF8String).second)
                throw std::runtime_error("Invalid or ambiguous BetterDisplay virtual display UUID list");
        }
        return ids;
    }
}

std::vector<detail::Screen> virtualScreens(const std::string& role = {}) {
    const auto allowed = virtualUuids(role);
    return detail::selectVirtual(detail::snapshot(), allowed);
}
} // namespace

detail::Device detail::borrowBetterDisplay(const DisplaySpec& spec) {
    auto screens = virtualScreens(spec.role);
    if (screens.size() != 1)
        throw std::runtime_error("Expected one active BetterDisplay virtual screen named Wireless Dock " + spec.role);
    return {{spec, screens.front().display}, nil};
}

std::vector<ActiveDisplay> existingDisplays() {
    @autoreleasepool {
        auto screens = virtualScreens();
        if (screens.size() != 3)
            throw std::runtime_error("Expected exactly three active BetterDisplay virtual screens");
        const char* roles[] = {"left", "center", "right"};
        std::vector<ActiveDisplay> result;
        for (std::size_t i = 0; i < screens.size(); ++i) {
            const auto& screen = screens[i];
            const auto& r = screen.bounds;
            auto mode = CGDisplayCopyDisplayMode(screen.display);
            if (!mode) throw std::runtime_error("Cannot read BetterDisplay screen mode");
            auto w = CGDisplayModeGetPixelWidth(mode);
            auto h = CGDisplayModeGetPixelHeight(mode);
            auto hz = CGDisplayModeGetRefreshRate(mode);
            CGDisplayModeRelease(mode);
            bool hidpi = w == 2 * r.size.width && h == 2 * r.size.height;
            if (!hidpi && (w != r.size.width || h != r.size.height))
                throw std::runtime_error("Unsupported virtual display scale");
            if (!(hz >= 1 && hz <= 1000))
                throw std::runtime_error("Unknown virtual display refresh rate");
            result.push_back({{roles[i], static_cast<int>(r.origin.x), static_cast<int>(r.origin.y),
                               static_cast<int>(r.size.width), static_cast<int>(r.size.height),
                               static_cast<int>(std::lround(hz)), hidpi}, screen.display});
        }
        return result;
    }
}
} // namespace wd
