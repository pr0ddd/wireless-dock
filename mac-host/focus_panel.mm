// SPDX-License-Identifier: GPL-3.0-only
#include "focus_panel.hpp"
#include "pointer_capture.hpp"
#include "../shared/workspace.hpp"
#include <QElapsedTimer>
#include <QHash>
#include <QSet>
#include <QCursor>
#include <QTimer>
#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>

// The control surface owns both key and main focus during a handoff.
// Activating the settings window would expose it above the user's work.
@interface WDControlSurface : NSView
@property(strong) NSCursor* blank;
@end
@implementation WDControlSurface
- (BOOL)acceptsFirstResponder {return YES;}
- (BOOL)needsPanelToBecomeKey {return YES;}
- (BOOL)acceptsFirstMouse:(NSEvent*)e {return YES;}
- (void)resetCursorRects {[self addCursorRect:self.bounds cursor:self.blank];}
@end

@interface WDControlPanel : NSPanel
@property(copy) BOOL (^forwardEvent)(NSEvent*);
@property(copy) void (^lostFocus)(void);
@end
@implementation WDControlPanel
- (BOOL)canBecomeKeyWindow {return YES;}
- (BOOL)canBecomeMainWindow {return YES;}
- (void)resignKeyWindow {
    [super resignKeyWindow];
    if(self.lostFocus) self.lostFocus();
}
- (BOOL)performKeyEquivalent:(NSEvent*)event {
    if(self.isKeyWindow && event.type==NSEventTypeKeyDown && self.forwardEvent && self.forwardEvent(event))
        return YES;
    return [super performKeyEquivalent:event];
}
- (void)sendEvent:(NSEvent*)e {
    if(self.forwardEvent && self.forwardEvent(e)) return;
    [super sendEvent:e];
}
@end

