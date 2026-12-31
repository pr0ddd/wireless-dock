// SPDX-License-Identifier: GPL-3.0-only
#include "quick_brightness_p.hpp"
#include "quick_brightness.hpp"
#include <QRegularExpression>

namespace {
constexpr CGFloat width = 340, rowH = 62, compactH = 36, inset = 18, headerH = 49, footerH = 52;

NSImage* symbol(NSString* name, CGFloat size) {
    auto image = [NSImage imageWithSystemSymbolName:name accessibilityDescription:nil];
    return [image imageWithSymbolConfiguration:
        [NSImageSymbolConfiguration configurationWithPointSize:size weight:NSFontWeightMedium]];
}
NSImage* trayIcon() {
    auto glyph = symbol(@"display.2",14) ?: symbol(@"display",14);
    NSImage* image = [NSImage imageWithSize:NSMakeSize(24,18) flipped:NO drawingHandler:^BOOL(NSRect rect) {
        const auto size = glyph.size;
        if (size.width <= 0 || size.height <= 0) return NO;
        const CGFloat scale = MIN(22 / size.width, 15 / size.height);
        const CGFloat w = size.width * scale, h = size.height * scale;
        [glyph drawInRect:NSMakeRect(NSMidX(rect)-w/2,NSMidY(rect)-h/2,w,h)];
        return YES;
    }];
    [image setTemplate:YES];
    return image;
}
NSTextField* label(NSRect frame, CGFloat size, CGFloat weight) {
    auto text = [NSTextField labelWithString:@""];
    text.frame = frame;
    text.font = [NSFont systemFontOfSize:size weight:weight];
    text.lineBreakMode = NSLineBreakByTruncatingTail;
    return text;
}
NSButton* iconButton(NSString* name, NSString* description, NSRect frame, id target, SEL action) {
    NSButton* button = [NSButton buttonWithImage:symbol(name,16) target:target action:action];
    button.frame = frame;
    button.bordered = NO;
    button.toolTip = description;
    [button setAccessibilityLabel:description];
    return button;
}
QString displayLabel(const QString& role, const QString& screen, int ordinal, bool classic) {
    if (classic) return role.left(1).toUpper()+role.mid(1);
    static const QRegularExpression windows(QStringLiteral("DISPLAY([0-9]+)$"),QRegularExpression::CaseInsensitiveOption);
    const auto match = windows.match(screen);
    if (match.hasMatch()) return "Display " + match.captured(1);
    return screen.isEmpty() ? QString("Display %1").arg(ordinal) : screen;
}
NSString* sessionStatus(const wd::ui::Panel& panel) {
    if (!panel.remoteAvailable()) return panel.canQueueConnection() && panel.busy()
        ? @"Waiting for PC · up to 5 minutes" : @"Waiting for PC";
    if (panel.desktopLocked())
        return panel.busy() && !panel.connected() ? @"Waiting for Windows to unlock" : @"Windows locked";
    if (panel.busy()) return panel.connected() ? @"Updating displays…" : @"Connecting…";
    return panel.connected() ? @"Connected" : @"Disconnected";
}
}

@implementation WDBrightnessView
- (BOOL)isFlipped { return YES; }
@end


@implementation WDBrightnessSlider
- (void)beginAdjustment { _trackingBrightness = YES; }
- (void)endAdjustment {
    if (!_trackingBrightness) return;
    _trackingBrightness = NO;
    if (self.enabled) [self sendAction:self.action to:self.target];
}
- (void)mouseDown:(NSEvent*)event {
    if (!self.enabled) return;
    [self beginAdjustment];
    [super mouseDown:event];
    [self endAdjustment];
}
@end

