// SPDX-License-Identifier: GPL-3.0-only
#include "wd_ui.hpp"
#include "monitor_profile.hpp"
#include <QApplication>
#include <QDir>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

static QQuickItem* findItem(QQuickItem* root, const QString& id) {
    if (root->objectName() == id) return root;
    for (auto child : root->childItems())
        if (auto match = findItem(child, id)) return match;
    return nullptr;
}

static QVariantMap scene(int count, bool hybrid) {
    QVariantList screens, rows;
    QVariantMap levels;
    const QStringList roles = count == 2 ? QStringList{"center","right"} : QStringList{"left","center","right"};
    for (int i=0; i<count; ++i) {
        const auto role=roles.at(i);
        const bool portrait = count==3 && i==2;
        const auto name=QString("DISPLAY%1").arg(i+1);
        QVariantMap screen{{"name",name},{"label",name},{"serial",""},{"primary",role=="center"},
            {"width",portrait ? 1080:1920},{"height",portrait ? 1920:1080},{"orientation",portrait ? 90:0},
            {"refresh",i==0 ? 120:144},{"dpr",1.0}};
        auto m = wd::ui::monitor::defaultRow(role,count,screen);
        m["x"] = 1920 * (i-(count==3));
        m["y"] = portrait ? -420:0;
        m["source"] = hybrid && i == count-1 ? "windows":"mac";
        m["fps"] = role=="center" ? 120:60;
        m["bitrate"] = role=="center" ? 60000000:30000000;
        m["hidpi"] = role=="center";
        m["yuv444"] = role=="center";
        levels[role] = i == 0 ? 62 : i == 1 ? 48:54;
        screens << screen;
        rows << m;
    }
    QVariantMap laptop{{"width",1512},{"height",982},{"x",204},{"y",1080},{"enabled",true}};
    QVariantMap config{{"audio",true},{"volume",0.65},{"codec",2},{"outputId",""},{"macbook",laptop},{"monitors",rows}};
    return {{"profile","Studio"},{"screens",screens},{"config",config},{"outputs",QVariantList{}},{"brightness",levels}};
}

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM","offscreen");
    qputenv("QT_QUICK_BACKEND","software");
    qputenv("QT_SCALE_FACTOR","2");
    QApplication app(argc,argv);
    app.setApplicationName("WirelessDockGuide");
    QTemporaryDir preferences;
    if (!preferences.isValid()) return 1;
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,preferences.path());
    wd::ui::Panel panel(nullptr,true);
    panel.change("motion",false);
    panel.show();
    auto w=qobject_cast<QQuickWindow*>(panel.settingsWindow());
    w->resize(1160,810);
    auto click=[&](QString id){
        auto item=findItem(w->contentItem(),id);
        if (!item || !item->isVisible()) qFatal("Missing visual element %s",qPrintable(id));
        auto at=item->mapToScene(item->boundingRect().center()).toPoint();
        qInfo().noquote()<<id<<at;
        QTest::mouseClick(w,Qt::LeftButton,Qt::NoModifier,at);
        QTest::qWait(150);
    };
    auto shot=[&](QString name){
        QTest::qWait(200);
        const auto frame=w->grabWindow();
        if (frame.isNull() || !frame.save(name+".png")) qFatal("Cannot write image");
        qInfo().noquote()<<name<<frame.size();
    };
    auto setup=[&](int count,bool hybrid,const QString& name){
        if(!panel.loadRemote(scene(count,hybrid),true)) qFatal("Bad scene");
        panel.setRemoteAvailable(true);
        panel.setConnected(true);
        panel.setStatus("Connected");
        if (!panel.saveWorkspace(name,count==3 ? 3 : hybrid ? 1 : 2)) qFatal("Cannot prepare workspace: %s",qPrintable(panel.draftValidation()));
        const QVariantMap standard{{"hidpi",false},{"yuv444",false}};
        panel.setLiveFormats({{"center", QVariantMap{{"hidpi",true},{"yuv444",true}}},
                              {"left",standard},
                              {"right",hybrid ? QVariantMap{{"native",true},{"park",false}} : standard}});
        QTest::qWait(120);
    };
    auto before=scene(2,true);
    auto cfg=before["config"].toMap();
    auto screens=cfg["monitors"].toList();
    auto first=screens.at(0).toMap();
    first["source"]="windows";
    screens[0]=first;
    cfg["monitors"]=screens;
    before["config"]=cfg;
    if (!panel.loadRemote(before,true)) return 2;
    panel.setRemoteAvailable(true);
    panel.setStatus("PC available");
    shot("prepare");
    click("sourcePicker");
    shot("choose");
    QTest::keyClick(w,Qt::Key_Home);
    QTest::keyClick(w,Qt::Key_Return);
    shot("apply");
    panel.discard();
    if (!panel.loadRemote(scene(2,true),true)) return 3;
    shot("ready");
    setup(2,true,"Mac + PC");
    shot("displays");
    click("display1");
    shot("windows");
    click("sourcePicker");
    shot("select-source");
    QTest::keyClick(w,Qt::Key_Home);
    QTest::keyClick(w,Qt::Key_Return);
    shot("switch");
    panel.discard();
    setup(2,false,"Wide desk");
    shot("dual");
    panel.setConnected(false);
    panel.setLiveFormats({});
    panel.setStatus("PC available");
    shot("connect");
    setup(3,true,"Studio");
    click("display1");
    shot("studio");
    panel.change("dark",false);
    shot("light");
    panel.change("dark",true);
    w->resize(1160,892);
    click("tab2");
    panel.setControl("clipboard",1);
    panel.setControl("files",1);
    panel.setControl("switchKey",1);
    shot("input");
    panel.change("dark",false);
    shot("input-light");
    return 0;
}
