// SPDX-License-Identifier: GPL-3.0-only
#import <AppKit/AppKit.h>
#include "focus_panel.hpp"
#include "relative_pointer.hpp"
#include "../shared/pointer_layout.hpp"
#include <QGuiApplication>
#include <QCursor>
#include <QTimer>
#include <QScreen>
#include <QWindow>
#include <cstdio>

namespace {
struct TestPointer {
    static inline QByteArray calls;
    static inline bool allowHide=true, allowDetach=true;
    static inline QPoint landing;
    bool hide(){ calls+='H';return allowHide; }
    void show(){ calls+='S'; }
    bool associate(bool on){ calls+=on?'A':'D';return on || allowDetach; }
    void land(QPoint p){ calls+='L';landing=p; }
};

int ownership(){
    using D=TestPointer;
    auto& history=D::calls;
    const wd::PointerFocus ready{true,true,true};
    const QPointF edge(0.125,820.25);
    for(int bits=0;bits<7;++bits){
        wd::RelativePointer<D> p;
        if(p.acquire({bool(bits&1),bool(bits&2),bool(bits&4)},edge) || p.active() || !history.isEmpty()) return 20;
    }
    {
        wd::RelativePointer<D> p;
        D::allowHide=false;
        if(p.acquire(ready,edge) || p.active() || history!="H") return 21;
        history.clear();D::allowHide=true;D::allowDetach=false;
        if(p.acquire(ready,edge) || p.active() || history!="HDS") return 22;
        history.clear();D::allowDetach=true;
        if(!p.acquire(ready,edge) || !p.acquire(ready,edge) || history!="HD") return 23;
        for(int i=0;i<1000;++i) p.observe(edge);
        if(p.drift()!=0 || history!="HD") return 24;
        p.observe(edge+QPointF(3,4));
        p.observe(edge);
        if(p.drift()!=5 || history!="HD") return 25;
        p.release(QPoint(-200,-500));
        p.release();
        if(p.active() || history!="HDLAS" || D::landing!=QPoint(-200,-500)) return 26;
        history.clear();
        if(!p.acquire(ready,edge) || p.drift()!=0) return 27;
    }
    return history=="HDAS" ? 0 : 28;
}
}

