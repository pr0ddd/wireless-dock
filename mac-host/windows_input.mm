// SPDX-License-Identifier: GPL-3.0-only
#include "windows_input.hpp"
#include "../shared/input/desk_controls.hpp"
#import <Carbon/Carbon.h>
#include <algorithm>
#include <cmath>

namespace wd {
namespace {
constexpr int ctrl = 0x11, win = 0x5b;
constexpr int controlSpace = 1, globe = 2;
constexpr auto shortcuts = kCGEventFlagMaskCommand | kCGEventFlagMaskControl |
                           kCGEventFlagMaskAlternate | kCGEventFlagMaskShift;
constexpr auto windowModifiers = kCGEventFlagMaskCommand | kCGEventFlagMaskShift;

CGEventFlags modifierFlag(unsigned code) {
    switch (code) {
        case kVK_Command: case kVK_RightCommand: return kCGEventFlagMaskCommand;
        case kVK_Control: case kVK_RightControl: return kCGEventFlagMaskControl;
        case kVK_Shift: case kVK_RightShift: return kCGEventFlagMaskShift;
        case kVK_Option: case kVK_RightOption: return kCGEventFlagMaskAlternate;
        default: return 0;
    }
}

void sendKey(WindowsInput::Messages& out, int vk, bool down) {
    out.append(QJsonObject{{"op", "key"}, {"vk", vk}, {"down", down}});
}

int virtualKey(unsigned code,const QVariantMap& options){
    auto modifier=[&](desk::Control setting){
        constexpr int codes[]={0x11,0x12,0x5b};
        return codes[setting(options)];
    };
    static constexpr int positions[]={
        'A','S','D','F','H','G','Z','X','C','V',0, 'B','Q','W','E','R',
        'Y','T','1','2','3','4','6','5',0xbb,'9','7',0xbd,'8','0',0xdd,'O',
        'U',0xdb,'I','P',0x0d,'L','J',0xde,'K',0xba,0xdc,0xbc,0xbf,'N','M',0xbe,
        9,32,0xc0,8,0,27
    };
    if(code<std::size(positions)) return positions[code];
    static constexpr unsigned fn[]={kVK_F1,kVK_F2,kVK_F3,kVK_F4,kVK_F5,kVK_F6,kVK_F7,kVK_F8,kVK_F9,
        kVK_F10,kVK_F11,kVK_F12,kVK_F13,kVK_F14,kVK_F15,kVK_F16,kVK_F17,kVK_F18,kVK_F19,kVK_F20};
    for(unsigned i=0;i<std::size(fn);++i) if(fn[i]==code) return 0x70+int(i);
    switch(code){
    case kVK_Command:case kVK_RightCommand:return modifier(desk::command);
    case kVK_Option:case kVK_RightOption:return modifier(desk::option);
    case kVK_Control:case kVK_RightControl:return modifier(desk::control);
    case kVK_Shift:case kVK_RightShift:return 16;
    case kVK_ANSI_KeypadEnter:return 13;
    case kVK_Home:return 36;case kVK_End:return 35;
    case kVK_PageUp:return 33;case kVK_PageDown:return 34;
    case kVK_LeftArrow:return 37;case kVK_UpArrow:return 38;
    case kVK_RightArrow:return 39;case kVK_DownArrow:return 40;
    case kVK_Help:return 45;case kVK_ForwardDelete:return 46;
    case kVK_ANSI_KeypadMultiply:return 106;case kVK_ANSI_KeypadPlus:return 107;
    case kVK_ANSI_KeypadMinus:return 109;case kVK_ANSI_KeypadDecimal:return 110;
    case kVK_ANSI_KeypadDivide:return 111;
    case kVK_ANSI_Keypad0:return 96;case kVK_ANSI_Keypad1:return 97;
    case kVK_ANSI_Keypad2:return 98;case kVK_ANSI_Keypad3:return 99;
    case kVK_ANSI_Keypad4:return 100;case kVK_ANSI_Keypad5:return 101;
    case kVK_ANSI_Keypad6:return 102;case kVK_ANSI_Keypad7:return 103;
    case kVK_ANSI_Keypad8:return 104;case kVK_ANSI_Keypad9:return 105;
    default:return 0;
    }
}

int wheelUnits(double delta, double& remainder, int step) {
    if (delta == 0) return 0;
    const auto sum = std::clamp(delta + remainder, -2400., 2400.);
    const int nearest = qRound(sum / step) * step;
    const int whole = (step == 1 || qFuzzyCompare(sum, double(nearest))) ? nearest : int(sum / step) * step;
    remainder = sum - whole;
    return whole;
}
}

bool WindowsInput::down(int vk) const {
    for (const auto& press : pressed)
        if (press.state == State::Sent && press.vk == vk) return true;
    return false;
}

void WindowsInput::flush(Messages& out) {
    for (auto& press : pressed) {
        if (press.state == State::Sent) continue;
        if (!down(press.vk)) sendKey(out, press.vk, true);
        press.state = State::Sent;
    }
}

void WindowsInput::release(unsigned code, Messages& out) {
    if (!pressed.contains(code)) return;
    const auto press = pressed.take(code);
    if (press.state == State::Consumed || down(press.vk)) return;
    if (press.state == State::Deferred) {
        for (const auto& other : pressed)
            if (other.vk == press.vk) return;
        sendKey(out, press.vk, true);
    }
    sendKey(out, press.vk, false);
}

void WindowsInput::releaseEquivalents(Messages& out) {
    // AppKit may consume key-up after performKeyEquivalent.
    for (auto code : pressed.keys())
        if (pressed.value(code).equivalent) release(code, out);
}

void WindowsInput::consumeModifiers(CGEventFlags source, Messages& out) {
    for (auto it = pressed.begin(); it != pressed.end(); ++it) {
        if (!(modifierFlag(it.key()) & source)) continue;
        const bool sent = it->state == State::Sent;
        it->state = State::Consumed;
        if (sent && !down(it->vk)) sendKey(out, it->vk, false);
    }
}

void WindowsInput::chord(CGEventFlags source, int modifier, int key, Messages& out) {
    consumeModifiers(source, out);
    const bool held = down(modifier);
    if (!held) sendKey(out, modifier, true);
    sendKey(out, key, true);
    sendKey(out, key, false);
    if (!held) sendKey(out, modifier, false);
}

bool WindowsInput::shortcut(CGEventType type, CGEventRef event, const QVariantMap& options,
                            Messages& out) {
    const auto code = CGKeyCode(CGEventGetIntegerValueField(event, kCGKeyboardEventKeycode));
    const auto flags = CGEventGetFlags(event);
    if (type == kCGEventKeyDown || (type == kCGEventFlagsChanged && code != kVK_Function))
        fnPending = false;
    if (type == kCGEventFlagsChanged && code == kVK_Function)
        return keyboard({type, code, flags, false, double(CGEventGetTimestamp(event)) * 1e-9}, options, out);
    if (code != kVK_Space) return false;
    if (type == kCGEventKeyUp && spaceCaptured) {
        spaceCaptured = false;
        return true;
    }
    if (type != kCGEventKeyDown) return false;
    const bool repeat = CGEventGetIntegerValueField(event, kCGKeyboardEventAutorepeat);
    if (repeat) return spaceCaptured;
    if ((flags & shortcuts) != kCGEventFlagMaskControl ||
        !(desk::languageKey(options) & controlSpace)) return false;
    spaceCaptured = true;
    layoutShortcutTime = double(CGEventGetTimestamp(event)) * 1e-9;
    return keyboard({type, code, flags, repeat}, options, out);
}

bool WindowsInput::keyboard(Key event, const QVariantMap& options, Messages& out) {
    const auto code = event.code;
    const auto flags = event.flags & shortcuts;
    const bool bringWindow = options.value(desk::bringWindow.name).toBool();
    if (event.type == kCGEventFlagsChanged && code == kVK_Function) {
        if (!(desk::languageKey(options) & globe)) {
            fnPending = false;
            return false;
        }
        if (event.flags & kCGEventFlagMaskSecondaryFn) {
            fnPending = !flags && pressed.isEmpty();
            fnStart = event.time;
        } else {
            if (fnPending && !flags && event.time >= fnStart && event.time - fnStart <= 0.6)
                chord(0, win, ' ', out);
            fnPending = false;
        }
        return true;
    }
    fnPending = false;
    if (event.type == kCGEventFlagsChanged) {
        const auto flag = modifierFlag(code);
        if (!flag) return false;
        if (!(flags & flag)) {
            if (flag == kCGEventFlagMaskCommand) releaseEquivalents(out);
            for (auto held : pressed.keys())
                if (modifierFlag(held) == flag) release(held, out);
        } else if (pressed.contains(code)) {
            release(code, out);
        } else {
            // A tap can consume Ctrl+Space before AppKit delivers the preceding Control-down.
            const bool consumed = flag == kCGEventFlagMaskControl && flags == flag &&
                                  event.time > 0 && event.time <= layoutShortcutTime;
            pressed.insert(code, Press{virtualKey(code, options), consumed ? State::Consumed : State::Deferred});
            if (consumed) return true;
            if (bringWindow && (flags == windowModifiers || flags == kCGEventFlagMaskCommand)) return true;
            // Sending Win before knowing the next key opens Start on a remapped Cmd+C.
            const bool defer = (flag == kCGEventFlagMaskCommand && desk::macClipboard(options)) ||
                               (flag == kCGEventFlagMaskControl && (desk::languageKey(options) & controlSpace));
            if (!defer || flags != flag) flush(out);
        }
        return true;
    }
    if (event.type == kCGEventKeyUp) {
        release(code, out);
        return true;
    }
    if (event.repeat && !pressed.contains(code)) return true;
    const int vk = virtualKey(code, options);
    if (!vk) return true;
    if (bringWindow && flags == windowModifiers && vk == 0x0d && !down(vk)) {
        if (!event.repeat) {
            releaseEquivalents(out);
            consumeModifiers(windowModifiers, out);
            out.append(QJsonObject{{"op","windowHere"}});
        }
        return true;
    }
    if (flags == kCGEventFlagMaskCommand && (vk == 'C' || vk == 'X' || vk == 'V') &&
        desk::macClipboard(options) && !down(vk)) {
        if (!event.repeat) {
            releaseEquivalents(out);
            chord(kCGEventFlagMaskCommand, ctrl, vk, out);
        }
        return true;
    }
    if (flags == kCGEventFlagMaskControl && code == kVK_Space &&
        (desk::languageKey(options) & controlSpace) && !down(vk)) {
        if (!event.repeat) chord(kCGEventFlagMaskControl, win, vk, out);
        return true;
    }

    includeHeldModifiers(flags, options);
    flush(out);
    if (!down(vk) || event.repeat || pressed.contains(code)) sendKey(out, vk, true);
    pressed.insert(code, Press{vk, State::Sent, bool(flags & kCGEventFlagMaskCommand)});
    return true;
}

void WindowsInput::includeHeldModifiers(CGEventFlags flags, const QVariantMap& options) {
    // The modifier-down event can predate capture. Wait for a real input action
    // so crossing the edge and releasing Command alone never opens Start.
    auto missing = flags & shortcuts;
    for (auto held = pressed.cbegin(); held != pressed.cend() && missing; ++held)
        missing &= ~modifierFlag(held.key());
    for (unsigned code : {kVK_Shift, kVK_Control, kVK_Option, kVK_Command})
        if (missing & modifierFlag(code))
            pressed.insert(code, Press{virtualKey(code, options), State::Deferred});
}

void WindowsInput::pointer(Messages& out) {
    fnPending = false;
    flush(out);
}

void WindowsInput::scroll(QPointF delta, bool precise, double time, const QVariantMap& options,
                          Messages& out, Pan phase) {
    if (!std::isfinite(delta.x()) || !std::isfinite(delta.y()) || !std::isfinite(time)) return;
    if (!delta.isNull()) fnPending = false;
    const int direction = desk::reverseScroll(options) ? -1 : 1;
    const int step = precise && desk::scrollSteps(options) ? 120 : 1;
    const int mode = direction * (precise ? step : 2);
    const bool native = precise && phase!=Pan::None && step==1 && options.value("panEnabled").toBool();
    if (lastStep != mode || (native && phase==Pan::Began)) {
        residual = {};
        velocity = lastScroll = 0;
        lastStep = mode;
    }
    double scale = 120.;
    const double interval = time - lastScroll;
    const int ms = interval>0 && interval<=0.1 ? std::max(1,qRound(interval*1000)) : 8;
    if (precise) {
        if (lastScroll > 0 && interval > 0 && interval < 0.15) {
            const double speed = std::min(4000., std::hypot(delta.x(), delta.y()) / interval);
            velocity += (speed - velocity) * (1. - std::exp(-interval / 0.04));
        } else if (interval != 0) velocity = 0;
        lastScroll = time;
        const double gain = 1. + (desk::scrollAcceleration(options) / 100.) * velocity / (velocity + 600.);
        scale = 4. * (desk::scrollSpeed(options) / 100.) * gain;
    }
    const int x = wheelUnits(-direction * scale * delta.x(), residual.rx(), step);
    const int y = wheelUnits(direction * scale * delta.y(), residual.ry(), step);
    if (!x && !y && !native) return;
    if (!delta.isNull()) flush(out);
    QJsonObject message{{"op","wheel"},{"vertical",y},{"horizontal",x}};
    if (native) {
        const auto displacement = delta * (direction * scale/4.);
        message["pan"] = int(phase);
        message["dx"] = std::clamp(displacement.x(),-600.,600.);
        message["dy"] = std::clamp(displacement.y(),-600.,600.);
        message["ms"] = ms;
    }
    out.append(message);
}

void WindowsInput::magnify(double scale, Messages& out) {
    if (!std::isfinite(scale)) return;
    fnPending = false;
    const int wheel = wheelUnits(scale * 1200., zoomResidual, 1);
    if (!wheel) return;
    flush(out);
    const bool held = down(ctrl);
    if (!held) sendKey(out, ctrl, true);
    out.append(QJsonObject{{"op", "wheel"}, {"vertical", wheel}});
    if (!held) sendKey(out, ctrl, false);
}

void WindowsInput::reset() {
    *this = WindowsInput{};
}
}
