// SPDX-License-Identifier: GPL-3.0-only
// Explicit local integration check for a signed host. No sockets, clipboard,
// file output or input forwarding. Only the probe's own windows are included.
#include "../mac-host/focus_panel.hpp"
#include "../mac-host/pointer_capture.hpp"
#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#include <QGuiApplication>
#include <QCursor>
#include <QScreen>
#include <QEventLoop>
#include <QTimer>
#include <QElapsedTimer>
#include <array>
#include <atomic>
#include <cstdio>

namespace {
void pump(int ms){
    QEventLoop loop;
    QTimer::singleShot(ms,&loop,&QEventLoop::quit);
    loop.exec();
}
void place(QPoint p){
    CGWarpMouseCursorPosition(CGPointMake(p.x(),p.y()));
    CGAssociateMouseAndMouseCursorPosition(true);
}
// Count high-contrast ink on a solid gray test tile. A visible control
// sample at the exact same location is required for every trial.
int ink(CGImageRef image){
    if(!image) return -1;
    std::array<unsigned char,96*96> pixels{};
    auto space=CGColorSpaceCreateDeviceGray();
    auto ctx=CGBitmapContextCreate(pixels.data(),96,96,8,96,space,kCGImageAlphaNone);
    CGColorSpaceRelease(space);
    if(!ctx) return -1;
    CGContextDrawImage(ctx,CGRectMake(0,0,96,96),image);
    CGContextRelease(ctx);
    int count=0;
    for(auto x:pixels) count+=x<50 || x>215;
    return count;
}
int sample(SCContentFilter* filter,CGRect area) API_AVAILABLE(macos(14.0)){
    SCStreamConfiguration* config=[SCStreamConfiguration new];
    config.sourceRect=area;config.width=96;config.height=96;config.showsCursor=YES;
    auto count=std::make_shared<std::atomic<int>>(-2);
    [SCScreenshotManager captureImageWithFilter:filter configuration:config
        completionHandler:^(CGImageRef image,NSError* err){
            count->store(err ? -1 : ink(image));
        }];
    // The main loop handles the event tap and window activation.
    QElapsedTimer timer;timer.start();
    while(count->load()==-2 && timer.elapsed()<2000) pump(2);
    return count->load();
}
}
int checkHandoff(QGuiApplication& app){
    if(@available(macOS 14,*)){
        if(!AXIsProcessTrusted() || !CGPreflightScreenCaptureAccess()){
            fprintf(stderr,"Handoff requires the signed host's existing grants\n");return 2;
        }
        const auto display=CGMainDisplayID();
        if(!CGDisplayIsBuiltin(display) || NSEvent.pressedMouseButtons) return 3;
        const auto screen=NSScreen.screens.firstObject;
        const auto r=app.primaryScreen()->geometry();
        const auto original=QCursor::pos();
        const auto target=wd::FocusPanel::guardPoint(r,NSMinY(screen.visibleFrame)>NSMinY(screen.frame));
        const int x=std::clamp(target.x()-24,0,r.width()-48),y=std::clamp(target.y()-24,0,r.height()-48);
        const auto area=CGRectMake(x,y,48,48);
        NSPanel* tile=[[NSPanel alloc] initWithContentRect:NSMakeRect(x,r.height()-y-48,48,48)
            styleMask:NSWindowStyleMaskBorderless|NSWindowStyleMaskNonactivatingPanel
            backing:NSBackingStoreBuffered defer:NO];
        tile.level=NSStatusWindowLevel;
        tile.ignoresMouseEvents=YES;
        tile.hidesOnDeactivate=NO;tile.opaque=YES;tile.hasShadow=NO;
        tile.backgroundColor=[NSColor colorWithDeviceWhite:0.5 alpha:1];
        [tile orderFrontRegardless];
        pump(75);
        __block SCContentFilter* ownWindows=nil;
        auto found=dispatch_semaphore_create(0);
        [SCShareableContent getShareableContentExcludingDesktopWindows:YES onScreenWindowsOnly:YES
          completionHandler:^(SCShareableContent* content,NSError* error){
            for(SCDisplay* d in content.displays) if(d.displayID==display)
                for(SCRunningApplication* a in content.applications) if(a.processID==getpid())
                    ownWindows=[[SCContentFilter alloc] initWithDisplay:d includingApplications:@[a] exceptingWindows:@[]];
            dispatch_semaphore_signal(found);
        }];
        if(dispatch_semaphore_wait(found,dispatch_time(DISPATCH_TIME_NOW,2*NSEC_PER_SEC)) || !ownWindows){
            [tile orderOut:nil];return 4;
        }
        SCContentFilter* filter=ownWindows;
        wd::FocusPanel panel;
        auto crossing=[&](int height){
            place(target);[NSCursor.arrowCursor set];pump(80);
            const auto before=sample(filter,area);
            const QPoint exitPoint(0,height);
            place(exitPoint);
            if(!wd::PointerCapture::postLocalMove(exitPoint)) return false;
            pump(80);
            if((QCursor::pos()-exitPoint).manhattanLength()>2){
                fprintf(stderr,"Pointer moved before acquisition\n");return false;
            }
            QPointF travel;
            bool lost=false;
            panel.leave=[&]{
                lost=true;
                fprintf(stderr,"lost active=%d key=%d exclusive=%d\n",NSApp.isActive,panel.key(),panel.exclusive());
            };
            panel.input=[](auto){};
            panel.motion=[&](QPointF d,bool){travel+=d;};
            panel.show(r);
            QElapsedTimer timeout;timeout.start();
            bool acquired=false;
            while(!lost && timeout.elapsed()<800){
                if((acquired=panel.acquire())) break;
                pump(5);
            }
            const bool ready=acquired && panel.hidden() && panel.relative() && panel.key() &&
                             panel.exclusive();
            if(!ready){
                fprintf(stderr,"Handoff unavailable active=%d key=%d exclusive=%d\n",
                        NSApp.isActive,panel.key(),panel.exclusive());
                panel.hide(exitPoint);
                panel.leave={};panel.motion={};
                return false;
            }
            const bool active=NSApp.isActive;
            const int initial=sample(filter,area);
            pump(15);
            const bool clean=travel.isNull();
            // Feed only this isolated panel, without posting any Windows input.
            // Recreate a queued event, a delayed warp and a physical reversal.
            panel.replayMotion({-3,0});
            panel.replayMotion(QPointF(target-exitPoint)+QPointF(-6,0));
            panel.replayMotion({2,1});
            const int moving=sample(filter,area);
            pump(45);
            const bool held=(QCursor::pos()-target).manhattanLength()<=2 && panel.hidden() && panel.key();
            const bool exact=clean && travel==QPointF(-7,1);
            const int settled=sample(filter,area);
            if(!held || !exact)
                fprintf(stderr,"hold active=%d key=%d exclusive=%d guard=%d motion=%.0f/%.0f\n",
                        NSApp.isActive,panel.key(),panel.exclusive(),(QCursor::pos()-target).manhattanLength(),
                        travel.x(),travel.y());
            const auto landing=exitPoint+QPoint(4,0);
            panel.hide(landing);
            const auto immediate=(QCursor::pos()-landing).manhattanLength();
            pump(50);
            const auto distance=(QCursor::pos()-landing).manhattanLength();
            const bool returned=distance<=2 &&
                                !panel.hidden() && !panel.relative() && !panel.exclusive();
            place(target);[NSCursor.arrowCursor set];pump(65);
            const int after=sample(filter,area);
            if(!returned || after<8)
                fprintf(stderr,"return error=%d/%d control error=%d\n",immediate,distance,
                        (QCursor::pos()-target).manhattanLength());
            const bool calibrated=before>=8 && after>=8 && before<=1500 && after<=1500;
            const bool invisible=initial>=0 && initial<4 && moving>=0 && moving<4 && settled>=0 && settled<4;
            const bool ok=calibrated && ready && held && !lost && exact && returned && invisible;
            fprintf(stderr,"Handoff ready=%d held=%d lost=%d clean=%d exact=%d returned=%d ink=%d/%d/%d/%d/%d active=%d passed=%d\n",
                ready,held,lost,clean,exact,returned,before,initial,moving,settled,after,active,ok);
            panel.leave={};panel.motion={};
            return ok;
        };
        bool passed=true;
        for(int y:{r.height()/2,r.height()/5,4*r.height()/5}){
            if(!crossing(y)) passed=false;
        }
        [tile orderOut:nil];place(original);
        fprintf(stderr,"Handoff suite passed=%d\n",passed);
        return passed ? 0 : 6;
    }
    return 7;
}
