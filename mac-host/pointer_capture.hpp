// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <ApplicationServices/ApplicationServices.h>
#include <QPointF>
#include <functional>
#include <utility>

namespace wd {
// Main run loop only. Install for the duration of a Windows handoff. The
// nonactivating panel still owns clicks, scroll and ordinary key events.
class PointerCapture final {
    CFMachPortRef port=nullptr;
    CFRunLoopSourceRef source=nullptr;
    CGPoint anchor{};
    static CGEventRef receive(CGEventTapProxy,CGEventType type,CGEventRef event,void* context){
        auto& self=*static_cast<PointerCapture*>(context);
        if(!self.port) return event;
        if(type==kCGEventTapDisabledByTimeout || type==kCGEventTapDisabledByUserInput){
            self.stop();
            if(self.cancel) self.cancel();
            return event;
        }
        if(!event || !self.move) return event;
        const auto dx=CGEventGetDoubleValueField(event,kCGMouseEventDeltaX);
        const auto dy=CGEventGetDoubleValueField(event,kCGMouseEventDeltaY);
        self.move({dx,dy},type!=kCGEventMouseMoved,CGEventGetTimestamp(event)*1e-9);
        if(!self.port) return nullptr;
        // Deliver to the same transparent surface, with a stationary
        // location. No warp, synthetic move, or absolute position polling.
        CGEventSetLocation(event,self.anchor);
        return event;
    }
public:
    std::function<void(QPointF,bool,double)> move;
    std::function<void()> cancel;
    PointerCapture()=default;
    PointerCapture(const PointerCapture&)=delete;
    PointerCapture& operator=(const PointerCapture&)=delete;
    ~PointerCapture(){stop();}
    bool active() const {return port!=nullptr;}
    bool start(QPoint point){
        stop();
        if(!AXIsProcessTrusted()) return false;
        anchor=CGPointMake(point.x(),point.y());
        constexpr CGEventMask mask=CGEventMaskBit(kCGEventMouseMoved)|
            CGEventMaskBit(kCGEventLeftMouseDragged)|CGEventMaskBit(kCGEventRightMouseDragged)|
            CGEventMaskBit(kCGEventOtherMouseDragged);
        port=CGEventTapCreate(kCGSessionEventTap,kCGHeadInsertEventTap,kCGEventTapOptionDefault,
                              mask,&receive,this);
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
