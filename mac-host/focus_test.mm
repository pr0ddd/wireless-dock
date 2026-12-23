// SPDX-License-Identifier: GPL-3.0-only
#import <AppKit/AppKit.h>
#include "focus_panel.hpp"
#include "pointer_capture.hpp"
#include <QGuiApplication>
#include <QCursor>
#include <QTimer>
#include <QScreen>
#include <cstdio>

int main(int argc,char** argv){
    @autoreleasepool {
        // Explicit interactive smoke test. Never part of unattended ctest.
        // No network connection, clipboard, keyboard logging or settings.
        if(argc==2 && QString::fromUtf8(argv[1])=="--handoff"){
            QGuiApplication app(argc,argv);
            [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
            app.setQuitOnLastWindowClosed(false);
            wd::FocusPanel panel;
            const auto start=QCursor::pos();
            auto* screen=app.screenAt(start);
            if(!screen) return 4;
            panel.input=[](auto){};
            panel.leave=[&]{panel.hide(start);app.exit(5);};
            QTimer::singleShot(100,&app,[&]{
                std::fprintf(stderr,"before active=%d\n",NSApp.isActive);
                if(!panel.show(screen->geometry(),"Test")){
                    std::fprintf(stderr,"Panel failed to start\n");
                    return app.exit(6);
                }
                QTimer::singleShot(250,&app,[&]{
                    const bool focused=panel.key() && panel.activating() && panel.hidden() &&
                                       panel.relative() && NSApp.isActive;
                    const bool stationary=QCursor::pos()==start;
                    std::fprintf(stderr,"focused=%d stationary=%d foreground=%d\n",focused,stationary,NSApp.isActive);
                    panel.hide(start);
                    const bool released=!panel.hidden() && !panel.relative() && !panel.key() &&
                                        !panel.exclusive() && !panel.activating();
                    std::fprintf(stderr,"released=%d\n",released);
                    app.exit(focused && stationary && released ? 0 : 7);
                });
            });
            return app.exec();
        }
        [NSApplication sharedApplication];
        auto local=wd::PointerCapture::newLocalMove({123,456});
        if(!local || !wd::PointerCapture::localMove(local) ||
           !CGPointEqualToPoint(CGEventGetLocation(local),CGPointMake(123,456)) ||
           CGEventGetDoubleValueField(local,kCGMouseEventDeltaX)!=0 ||
           CGEventGetDoubleValueField(local,kCGMouseEventDeltaY)!=0) return 8;
        CFRelease(local);
        auto ordinary=CGEventCreateMouseEvent(nullptr,kCGEventMouseMoved,CGPointMake(123,456),kCGMouseButtonLeft);
        if(!ordinary || wd::PointerCapture::localMove(ordinary)) return 9;
        CFRelease(ordinary);
        // Inspect the production panel without taking mouse or keyboard focus.
        wd::FocusPanel panel;
        if(panel.activating() || panel.hidden() || panel.relative() || panel.key()){
            std::fprintf(stderr,"Unexpected initial focus panel state\n");
            return 1;
        }
        if(panel.exclusive()) return 3;
        panel.hide();
        if(panel.hidden() || panel.relative() || panel.key()) return 2;
    }
    return 0;
}
