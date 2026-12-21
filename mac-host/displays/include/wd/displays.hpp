// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <utility>

namespace wd {

// All coordinates and extents are CoreGraphics logical points. The top left
// of the primary screen is (0,0), positive y goes down. HiDPI doubles backing
// pixels in both axes; it never changes input coordinates or screen placement.
struct DisplaySpec {
    std::string role; // Stable, unique profile key, e.g. "center".
    int x, y, width, height, fps;
    bool hidpi = false;
    // Optional laptop anchor in the external center panel's coordinates.
    int laptopX = 0, laptopY = 0, laptopWidth = 0, laptopHeight = 0;

    int pixelWidth() const { return width * (hidpi ? 2 : 1); }
    int pixelHeight() const { return height * (hidpi ? 2 : 1); }
};

struct ActiveDisplay {
    DisplaySpec spec;
    std::uint32_t id; // Only valid for this session. Match SCDisplay.displayID.
};

std::vector<DisplaySpec> homeDisplays();
std::pair<int,int> builtInSize();
// Read-only. Requires three already active BetterDisplay virtual displays,
// ordered left to right. Returns absolute Quartz origins, including offsets
// from a physical primary. Re-resolve on hotplug before resuming captures.
std::vector<ActiveDisplay> existingDisplays();
// Read-only trial of an existing native center. No display creation or layout change.
ActiveDisplay existingDockCenter();
void validateLayout(const std::vector<DisplaySpec>& specs);

enum class DisplayBackend {
    Native,
    BetterDisplay, // Borrow already active, uniquely named virtual displays.
    NativeAutoPlacement // Let WindowServer place new screens. Never configure origins.
};

// Call all operations, including destruction, on the main thread. Stop captures
// before removing their displays. Failures are reported as std::runtime_error.
class DisplayManager {
public:
    DisplayManager();
    ~DisplayManager();
    DisplayManager(const DisplayManager&) = delete;
    DisplayManager& operator=(const DisplayManager&) = delete;

    static bool nativeAvailable() noexcept; // ABI check only, no display changes.
    std::vector<ActiveDisplay> start(const std::vector<DisplaySpec>& specs,
                                     DisplayBackend backend = DisplayBackend::Native);
    // Reconcile after wake, physical hotplug, or an edited profile. Keeps
    // healthy native screens with unchanged modes. Refresh capture IDs from
    // the return value. A device/configuration error tears down the session.
    std::vector<ActiveDisplay> update(const std::vector<DisplaySpec>& specs);
    bool needsUpdate() const;
    // Re-anchor existing native displays when the built-in panel disappears
    // or returns. Never recreate or replace a capture source mid-stream.
    bool reflowLaptop(std::vector<ActiveDisplay>& screens);
    void stop();

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace wd
