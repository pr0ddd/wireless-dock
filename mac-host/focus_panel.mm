// SPDX-License-Identifier: GPL-3.0-only
#include "focus_panel.hpp"
#include "pointer_capture.hpp"
#include "../shared/workspace.hpp"
#include <QElapsedTimer>
#include <QHash>
#include <QSet>
#include <QCursor>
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
- (void)cursorUpdate:(NSEvent*)event {[self.blank set];}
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
    NSTextField* caption;
    WDControlSurface* surface;
    QHash<unsigned,int> pressed;
    QSet<unsigned> equivalents;
    QElapsedTimer escape;
    PointerCapture capture;
    bool opened=false,hidden=false,relative=false,restoreCoalescing=false;
    CGDirectDisplayID display=0;
    QRect frame;
    desk::WarpDelta warp;
    bool refreshOnMotion=false;
    void conceal(){
        [surface.blank set];
        // Releasing the Dock can reset the image after a successful hide.
        // Match the hide count, including on an interrupted handoff.
        if(hidden && CGDisplayShowCursor(display)!=kCGErrorSuccess) return;
        hidden=CGDisplayHideCursor(display)==kCGErrorSuccess;
    }
    void moved(QPointF d,bool drag){
        if(!opened || !owner.motion) return;
        const auto motion=warp.physical(d);
        if(refreshOnMotion && !motion.isNull()){
            refreshOnMotion=false;
            conceal();
        }
        owner.motion(motion,drag);
    }
    void releasePointer(std::optional<QPoint> landing={}){
        capture.stop();
        refreshOnMotion=false;
        warp.reset();
        // Land while the control panel still owns the hidden cursor.
        if(relative){CGAssociateMouseAndMouseCursorPosition(true);relative=false;}
        if(landing){
            CGWarpMouseCursorPosition(CGPointMake(landing->x(),landing->y()));
            CGAssociateMouseAndMouseCursorPosition(true);
        }
        if(hidden){CGDisplayShowCursor(display);hidden=false;}
        if(previousApp && !previousApp.isTerminated && NSApp.isActive && panel.isKeyWindow){
            if(@available(macOS 14,*)){
                [NSApp yieldActivationToApplication:previousApp];
                [previousApp activateFromApplication:NSRunningApplication.currentApplication options:0];
            }else [previousApp activateWithOptions:0];
        }
        previousApp=nil;
        [panel orderOut:nil];
        if(restoreCoalescing){NSEvent.mouseCoalescingEnabled=YES;restoreCoalescing=false;}
    }
    explicit Impl(FocusPanel& p):owner(p){
        capture.move=[this](QPointF delta,bool drag){
            moved(delta,drag);
        };
        capture.cancel=[this]{if(opened && owner.leave) owner.leave();};
        panel=[[WDControlPanel alloc] initWithContentRect:NSMakeRect(0,0,400,200)
            styleMask:NSWindowStyleMaskBorderless
            backing:NSBackingStoreBuffered defer:NO];
        panel.releasedWhenClosed=NO;
        panel.hidesOnDeactivate=NO;
        panel.floatingPanel=YES;
        panel.becomesKeyOnlyIfNeeded=NO;
        panel.acceptsMouseMovedEvents=YES;
        panel.ignoresMouseEvents=NO;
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
        panel.lostFocus=^{if(opened && relative && owner.leave) owner.leave();};
    }
    ~Impl(){opened=false;panel.forwardEvent=nil;panel.lostFocus=nil;releasePointer();}
    bool handle(NSEvent* e){
        switch(e.type){
        case NSEventTypeMouseMoved:case NSEventTypeLeftMouseDragged:
        case NSEventTypeRightMouseDragged:case NSEventTypeOtherMouseDragged:
            if(PointerCapture::localMove(e.CGEvent)) [surface.blank set];
            else if(!capture.active()) moved({e.deltaX,e.deltaY},e.type!=NSEventTypeMouseMoved);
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
void FocusPanel::show(QRect where,QString role){
    const auto top=NSMaxY(NSScreen.screens.firstObject.frame);
    d->previousApp=NSApp.isActive ? nil : NSWorkspace.sharedWorkspace.frontmostApplication;
    [d->panel setFrame:NSMakeRect(where.left(),top-where.y()-where.height(),where.width(),where.height()) display:NO];
    d->display=[d->panel.screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
    if(!d->display) d->display=CGMainDisplayID();
    // Cover the source edge before taking the mouse away from the Dock.
    // The panel is ordered out synchronously on loss of control.
    d->panel.level=CGDisplayIsBuiltin(d->display) ? NSScreenSaverWindowLevel : NSPopUpMenuWindowLevel;
    d->caption.frame=NSMakeRect((where.width()-300)/2.,where.height()-76,300,26);
    rename(role);
    [d->surface.blank set];
    [d->panel makeFirstResponder:d->surface];
    [d->panel makeKeyAndOrderFront:nil];
    [d->panel makeMainWindow];
    // A rapid re-entry can race an outstanding yield to the previous app.
    // Activating also cancels that yield when we are still foreground.
    if(@available(macOS 14,*)) [NSApp activate];
    else if(!NSApp.isActive) [NSApp activateIgnoringOtherApps:YES];
    d->frame=where;
    d->restoreCoalescing=NSEvent.isMouseCoalescingEnabled;
    if(d->restoreCoalescing) NSEvent.mouseCoalescingEnabled=NO;
    d->opened=true;
    d->capture.start();
}
QPoint FocusPanel::guardPoint(QRect r,bool dockBelow){
    return dockBelow ? QPoint(r.right()-7,r.center().y()) : QPoint(r.center().x(),r.bottom()-7);
}
bool FocusPanel::acquire(){
    if(!d->opened || !NSApp.isActive || !d->panel.isKeyWindow) return false;
    if(d->relative) return d->hidden;
    if(CGAssociateMouseAndMouseCursorPosition(false)!=kCGErrorSuccess) return false;
    d->relative=true;
    d->conceal();
    if(!d->hidden) return false;
    auto hover=QCursor::pos();
    if(CGDisplayIsBuiltin(d->display)){
        // Keep the tip on an exposed edge of the source panel, outside
        // Dock hover. Keep this location separate from the remote pointer.
        const auto screen=d->panel.screen;
        const bool dockAtBottom=NSMinY(screen.visibleFrame)>NSMinY(screen.frame);
        const auto target=guardPoint(d->frame,dockAtBottom);
        if(CGWarpMouseCursorPosition(CGPointMake(target.x(),target.y()))!=kCGErrorSuccess){
            if(leave) leave();
            return false;
        }
        d->warp.reset(target-hover);
        hover=target;
        d->refreshOnMotion=true;
    }
    if(d->capture.active() && !PointerCapture::postLocalMove(hover)){
        if(leave) leave();
        return false;
    }
    return true;
}
#ifdef WD_HANDOFF_CHECK
void FocusPanel::replayMotion(QPointF step){d->moved(step,false);}
#endif
void FocusPanel::rename(QString role){
    d->caption.stringValue=[NSString stringWithFormat:@"Windows · %@     ⌃⌥ Esc  ·  Return to Mac",role.toNSString()];
}
void FocusPanel::hide(std::optional<QPoint> landing){
    d->opened=false;
    d->releasePointer(landing);
    [NSCursor.arrowCursor set];
    d->pressed.clear();d->equivalents.clear();d->escape.invalidate();
}
bool FocusPanel::hidden() const {return d->hidden;}
bool FocusPanel::relative() const {return d->relative;}
bool FocusPanel::key() const {return d->panel.isKeyWindow;}
bool FocusPanel::activating() const {return d->panel.isMainWindow || d->panel.isVisible;}
bool FocusPanel::exclusive() const {return d->capture.active();}
}
