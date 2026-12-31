// SPDX-License-Identifier: GPL-3.0-only
#include "windows_input.hpp"
#include "../shared/input/desk_controls.hpp"
#import <Carbon/Carbon.h>
#include <cstdio>
#include <cstdlib>
#include <limits>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "windows_input:%d: %s\n", __LINE__, #condition); std::exit(1); \
} } while (false)

namespace {
using namespace wd;
constexpr int ctrl = 0x11, win = 0x5b;
constexpr auto command = kCGEventFlagMaskCommand;
constexpr auto control = kCGEventFlagMaskControl;
constexpr auto fn = kCGEventFlagMaskSecondaryFn;
constexpr auto flags = kCGEventFlagsChanged;
constexpr auto press = kCGEventKeyDown;
constexpr auto release = kCGEventKeyUp;

struct Input {
    WindowsInput input;
    WindowsInput::Messages out;
    QVariantMap options;

    void key(CGEventType type, unsigned code, CGEventFlags mods = 0, bool repeat = false, double time = 0) {
        CHECK(input.keyboard({type, code, mods, repeat, time}, options, out));
    }
    void keys(std::initializer_list<int> sequence) {
        CHECK(out.size() == qsizetype(sequence.size()));
        for (auto expected : sequence) {
            const auto m = out.takeFirst();
            CHECK(m["op"] == "key");
            CHECK(m["vk"] == std::abs(expected));
            CHECK(m["down"] == (expected > 0));
        }
    }
    QPoint scroll(double dx, double dy, int samples, double interval = 0.01, bool precise = true) {
        QPoint total;
        for (int i = 0; i < samples; ++i) {
            input.scroll({dx/samples, dy/samples}, precise, 1 + interval*i, options, out);
            CHECK(out.size() <= 1);
            if (out.isEmpty()) continue;
            const auto m = out.takeFirst();
            CHECK(m["op"] == "wheel");
            const QPoint amount(m["horizontal"].toInt(), m["vertical"].toInt());
            CHECK(!amount.isNull());
            total += amount;
        }
        return total;
    }
};

void heldOnEntry() {
    Input f;
    f.key(press,kVK_ANSI_A,kCGEventFlagMaskShift);
    f.key(release,kVK_ANSI_A,kCGEventFlagMaskShift);
    f.key(flags,kVK_RightShift);
    f.keys({16,'A',-'A',-16});
    f.input.includeHeldModifiers(kCGEventFlagMaskAlternate,f.options);
    f.input.pointer(f.out);
    f.key(flags,kVK_RightOption);
    f.keys({18,-18});
    f.key(press,kVK_ANSI_C,command);
    f.key(release,kVK_ANSI_C,command);
    f.key(flags,kVK_Command);
    f.keys({ctrl,'C',-'C',-ctrl});
}

void clipboard() {
    Input f;
    for (auto code : {kVK_Command, kVK_RightCommand}) {
        f.key(flags, code, command);
        f.keys({});
        for (auto key : {kVK_ANSI_C, kVK_ANSI_V, kVK_ANSI_X}) {
            const int vk = key == kVK_ANSI_C ? 'C' : key == kVK_ANSI_X ? 'X' : 'V';
            f.key(press, key, command);
            f.key(press, key, command, true);
            f.key(release, key, command);
            f.keys({ctrl, vk, -vk, -ctrl});
        }
        f.key(flags, code);
        f.keys({});
    }
    f.key(flags, kVK_Command, command);
    f.key(press, kVK_ANSI_C, command);
    f.key(press, kVK_LeftArrow, command);
    f.key(flags, kVK_Command);
    f.keys({ctrl,'C',-'C',-ctrl,win,37,-37,-win});
    f.key(flags, kVK_Command, command);
    f.input.pointer(f.out);
    f.key(flags, kVK_Command);
    f.keys({win,-win});
    f.key(flags, kVK_Command, command);
    f.key(flags, kVK_Command);
    f.keys({win,-win});
    f.key(flags, kVK_Command, command);
    f.key(flags, kVK_RightCommand, command);
    f.key(flags, kVK_Command, command);
    f.keys({});
    f.key(flags, kVK_RightCommand);
    f.keys({win,-win});
    f.key(flags, kVK_Command, command);
    f.key(press, kVK_ANSI_V, command);
    f.key(flags, kVK_Command);
    f.key(press, kVK_ANSI_V, 0, true);
    f.key(release, kVK_ANSI_V);
    f.keys({ctrl,'V',-'V',-ctrl});

    f.options["macClipboard"] = 0;
    f.key(flags, kVK_Command, command);
    f.key(press, kVK_ANSI_V, command);
    f.options["cmd"] = 0;
    f.key(flags, kVK_Command);
    f.key(release, kVK_ANSI_V);
    f.keys({win,'V',-'V',-win});
    f.key(flags, kVK_Command, command);
    f.key(flags, kVK_RightCommand, command);
    f.key(flags, kVK_Command, command);
    f.key(press, kVK_ANSI_C, command);
    f.key(release, kVK_ANSI_C, command);
    f.key(flags, kVK_RightCommand);
    f.keys({ctrl,'C',-'C',-ctrl});
    f.key(flags, kVK_Control, control);
    f.key(press, kVK_ANSI_V, control);
    f.key(release, kVK_ANSI_V, control);
    f.key(flags, kVK_Control);
    f.keys({ctrl,'V',-'V',-ctrl});
}

void languages() {
    Input f;
    f.key(flags, kVK_Control, control);
    f.key(press, kVK_Space, control);
    f.key(press, kVK_Space, control, true);
    f.key(release, kVK_Space, control);
    f.key(flags, kVK_Control);
    f.keys({win,32,-32,-win});
    f.key(flags, kVK_Function, fn, false, 1);
    f.key(flags, kVK_Function, 0, false, 1.2);
    f.keys({win,32,-32,-win});
    f.key(flags, kVK_Function, fn, false, 2);
    f.key(flags, kVK_Function, 0, false, 3);
    f.keys({});
    f.key(flags, kVK_Function, fn);
    f.key(press, kVK_F3, fn);
    f.key(release, kVK_F3, fn);
    f.key(flags, kVK_Function);
    f.keys({0x72,-0x72});
    f.key(flags, kVK_Function, fn);
    f.input.pointer(f.out);
    f.key(flags, kVK_Function);
    f.keys({});
    f.key(press, kVK_Space);
    f.key(flags, kVK_Function, fn);
    f.key(flags, kVK_Function);
    f.key(release, kVK_Space);
    f.keys({32,-32});

    f.options["languageKey"] = 0;
    CHECK(!f.input.keyboard({flags, kVK_Function, fn}, f.options, f.out));
    f.key(flags, kVK_Control, control);
    f.key(press, kVK_Space, control);
    f.key(release, kVK_Space, control);
    f.key(flags, kVK_Control);
    f.keys({ctrl,32,-32,-ctrl});

    f.options["languageKey"] = 1;
    auto event = CGEventCreateKeyboardEvent(nullptr, kVK_Space, true);
    CHECK(event);
    CGEventSetFlags(event, control);
    f.key(flags, kVK_Control, control);
    CHECK(f.input.shortcut(press, event, f.options, f.out));
    CGEventSetIntegerValueField(event, kCGKeyboardEventAutorepeat, 1);
    CHECK(f.input.shortcut(press, event, f.options, f.out));
    CGEventSetFlags(event, 0);
    CHECK(f.input.shortcut(release, event, f.options, f.out));
    f.key(flags, kVK_Control);
    f.keys({win,32,-32,-win});
    CGEventSetFlags(event, command);
    CHECK(!f.input.shortcut(press, event, f.options, f.out));
    // Holding Space before Control must not turn its repeat into a captured shortcut.
    f.key(press, kVK_Space);
    f.key(flags, kVK_Control, control);
    CGEventSetFlags(event, control);
    CGEventSetIntegerValueField(event, kCGKeyboardEventAutorepeat, 1);
    CHECK(!f.input.shortcut(press, event, f.options, f.out));
    f.key(press, kVK_Space, control, true);
    CGEventSetIntegerValueField(event, kCGKeyboardEventAutorepeat, 0);
    CHECK(!f.input.shortcut(release, event, f.options, f.out));
    f.key(release, kVK_Space, control);
    f.key(flags, kVK_Control);
    f.keys({32,ctrl,32,-32,-ctrl});

    f.options["ctrl"] = 2;
    CGEventSetTimestamp(event, 2500000000);
    CGEventSetFlags(event, control);
    CGEventSetIntegerValueField(event, kCGKeyboardEventAutorepeat, 0);
    CHECK(f.input.shortcut(press, event, f.options, f.out));
    CHECK(f.input.shortcut(release, event, f.options, f.out));
    f.key(flags, kVK_Control, control, false, 2.4);
    f.key(flags, kVK_Control, 0, false, 2.6);
    f.keys({win,32,-32,-win});
    f.key(flags, kVK_Control, control, false, 3.0);
    f.key(flags, kVK_Control, 0, false, 3.2);
    f.keys({win,-win});
    CFRelease(event);
}

void windowPlacement() {
    constexpr auto shift = kCGEventFlagMaskShift;
    for (bool shiftFirst : {true,false}) for (auto key : {unsigned(kVK_Return),unsigned(kVK_ANSI_KeypadEnter)}) {
        Input f;
        f.options = {{"bringWindow",1},{"macClipboard",0},{"cmd",0}};
        f.key(flags,shiftFirst?kVK_Shift:kVK_Command,shiftFirst?shift:command);
        f.key(flags,shiftFirst?kVK_Command:kVK_Shift,command|shift);
        f.key(press,key,command|shift);
        f.key(press,key,command|shift,true);
        f.key(release,key,command|shift);
        f.key(flags,kVK_Shift,command);
        f.key(flags,kVK_Command);
        CHECK(!f.out.isEmpty() && f.out.takeLast()["op"]=="windowHere");
        if (shiftFirst) f.keys({16,-16});
        else f.keys({});
    }
    Input f;
    f.options["bringWindow"]=1;
    f.key(flags,kVK_Shift,shift);
    f.key(flags,kVK_Command,command|shift);
    for(int i=0;i<2;++i){
        f.key(press,kVK_RightArrow,command|shift);
        f.key(release,kVK_RightArrow,command|shift);
    }
    f.key(flags,kVK_Command,shift);
    f.key(flags,kVK_Shift);
    f.keys({16,win,39,-39,39,-39,-win,-16});
    f.options["bringWindow"]=0;
    f.key(flags,kVK_Shift,shift);
    f.key(flags,kVK_Command,command|shift);
    f.key(press,kVK_Return,command|shift);
    f.key(release,kVK_Return,command|shift);
    f.key(flags,kVK_Command,shift);
    f.key(flags,kVK_Shift);
    f.keys({16,win,13,-13,-win,-16});
}

void gestures() {
    Input f;
    using Pan = WindowsInput::Pan;
    f.options = {{"panEnabled",true},{"scrollAcceleration",0}};
    f.input.scroll({0,.01},true,1,f.options,f.out,Pan::Began);
    CHECK(f.out.size()==1 && f.out.first()["pan"]==int(Pan::Began));
    CHECK(f.out.first()["dy"]==.01 && f.out.first()["vertical"]==0);
    f.input.scroll({.5,-1.25},true,1.016,f.options,f.out,Pan::Changed);
    CHECK(f.out.size()==2 && f.out.last()["ms"]==16);
    CHECK(f.out.last()["dx"]==.5 && f.out.last()["dy"]==-1.25);
    CHECK(f.out.last()["horizontal"]==-2 && f.out.last()["vertical"]==-5);
    f.input.scroll({},true,1.032,f.options,f.out,Pan::Ended);
    CHECK(f.out.size()==3 && f.out.last()["pan"]==int(Pan::Ended));
    f.input.scroll({0,1},true,1.04,f.options,f.out,Pan::Momentum);
    CHECK(f.out.size()==4 && f.out.last()["pan"]==int(Pan::Momentum));
    f.options["scroll"]=1;
    f.options["scrollSpeed"]=150;
    f.input.scroll({1,-2},true,2,f.options,f.out,Pan::Began);
    CHECK(f.out.last()["dx"]==-1.5 && f.out.last()["dy"]==3);
    f.input.scroll({},true,2.1,f.options,f.out,Pan::Cancelled);
    CHECK(f.out.last()["pan"]==int(Pan::Cancelled));
    f.options["scrollSteps"]=1;
    f.input.scroll({0,20},true,2.2,f.options,f.out,Pan::Changed);
    CHECK(!f.out.last().contains("pan") && f.out.last()["vertical"]==-120);
    f.options["scrollSteps"]=0;
    f.input.scroll({0,1},false,2.3,f.options,f.out);
    CHECK(!f.out.last().contains("pan") && f.out.last()["vertical"]==-120);
}

void scrolling() {
    Input f;
    f.options["scrollAcceleration"] = 0;
    for (int n : {1, 5, 40, 100, 800}) {
        f.input.reset();
        CHECK(f.scroll(5, -10, n) == QPoint(-20,-40));
    }
    f.options["scrollSpeed"] = 200;
    f.options["scroll"] = 1;
    CHECK(f.scroll(5, -10, 100) == QPoint(40,80));
    CHECK(f.scroll(1, 1, 1, 0.01, false) == QPoint(120,-120));
    f.options["scrollSteps"] = 1;
    CHECK(f.scroll(14, 0, 10).isNull());
    CHECK(f.scroll(0, 16, 20) == QPoint(0,-120));
    CHECK(f.scroll(2, 0, 5) == QPoint(120,0));
    f.input.reset();
    CHECK(f.scroll(1, 0, 20).isNull());
    f.input.reset();
    CHECK(f.scroll(14.5, 0, 1).isNull());
    f.input.reset();
    CHECK(f.scroll(15, 0, 1000) == QPoint(120,0));

    f.options = {{"scrollAcceleration", 100}};
    f.input.reset();
    const auto slow = f.scroll(0, 120, 60, 0.1);
    f.input.reset();
    const auto fast = f.scroll(0, 120, 60, 0.002);
    CHECK(fast.y() > slow.y());
    CHECK(fast.y() < 960 && slow.y() >= 480);
    CHECK(f.scroll(std::numeric_limits<double>::quiet_NaN(), 4, 1).isNull());
    CHECK(f.scroll(10000, 0, 1) == QPoint(-2400,0));
    CHECK(f.scroll(0, 0, 1).isNull());
}

void controls() {
    using namespace wd::desk;
    for (const auto& setting : wd::desk::controls) {
        CHECK(setting.read({}) == setting.initial);
        CHECK(!setting.accepts(setting.minimum - 1));
        CHECK(!setting.accepts(setting.maximum + 1));
        CHECK(setting.accepts(setting.minimum));
        CHECK(setting.accepts(setting.maximum));
    }
    CHECK(scrollSpeed.read(-1) == 100);
    CHECK(scrollSpeed.read(250) == 250);
    CHECK(languageKey.read(2) == 2);
    CHECK(scrollAcceleration.read(0) == 0);
}
}

int main() {
    @autoreleasepool {
        controls();
        heldOnEntry();
        clipboard();
        languages();
        windowPlacement();
        gestures();
        scrolling();
    }
}
