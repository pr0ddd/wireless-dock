// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "pan_motion.hpp"
#include <windows.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace wd::desk {
class PrecisionPad final {
    // The Windows 11 runtime includes these interfaces before SDK 26100 declares them.
    struct Definition {
        POINTER_INPUT_TYPE type;
        ULONG count;
        POINTER_FEEDBACK_MODE feedback;
        HMONITOR display;
        ULONG width, height, options;
    };
    using Device = HSYNTHETICPOINTERDEVICE;
    using Create = Device (WINAPI*)(const Definition*);
    using Inject = BOOL (WINAPI*)(Device,const POINTER_TYPE_INFO*,UINT32);
    using Destroy = void (WINAPI*)(Device);
    using Action = BOOL (WINAPI*)(Device,UINT32);
    static constexpr ULONG width = 30000, height = 30000;
    static constexpr UINT32 gestureOnly = 2, physicalSize = 1, stopInertia = 9;
    static constexpr LONG spread = 1000;
    HMODULE user = GetModuleHandleW(L"user32.dll");
    Create create = reinterpret_cast<Create>(GetProcAddress(user,"CreateSyntheticPointerDevice2"));
    Inject inject = reinterpret_cast<Inject>(GetProcAddress(user,"InjectSyntheticPointerInput"));
    Destroy destroy = reinterpret_cast<Destroy>(GetProcAddress(user,"DestroySyntheticPointerDevice"));
    Action action = reinterpret_cast<Action>(GetProcAddress(user,"InjectTouchpadAction"));
    Device pad = nullptr;
    bool contacts = false, native = false, unavailable = false;
    double x = 0, y = 0;
    DWORD stamp = 0;
    int direction = 1;

    void reset() {
        if (pad) destroy(std::exchange(pad,nullptr));
        contacts = native = false;
    }
    bool frame(bool touch, DWORD ms) {
        std::array<POINTER_TYPE_INFO,2> points{};
        stamp += ms;
        for (UINT32 i=0;i<points.size();++i) {
            points[i].type = PT_TOUCHPAD;
            auto& p = points[i].touchInfo.pointerInfo;
            p.pointerId = i;
            p.pointerFlags = POINTER_FLAG_CONFIDENCE;
            if (touch) p.pointerFlags |= POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT;
            p.ptHimetricLocation = {LONG(std::lround(x))+(i ? spread : -spread),LONG(std::lround(y))};
            p.dwTime = stamp;
        }
        if (!inject(pad,points.data(),UINT32(points.size()))) {
            reset();
            unavailable = true;
            return false;
        }
        contacts = touch;
        return true;
    }
    bool begin(PanMotion motion) {
        if (!available()) return false;
        const auto first = motion.origin();
        x = width/2. + first.x;
        y = height/2. + first.y;
        if (!frame(true,1)) return false;
        x = width/2.;
        y = height/2.;
        native = frame(true,DWORD(first.ms));
        return native;
    }
public:
    PrecisionPad() = default;
    PrecisionPad(const PrecisionPad&) = delete;
    PrecisionPad& operator=(const PrecisionPad&) = delete;
    ~PrecisionPad() { reset(); }
    bool available() {
        if (pad) return true;
        if (unavailable || !create || !inject || !destroy) return false;
        const Definition options{PT_TOUCHPAD,2,POINTER_FEEDBACK_NONE,nullptr,width,height,physicalSize|gestureOnly};
        pad = create(&options);
        if (!pad) return false;
        // The second flag word in TOUCHPAD_PARAMETERS_V1 holds pan and scroll direction.
        struct ParametersV1 {
            UINT version, maxContacts, legacy, status, settings, sensitivity, speed, feedback, force, zoneW, zoneH;
        } settings{1};
        if (SystemParametersInfoW(0x00AE,sizeof(settings),&settings,0)) {
            direction = (settings.settings & (1u<<9)) ? -1 : 1;
            if (!(settings.settings & (1u<<7))) {
                reset();
                return false;
            }
        }
        return true;
    }
    bool active() const { return contacts; }
    void close() {
        reset();
        stamp = 0;
        unavailable = false;
    }
    void stop(bool cancel) {
        // AppKit supplies the kinetic tail. End with stationary contacts so
        // Windows neither adds another fling nor boosts the following swipe.
        if (contacts && frame(true,100) && frame(true,80)) frame(false,1);
        if (cancel && native && pad && action) action(pad,stopInertia);
        if (cancel) native = false;
    }
    bool pan(double dx,double dy,int elapsed) {
        const auto motion = PanMotion::convert(dx*direction,dy*direction,elapsed);
        if (!motion.ms) return false;
        if (contacts && (x+motion.x < spread+1 || x+motion.x > width-spread-1 ||
                         y+motion.y < 1 || y+motion.y > height-1)) {
            stop(true);
        }
        if (!contacts && !begin(motion)) return false;
        x += motion.x;
        y += motion.y;
        return frame(true,DWORD(motion.ms));
    }
};
}