@implementation WDBrightnessRow
- (instancetype)initWithFrame:(NSRect)frame {
    if ((self = [super initWithFrame:frame])) {
        _name = label(NSMakeRect(inset,3,width-2*inset-94,19),13,NSFontWeightSemibold);
        _value = label(NSMakeRect(width-inset-88,4,88,18),12,NSFontWeightMedium);
        _value.font = [NSFont monospacedDigitSystemFontOfSize:12 weight:NSFontWeightMedium];
        _value.alignment = NSTextAlignmentRight;
        _value.textColor = NSColor.secondaryLabelColor;
        [self addSubview:_name];
        [self addSubview:_value];
        for (int i=0; i<2; ++i) {
            NSImageView* icon = [NSImageView imageViewWithImage:symbol(i ? @"sun.max.fill" : @"sun.min.fill",i ? 16 : 13)];
            icon.contentTintColor = NSColor.secondaryLabelColor;
            icon.frame = NSMakeRect(i ? width-inset-20 : inset,28,20,20);
            [self addSubview:icon];
            if (i) _bright = icon; else _dim = icon;
        }
        _slider = [[WDBrightnessSlider alloc] initWithFrame:NSMakeRect(inset+25,24,width-2*inset-50,28)];
        _slider.minValue = 0;
        _slider.maxValue = 100;
        _slider.continuous = YES;
        _slider.altIncrementValue = 1;
        [self addSubview:_slider];
    }
    return self;
}
- (void)readback:(NSInteger)percent available:(BOOL)available {
    const BOOL missing = percent < 0;
    _slider.enabled = available && !missing;
    _slider.hidden = _dim.hidden = _bright.hidden = missing;
    if (_slider.trackingBrightness && _slider.enabled) return;
    _slider.doubleValue = MAX(0,percent);
    _value.stringValue = missing ? @"Unavailable" : [NSString stringWithFormat:@"%ld%%",(long)percent];
    _value.toolTip = missing ? @"No brightness reading. Check DDC/CI in the monitor menu." : nil;
    _value.textColor = NSColor.secondaryLabelColor;
}
@end


@interface WDBrightnessPopover ()
@property(nonatomic,strong) id localClick;
@property(nonatomic,strong) id externalClick;
@end

