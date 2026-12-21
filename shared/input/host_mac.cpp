// SPDX-License-Identifier: GPL-3.0-only
#include "native_event.hpp"
#include <algorithm>

namespace wd::input::detail {

EventFactory::EventFactory() : source(CGEventSourceCreate(kCGEventSourceStatePrivate)) {
    if (source) CGEventSourceSetLocalEventsSuppressionInterval(source, 0);
}

EventFactory::~EventFactory() {
    if (source) CFRelease(source);
}

void EventFactory::reset() {
    previousButton = -1;
    clickTimer.invalidate();
}

CGEventRef EventFactory::create(const Event &e, const State &s) {
    if (!source) return nullptr;
    CGEventRef native = nullptr;
    const auto location = CGPointMake(s.cursor.x(), s.cursor.y());
    switch (e.kind) {
    case Kind::Absolute:
    case Kind::Relative: {
        const int drag = s.dragButton();
        const auto type = drag < 0 ? kCGEventMouseMoved :
                          drag == 0 ? kCGEventLeftMouseDragged :
                          drag == 1 ? kCGEventRightMouseDragged : kCGEventOtherMouseDragged;
        native = CGEventCreateMouseEvent(source, type, location, CGMouseButton(std::max(drag, 0)));
        if (native) {
            CGEventSetIntegerValueField(native, kCGMouseEventDeltaX, e.value.x());
            CGEventSetIntegerValueField(native, kCGMouseEventDeltaY, e.value.y());
            if (drag >= 0) CGEventSetIntegerValueField(native, kCGMouseEventClickState, clicks[drag]);
        }
        break;
    }
    case Kind::Button: {
        if (e.down) {
            const bool successive = previousButton == e.code && clickTimer.isValid() &&
                                    clickTimer.elapsed() <= 500 && (s.cursor - previousPoint).manhattanLength() <= 4;
            int &count = clicks[e.code];
            count = successive && count < 3 ? count + 1 : 1;
            previousButton = e.code;
            previousPoint = s.cursor;
            clickTimer.start();
        }
        const auto type = e.code == 0 ? (e.down ? kCGEventLeftMouseDown : kCGEventLeftMouseUp) :
                          e.code == 1 ? (e.down ? kCGEventRightMouseDown : kCGEventRightMouseUp) :
                                        (e.down ? kCGEventOtherMouseDown : kCGEventOtherMouseUp);
        native = CGEventCreateMouseEvent(source, type, location, CGMouseButton(e.code));
        if (native) {
            CGEventSetIntegerValueField(native, kCGMouseEventClickState, clicks[e.code]);
            CGEventSetIntegerValueField(native, kCGMouseEventButtonNumber, e.code);
        }
        break;
    }
    case Kind::Wheel:
        native = CGEventCreateScrollWheelEvent(source, kCGScrollEventUnitPixel, 2, e.value.y(), e.value.x());
        if (native) CGEventSetLocation(native, location);
        break;
    case Kind::Key:
        native = CGEventCreateKeyboardEvent(source, CGKeyCode(macKey(e.code)), e.down);
        if (native) CGEventSetIntegerValueField(native, kCGKeyboardEventAutorepeat, e.repeat);
        break;
    case Kind::Reset:
        return nullptr;
    }
    if (native) {
        auto flags = CGEventGetFlags(native) & ~(kCGEventFlagMaskShift | kCGEventFlagMaskControl |
                                                kCGEventFlagMaskAlternate | kCGEventFlagMaskCommand);
        if (s.keys[0x5b] || s.keys[0x5c]) flags |= kCGEventFlagMaskCommand;
        if (s.keys[0xa0] || s.keys[0xa1]) flags |= kCGEventFlagMaskShift;
        if (s.keys[0xa2] || s.keys[0xa3]) flags |= kCGEventFlagMaskControl;
        if (s.keys[0xa4] || s.keys[0xa5]) flags |= kCGEventFlagMaskAlternate;
        CGEventSetFlags(native, flags);
    }
    return native;
}

} // namespace wd::input::detail

namespace wd::input {

struct Host::Impl {
    detail::State state;
    detail::EventFactory factory;
    bool ok = true;
    const detail::State::Sink post = [this](const detail::Event &e, const detail::State &s) {
        if (auto native = factory.create(e, s)) {
            CGEventPost(kCGHIDEventTap, native);
            CFRelease(native);
        } else {
            ok = false;
        }
    };
};

Host::Host() : d(std::make_unique<Impl>()) {}
Host::~Host() { releaseAll(); }

bool Host::permitted() { return CGPreflightPostEventAccess(); }

void Host::setScreens(const std::vector<QRect> &screens) {
    releaseAll();
    QPoint cursor;
    if (CGEventRef current = CGEventCreate(nullptr)) {
        const auto p = CGEventGetLocation(current);
        cursor = {qRound(p.x), qRound(p.y)};
        CFRelease(current);
    }
    d->state.configure(screens, cursor);
}

bool Host::handle(const QByteArray &packet) {
    const auto event = detail::Event::unpack(packet);
    if (!event) return false;
    if (event->kind == detail::Kind::Reset) {
        releaseAll();
        return true;
    }
    if (!permitted()) return false;
    d->ok = true;
    return d->state.apply(*event, d->post) && d->ok;
}

void Host::releaseAll() {
    if (d->state.keys.any() || d->state.buttons.any()) {
        // Never trigger an accessibility prompt when the user has revoked access.
        if (permitted()) d->state.release(d->post);
        d->state.keys.reset();
        d->state.buttons.reset();
    }
    d->factory.reset();
}

} // namespace wd::input
