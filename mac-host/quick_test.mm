// SPDX-License-Identifier: GPL-3.0-only
#include "dock_application.hpp"
#include "quick_brightness_p.hpp"
#include <monitor_profile.hpp>
#include <QApplication>
#include <QTimer>
#include <cstdio>

#define EXPECT(expr) do { if (!(expr)) { std::fprintf(stderr,"Quick test %d: %s\n",__LINE__,#expr); return 1; } } while (false)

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
    auto pop=[[WDBrightnessPopover alloc] initWithStatusItem:app.arguments().contains("--show")];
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
    [pop refresh];
    EXPECT(pop.rows.count==3 && pop.message.hidden);
    EXPECT(pop.rows[1].slider.intValue==54 && pop.rows[1].slider.enabled);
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
    row.slider.intValue=68;
    [row.slider sendAction:row.slider.action to:row.slider.target];
    EXPECT(writes==1 && role=="center" && value==68 && row.pending);
    EXPECT(pop.rows[0].slider.intValue==61 && pop.rows[2].slider.intValue==62);
    panel.setBrightness("left",60);
    [pop refresh];
    EXPECT(row.pending && row.slider.intValue==68);
    panel.setBrightness("center",67);
    [pop refresh];
    EXPECT(!row.pending && row.slider.intValue==67 && row.slider.enabled);
    panel.setBusy(true);
    [pop refresh];
    EXPECT(!row.slider.enabled);
    panel.setBusy(false);
    panel.setBrightness("right",-1);
    [pop refresh];
    EXPECT(!pop.rows[2].slider.enabled && row.slider.enabled);
    EXPECT(panel.loadRemote(fixture(1),true));
    [pop refresh];
    EXPECT(pop.rows.count==1 && pop.rows[0].slider.intValue==61);
    [row.slider sendAction:row.slider.action to:row.slider.target];
    EXPECT(writes==1);
    EXPECT(panel.loadRemote(fixture(9),true));
    [pop refresh];
    EXPECT(pop.rows.count==9 && pop.scroll.frame.size.height<=pop.content.frame.size.height);
    pop.rows[8].slider.intValue=0;
    [pop.rows[8].slider sendAction:pop.rows[8].slider.action to:pop.rows[8].slider.target];
    EXPECT(writes==2 && role=="display9" && value==0);
    panel.setConnected(false);
    [pop refresh];
    EXPECT(!pop.rows.count && pop.scroll.hidden);
    [pop shutdown];
  }
}
