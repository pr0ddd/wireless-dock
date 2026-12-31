// SPDX-License-Identifier: GPL-3.0-only
#include <wd/pointer_observer.hpp>
#include <QObject>
#import <AppKit/AppKit.h>

namespace wd::input {
struct PointerObserver::Impl : QObject {
    id local=nil, global=nil;
    Handler changed;
    Sample latest;
    bool queued=false;

    explicit Impl(Handler callback):changed(std::move(callback)){
        constexpr auto mask=NSEventMaskMouseMoved | NSEventMaskLeftMouseDragged |
                            NSEventMaskRightMouseDragged | NSEventMaskOtherMouseDragged |
                            NSEventMaskLeftMouseUp;
        // Local and global monitors are disjoint. No key events or button
        // presses. A release lets the drag shelf close without further motion.
        local=[NSEvent addLocalMonitorForEventsMatchingMask:mask handler:^NSEvent*(NSEvent* event){
            notifyMovement(event);
            return event;
        }];
        global=[NSEvent addGlobalMonitorForEventsMatchingMask:mask handler:^(NSEvent* event){
            notifyMovement(event);
        }];
    }
    ~Impl() override {
        if(local) [NSEvent removeMonitor:local];
        if(global) [NSEvent removeMonitor:global];
    }
    void notifyMovement(NSEvent* event){
        latest=event.type==NSEventTypeMouseMoved ? Sample{{event.deltaX,event.deltaY},true} : Sample{};
        // Avoid reentering AppKit while it dispatches the event. Destroying
        // this observer also cancels an outstanding notification.
        if(queued) return;
        queued=true;
        QMetaObject::invokeMethod(this,[this]{
            queued=false;
            auto callback=changed;
            callback(latest);
        },Qt::QueuedConnection);
    }
};
PointerObserver::PointerObserver()=default;
PointerObserver::~PointerObserver()=default;
void PointerObserver::start(Handler changed){
    d=std::make_unique<Impl>(std::move(changed));
}
void PointerObserver::stop(){d.reset();}
}
