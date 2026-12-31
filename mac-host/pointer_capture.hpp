// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <ApplicationServices/ApplicationServices.h>
#include <QPointF>
#include <functional>
#include <utility>

namespace wd {
class PointerCapture final {
    CFMachPortRef port=nullptr;
    CFRunLoopSourceRef source=nullptr;
    static CGEventRef receive(CGEventTapProxy,CGEventType type,CGEventRef event,void* context){
        auto& self=*static_cast<PointerCapture*>(context);
        if(!self.port) return event;
        if(type==kCGEventTapDisabledByTimeout || type==kCGEventTapDisabledByUserInput){
            self.stop();
            if(self.cancel) self.cancel();
            return event;
        }
        if(!event) return event;
        if(type==kCGEventFlagsChanged || type==kCGEventKeyDown || type==kCGEventKeyUp)
            return self.shortcut && self.shortcut(type,event) ? nullptr : event;
        const auto dx=CGEventGetDoubleValueField(event,kCGMouseEventDeltaX);
        const auto dy=CGEventGetDoubleValueField(event,kCGMouseEventDeltaY);
        if(self.filter)
            return self.filter(QPointF::fromCGPoint(CGEventGetLocation(event)),{dx,dy}) ? nullptr : event;
        if(!self.move) return event;
        self.move({dx,dy},type!=kCGEventMouseMoved);
        return nullptr;
    }
public:
    std::function<bool(QPointF,QPointF)> filter;
    std::function<void(QPointF,bool)> move;
    std::function<bool(CGEventType,CGEventRef)> shortcut;
    std::function<void()> cancel;
    PointerCapture()=default;
    PointerCapture(const PointerCapture&)=delete;
    PointerCapture& operator=(const PointerCapture&)=delete;
    ~PointerCapture(){stop();}
    bool active() const {return port!=nullptr;}
    bool start(bool languageShortcuts=false){
        stop();
        if(!AXIsProcessTrusted()) return false;
        constexpr CGEventMask movement=CGEventMaskBit(kCGEventMouseMoved);
        constexpr CGEventMask capture=movement|
            CGEventMaskBit(kCGEventLeftMouseDragged)|CGEventMaskBit(kCGEventRightMouseDragged)|
            CGEventMaskBit(kCGEventOtherMouseDragged);
        constexpr CGEventMask keys=CGEventMaskBit(kCGEventKeyDown)|CGEventMaskBit(kCGEventKeyUp)|
                                   CGEventMaskBit(kCGEventFlagsChanged);
        const auto install=[this](CGEventMask events){
            return CGEventTapCreate(kCGSessionEventTap,kCGHeadInsertEventTap,kCGEventTapOptionDefault,
                                    events,&receive,this);
        };
        if(!filter && languageShortcuts && shortcut) port=install(capture|keys);
        if(!port) port=install(filter ? movement : capture);
        if(!port) return false;
        source=CFMachPortCreateRunLoopSource(kCFAllocatorDefault,port,0);
        if(!source){stop();return false;}
        CFRunLoopAddSource(CFRunLoopGetMain(),source,kCFRunLoopCommonModes);
        if(!CGEventTapIsEnabled(port)){stop();return false;}
        return true;
    }
    void stop(){
        if(port) CGEventTapEnable(port,false);
        if(source){
            CFRunLoopRemoveSource(CFRunLoopGetMain(),source,kCFRunLoopCommonModes);
            CFRunLoopSourceInvalidate(source);
            CFRelease(std::exchange(source,nullptr));
        }
        if(port){
            CFMachPortInvalidate(port);
            CFRelease(std::exchange(port,nullptr));
        }
    }
};
}