@implementation WDBrightnessPopover
- (instancetype)initWithStatusItem:(BOOL)useItem {
    if ((self = [super init])) {
        if (useItem) {
            _status = [NSStatusBar.systemStatusBar statusItemWithLength:NSVariableStatusItemLength];
            [self configureButton:_status.button];
        }
        _rows = [NSMutableArray array];
        _popover = [NSPopover new];
        _popover.behavior = NSPopoverBehaviorTransient;
        _popover.delegate = self;
        auto controller = [NSViewController new];
        auto root = [[WDBrightnessView alloc] initWithFrame:NSMakeRect(0,0,width,160)];
        controller.view = root;
        auto heading = label(NSMakeRect(inset,15,230,22),15,NSFontWeightSemibold);
        heading.stringValue = @"Brightness";
        [root addSubview:heading];
        [root addSubview:iconButton(@"ellipsis.circle",@"More options",NSMakeRect(width-47,9,32,31),self,@selector(more:))];
        _scroll = [[NSScrollView alloc] initWithFrame:NSZeroRect];
        _scroll.drawsBackground = NO;
        _scroll.hasVerticalScroller = YES;
        _scroll.scrollerStyle = NSScrollerStyleOverlay;
        _scroll.autohidesScrollers = YES;
        _content = [[WDBrightnessView alloc] initWithFrame:NSZeroRect];
        _scroll.documentView = _content;
        [root addSubview:_scroll];
        _message = label(NSMakeRect(inset,headerH,width-inset*2,22),13,NSFontWeightRegular);
        _message.textColor = NSColor.secondaryLabelColor;
        [root addSubview:_message];
        _divider = [NSBox new];
        _divider.boxType = NSBoxSeparator;
        [root addSubview:_divider];
        _settings = [NSButton buttonWithTitle:@"Display Settings…" target:self action:@selector(openSettings)];
        _settings.bordered = NO;
        _settings.font = [NSFont systemFontOfSize:13];
        _settings.contentTintColor = NSColor.controlAccentColor;
        _settings.alignment = NSTextAlignmentLeft;
        [root addSubview:_settings];
        _connection = [NSButton buttonWithTitle:@"Connect" target:self action:@selector(connectionClicked:)];
        _connection.bezelStyle = NSBezelStyleRounded;
        _connection.controlSize = NSControlSizeSmall;
        [root addSubview:_connection];
        _popover.contentViewController = controller;
    }
    return self;
}
- (void)configureButton:(NSButton*)button {
    button.image = trayIcon();
    button.imagePosition = NSImageOnly;
    button.imageScaling = NSImageScaleProportionallyDown;
    button.target = self;
    button.action = @selector(toggle:);
    [button sendActionOn:NSEventMaskLeftMouseUp | NSEventMaskRightMouseUp];
    [button setAccessibilityLabel:@"Wireless Dock"];
    button.accessibilityCustomActions = @[
        [[NSAccessibilityCustomAction alloc] initWithName:@"Display Settings" target:self selector:@selector(openSettings)],
        [[NSAccessibilityCustomAction alloc] initWithName:@"Brightness" target:self selector:@selector(present)],
        [[NSAccessibilityCustomAction alloc] initWithName:@"More options" target:self selector:@selector(more:)]
    ];
}
- (BOOL)showsBrightnessOnClick {
    if (_panel && _panel->connected()) return YES;
    if (!_connectionAction) return NO;
    const auto command = _connectionAction->data().value<wd::TrayCommand>();
    return command == wd::TrayCommand::Disconnect || command == wd::TrayCommand::Undock;
}
- (void)refreshButton:(NSButton*)button {
    if (!button || !_panel || !_connectionAction) return;
    NSString* state = sessionStatus(*_panel);
    NSString* help = @"Right-click for settings";
    if ([self showsBrightnessOnClick])
        help = [@"Click for brightness and disconnect controls\n" stringByAppendingString:help];
    else if (_panel->canQueueConnection() && !_panel->busy() && !_panel->dirty())
        help = [@"Click to connect when the PC is ready\n" stringByAppendingString:help];
    else if (_connectionAction->isEnabled())
        help = [NSString stringWithFormat:@"Click to %@\n%@",_connectionAction->text().toLower().toNSString(),help];
    else if (!_panel->busy()) help = [@"Click to open settings\n" stringByAppendingString:help];
    NSString* tip = [NSString stringWithFormat:@"Wireless Dock · %@\n%@",state,help];
    if ([button.toolTip isEqualToString:tip]) return;
    button.toolTip = tip;
    [button setAccessibilityValue:state];
    [button setAccessibilityHelp:help];
}
- (void)handleMouseDownInWindow:(NSWindow*)window {
    if (!_popover.shown) return;
    if (window && (window == _popover.contentViewController.view.window || window == _status.button.window)) return;
    for (WDBrightnessRow* row in _rows)
        if (row.slider.trackingBrightness) return;
    [_popover close];
}
- (void)stopClickMonitoring {
    if (_localClick) [NSEvent removeMonitor:_localClick];
    if (_externalClick) [NSEvent removeMonitor:_externalClick];
    _localClick = _externalClick = nil;
    [NSNotificationCenter.defaultCenter removeObserver:self name:NSApplicationDidResignActiveNotification object:NSApp];
}
- (void)resignedActive:(NSNotification*)note {
    [self handleMouseDownInWindow:nil];
}
- (void)popoverDidShow:(NSNotification*)notification {
    [self stopClickMonitoring];
    const NSEventMask clicks=NSEventMaskLeftMouseDown|NSEventMaskRightMouseDown|NSEventMaskOtherMouseDown;
    __weak WDBrightnessPopover* owner=self;
    _localClick=[NSEvent addLocalMonitorForEventsMatchingMask:clicks handler:^NSEvent*(NSEvent* event){
        [owner handleMouseDownInWindow:event.window];
        return event;
    }];
    _externalClick=[NSEvent addGlobalMonitorForEventsMatchingMask:clicks handler:^(NSEvent*){
        [owner handleMouseDownInWindow:nil];
    }];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(resignedActive:)
        name:NSApplicationDidResignActiveNotification object:NSApp];
}
- (void)popoverDidClose:(NSNotification*)notification {
    [self stopClickMonitoring];
}
- (void)shutdown {
    [self stopClickMonitoring];
    _popover.delegate=nil;
    [_popover close];
    _status.button.target = nil;
    if (_status) [NSStatusBar.systemStatusBar removeStatusItem:_status];
    _panel = nullptr;
    _menu = nullptr;
    _settingsAction = _connectionAction = nullptr;
}
- (BOOL)openSettings {
    [_popover close];
    if (!_settingsAction || !_settingsAction->isEnabled()) return NO;
    _settingsAction->trigger();
    return YES;
}
- (BOOL)more:(id)sender {
    [_popover close];
    if (!_menu) return NO;
    NSMenu* native = _menu->toNSMenu();
    return [native popUpMenuPositioningItem:nil atLocation:NSMakePoint(0,NSMinY(_status.button.bounds)) inView:_status.button];
}
- (void)connectionClicked:(id)sender {
    [_popover close];
    if (_connectionAction && _connectionAction->isEnabled()) _connectionAction->trigger();
    else if (_panel && !_panel->busy()) [self openSettings];
    if (_panel && _panel->canQueueConnection() && _panel->busy()) [self present];
}
- (void)toggle:(id)sender {
    [self activateForEvent:NSApp.currentEvent];
}
- (void)activateForEvent:(NSEvent*)e {
    const bool mouse = e.type == NSEventTypeLeftMouseUp || e.type == NSEventTypeRightMouseUp;
    if (mouse && e.clickCount > 1) return;
    const auto flags = mouse ? e.modifierFlags : 0;
    const bool secondary = e.type == NSEventTypeRightMouseUp || (flags & NSEventModifierFlagControl);
    if (secondary) {
        if (flags & NSEventModifierFlagOption) [self more:nil];
        else [self openSettings];
    } else if ([self showsBrightnessOnClick] || (flags & NSEventModifierFlagOption)) {
        if (_popover.shown) [_popover close];
        else [self present];
    } else [self connectionClicked:nil];
}
- (BOOL)present {
    if (!_panel || !_status.button) return NO;
    [self refresh];
    if (!_popover.shown) {
        [_popover showRelativeToRect:_status.button.bounds ofView:_status.button preferredEdge:NSRectEdgeMinY];
    }
    return _popover.shown;
}
- (void)changed:(WDBrightnessSlider*)sender {
    auto row = (WDBrightnessRow*)sender.superview;
    if (!_panel || ![_rows containsObject:row] || !sender.enabled) return;
    const int level = qBound(0,qRound(sender.doubleValue),100);
    const auto role = QString::fromNSString(row.role);
    for (const auto& entry : _panel->settings()["monitors"].toList()) {
        const auto m = entry.toMap();
        if (m["role"] != role || m["screen"] != QString::fromNSString(row.screen)) continue;
        row.value.stringValue = [NSString stringWithFormat:@"%d%%",level];
        _panel->adjustBrightness(role,level,!sender.trackingBrightness);
        return;
    }
}
- (void)refresh {
    if (!_panel) return;
    const bool live = _panel->remoteAvailable() && _panel->connected();
    const auto levels = _panel->brightnessPreview();
    const auto monitors = _panel->settings()["monitors"].toList();
    const bool classic = monitors.size()==3 && monitors[0].toMap()["role"]=="left" &&
                         monitors[1].toMap()["role"]=="center" && monitors[2].toMap()["role"]=="right";
    NSUInteger n = 0;
    CGFloat height = 0;
    if (live) for (const auto& entry : monitors) {
        const auto m = entry.toMap();
        if (!m["enabled"].toBool() || !m["present"].toBool()) continue;
        const QString role=m["role"].toString(), screen=m["screen"].toString();
        WDBrightnessRow* row = n < _rows.count ? _rows[n] : nil;
        if (row && (![row.role isEqualToString:role.toNSString()] || ![row.screen isEqualToString:screen.toNSString()])) {
            [row removeFromSuperview];
            [_rows removeObjectAtIndex:n];
            row = nil;
        }
        if (!row) {
            row = [[WDBrightnessRow alloc] initWithFrame:NSMakeRect(0,height,width,rowH)];
            row.role = role.toNSString();
            row.screen = screen.toNSString();
            row.slider.target = self;
            row.slider.action = @selector(changed:);
            [_rows insertObject:row atIndex:n];
            [_content addSubview:row];
        }
        row.name.stringValue = displayLabel(role,screen,int(n)+1,classic).toNSString();
        row.name.toolTip = row.name.stringValue;
        [row.slider setAccessibilityLabel:[row.name.stringValue stringByAppendingString:@" brightness"]];
        [row readback:levels.value(role,-1).toInt() available:!_panel->busy()];
        const CGFloat h = row.slider.hidden ? compactH : rowH;
        row.frame = NSMakeRect(0,height,width,h);
        height += h;
        ++n;
    }
    while (_rows.count > n) {
        [_rows.lastObject removeFromSuperview];
        [_rows removeLastObject];
    }
    _message.hidden = n>0;
    _message.stringValue = live ? @"No active displays" : sessionStatus(*_panel);
    _scroll.hidden = n==0;
    const CGFloat screenH = (_status.button.window.screen ?: NSScreen.mainScreen).visibleFrame.size.height;
    const CGFloat bodyH = n ? MIN(height, MAX(2*rowH,screenH*0.65-headerH-footerH)) : 35;
    _scroll.frame = NSMakeRect(0,headerH,width,bodyH);
    _content.frame = NSMakeRect(0,0,width,height);
    const CGFloat bottom = headerH+bodyH;
    _divider.frame = NSMakeRect(inset,bottom,width-inset*2,1);
    _settings.frame = NSMakeRect(inset-2,bottom+10,165,31);
    _connection.title = _connectionAction->text().toNSString();
    _connection.enabled = _connectionAction->isEnabled();
    _connection.frame = NSMakeRect(width-inset-96,bottom+12,100,28);
    _popover.contentSize = NSMakeSize(width,bottom+footerH);
}
@end