namespace wd {
namespace {
int virtualKey(unsigned code,const QVariantMap& options){
    auto modifier=[&](const QString& name){
        constexpr int codes[]={0x11,0x12,0x5b};
        return codes[std::clamp(options[name].toInt(),0,2)];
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
    for(unsigned i=0;i<std::size(fn);++i) if(fn[i]==code) return 0x70+i;
    switch(code){
    case kVK_Command:case 54:return modifier("cmd");
    case kVK_Option:case kVK_RightOption:return modifier("option");
    case kVK_Control:case kVK_RightControl:return modifier("ctrl");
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
}
struct FocusPanel::Impl {
    FocusPanel& owner;
    WDControlPanel* panel;
    NSRunningApplication* previousApp;
    id activation;
    NSTextField* caption;
    WDControlSurface* surface;
    QHash<unsigned,int> pressed;
    QSet<unsigned> equivalents;
    QElapsedTimer escape;
    PointerCapture capture;
    bool opened=false,hidden=false,relative=false,usedCapture=false;
    bool restoreCoalescing=false;
    int events=0,drifts=0;
    bool parked=false,hoverPosted=false,hoverReceived=false;
    QTimer settle;
    CGDirectDisplayID display=0;
    QPoint anchor;
    desk::InitialMotion firstMotion;
    qint64 ageUs=0;
    void hold(){
        // Mouse association is a foreground operation. A session tap
        // receives the deltas but cannot replace this call.
        if(CGAssociateMouseAndMouseCursorPosition(false)==kCGErrorSuccess) relative=true;
        [surface.blank set];
    }
    void refreshHidden(){
        if(!opened || !parked) return;
        // Dock may undo a hide even when the API reported success.
        // Balance each successful hide within this ownership interval.
        [surface.blank set];
        if(hidden && CGDisplayShowCursor(display)==kCGErrorSuccess) hidden=false;
        if(!hidden) hidden=CGDisplayHideCursor(display)==kCGErrorSuccess;
        hold();
    }
    void releasePointer(std::optional<QPoint> landing={}){
        settle.stop();parked=false;
        capture.stop();
        if(activation){
            [NSNotificationCenter.defaultCenter removeObserver:activation];activation=nil;
        }
        if(previousApp && !previousApp.isTerminated && NSApp.isActive && panel.isKeyWindow){
            if(@available(macOS 14,*)){
                [NSApp yieldActivationToApplication:previousApp];
                [previousApp activateFromApplication:NSRunningApplication.currentApplication options:0];
            }else [previousApp activateWithOptions:0];
        }
        previousApp=nil;
        [panel orderOut:nil];
        if(relative){CGAssociateMouseAndMouseCursorPosition(true);relative=false;}
        if(landing){
            CGWarpMouseCursorPosition(CGPointMake(landing->x(),landing->y()));
            CGAssociateMouseAndMouseCursorPosition(true);
        }
        if(hidden){CGDisplayShowCursor(display);hidden=false;}
        if(restoreCoalescing){NSEvent.mouseCoalescingEnabled=YES;restoreCoalescing=false;}
    }
    void forward(QPointF delta,bool drag,double timestamp){
        if(!opened || !owner.motion) return;
        ++events;
        ageUs=qMax<qint64>(0,qRound64((NSProcessInfo.processInfo.systemUptime-timestamp)*1e6));
        const auto step=firstMotion.take(delta);
        if(parked && capture.active()){
            const auto displacement=anchor-QCursor::pos();
            if(displacement.manhattanLength()>2){
                ++drifts;
                firstMotion.arm(displacement);
                CGWarpMouseCursorPosition(CGPointMake(anchor.x(),anchor.y()));
                refreshHidden();
            }
        }
        owner.motion(step,drag);
    }
    explicit Impl(FocusPanel& p):owner(p){
        settle.setSingleShot(true);
        QObject::connect(&settle,&QTimer::timeout,&settle,[this]{refreshHidden();});
        capture.move=[this](QPointF delta,bool drag,double stamp){forward(delta,drag,stamp);};
        capture.cancel=[this]{if(opened && owner.leave) owner.leave();};
        panel=[[WDControlPanel alloc] initWithContentRect:NSMakeRect(0,0,400,200)
            styleMask:NSWindowStyleMaskBorderless|NSWindowStyleMaskNonactivatingPanel
            backing:NSBackingStoreBuffered defer:NO];
        panel.releasedWhenClosed=NO;
        panel.hidesOnDeactivate=NO;
        panel.floatingPanel=YES;
        panel.becomesKeyOnlyIfNeeded=NO;
        panel.acceptsMouseMovedEvents=YES;
        panel.ignoresMouseEvents=NO;
        panel.level=NSPopUpMenuWindowLevel;
        panel.collectionBehavior=NSWindowCollectionBehaviorCanJoinAllSpaces|
                                 NSWindowCollectionBehaviorStationary|
                                 NSWindowCollectionBehaviorFullScreenAuxiliary|
                                 NSWindowCollectionBehaviorIgnoresCycle;
        panel.opaque=NO;panel.hasShadow=NO;
        panel.backgroundColor=[NSColor colorWithWhite:0 alpha:0.01];
        surface=[[WDControlSurface alloc] initWithFrame:panel.contentView.bounds];
        NSImage* clear=[NSImage imageWithSize:NSMakeSize(16,16) flipped:NO drawingHandler:^BOOL(NSRect rect){
            [NSColor.clearColor setFill];NSRectFillUsingOperation(rect,NSCompositingOperationCopy);return YES;
        }];
        surface.blank=[[NSCursor alloc] initWithImage:clear hotSpot:NSZeroPoint];
        panel.contentView=surface;
        caption=[NSTextField labelWithString:@""];
        caption.alignment=NSTextAlignmentCenter;
        caption.textColor=NSColor.whiteColor;
        caption.font=[NSFont systemFontOfSize:13 weight:NSFontWeightMedium];
        caption.wantsLayer=YES;
        caption.layer.cornerRadius=9;
        caption.layer.backgroundColor=[NSColor colorWithCalibratedRed:0.05 green:0.14 blue:0.20 alpha:0.93].CGColor;
        caption.cell.wraps=NO;
        [surface addSubview:caption];
        panel.forwardEvent=^BOOL(NSEvent* e){return opened && handle(e);};
        panel.lostFocus=^{if(opened && owner.leave) owner.leave();};
    }
    ~Impl(){opened=false;panel.forwardEvent=nil;panel.lostFocus=nil;releasePointer();}
    bool handle(NSEvent* e){
        switch(e.type){
        case NSEventTypeMouseMoved:case NSEventTypeLeftMouseDragged:
        case NSEventTypeRightMouseDragged:case NSEventTypeOtherMouseDragged:
            if(PointerCapture::localMove(e.CGEvent)){
                hoverReceived=true;
                [surface.blank set];
                return true;
            }
            if(!capture.active()) forward({e.deltaX,e.deltaY},e.type!=NSEventTypeMouseMoved,e.timestamp);
            return true;
        case NSEventTypeLeftMouseDown:case NSEventTypeLeftMouseUp:
        case NSEventTypeRightMouseDown:case NSEventTypeRightMouseUp:
        case NSEventTypeOtherMouseDown:case NSEventTypeOtherMouseUp:{
            const bool down=e.type==NSEventTypeLeftMouseDown || e.type==NSEventTypeRightMouseDown ||
                            e.type==NSEventTypeOtherMouseDown;
            if(down && !panel.isKeyWindow) [panel makeKeyWindow];
            if(e.buttonNumber<=4) owner.input({{"op","button"},{"button",int(e.buttonNumber)},{"down",down}});
            return true;
        }
        case NSEventTypeScrollWheel:{
            double scale=(e.hasPreciseScrollingDeltas?3.:120.)*(owner.options["scroll"].toBool()?-1:1);
            owner.input({{"op","wheel"},{"vertical",qRound(e.scrollingDeltaY*scale)},
                         {"horizontal",-qRound(e.scrollingDeltaX*scale)}});
            return true;
        }
        case NSEventTypeMagnify:
            if(!pressed.values().contains(0x11)){
                owner.input({{"op","key"},{"vk",0x11},{"down",true}});
                owner.input({{"op","wheel"},{"vertical",qRound(e.magnification*1200)}});
                owner.input({{"op","key"},{"vk",0x11},{"down",false}});
            }
            return true;
        case NSEventTypeKeyDown:case NSEventTypeKeyUp:case NSEventTypeFlagsChanged:{
            if(!panel.isKeyWindow) return false;
            const auto code=e.keyCode;
            bool down=e.type==NSEventTypeKeyDown;
            if(e.type==NSEventTypeFlagsChanged){
                NSEventModifierFlags flag=0;
                switch(code){
                case kVK_Command:case 54:flag=NSEventModifierFlagCommand;break;
                case kVK_Control:case kVK_RightControl:flag=NSEventModifierFlagControl;break;
                case kVK_Shift:case kVK_RightShift:flag=NSEventModifierFlagShift;break;
                case kVK_Option:case kVK_RightOption:flag=NSEventModifierFlagOption;break;
                default:return false;
                }
                down=(e.modifierFlags&flag) && !pressed.contains(code);
                // AppKit sometimes consumes key-up for Command equivalents.
                // Do not leave an arrow held on Windows after a window move.
                if(flag==NSEventModifierFlagCommand && !(e.modifierFlags&flag)){
                    const auto pending=equivalents;
                    equivalents.clear();
                    for(auto key:pending){
                        const int vk=pressed.take(key);
                        if(vk && !pressed.values().contains(vk))
                            owner.input({{"op","key"},{"vk",vk},{"down",false}});
                    }
                }
            }
            if(down && code==kVK_Escape && !e.isARepeat){
                const auto combo=NSEventModifierFlagControl|NSEventModifierFlagOption;
                if((e.modifierFlags&combo)==combo || (escape.isValid() && escape.elapsed()<400)){
                    owner.leave();return true;
                }
                escape.start();
            }
            const auto vk=down ? virtualKey(code,owner.options) : pressed.take(code);
            if(!vk) return true;
            if(e.type==NSEventTypeKeyDown && (e.modifierFlags&NSEventModifierFlagCommand)) equivalents.insert(code);
            if(!down) equivalents.remove(code);
            if(down) pressed.insert(code,vk);
            if(down || !pressed.values().contains(vk)) owner.input({{"op","key"},{"vk",vk},{"down",down}});
            return true;
        }
        default:return false;
        }
    }
};

FocusPanel::FocusPanel():d(std::make_unique<Impl>(*this)){}
FocusPanel::~FocusPanel()=default;
bool FocusPanel::show(QRect where,QString role){
    const auto top=NSMaxY(NSScreen.screens.firstObject.frame);
    const auto start=QCursor::pos();
    d->anchor=desk::holdPoint(where,start);
    d->previousApp=NSApp.isActive ? nil : NSWorkspace.sharedWorkspace.frontmostApplication;
    [d->panel setFrame:NSMakeRect(where.left(),top-where.y()-where.height(),where.width(),where.height()) display:NO];
    d->caption.frame=NSMakeRect((where.width()-300)/2.,where.height()-76,300,26);
    rename(role);
    [d->panel makeFirstResponder:d->surface];
    [d->panel orderFrontRegardless];
    [d->panel makeKeyWindow];
    [d->panel makeMainWindow];
    // A background menu-bar process may still be awaiting activation.
    // The panel can accept key events during that transition. AppKit can
    // assign main status later, so do not abort the handoff here.
    if(!NSApp.isActive){
        auto* impl=d.get();
        d->activation=[NSNotificationCenter.defaultCenter
            addObserverForName:NSApplicationDidBecomeActiveNotification object:NSApp queue:nil
            usingBlock:^(NSNotification*){
                if(!impl->opened) return;
                [impl->panel makeMainWindow];
                [impl->panel makeKeyWindow];
                impl->hold();
            }];
        if(@available(macOS 14,*)) [NSApp activate];
        else [NSApp activateIgnoringOtherApps:YES];
    }
    d->display=[d->panel.screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
    if(!d->display) d->display=CGMainDisplayID();
    d->hidden=CGDisplayHideCursor(d->display)==kCGErrorSuccess;
    d->restoreCoalescing=NSEvent.isMouseCoalescingEnabled;
    if(d->restoreCoalescing) NSEvent.mouseCoalescingEnabled=NO;
    d->events=d->drifts=0;d->ageUs=0;
    d->hoverPosted=d->hoverReceived=false;
    d->hold();
    d->usedCapture=d->capture.start();
    if(!d->hidden || !d->relative){
        NSLog(@"Cannot hold pointer hidden=%d relative=%d",d->hidden,d->relative);
        hide(start);
        return false;
    }
    d->firstMotion={};
    d->opened=true;
    return true;
}
bool FocusPanel::park(){
    if(!d->opened) return false;
    // The local application underneath the panel must never receive this
    // move. Only post once the panel is in place and the cursor is blank.
    [d->surface.blank set];
    d->firstMotion.arm(d->anchor-QCursor::pos());
    if(CGWarpMouseCursorPosition(CGPointMake(d->anchor.x(),d->anchor.y()))!=kCGErrorSuccess) return false;
    d->parked=true;
    d->hoverPosted=d->capture.endHover(d->anchor);
    d->settle.start(32);
    return true;
}
void FocusPanel::rename(QString role){
    d->caption.stringValue=[NSString stringWithFormat:@"Windows · %@     ⌃⌥ Esc  ·  Return to Mac",role.toNSString()];
}
void FocusPanel::hide(std::optional<QPoint> landing){
    d->opened=false;
    d->releasePointer(landing);
    [NSCursor.arrowCursor set];
    d->pressed.clear();d->equivalents.clear();d->escape.invalidate();
}
QString FocusPanel::takeMotionStats(){
    const bool held=!d->opened || (QCursor::pos()-d->anchor).manhattanLength()<=2;
    return QString("events=%1 exclusive=%2 held=%3 foreground=%4 hover=%5/%6 repins=%7")
        .arg(std::exchange(d->events,0)).arg(d->usedCapture).arg(held).arg(NSApp.isActive)
        .arg(d->hoverPosted).arg(d->hoverReceived).arg(std::exchange(d->drifts,0));
}
qint64 FocusPanel::eventAgeUs() const {return d->ageUs;}
bool FocusPanel::hidden() const {return d->hidden;}
bool FocusPanel::relative() const {return d->relative;}
bool FocusPanel::key() const {return d->panel.isKeyWindow;}
bool FocusPanel::activating() const {return d->panel.isMainWindow || d->panel.isVisible;}
bool FocusPanel::exclusive() const {return d->capture.active();}
}
