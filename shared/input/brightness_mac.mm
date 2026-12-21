// SPDX-License-Identifier: GPL-3.0-only
#include <wd/brightness.hpp>
#include "brightness_buttons.hpp"
#include <ApplicationServices/ApplicationServices.h>
#include <IOKit/hidsystem/ev_keymap.h>
#include <utility>

namespace wd::input {

bool detail::BrightnessButtons::consume(NSEvent *event, const std::function<bool(int)> &adjust) {
    if (!event || event.type != NSEventTypeSystemDefined || event.subtype != NX_SUBTYPE_AUX_CONTROL_BUTTONS)
        return false;

    const auto data = static_cast<uint32_t>(event.data1);
    const auto button = data >> 16;
    if (button != NX_KEYTYPE_BRIGHTNESS_UP && button != NX_KEYTYPE_BRIGHTNESS_DOWN) return false;

    const bool brighter = button == NX_KEYTYPE_BRIGHTNESS_UP;
    bool &owned = brighter ? up : down;
    const auto phase = (data >> 8) & 0xff;
    if (phase == NX_KEYUP) return std::exchange(owned, false);
    if (phase != NX_KEYDOWN) return false;

    // A native press stays native, even if the pointer or modifiers change
    // mid-hold. macOS supplies its own repeat cadence in the low bit.
    const bool repeat = data & 1;
    if (repeat && !owned) return false;
    if (!repeat) owned = false;

    // Preserve macOS shortcuts, including Option and Option+Shift. Fn may
    // legitimately be present when the top row defaults to F1 and F2.
    constexpr auto modifiers = NSEventModifierFlagOption | NSEventModifierFlagCommand |
                               NSEventModifierFlagControl | NSEventModifierFlagShift;
    if (event.modifierFlags & modifiers) return owned;

    try {
        owned = adjust && adjust(brighter ? 1 : -1);
    } catch (...) {
        // Never propagate an application exception across the Quartz callback.
        owned = false;
    }
    return owned;
}

struct BrightnessKeys::Impl final : std::enable_shared_from_this<Impl> {
    CFMachPortRef port = nullptr;
    CFRunLoopSourceRef source = nullptr;
    detail::BrightnessButtons buttons;
    std::function<bool(int)> adjust;

    explicit Impl(std::function<bool(int)> handler) : adjust(std::move(handler)) {}
    ~Impl() { close(); }

    void close() {
        if (port) CGEventTapEnable(port, false);
        if (source) {
            CFRunLoopRemoveSource(CFRunLoopGetMain(), source, kCFRunLoopCommonModes);
            CFRunLoopSourceInvalidate(source);
            CFRelease(std::exchange(source, nullptr));
        }
        if (port) {
            CFMachPortInvalidate(port);
            CFRelease(std::exchange(port, nullptr));
        }
    }

    static CGEventRef receive(CGEventTapProxy, CGEventType type, CGEventRef event, void *context) {
        // adjust() can synchronously close the session and call stop().
        auto self = static_cast<Impl *>(context)->weak_from_this().lock();
        if (!self || !self->port) return event;
        if (type == kCGEventTapDisabledByTimeout || type == kCGEventTapDisabledByUserInput) {
            self->close(); // never re-enable a disabled filter behind the user's back
            return event;
        }
        if (!event || type != NX_SYSDEFINED) return event;
        @autoreleasepool {
            NSEvent *native = [NSEvent eventWithCGEvent:event];
            if (self->buttons.consume(native, self->adjust)) return nullptr;
        }
        return event;
    }

    bool open() {
        static_assert(NX_SYSDEFINED == NSEventTypeSystemDefined);
        // System-defined media buttons only. No ordinary keyboard events,
        // flags-changed events, mouse events or text are subscribed to.
        port = CGEventTapCreate(kCGSessionEventTap, kCGHeadInsertEventTap, kCGEventTapOptionDefault,
                                CGEventMaskBit(NX_SYSDEFINED), &receive, this);
        if (!port) return false;
        source = CFMachPortCreateRunLoopSource(kCFAllocatorDefault, port, 0);
        if (!source) return false;
        CFRunLoopAddSource(CFRunLoopGetMain(), source, kCFRunLoopCommonModes);
        return CGEventTapIsEnabled(port);
    }
};

BrightnessKeys::~BrightnessKeys() { stop(); }

bool BrightnessKeys::start(std::function<bool(int)> adjust) {
    if (CFRunLoopGetCurrent() != CFRunLoopGetMain()) return false;
    stop();
    // AXIsProcessTrusted performs only a preflight. The scoped active tap
    // must also succeed. Never request TCC grants or start a passive fallback.
    if (!adjust || !AXIsProcessTrusted()) return false;
    auto session = std::make_shared<Impl>(std::move(adjust));
    if (!session->open()) return false;
    d = std::move(session);
    return true;
}

void BrightnessKeys::stop() {
    if (auto active = std::move(d)) active->close();
}

} // namespace wd::input
