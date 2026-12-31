// SPDX-License-Identifier: GPL-3.0-only
#include "dock_application.hpp"
#include "quick_brightness_p.hpp"
#include <monitor_profile.hpp>
#include <QApplication>
#include <QTimer>
#include <cstdio>

#define EXPECT(expr) do { if (!(expr)) { std::fprintf(stderr,"Quick test %d: %s\n",__LINE__,#expr); return 1; } } while (false)

@interface WDTestPopover : WDBrightnessPopover
@property(nonatomic) int menus;
@property(nonatomic) int panels;
@end
@implementation WDTestPopover
- (BOOL)more:(id)sender { ++_menus; return YES; }
- (BOOL)present { ++_panels; return YES; }
@end

@interface WDTestBubble : NSPopover
@property(nonatomic) BOOL visibleForTest;
@end
@implementation WDTestBubble
- (BOOL)isShown { return _visibleForTest; }
- (void)close { _visibleForTest=NO; }
@end

static NSEvent* click(NSEventType type, NSEventModifierFlags flags=0, NSInteger count=1) {
    return [NSEvent mouseEventWithType:type location:NSZeroPoint modifierFlags:flags
        timestamp:0 windowNumber:0 context:nil eventNumber:0 clickCount:count pressure:0];
}

static QVariantMap fixture(int count);

static int checkIcon(NSImage* image, int scale) {
    const auto size = image.size;
    const NSInteger w = size.width*scale, h = size.height*scale;
    NSBitmapImageRep* rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nil pixelsWide:w pixelsHigh:h
        bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace
        bytesPerRow:0 bitsPerPixel:0];
    rep.size = size;
    [NSGraphicsContext saveGraphicsState];
    NSGraphicsContext.currentContext = [NSGraphicsContext graphicsContextWithBitmapImageRep:rep];
    [NSColor.clearColor setFill];
    NSRectFillUsingOperation(NSMakeRect(0,0,size.width,size.height), NSCompositingOperationCopy);
    [image drawInRect:NSMakeRect(0,0,size.width,size.height)];
    [NSGraphicsContext restoreGraphicsState];
    int coverage=0;
    for (NSInteger y=0;y<h;++y) for (NSInteger x=0;x<w;++x) {
        if ([rep colorAtX:x y:y].alphaComponent < 0.05) continue;
        EXPECT(x>0 && y>0 && x<w-1 && y<h-1);
        ++coverage;
    }
    EXPECT(coverage>w*h/8);
    return 0;
}

