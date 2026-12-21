// SPDX-License-Identifier: GPL-3.0-only
#include "quick_brightness_p.hpp"
#include "quick_brightness.hpp"
#include <QTimer>
#include <QRegularExpression>

namespace {
constexpr CGFloat width = 326, rowH = 64, inset = 18, headerH = 49, footerH = 52;

NSImage* symbol(NSString* name, CGFloat size) {
    auto image = [NSImage imageWithSystemSymbolName:name accessibilityDescription:nil];
    return [image imageWithSymbolConfiguration:
        [NSImageSymbolConfiguration configurationWithPointSize:size weight:NSFontWeightMedium]];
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
}

@implementation WDBrightnessView
- (BOOL)isFlipped { return YES; }
@end


@implementation WDBrightnessRow
- (instancetype)initWithFrame:(NSRect)frame {
    if ((self = [super initWithFrame:frame])) {
        _confirmed = -1;
        _name = label(NSMakeRect(inset,3,width-2*inset-60,19),13,NSFontWeightSemibold);
        _value = label(NSMakeRect(width-inset-60,4,60,18),12,NSFontWeightMedium);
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
        }
        _slider = [NSSlider sliderWithValue:0 minValue:0 maxValue:100 target:nil action:nil];
        _slider.frame = NSMakeRect(inset+25,24,width-2*inset-50,28);
        _slider.continuous = NO; // One DDC request on release, never one per mouse movement.
        _slider.altIncrementValue = 1;
        [self addSubview:_slider];
    }
    return self;
}
- (void)readback:(NSInteger)percent available:(BOOL)available {
    if (percent != _confirmed || !available) {
        _pending = NO;
        ++_revision;
    }
    _confirmed = percent;
    if (_pending) return;
    _slider.enabled = available && percent >= 0;
    _slider.doubleValue = MAX(0,percent);
    _value.stringValue = percent < 0 ? @"—" : [NSString stringWithFormat:@"%ld%%",(long)percent];
    _value.textColor = NSColor.secondaryLabelColor;
}
@end


