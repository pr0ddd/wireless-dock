// SPDX-License-Identifier: GPL-3.0-only
#include "focus_panel.hpp"
#include "pointer_capture.hpp"
#include "relative_pointer.hpp"
#include "../shared/pointer_layout.hpp"
#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QWindow>
#include <unistd.h>
#include "windows_input.hpp"
#include "../shared/input/desk_controls.hpp"
#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>

@interface WDControlSurface : NSView
@property(strong) NSCursor* blank;
@property BOOL guarding;
@end
@implementation WDControlSurface
- (BOOL)acceptsFirstResponder {return YES;}
- (BOOL)needsPanelToBecomeKey {return YES;}
- (BOOL)acceptsFirstMouse:(NSEvent*)e {return YES;}
- (void)resetCursorRects {if(self.guarding) [self addCursorRect:self.bounds cursor:self.blank];}
- (void)cursorUpdate:(NSEvent*)event {if(self.guarding) [self.blank set];}
@end

@interface WDControlPanel : NSPanel
@property(copy) BOOL (^forwardEvent)(NSEvent*);
@property(copy) void (^gainedFocus)(void);
@property(copy) void (^lostFocus)(void);
@end
@implementation WDControlPanel
- (BOOL)canBecomeKeyWindow {return YES;}
- (BOOL)canBecomeMainWindow {return YES;}
- (void)becomeKeyWindow {
    [super becomeKeyWindow];
    if(self.gainedFocus) self.gainedFocus();
}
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
QPointF desktopPointer(){
    const auto p = NSEvent.mouseLocation;
    return {p.x, NSMaxY(NSScreen.screens.firstObject.frame) - p.y};
}
namespace {
WindowsInput::Pan panPhase(NSEvent* event) {
    using Pan = WindowsInput::Pan;
    if (event.momentumPhase & (NSEventPhaseEnded|NSEventPhaseCancelled)) return Pan::MomentumEnd;
    if (event.momentumPhase!=NSEventPhaseNone) return Pan::Momentum;
    const auto phase = event.phase;
    if (phase & (NSEventPhaseCancelled|NSEventPhaseMayBegin)) return Pan::Cancelled;
    if (phase & NSEventPhaseEnded) return Pan::Ended;
    if (phase & NSEventPhaseBegan) return Pan::Began;
    if (phase & (NSEventPhaseChanged|NSEventPhaseStationary)) return Pan::Changed;
    return event.hasPreciseScrollingDeltas ? Pan::Changed : Pan::None;
}
struct QuartzPointer {
    bool hide() { return CGDisplayHideCursor(kCGNullDirectDisplay)==kCGErrorSuccess; }
    void show() { CGDisplayShowCursor(kCGNullDirectDisplay); }
    bool associate(bool enabled) {
        return CGAssociateMouseAndMouseCursorPosition(enabled)==kCGErrorSuccess;
    }
    void land(QPoint p) { CGWarpMouseCursorPosition(CGPointMake(p.x(),p.y())); }
};
bool ownsDesktop() {
    return NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier==getpid();
}
}
struct FocusPanel::Impl : QObject {
    FocusPanel& owner;
    WDControlPanel* panel;
    NSRunningApplication* previousApp;
    QPointer<QWindow> backgroundEditor;
    WDControlSurface* surface;
    WindowsInput input;
    QElapsedTimer escape;
    PointerCapture capture;
    RelativePointer<QuartzPointer> mouse;
    bool opened=false,returningFocus=false,restoreCoalescing=false;
    QRect frame;
    id activated=nil, deactivated=nil, switched=nil;
    PointerFocus focus() const { return {bool(panel.isKeyWindow),bool(NSApp.isActive),ownsDesktop()}; }
    void ready() {
        if(opened && owner.ready) owner.ready();
    }
    void lost() {
        if(opened && mouse.active() && owner.leave) owner.leave();
    }
    void dismiss() {
        previousApp=nil;
        [panel orderOut:nil];
        if(backgroundEditor) backgroundEditor->setFlag(Qt::WindowDoesNotAcceptFocus,false);
        backgroundEditor.clear();
        if(std::exchange(returningFocus,false) && owner.released) owner.released();
    }
    void takeFocus(QWindow* editor) {
        NSRunningApplication* front=NSWorkspace.sharedWorkspace.frontmostApplication;
        previousApp=front.processIdentifier==getpid() ? nil : front;
        if(previousApp && editor && editor->isVisible() && editor->visibility()!=QWindow::Minimized &&
           !editor->flags().testFlag(Qt::WindowDoesNotAcceptFocus)){
            backgroundEditor=editor;
            editor->setFlag(Qt::WindowDoesNotAcceptFocus,true);
        }
        panel.ignoresMouseEvents=NO;
        panel.alphaValue=1;
        [panel makeKeyAndOrderFront:nil];
        [panel makeMainWindow];
        if(!previousApp || ownsDesktop()) return;
        if(@available(macOS 14,*))
            [NSRunningApplication.currentApplication activateFromApplication:previousApp options:0];
        else
            [NSRunningApplication.currentApplication activateWithOptions:0];
    }
    void returnFocus(bool returning) {
        if(!previousApp || !returning) return dismiss();
        // Ordering out the key panel before AppKit deactivates promotes the settings window.
        if(!previousApp.isTerminated){
            if(@available(macOS 14,*)){
                [NSApp yieldActivationToApplication:previousApp];
                if([previousApp activateFromApplication:NSRunningApplication.currentApplication options:0]) return;
            }else if([previousApp activateWithOptions:0]) return;
        }
        [NSApp deactivate];
    }
    void moved(QPointF d,bool drag){
        if(!opened || !owner.motion) return;
        if(mouse.active()) mouse.observe(QPointF::fromCGPoint(NSEvent.mouseLocation));
        owner.motion(d,drag);
    }
    void releasePointer(std::optional<QPoint> landing={}){
        returningFocus=true;
        if(activated) [NSNotificationCenter.defaultCenter removeObserver:activated];
        if(switched) [NSWorkspace.sharedWorkspace.notificationCenter removeObserver:switched];
        activated=switched=nil;
        capture.stop();
        surface.guarding=NO;
        const bool returning=ownsDesktop() && panel.isKeyWindow;
        panel.ignoresMouseEvents=YES;
        panel.alphaValue=0;
        mouse.release(returning ? landing : std::nullopt);
        if(restoreCoalescing){NSEvent.mouseCoalescingEnabled=YES;restoreCoalescing=false;}
        returnFocus(returning);
    }
    void deliver(const WindowsInput::Messages& messages){
        for(const auto& message:messages){
            if(!opened || !owner.input) return;
            owner.input(message);
        }
    }
    explicit Impl(FocusPanel& p):owner(p){
        capture.shortcut=[this](CGEventType type,CGEventRef event){
            if(!opened || !mouse.active() || !panel.isKeyWindow) return false;
            WindowsInput::Messages messages;
            const auto handled=input.shortcut(type,event,owner.options,messages);
            deliver(messages);
            return handled;
        };
        capture.move=[this](QPointF delta,bool drag){
            moved(delta,drag);
        };
        capture.cancel=[this]{if(opened && owner.leave) owner.leave();};
        panel=[[WDControlPanel alloc] initWithContentRect:NSMakeRect(0,0,400,200)
            styleMask:NSWindowStyleMaskBorderless
            backing:NSBackingStoreBuffered defer:NO];
        panel.releasedWhenClosed=NO;
        panel.hidesOnDeactivate=NO;
        panel.floatingPanel=NO;
        panel.animationBehavior=NSWindowAnimationBehaviorNone;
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
        surface.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;
        NSImage* clear=[NSImage imageWithSize:NSMakeSize(16,16) flipped:NO drawingHandler:^BOOL(NSRect rect){
            [NSColor.clearColor setFill];NSRectFillUsingOperation(rect,NSCompositingOperationCopy);return YES;
        }];
        surface.blank=[[NSCursor alloc] initWithImage:clear hotSpot:NSZeroPoint];
        const auto tracking=NSTrackingCursorUpdate|NSTrackingActiveInKeyWindow|
                            NSTrackingInVisibleRect|NSTrackingEnabledDuringMouseDrag;
        [surface addTrackingArea:[[NSTrackingArea alloc] initWithRect:NSZeroRect options:tracking
                                                               owner:surface userInfo:nil]];
        panel.contentView=surface;
        panel.forwardEvent=^BOOL(NSEvent* e){return opened && handle(e);};
        panel.gainedFocus=^{ready();};
        panel.lostFocus=^{lost();};
        deactivated=[NSNotificationCenter.defaultCenter
            addObserverForName:NSApplicationDidResignActiveNotification object:NSApp queue:nil
            usingBlock:^(NSNotification*){
                if(opened) lost();
                else if(returningFocus) dismiss();
            }];
    }
    ~Impl(){
        [NSNotificationCenter.defaultCenter removeObserver:deactivated];
        panel.forwardEvent=nil;panel.gainedFocus=nil;panel.lostFocus=nil;
        if(std::exchange(opened,false)) releasePointer();
        dismiss();
    }
    bool handle(NSEvent* e){
        WindowsInput::Messages messages;
        switch(e.type){
        case NSEventTypeMouseMoved:case NSEventTypeLeftMouseDragged:
        case NSEventTypeRightMouseDragged:case NSEventTypeOtherMouseDragged:
            if(!capture.active()) moved({e.deltaX,e.deltaY},e.type!=NSEventTypeMouseMoved);
            return true;
        case NSEventTypeLeftMouseDown:case NSEventTypeLeftMouseUp:
        case NSEventTypeRightMouseDown:case NSEventTypeRightMouseUp:
        case NSEventTypeOtherMouseDown:case NSEventTypeOtherMouseUp:{
            const bool down=e.type==NSEventTypeLeftMouseDown || e.type==NSEventTypeRightMouseDown ||
                            e.type==NSEventTypeOtherMouseDown;
            if(down && !panel.isKeyWindow) [panel makeKeyWindow];
            if(down) input.includeHeldModifiers(e.modifierFlags,owner.options);
            input.pointer(messages);
            if(e.buttonNumber<=4) messages.append(QJsonObject{{"op","button"},{"button",int(e.buttonNumber)},{"down",down}});
            deliver(messages);
            return true;
        }
        case NSEventTypeScrollWheel:
            if(e.scrollingDeltaX || e.scrollingDeltaY) input.includeHeldModifiers(e.modifierFlags,owner.options);
            input.scroll({e.scrollingDeltaX,e.scrollingDeltaY},e.hasPreciseScrollingDeltas,e.timestamp,
                         owner.options,messages,panPhase(e));
            deliver(messages);
            return true;
        case NSEventTypeMagnify:
            input.magnify(e.magnification,messages);
            deliver(messages);
            return true;
        case NSEventTypeKeyDown:case NSEventTypeKeyUp:case NSEventTypeFlagsChanged:{
            if(!panel.isKeyWindow) return false;
            if(e.type==NSEventTypeKeyDown && e.keyCode==kVK_Escape && !e.isARepeat){
                const auto combo=NSEventModifierFlagControl|NSEventModifierFlagOption;
                if((e.modifierFlags&combo)==combo || (escape.isValid() && escape.elapsed()<400)){
                    owner.leave();return true;
                }
                escape.start();
            }
            const auto type=e.type==NSEventTypeKeyDown ? kCGEventKeyDown :
                            e.type==NSEventTypeKeyUp ? kCGEventKeyUp : kCGEventFlagsChanged;
            const auto handled=input.keyboard({type,e.keyCode,e.modifierFlags,
                                                type==kCGEventKeyDown && e.isARepeat,e.timestamp},
                                               owner.options,messages);
            if(handled && type==kCGEventFlagsChanged && NSEvent.pressedMouseButtons) input.pointer(messages);
            deliver(messages);
            return handled;
        }
        default:return false;
        }
    }
};