static int checkTray(wd::ui::Panel& panel) {
    using wd::TrayCommand;
    auto tray = [[WDTestPopover alloc] initWithStatusItem:NO];
    QAction settings,connection;
    tray.settingsAction = &settings;
    tray.connectionAction = &connection;
    tray.panel = &panel;
    auto button = [NSButton new];
    [tray configureButton:button];
    EXPECT(button.image && button.image.isTemplate && button.image.size.height<=18);
    EXPECT(checkIcon(button.image,1)==0 && checkIcon(button.image,2)==0);
    EXPECT(button.accessibilityCustomActions.count==3);
    int actions=0,opened=0;
    QObject::connect(&settings,&QAction::triggered,[&]{++opened;});
    QObject::connect(&connection,&QAction::triggered,[&]{++actions;});
    auto state=[&](bool active, bool pending=false) {
        const auto cmd=wd::updateConnectionAction(connection,panel,active,pending);
        [tray refreshButton:button];
        [tray refresh];
        return cmd;
    };
    EXPECT(state(false)==TrayCommand::Offline && !connection.isEnabled());
    [tray activateForEvent:click(NSEventTypeLeftMouseUp)];
    EXPECT(opened==1 && actions==0);
    panel.setCanQueueConnection(true);
    EXPECT(state(false)==TrayCommand::Connect && connection.isEnabled());
    EXPECT([button.toolTip containsString:@"when the PC is ready"]);
    panel.setBusy(true);
    EXPECT(state(false)==TrayCommand::Cancel && [tray.message.stringValue containsString:@"5 minutes"]);
    panel.setBusy(false);
    panel.setCanQueueConnection(false);
    EXPECT(state(true)==TrayCommand::Undock && connection.isEnabled());
    EXPECT([tray.connection.title isEqualToString:@"Disconnect"]);
    [tray activateForEvent:click(NSEventTypeLeftMouseUp)];
    EXPECT(actions==0 && tray.panels==1);
    tray.panels=0;
    auto offline = fixture(1);
    offline["screens"] = QVariantList{};
    EXPECT(panel.loadRemote(offline,true));
    panel.setRemoteAvailable(true);
    EXPECT(state(false)==TrayCommand::Review);
    panel.setDesktopLocked(true);
    EXPECT(state(false)==TrayCommand::Connect && [button.accessibilityValue isEqual:@"Windows locked"]);
    panel.setBusy(true);
    EXPECT(state(false)==TrayCommand::Cancel && [tray.message.stringValue containsString:@"unlock"]);
    panel.setBusy(false);
    panel.setDesktopLocked(false);
    EXPECT(panel.loadRemote(fixture(3),true));
    EXPECT(state(false)==TrayCommand::Connect && connection.isEnabled());
    EXPECT([button.toolTip containsString:@"Click to connect"]);
    [tray activateForEvent:click(NSEventTypeLeftMouseUp)];
    [tray activateForEvent:click(NSEventTypeLeftMouseUp,0,2)];
    EXPECT(actions==1 && !tray.panels);
    panel.setBusy(true);
    EXPECT(state(false,true)==TrayCommand::Pending && !connection.isEnabled());
    [tray activateForEvent:click(NSEventTypeLeftMouseUp)];
    EXPECT(actions==1 && opened==1);
    EXPECT(state(false)==TrayCommand::Cancel && connection.isEnabled());
    EXPECT([tray.connection.title isEqualToString:@"Cancel"] && tray.connection.enabled);
    [tray activateForEvent:click(NSEventTypeLeftMouseUp)];
    EXPECT(actions==2);
    panel.setBusy(false);
    panel.setConnected(true);
    EXPECT(state(true)==TrayCommand::Disconnect && [button.toolTip containsString:@"Click for brightness"]);
    EXPECT(![button.toolTip containsString:@"Option"]);
    EXPECT([button.accessibilityHelp containsString:@"settings"] && [button.accessibilityValue isEqual:@"Connected"]);
    [tray activateForEvent:click(NSEventTypeLeftMouseUp)];
    EXPECT(actions==2 && tray.panels==1 && opened==1);
    [tray activateForEvent:click(NSEventTypeLeftMouseUp,0,2)];
    EXPECT(actions==2 && tray.panels==1);
    [tray activateForEvent:click(NSEventTypeRightMouseUp)];
    [tray activateForEvent:click(NSEventTypeLeftMouseUp,NSEventModifierFlagControl)];
    [tray activateForEvent:click(NSEventTypeLeftMouseUp,NSEventModifierFlagOption)];
    [tray activateForEvent:click(NSEventTypeRightMouseUp,NSEventModifierFlagOption)];
    EXPECT(actions==2 && opened==3 && tray.menus==1 && tray.panels==2);
    [tray.connection sendAction:tray.connection.action to:tray.connection.target];
    EXPECT(actions==3 && opened==3);
    panel.setBusy(true);
    EXPECT(state(true,true)==TrayCommand::Pending && [button.toolTip containsString:@"Click for brightness"]);
    [tray activateForEvent:click(NSEventTypeLeftMouseUp)];
    EXPECT(actions==3 && tray.panels==3 && !tray.connection.enabled);
    panel.setBusy(false);
    EXPECT(state(true)==TrayCommand::Disconnect);
    [tray.settings sendAction:tray.settings.action to:tray.settings.target];
    EXPECT(opened==4);
    [tray shutdown];
    panel.setConnected(false);
    panel.setRemoteAvailable(false);
    return 0;
}

static QVariantMap fixture(int count) {
    QVariantList screens, rows;
    QVariantMap levels;
    const QStringList names{"left","center","right"};
    for (int i=0; i<count; ++i) {
        const auto role = count==1 ? QString("center") : i<3 ? names[i] : QString("display%1").arg(i+1);
        auto m = wd::ui::monitor::defaultRow(role,count);
        const auto name=QString("DISPLAY%1").arg(i+1);
        screens << QVariantMap{{"name",name},{"label",name},{"serial",""},{"primary",role=="center"},
                   {"width",1920},{"height",1080},{"orientation",0},{"refresh",120},{"dpr",1}};
        rows << m;
        levels[role] = i==0 ? 61 : i==1 ? 54 : 62;
    }
    QVariantMap laptop{{"width",1512},{"height",982},{"x",204},{"y",1080},{"enabled",false}};
    wd::ui::monitor::reflow(rows,laptop);
    QVariantMap config{{"audio",false},{"volume",1.0},{"codec",0},{"outputId",""},{"macbook",laptop},{"monitors",rows}};
    return {{"profile","test"},{"screens",screens},{"config",config},{"outputs",QVariantList{}},{"brightness",levels}};
}

