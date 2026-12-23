// SPDX-License-Identifier: GPL-3.0-only
#include "focus_panel.hpp"
#include "../shared/workspace.hpp"
#include <QElapsedTimer>
#include <QHash>
#include <QCursor>
#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>

// A nonactivating panel can accept key events for the current gesture
// without ordering the app's preferences in front of the user's work.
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
- (BOOL)canBecomeMainWindow {return NO;}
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
    NSTextField* caption;
    WDControlSurface* surface;
    QHash<unsigned,int> pressed;
    QElapsedTimer escape;
    desk::Travel travel;
    QRect frame;
    bool opened=false,hidden=false,relative=false;
    QPointF residual;
    void releasePointer(){
        if(relative){CGAssociateMouseAndMouseCursorPosition(true);relative=false;}
        if(hidden){CGDisplayShowCursor(CGMainDisplayID());hidden=false;}
        residual={};
    }
    explicit Impl(FocusPanel& p):owner(p){
        panel=[[WDControlPanel alloc] initWithContentRect:NSMakeRect(0,0,400,200)
            styleMask:NSWindowStyleMaskBorderless|NSWindowStyleMaskNonactivatingPanel
            backing:NSBackingStoreBuffered defer:NO];
        panel.releasedWhenClosed=NO;
        panel.hidesOnDeactivate=NO;
        panel.floatingPanel=YES;
        panel.becomesKeyOnlyIfNeeded=NO;
        panel.acceptsMouseMovedEvents=YES;
        panel.level=NSStatusWindowLevel;
        panel.collectionBehavior=NSWindowCollectionBehaviorMoveToActiveSpace|
                                 NSWindowCollectionBehaviorFullScreenAuxiliary|
                                 NSWindowCollectionBehaviorIgnoresCycle;
        panel.opaque=NO;panel.hasShadow=NO;
        panel.backgroundColor=[NSColor colorWithWhite:0 alpha:0.01];
        surface=[[WDControlSurface alloc] initWithFrame:panel.contentView.bounds];
        surface.blank=[[NSCursor alloc] initWithImage:[[NSImage alloc] initWithSize:NSMakeSize(1,1)] hotSpot:NSZeroPoint];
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
    ~Impl(){releasePointer();panel.forwardEvent=nil;panel.lostFocus=nil;[panel orderOut:nil];}
    void recenter(){
        const auto c=frame.center();
        CGWarpMouseCursorPosition(CGPointMake(c.x(),c.y()));
        // A warp is a change of reference, never a movement on the PC.
        travel.reset(QCursor::pos());
    }
    void sample(){
        if(!opened) return;
        // The system can restore association during a Space change. If
        // physical movement resumes, keep the local pointer hidden and use
        // position samples instead of applying the same delta twice.
        if(relative){
            if((QCursor::pos()-travel.anchor).manhattanLength()<6) return;
            CGAssociateMouseAndMouseCursorPosition(true);
            relative=false;
        }
        const auto point=QCursor::pos();
        const auto delta=travel.sample(point);
        if(delta.isNull()) return;
        if(!frame.adjusted(84,84,-84,-84).contains(point)) recenter();
        if(owner.motion) owner.motion(delta,NSEvent.pressedMouseButtons!=0);
    }
    bool handle(NSEvent* e){
        switch(e.type){
        case NSEventTypeMouseMoved:case NSEventTypeLeftMouseDragged:
        case NSEventTypeRightMouseDragged:case NSEventTypeOtherMouseDragged:
            [surface.blank set];
            if(relative){
                // Read the event delivered to this panel, not NSApp.currentEvent
                // after Qt has queued or coalesced an unrelated mouse event.
                residual+=QPointF(e.deltaX,e.deltaY);
                const auto delta=residual.toPoint();
                residual-=delta;
                if(!delta.isNull() && owner.motion) owner.motion(delta,NSEvent.pressedMouseButtons!=0);
            }else sample();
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
    d->frame=where;
    [d->panel setFrame:NSMakeRect(where.left(),top-where.y()-where.height(),where.width(),where.height()) display:NO];
    d->caption.frame=NSMakeRect((where.width()-300)/2.,where.height()-76,300,26);
    rename(role);
    [d->panel makeFirstResponder:d->surface];
    [d->panel orderFrontRegardless];
    [d->panel makeKeyWindow];
    [d->surface.blank set];
    d->recenter();
    d->hidden=CGDisplayHideCursor(CGMainDisplayID())==kCGErrorSuccess;
    d->relative=CGAssociateMouseAndMouseCursorPosition(false)==kCGErrorSuccess;
    d->opened=true;
}
void FocusPanel::rename(QString role){
    d->caption.stringValue=[NSString stringWithFormat:@"Windows · %@     ⌃⌥ Esc  ·  Return to Mac",role.toNSString()];
}
void FocusPanel::hide(){
    d->opened=false;
    d->releasePointer();
    [d->panel orderOut:nil];
    [NSCursor.arrowCursor set];
    d->pressed.clear();d->escape.invalidate();
}
bool FocusPanel::hidden() const {return d->hidden;}
bool FocusPanel::relative() const {return d->relative;}
bool FocusPanel::key() const {return d->panel.isKeyWindow;}
bool FocusPanel::activating() const {return !(d->panel.styleMask&NSWindowStyleMaskNonactivatingPanel) || d->panel.canBecomeMainWindow;}
void FocusPanel::sample(){d->sample();}
}