namespace wd {
TrayCommand updateConnectionAction(QAction& action,const ui::Panel& panel,bool hostActive,bool pending) {
    const bool ready = panel.remoteAvailable() && panel.remoteLoaded();
    auto apply = [&](TrayCommand command, const QString& text, bool enabled=true) {
        action.setData(QVariant::fromValue(command));
        action.setText(text);
        action.setEnabled(enabled);
        return command;
    };
    if (pending) return apply(TrayCommand::Pending, "Working…", false);
    if (!ready && hostActive) return apply(TrayCommand::Undock, "Disconnect");
    if (panel.canQueueConnection()) {
        if (panel.busy()) return apply(TrayCommand::Cancel, "Cancel");
        if (!panel.dirty()) return apply(TrayCommand::Connect, "Connect");
    }
    if (!ready) return apply(TrayCommand::Offline, "Connect", false);
    if (panel.connected()) return apply(TrayCommand::Disconnect, "Disconnect");
    if (panel.busy()) return apply(TrayCommand::Cancel, "Cancel");
    if (hostActive) return apply(TrayCommand::Disconnect, "Disconnect");
    if (panel.dirty() || (!panel.desktopLocked() && !panel.validation().isEmpty()))
        return apply(TrayCommand::Review, "Review…");
    return apply(TrayCommand::Connect, "Connect");
}

struct QuickBrightness::Impl {
    __strong WDBrightnessPopover* pop = [[WDBrightnessPopover alloc] initWithStatusItem:YES];
    bool repaintPending = false;
};
QuickBrightness::QuickBrightness(ui::Panel& panel,QMenu& menu,QAction& settings,QAction& connection)
    : d(std::make_unique<Impl>()) {
    d->pop.panel = &panel;
    d->pop.menu = &menu;
    d->pop.settingsAction = &settings;
    d->pop.connectionAction = &connection;
    const auto changed = [this]{
        if (d->repaintPending) return;
        d->repaintPending = true;
        QMetaObject::invokeMethod(this,[this]{
            d->repaintPending = false;
            sync();
        },Qt::QueuedConnection);
    };
    connect(&panel,&ui::Panel::brightnessPreviewChanged,this,changed);
    connect(&panel,&ui::Panel::stateChanged,this,changed);
    connect(&panel,&ui::Panel::draftChanged,this,changed);
    connect(&panel,&ui::Panel::devicesChanged,this,changed);
    connect(&connection,&QAction::changed,this,changed);
    sync();
}
QuickBrightness::~QuickBrightness(){ [d->pop shutdown]; }
bool QuickBrightness::isVisible() const { return d->pop.popover.shown; }
void QuickBrightness::show(){ [d->pop present]; }
void QuickBrightness::sync(){
    [d->pop refreshButton:d->pop.status.button];
    if (isVisible()) [d->pop refresh];
}
}
