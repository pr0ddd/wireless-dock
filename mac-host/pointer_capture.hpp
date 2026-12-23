// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <ApplicationServices/ApplicationServices.h>
#include <QPointF>
#include <functional>
#include <utility>
#include <unistd.h>

namespace wd {
// Main run loop only. Install for the duration of a Windows handoff. The
// input panel still owns clicks, scroll and ordinary key events.
class PointerCapture final {
    CFMachPortRef port=nullptr;
    CFRunLoopSourceRef source=nullptr;
    static constexpr int64_t localMoveTag=0x57444C4F43414C;
    static CGEventRef receive(CGEventTapProxy,CGEventType type,CGEventRef event,void* context){
        auto& self=*static_cast<PointerCapture*>(context);
        if(!self.port) return event;
        if(type==kCGEventTapDisabledByTimeout || type==kCGEventTapDisabledByUserInput){
            self.stop();
            if(self.cancel) self.cancel();
            return event;
        }
        if(!event || !self.move || localMove(event)) return event;
        const auto dx=CGEventGetDoubleValueField(event,kCGMouseEventDeltaX);
        const auto dy=CGEventGetDoubleValueField(event,kCGMouseEventDeltaY);
        self.move({dx,dy},type!=kCGEventMouseMoved,CGEventGetTimestamp(event)*1e-9);
        // Consume the motion. Forwarding a modified event would still
        // deliver a hover to the Dock, even with its location rewritten.
        return nullptr;
    }
public:
    std::function<void(QPointF,bool,double)> move;
    std::function<void()> cancel;
    PointerCapture()=default;
    PointerCapture(const PointerCapture&)=delete;
    PointerCapture& operator=(const PointerCapture&)=delete;
    ~PointerCapture(){stop();}
    bool active() const {return port!=nullptr;}
    static bool localMove(CGEventRef event){
        return event && CGEventGetType(event)==kCGEventMouseMoved &&
               CGEventGetIntegerValueField(event,kCGEventSourceUserData)==localMoveTag &&
               CGEventGetIntegerValueField(event,kCGEventSourceUnixProcessID)==getpid();
    }
    // A warp alone leaves Dock hover active. Notify WindowServer once,
    // over the panel that owns the pointer. No click or remote motion.
    static CGEventRef newLocalMove(QPoint point){
        auto source=CGEventSourceCreate(kCGEventSourceStatePrivate);
        if(!source) return nullptr;
        CGEventSourceSetLocalEventsSuppressionInterval(source,0);
        auto event=CGEventCreateMouseEvent(source,kCGEventMouseMoved,
                                          CGPointMake(point.x(),point.y()),kCGMouseButtonLeft);
        CFRelease(source);
        if(event){
            CGEventSetIntegerValueField(event,kCGEventSourceUserData,localMoveTag);
            CGEventSetDoubleValueField(event,kCGMouseEventDeltaX,0);
            CGEventSetDoubleValueField(event,kCGMouseEventDeltaY,0);
        }
        return event;
    }
    bool endHover(QPoint point) const {
        if(!active()) return false;
        auto event=newLocalMove(point);
        if(!event) return false;
        CGEventPost(kCGSessionEventTap,event);
        CFRelease(event);
        return true;
    }
    bool start(){
        stop();
        if(!AXIsProcessTrusted()) return false;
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