int main(int argc,char** argv) {
  @autoreleasepool {
    wd::DockApplication app(argc,argv);
    app.setQuitOnLastWindowClosed(false);
    const auto id=QStringLiteral("local.wirelessdock.Host");
    EXPECT(wd::brightnessLink(QUrl("local.wirelessdock.host://brightness"),id));
    EXPECT(!wd::brightnessLink(QUrl("local.wirelessdock.host://brightness?value=5"),id));
    EXPECT(!wd::brightnessLink(QUrl("local.wirelessdock.host.development://brightness"),id));
    wd::ui::Panel panel(nullptr,true);
    QMenu menu;
    QAction settings,connection;
    menu.addAction(&settings);
    EXPECT(menu.toNSMenu()!=nil);
    // Only the isolated sandbox-to-host test installs this test bundle.
    if ([NSBundle.mainBundle.bundleIdentifier isEqualToString:@"local.wirelessdock.ControlsTest"]) {
        EXPECT(panel.loadRemote(fixture(3),true));
        panel.setRemoteAvailable(true);
        panel.setConnected(true);
        wd::QuickBrightness quick(panel,menu,settings,connection);
        app.brightness=&quick;
        if (app.pendingBrightness) QTimer::singleShot(180,&quick,&wd::QuickBrightness::show);
        QTimer poll;
        QObject::connect(&poll,&QTimer::timeout,&app,[&]{
            if (!quick.isVisible()) return;
            NSURL* dir=[NSBundle.mainBundle.bundleURL URLByDeletingLastPathComponent];
            NSURL* result=[dir URLByAppendingPathComponent:@"link-result.txt"];
            app.exit([@"shown" writeToURL:result atomically:YES encoding:NSUTF8StringEncoding error:nil] ? 0 : 1);
        });
        poll.start(100);
        QTimer::singleShot(6000,&app,[&]{app.exit(3);});
        return app.exec();
    }
    EXPECT(checkTray(panel)==0);
    const bool nativeCheck=app.arguments().contains("--check-popover");
    auto pop=[[WDBrightnessPopover alloc] initWithStatusItem:nativeCheck || app.arguments().contains("--show")];
    pop.panel=&panel;
    pop.settingsAction=&settings;
    pop.connectionAction=&connection;
    pop.menu=&menu;
    int writes=0, value=-1;
    QString role;
    QObject::connect(&panel,&wd::ui::Panel::brightnessRequested,[&](QString r,int v){
        ++writes; role=r; value=v;
    });
    [pop refresh];
    EXPECT(pop.rows.count==0 && !pop.message.hidden);
    EXPECT(panel.loadRemote(fixture(3),true));
    panel.setRemoteAvailable(true);
    panel.setConnected(true);
    wd::updateConnectionAction(connection,panel,true,false);
    [pop refresh];
    EXPECT(pop.rows.count==3 && pop.message.hidden);
    EXPECT(pop.rows[1].slider.intValue==54 && pop.rows[1].slider.enabled);
    if(nativeCheck){
        auto outside=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,100,100)
            styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
        pop.popover.animates=NO;
        QTimer::singleShot(100,&app,[&]{
            if (![pop present]) app.exit(4);
        });
        QTimer::singleShot(420,&app,[&]{
            if(!pop.popover.shown) {app.exit(5);return;}
            auto row=pop.rows[1];
            [row.slider beginAdjustment];
            for(int level : {27,41,74,63}){
                row.slider.intValue=level;
                [row.slider sendAction:row.slider.action to:row.slider.target];
                [pop refresh];
                if(![row.value.stringValue isEqualToString:[NSString stringWithFormat:@"%d%%",level]]){
                    app.exit(6);return;
                }
            }
            [row.slider endAdjustment];
            if (!pop.popover.shown || value!=63) {app.exit(7);return;}
            auto event=[NSEvent mouseEventWithType:NSEventTypeLeftMouseDown location:NSMakePoint(5,5)
                modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:outside.windowNumber
                context:nil eventNumber:11 clickCount:1 pressure:1];
            [NSApp sendEvent:event];
        });
        QTimer::singleShot(730,&app,[&]{
            if(pop.popover.shown) {app.exit(8);return;}
            if(![pop present]) {app.exit(9);return;}
            [pop handleMouseDownInWindow:nil];
        });
        QTimer::singleShot(1000,&app,[&]{app.exit(pop.popover.shown?10:0);});
        const auto result=app.exec();
        [pop shutdown];
        return result;
    }
    if(app.arguments().contains("--show")){
        QTimer::singleShot(200,&app,[&]{[pop present];});
        QTimer::singleShot(900,&app,[&]{
            if (!pop.popover.shown) {app.exit(2);return;}
            if (!qEnvironmentVariableIsSet("WD_UI_SCREENSHOTS")) return;
            auto view=pop.popover.contentViewController.view;
            auto rep=[view bitmapImageRepForCachingDisplayInRect:view.bounds];
            [view cacheDisplayInRect:view.bounds toBitmapImageRep:rep];
            NSData* png=[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
            app.exit([png writeToFile:@"quick-preview.png" atomically:YES] ? 0 : 3);
        });
        QTimer::singleShot(15000,&app,&QCoreApplication::quit);
        return app.exec();
    }
    auto row=pop.rows[1];
    EXPECT(pop.popover.delegate==pop);
    auto real=pop.popover;
    auto bubble=[WDTestBubble new];
    auto content=[NSViewController new];
    auto window=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,180,120)
        styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:YES];
    content.view=window.contentView;
    bubble.contentViewController=content;
    pop.popover=bubble;
    bubble.visibleForTest=YES;
    [pop handleMouseDownInWindow:window];
    EXPECT(bubble.shown);
    [row.slider beginAdjustment];
    [pop handleMouseDownInWindow:nil];
    EXPECT(bubble.shown);
    [row.slider endAdjustment];
    [pop handleMouseDownInWindow:nil];
    EXPECT(!bubble.shown);
    bubble.visibleForTest=YES;
    auto outside=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,100,100)
        styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:YES];
    [pop handleMouseDownInWindow:outside];
    EXPECT(!bubble.shown);
    pop.popover=real;
    EXPECT(row.slider.continuous);
    [row.slider beginAdjustment];
    for (int level : {55, 62, 100, 0, 68}) {
        row.slider.intValue=level;
        [row.slider sendAction:row.slider.action to:row.slider.target];
        [pop refresh];
        EXPECT(writes==1 && value==55 && row.slider.intValue==level);
        auto expected=[NSString stringWithFormat:@"%d%%",level];
        EXPECT([row.value.stringValue isEqualToString:expected]);
    }
    [row.slider endAdjustment];
    EXPECT(writes==2 && role=="center" && value==68);
    EXPECT(pop.rows[0].slider.intValue==61 && pop.rows[2].slider.intValue==62);
    panel.setBrightness("left",60);
    [pop refresh];
    EXPECT(row.slider.intValue==68);
    panel.setBrightness("center",67);
    [pop refresh];
    EXPECT(row.slider.intValue==68 && row.slider.enabled);
    panel.setBrightness("center",68);
    [pop refresh];
    EXPECT(row.slider.intValue==68 && row.slider.enabled);
    panel.adjustBrightness("center",35,false);
    panel.adjustBrightness("center",68,true);
    EXPECT(writes==4 && role=="center" && value==68);
    panel.setBusy(true);
    [pop refresh];
    EXPECT(!row.slider.enabled);
    panel.setBusy(false);
    panel.setBrightness("right",-1);
    [pop refresh];
    EXPECT(!pop.rows[2].slider.enabled && row.slider.enabled);
    EXPECT(pop.rows[2].slider.hidden && !row.slider.hidden && pop.rows[2].frame.size.height<row.frame.size.height);
    EXPECT([pop.rows[2].value.stringValue isEqualToString:@"Unavailable"]);
    panel.setBrightness("right",45);
    [pop refresh];
    EXPECT(!pop.rows[2].slider.hidden && pop.rows[2].slider.intValue==45);
    EXPECT(panel.loadRemote(fixture(1),true));
    [pop refresh];
    EXPECT(pop.rows.count==1 && pop.rows[0].slider.intValue==61);
    [row.slider sendAction:row.slider.action to:row.slider.target];
    EXPECT(writes==4);
    EXPECT(panel.loadRemote(fixture(9),true));
    [pop refresh];
    EXPECT(pop.rows.count==9 && pop.scroll.frame.size.height<=pop.content.frame.size.height);
    pop.rows[8].slider.intValue=0;
    [pop.rows[8].slider sendAction:pop.rows[8].slider.action to:pop.rows[8].slider.target];
    EXPECT(writes==5 && role=="display9" && value==0);
    panel.setConnected(false);
    [pop refresh];
    EXPECT(!pop.rows.count && pop.scroll.hidden);
    [pop shutdown];
  }
}