FocusPanel::FocusPanel():d(std::make_unique<Impl>(*this)){}
FocusPanel::~FocusPanel(){released={};d.reset();}
void FocusPanel::show(QRect where,QWindow* editor){
    if(d->opened || d->returningFocus) return;
    const auto top=NSMaxY(NSScreen.screens.firstObject.frame);
    d->frame=where;
    [d->panel setFrame:NSMakeRect(where.left(),top-where.y()-where.height(),where.width(),where.height()) display:NO];
    d->panel.level=NSPopUpMenuWindowLevel;
    d->surface.guarding=YES;
    [d->panel invalidateCursorRectsForView:d->surface];
    [d->panel makeFirstResponder:d->surface];
    d->restoreCoalescing=NSEvent.isMouseCoalescingEnabled;
    if(d->restoreCoalescing) NSEvent.mouseCoalescingEnabled=NO;
    d->opened=true;
    d->capture.start(desk::languageKey(options)!=0);
    QPointer<Impl> state=d.get();
    d->activated=[NSNotificationCenter.defaultCenter
        addObserverForName:NSApplicationDidBecomeActiveNotification object:NSApp queue:nil
        usingBlock:^(NSNotification*){
            if(!state || !state->opened) return;
            if(!state->panel.isKeyWindow && !NSApp.keyWindow && !NSApp.modalWindow)
                [state->panel makeKeyWindow];
            state->ready();
        }];
    d->switched=[NSWorkspace.sharedWorkspace.notificationCenter
        addObserverForName:NSWorkspaceDidActivateApplicationNotification object:nil queue:NSOperationQueue.mainQueue
        usingBlock:^(NSNotification* note){
            if(!state) return;
            NSRunningApplication* app=note.userInfo[NSWorkspaceApplicationKey];
            if(app.processIdentifier==getpid()) state->ready();
            else if(!ownsDesktop()) state->lost();
        }];
    d->takeFocus(editor);
}
bool FocusPanel::acquire(){
    if(!d->opened) return false;
    const auto focus=d->focus();
    if(!focus.ownsInput()) return false;
    if(d->mouse.active()) return true;
    const auto point=QPointF::fromCGPoint(NSEvent.mouseLocation);
    if(!d->frame.contains(desk::containingPoint(desktopPointer())) || !d->mouse.acquire(focus,point)){
        if(leave) leave();
        return false;
    }
    [d->surface.blank set];
    return true;
}
#ifdef WD_HANDOFF_CHECK
void FocusPanel::replayMotion(QPointF step){d->moved(step,false);}
#endif
void FocusPanel::hide(std::optional<QPoint> landing){
    if(!std::exchange(d->opened,false)) return;
    d->releasePointer(landing);
    d->input.reset();
    d->escape.invalidate();
}
bool FocusPanel::hidden() const {return d->mouse.active();}
bool FocusPanel::relative() const {return d->mouse.active();}
bool FocusPanel::key() const {return d->panel.isKeyWindow;}
bool FocusPanel::visible() const {return d->panel.isVisible;}
bool FocusPanel::foreground() const {return d->focus().ownsInput();}
double FocusPanel::drift() const {return d->mouse.drift();}
bool FocusPanel::exclusive() const {return d->capture.active();}
}
