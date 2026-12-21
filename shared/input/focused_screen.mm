// SPDX-License-Identifier: GPL-3.0-only
#include <wd/brightness.hpp>
#include "focused_screen.hpp"

#import <AppKit/NSRunningApplication.h>
#import <AppKit/NSWorkspace.h>
#include <ApplicationServices/ApplicationServices.h>
#include <chrono>
#include <cmath>

namespace wd::input {

int detail::largestIntersection(QRectF window, const std::vector<QRect> &areas) {
    if (!window.isValid() || !std::isfinite(window.left()) || !std::isfinite(window.top()) ||
        !std::isfinite(window.right()) || !std::isfinite(window.bottom())) return -1;
    qreal largest = 0;
    int index = -1;
    for (size_t i = 0; i < areas.size(); ++i) {
        if (areas[i].isEmpty()) continue;
        const auto visible = window.intersected(QRectF(areas[i]));
        const qreal size = visible.width() * visible.height();
        if (size > largest) {
            largest = size;
            index = int(i);
        }
    }
    return index;
}

namespace {
using Clock = std::chrono::steady_clock;

// Both AX requests share a short budget inside the brightness event callback.
// Only the two temporary references get a timeout, never a system-wide object.
bool setBudget(AXUIElementRef element, Clock::time_point deadline) {
    const auto seconds = std::chrono::duration<float>(deadline - Clock::now()).count();
    return seconds >= 0.001f && AXUIElementSetMessagingTimeout(element, seconds) == kAXErrorSuccess;
}

bool readValue(CFArrayRef values, CFIndex index, AXValueType type, void *target) {
    const auto raw = CFArrayGetValueAtIndex(values, index);
    if (!raw || CFGetTypeID(raw) != AXValueGetTypeID()) return false;
    const auto value = static_cast<AXValueRef>(raw);
    return AXValueGetType(value) == type && AXValueGetValue(value, type, target);
}

QRectF windowBounds(AXUIElementRef window, Clock::time_point deadline) {
    if (!setBudget(window, deadline)) return {};
    const void *fields[] = {kAXPositionAttribute, kAXSizeAttribute};
    auto attributes = CFArrayCreate(kCFAllocatorDefault, fields, 2, &kCFTypeArrayCallBacks);
    if (!attributes) return {};
    CFArrayRef values = nullptr;
    const auto status = AXUIElementCopyMultipleAttributeValues(
        window, attributes, kAXCopyMultipleAttributeOptionStopOnError, &values);
    CFRelease(attributes);
    if (!values) return {};
    CGPoint position{};
    CGSize size{};
    const bool valid = status == kAXErrorSuccess && CFArrayGetCount(values) == 2 &&
                       readValue(values, 0, kAXValueTypeCGPoint, &position) &&
                       readValue(values, 1, kAXValueTypeCGSize, &size);
    CFRelease(values);
    // AXPosition and CGDisplayBounds share the same top-left global origin.
    return valid ? QRectF(position.x, position.y, size.width, size.height) : QRectF{};
}

QRectF focusedBounds(pid_t pid, Clock::time_point deadline) {
    auto app = AXUIElementCreateApplication(pid);
    if (!app) return {};
    CFTypeRef focused = nullptr;
    if (setBudget(app, deadline)) {
        const auto status = AXUIElementCopyAttributeValue(app, kAXFocusedWindowAttribute, &focused);
        if (status != kAXErrorSuccess && focused) {
            CFRelease(focused);
            focused = nullptr;
        }
    }
    CFRelease(app);
    if (!focused) return {};
    const auto frame = CFGetTypeID(focused) == AXUIElementGetTypeID()
        ? windowBounds(static_cast<AXUIElementRef>(focused), deadline) : QRectF{};
    CFRelease(focused);
    return frame;
}
} // namespace

int focusedScreen(const std::vector<QRect> &areas) {
    if (areas.empty() || CFRunLoopGetCurrent() != CFRunLoopGetMain() || !AXIsProcessTrusted()) return -1;
    @autoreleasepool {
        NSWorkspace *workspace = NSWorkspace.sharedWorkspace;
        const auto pid = workspace.frontmostApplication.processIdentifier;
        if (pid <= 0) return -1;
        const auto deadline = Clock::now() + std::chrono::milliseconds(30);
        const auto bounds = focusedBounds(pid, deadline);
        if (bounds.isEmpty() || Clock::now() > deadline ||
            workspace.frontmostApplication.processIdentifier != pid) return -1;
        return detail::largestIntersection(bounds, areas);
    }
}

} // namespace wd::input