@implementation WDBrightnessPopover
- (instancetype)initWithStatusItem:(BOOL)useItem {
    if ((self = [super init])) {
        if (useItem) _status = [NSStatusBar.systemStatusBar statusItemWithLength:NSSquareStatusItemLength];
        _status.button.image = symbol(@"display.2",15);
        _status.button.toolTip = @"Wireless Dock";
        [_status.button setAccessibilityLabel:@"Wireless Dock"];
        _status.button.target = self;
        _status.button.action = @selector(toggle:);
        [_status.button sendActionOn:NSEventMaskLeftMouseUp | NSEventMaskRightMouseUp];
        _rows = [NSMutableArray array];
        _popover = [NSPopover new];
        _popover.behavior = NSPopoverBehaviorTransient;
        auto controller = [NSViewController new];
        auto root = [[WDBrightnessView alloc] initWithFrame:NSMakeRect(0,0,width,160)];
        controller.view = root;
        auto heading = label(NSMakeRect(inset,15,230,22),15,NSFontWeightSemibold);
        heading.stringValue = @"Wireless Dock";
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
        _settings = [NSButton buttonWithTitle:@"Display Settings…" target:self action:@selector(settingsClicked:)];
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
- (void)shutdown {
    [_popover close];
    _status.button.target = nil;
    if (_status) [NSStatusBar.systemStatusBar removeStatusItem:_status];
    _panel = nullptr;
    _menu = nullptr;
}
- (void)more:(id)sender {
    [_popover close];
    if (!_menu) return;
    NSMenu* native = _menu->toNSMenu();
    [native popUpMenuPositioningItem:nil atLocation:NSMakePoint(0,NSMinY(_status.button.bounds)) inView:_status.button];
}
- (void)settingsClicked:(id)sender {
    [_popover close];
    _settingsAction->trigger();
}
- (void)connectionClicked:(id)sender {
    [_popover close];
    _connectionAction->trigger();
}
- (void)toggle:(id)sender {
    NSEvent* e = NSApp.currentEvent;
    if (e.type == NSEventTypeRightMouseUp || (e.modifierFlags & NSEventModifierFlagControl))
        [self more:sender];
    else if (_popover.shown) [_popover close];
    else [self present];
}
- (void)present {
    [self refresh];
    if (!_popover.shown) {
        [_popover showRelativeToRect:_status.button.bounds ofView:_status.button preferredEdge:NSRectEdgeMinY];
    }
}
- (void)changed:(NSSlider*)sender {
    auto row = (WDBrightnessRow*)sender.superview;
    if (!_panel || ![_rows containsObject:row] || !sender.enabled || row.pending) return;
    const auto role = QString::fromNSString(row.role);
    const int level = qBound(0,qRound(sender.doubleValue),100);
    const auto values = _panel->brightness();
    bool same = false;
    for (const auto& entry : _panel->settings()["monitors"].toList()) {
        const auto m = entry.toMap();
        if (m["role"] == role && m["screen"] == QString::fromNSString(row.screen)) same = true;
    }
    if (!same || _panel->busy() || !_panel->remoteAvailable() || !values.contains(role) ||
        values.value(role).toInt() == level) {
        [self refresh];
        return;
    }
    row.pending = YES;
    const auto request = ++row.revision;
    row.value.stringValue = [NSString stringWithFormat:@"%d%%",level];
    row.value.textColor = NSColor.controlAccentColor;
    sender.enabled = NO;
    _panel->requestBrightness(role,level);
    __weak WDBrightnessPopover* weakSelf = self;
    __weak WDBrightnessRow* weakRow = row;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 3*NSEC_PER_SEC),dispatch_get_main_queue(),^{
        WDBrightnessRow* updated = weakRow;
        if (updated && updated.pending && updated.revision == request) {
            updated.pending = NO;
            [weakSelf refresh];
        }
    });
}
- (void)refresh {
    if (!_panel) return;
    const bool live = _panel->remoteAvailable() && _panel->connected();
    const auto levels = _panel->brightness();
    const auto monitors = _panel->settings()["monitors"].toList();
    const bool classic = monitors.size()==3 && monitors[0].toMap()["role"]=="left" &&
                         monitors[1].toMap()["role"]=="center" && monitors[2].toMap()["role"]=="right";
    NSUInteger n = 0;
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
            row = [[WDBrightnessRow alloc] initWithFrame:NSMakeRect(0,n*rowH,width,rowH)];
            row.role = role.toNSString();
            row.screen = screen.toNSString();
            row.slider.target = self;
            row.slider.action = @selector(changed:);
            [_rows insertObject:row atIndex:n];
            [_content addSubview:row];
        }
        row.frame = NSMakeRect(0,n*rowH,width,rowH);
        row.name.stringValue = displayLabel(role,screen,int(n)+1,classic).toNSString();
        [row.slider setAccessibilityLabel:[row.name.stringValue stringByAppendingString:@" brightness"]];
        [row readback:levels.value(role,-1).toInt() available:!_panel->busy()];
        ++n;
    }
    while (_rows.count > n) {
        [_rows.lastObject removeFromSuperview];
        [_rows removeLastObject];
    }
    _message.hidden = n>0;
    _message.stringValue = _panel->busy() ? @"Connecting…" : !_panel->remoteAvailable() ?
        @"Waiting for PC" : live ? @"No active displays" : @"Displays disconnected";
    _scroll.hidden = n==0;
    const CGFloat screenH = (_status.button.window.screen ?: NSScreen.mainScreen).visibleFrame.size.height;
    const CGFloat bodyH = n ? MIN(n*rowH, MAX(2*rowH,screenH*0.65-headerH-footerH)) : 35;
    _scroll.frame = NSMakeRect(0,headerH,width,bodyH);
    _content.frame = NSMakeRect(0,0,width,n*rowH);
    const CGFloat bottom = headerH+bodyH;
    _divider.frame = NSMakeRect(inset,bottom,width-inset*2,1);
    _settings.frame = NSMakeRect(inset-2,bottom+10,165,31);
    _connection.title = live ? @"Disconnect" : @"Connect";
    _connection.enabled = _connectionAction->isEnabled() && !_panel->busy();
    _connection.frame = NSMakeRect(width-inset-96,bottom+12,100,28);
    _popover.contentSize = NSMakeSize(width,bottom+footerH);
}
@end

namespace wd {
struct QuickBrightness::Impl {
    __strong WDBrightnessPopover* pop = [[WDBrightnessPopover alloc] initWithStatusItem:YES];
    QTimer repaint;
};
QuickBrightness::QuickBrightness(ui::Panel& panel,QMenu& menu,QAction& settings,QAction& connection)
    : d(std::make_unique<Impl>()) {
    d->pop.panel = &panel;
    d->pop.menu = &menu;
    d->pop.settingsAction = &settings;
    d->pop.connectionAction = &connection;
    d->repaint.setSingleShot(true);
    connect(&d->repaint,&QTimer::timeout,this,[this]{ if(d->pop.popover.shown) sync(); });
    const auto changed = [this]{ d->repaint.start(0); };
    connect(&panel,&ui::Panel::brightnessChanged,this,changed);
    connect(&panel,&ui::Panel::stateChanged,this,changed);
    connect(&panel,&ui::Panel::draftChanged,this,changed);
    connect(&panel,&ui::Panel::devicesChanged,this,changed);
    connect(&connection,&QAction::changed,this,changed);
}
QuickBrightness::~QuickBrightness(){ [d->pop shutdown]; }
bool QuickBrightness::isVisible() const { return d->pop.popover.shown; }
void QuickBrightness::show(){ [d->pop present]; }
void QuickBrightness::sync(){ [d->pop refresh]; }
}