int main(int argc,char** argv){
    if(const auto error=ownership()) return error;
    if(argc==2 && QString::fromUtf8(argv[1])=="--ownership") return 0;
    @autoreleasepool {
        // Explicit interactive smoke test. Never part of unattended ctest.
        // No network connection, clipboard, keyboard logging or settings.
        const QString test=argc==2 ? QString::fromUtf8(argv[1]) : QString();
        const bool closed=test=="--handoff-closed";
        const bool withEditor=closed || test=="--handoff-editor";
        if(test=="--handoff" || test=="--handoff-repeat" || withEditor){
            QGuiApplication app(argc,argv);
            [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
            app.setQuitOnLastWindowClosed(false);
            wd::FocusPanel panel;
            auto* initial=NSWorkspace.sharedWorkspace.frontmostApplication;
            int remaining=test=="--handoff" ? 1 : 4;
            QWindow settings;
            int promotions=0;
            int* count=&promotions;
            id key=nil,main=nil;
            NSWindow* editor=nil;
            if(withEditor){
                settings.setTitle("Dock Lab");
                settings.resize(140,32);
                for(auto* screen:app.screens()) if(screen!=app.screenAt(QCursor::pos())){
                    settings.setPosition(screen->availableGeometry().center());
                    break;
                }
                editor=((__bridge NSView*)reinterpret_cast<void*>(settings.winId())).window;
                editor.animationBehavior=NSWindowAnimationBehaviorNone;
                auto* center=NSNotificationCenter.defaultCenter;
                key=[center addObserverForName:NSWindowDidBecomeKeyNotification object:editor queue:nil
                                    usingBlock:^(NSNotification*){++*count;}];
                main=[center addObserverForName:NSWindowDidBecomeMainNotification object:editor queue:nil
                                     usingBlock:^(NSNotification*){++*count;}];
            }
            auto checkEditor=[&]{
                if(!editor) return true;
                std::fprintf(stderr,"editorVisible=%d promotions=%d\n",editor.isVisible,promotions);
                return bool(editor.isVisible)==!closed && !editor.isKeyWindow && !editor.isMainWindow &&
                       !settings.flags().testFlag(Qt::WindowDoesNotAcceptFocus) && promotions==0;
            };
            int samples=0;
            std::function<void()> resume;
            panel.motion=[&](QPointF,bool){++samples;};
            panel.input=[](auto){};
            panel.ready=[&]{QMetaObject::invokeMethod(&app,[&]{panel.acquire();},Qt::QueuedConnection);};
            panel.leave=[&]{panel.hide();app.exit(5);};
            panel.released=[&]{
                if(!resume) return app.exit(10);
                QMetaObject::invokeMethod(&app,std::exchange(resume,{}),Qt::QueuedConnection);
            };
            std::function<void()> launch=[&]{
                const auto screen=app.screenAt(QCursor::pos());
                if(!screen) return app.exit(4);
                const auto geometry=screen->geometry();
                samples=0;
                std::fprintf(stderr,"before active=%d\n",NSApp.isActive);
                const auto previous=NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier;
                panel.show(geometry,editor ? &settings : nullptr);
                panel.acquire();
                QTimer::singleShot(250,&app,[&,previous,geometry]{
                    const bool focused=panel.foreground() && panel.key() && panel.visible() && panel.hidden() &&
                                       panel.relative();
                    const bool onSource=geometry.contains(wd::desk::containingPoint(wd::desktopPointer()));
                    const auto front=NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier;
                    std::fprintf(stderr,"focused=%d onSource=%d foreground=%d sameApp=%d\n",
                                 focused,onSource,NSApp.isActive,front==previous);
                    std::fprintf(stderr,"motion=%d localDrift=%.2f ownFront=%d\n",samples,panel.drift(),front==getpid());
                    resume=[&,previous,focused,onSource]{
                        const bool restored=NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier==previous;
                        std::fprintf(stderr,"restored=%d\n",restored);
                        if(!checkEditor() || !focused || !onSource || !restored ||
                           panel.key() || panel.visible() || panel.drift()>2) return app.exit(7);
                        if(--remaining>0) QTimer::singleShot(remaining%2 ? 0 : 440,&app,launch);
                        else {std::fprintf(stderr,"handoff passed\n");app.quit();}
                    };
                    panel.hide();
                    const bool released=!panel.hidden() && !panel.relative() && !panel.exclusive();
                    std::fprintf(stderr,"released=%d\n",released);
                    if(!released) app.exit(6);
                });
            };
            QTimer::singleShot(6500,&app,[&]{app.exit(11);});
            if(editor){
                settings.show();
                QTimer::singleShot(120,&app,[&]{
                    if(!initial || initial.processIdentifier==getpid()) return app.exit(8);
                    if(@available(macOS 14,*)){
                        [NSApp yieldActivationToApplication:initial];
                        [initial activateFromApplication:NSRunningApplication.currentApplication options:0];
                    }else [initial activateWithOptions:0];
                    QTimer::singleShot(160,&app,[&]{
                        if(NSApp.isActive) return app.exit(9);
                        if(closed) settings.hide();
                        promotions=0;
                        QTimer::singleShot(100,&app,launch);
                    });
                });
            }else QTimer::singleShot(100,&app,launch);
            const auto code=app.exec();
            if(key) [NSNotificationCenter.defaultCenter removeObserver:key];
            if(main) [NSNotificationCenter.defaultCenter removeObserver:main];
            return code;
        }
        [NSApplication sharedApplication];
        // Inspect the production panel without taking mouse or keyboard focus.
        wd::FocusPanel panel;
        if(panel.visible() || panel.hidden() || panel.relative() || panel.key()){
            std::fprintf(stderr,"Unexpected initial focus panel state\n");
            return 1;
        }
        if(panel.exclusive()) return 3;
        panel.hide();
        if(panel.hidden() || panel.relative() || panel.key()) return 2;
    }
    return 0;
}
