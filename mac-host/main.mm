// SPDX-License-Identifier: GPL-3.0-only
#import <ServiceManagement/ServiceManagement.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ApplicationServices/ApplicationServices.h>
#import <AppKit/NSApplication.h>
#include "host.hpp"
#include "panel_bridge.hpp"
#include <QApplication>
#include <QMenu>
#include "dock_application.hpp"
#include "workspace.hpp"
#include <QScreen>
#include <QInputDialog>
#include <QDesktopServices>
#include <QMessageBox>
#include <QPainter>
#include <QSocketNotifier>
#include <QActionGroup>
#include <QStyle>
#include <QFile>
#include <QDir>
#include <QStandardPaths>
#include <QLockFile>
#include <unistd.h>
#include <cstdio>
using namespace wd;

class Card final: public QWidget {
    int index;
    int paints=0;
    QTimer tick;
    void paintEvent(QPaintEvent*) override {
        ++paints;
        QPainter p(this);
        p.fillRect(rect(),QColor::fromHsv(196+index*52,140,80+index*60));
        p.setPen(Qt::white);
        p.setFont(QFont("Helvetica Neue",60,QFont::DemiBold));
        p.drawText(rect(),Qt::AlignCenter,QStringList{"Left","Center","Right"}[index]);
        int x=int((nowUs()/2000)%width());
        p.fillRect(x,0,20,height(),Qt::white);
    }
public:
    Card(int i,const QRect& r,uint32_t displayId=0):QWidget(nullptr,Qt::FramelessWindowHint|Qt::Tool|Qt::WindowStaysOnTopHint|Qt::WindowDoesNotAcceptFocus),index(i){
        setAttribute(Qt::WA_ShowWithoutActivating);
        setAttribute(Qt::WA_MacAlwaysShowToolWindow);
        if(displayId){
            auto poll=new QTimer(this);
            connect(poll,&QTimer::timeout,this,[this,displayId]{
                auto bounds=CGDisplayBounds(displayId);
                if(bounds.size.width<=0 || bounds.size.height<=0) return;
                QRect current(int(bounds.origin.x),int(bounds.origin.y),int(bounds.size.width),int(bounds.size.height));
                if(geometry()!=current) { qInfo()<<"Reposition"<<index<<geometry()<<current;setGeometry(current); }
                if(!isVisible()) show();
                qInfo()<<"paint count"<<index<<paints<<geometry()<<isVisible();
                paints=0;
            });
            poll->start(1000);
        }
        setGeometry(r);
        connect(&tick,&QTimer::timeout,this,[this]{update();});
        tick.setTimerType(Qt::PreciseTimer);
        tick.start(8);
        show();
    }
};
static int trial(QApplication& app,QStringList args){
    auto remote=QHostAddress(args.value(2));
    if(remote.isNull() || remote.protocol()!=QAbstractSocket::IPv4Protocol || remote.isMulticast() || remote==QHostAddress::AnyIPv4) return 2;
    Host host(true);
    host.borrowedCenter=args.contains("--borrow-center");
    host.useExisting=host.borrowedCenter || !args.contains("--native");
    host.autoPlacement=!args.contains("--layout");
    std::vector<std::unique_ptr<Card>> cards;
    bool started=false;
    int sessions=0;
    QObject::connect(&host,&Host::status,[&](QString msg){
        if(!msg.isEmpty()) qInfo().noquote()<<"Host"<<msg;
        if(!host.active() && args.contains("--reconnect") && sessions==1) return;
        if(!host.active()) QTimer::singleShot(0,&app,[&]{app.exit(started?0:3);});
    });
    QObject::connect(&host,&Host::displaysChanged,[&](QStringList screens){if(!screens.empty()){started=true;++sessions;qInfo()<<screens;}});
    if(!host.listen(remote)) return 3;
    QSocketNotifier pipe(STDIN_FILENO,QSocketNotifier::Read);
    QString pin;
    bool requested=false;
    QObject::connect(&pipe,&QSocketNotifier::activated,[&]{
        pipe.setEnabled(false);
        char buf[12]={};
        if(!fgets(buf,sizeof buf,stdin)) return app.exit(4);
        pin=QString::fromLatin1(buf).trimmed();
        if(requested) host.submitPin(pin);
    });
    QObject::connect(&host,&Host::pinRequested,[&](QString){requested=true;if(!pin.isEmpty())host.submitPin(pin);});
    if(host.useExisting && !host.borrowedCenter && !args.contains("--desktop")){
        int n=qBound(2,args.value(3).toInt(),3);
        auto screens=existingDisplays();
        for(int i=0;i<n;++i){
            const auto& d=screens.at(i).spec;
            cards.push_back(std::make_unique<Card>(i,QRect(d.x,d.y,d.width,d.height)));
        }
    }
    if(!host.useExisting && !args.contains("--desktop")){
        QObject::connect(&host,&Host::readyForTest,[&]{
            QTimer::singleShot(240,&host,[&]{
                int i=0;
                for(auto& d:host.activeScreens()){
                    auto bounds=CGDisplayBounds(d.id);
                    QRect r(int(bounds.origin.x),int(bounds.origin.y),int(bounds.size.width),int(bounds.size.height));
                    for(auto s:app.screens()) if(s->geometry()==r){
                        qInfo()<<"Local source"<<i<<r<<s->refreshRate()<<"Hz DPR"<<s->devicePixelRatio();
                        cards.push_back(std::make_unique<Card>(i,r,d.id));
                    }
                    ++i;
                }
            });
        });
    }
    fprintf(stdout,"PORT %d\n",int(host.port()));fflush(stdout);
    QTimer::singleShot(120000,&app,[&]{app.exit(6);});
    int rc=app.exec();
    cards.clear();
    host.shutdown();
    return rc;
}
static void launchAtLogin(bool enable){
    if(@available(macOS 13.0,*)){
        NSError* error=nil;
        SMAppService* service=SMAppService.mainAppService;
        if(enable) [service registerAndReturnError:&error];
        else [service unregisterAndReturnError:&error];
        if(error) QMessageBox::warning(nullptr,"Wireless Dock",QString::fromNSString(error.localizedDescription));
    }
}
int main(int argc,char** argv){
    DockApplication app(argc,argv);
    app.setQuitOnLastWindowClosed(false);
    app.setOrganizationName("WirelessDock");
    const bool release = [NSBundle.mainBundle.bundleIdentifier isEqualToString:@"local.wirelessdock.Host"];
    app.setApplicationName(release ? "WirelessDockHost" : "WirelessDockHostDev");
    const QString identityAccount = release ? QStringLiteral("host") : QStringLiteral("host-development");
    bool test=app.arguments().value(1)=="--trial";
    const bool checkPanel=app.arguments().contains("--check-panel");
    try{
        if(!QSslSocket::setActiveBackend("openssl")) throw std::runtime_error("Qt TLS OpenSSL plugin unavailable");
        if(checkPanel){
            if(!QSslSocket::supportsSsl()) return 4;
            qInfo().noquote()<<"Host variant"<<app.applicationName()<<identityAccount;
            ui::Panel editor(nullptr,true);
            editor.show();
            QTimer::singleShot(350,&app,&QCoreApplication::quit);
            return app.exec();
        }
        if(test) return trial(app,app.arguments());
        // Check for a second launch before requesting the Keychain item.
        // Both variants use the same listening port and cannot run together.
        const auto lockDir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/WirelessDock";
        if (!QDir().mkpath(lockDir)) throw std::runtime_error("Cannot create the host settings directory");
        QLockFile running(lockDir + "/host.lock");
        running.setStaleLockTime(0);
        if (!running.tryLock()) {
            if (running.error() == QLockFile::LockFailedError) return 0;
            throw std::runtime_error("Cannot lock the host settings directory");
        }
#ifdef WD_HANDOFF_CHECK
        // Honor the same single-instance lock before touching the cursor.
        if(app.arguments().value(1)=="--check-handoff"){
            extern int checkHandoff(QGuiApplication&);
            // Let AppKit finish launching before the test starts nested
            // event loops. The live host enters through the workspace poll.
            QTimer::singleShot(250,&app,[&app]{app.exit(checkHandoff(app));});
            return app.exec();
        }
#endif
        Host host(false, identityAccount);
        QSettings prefs;
        if(app.arguments().contains("--setup-brightness")){
            // Accessibility for the local brightness buttons does not imply
            // permission for the paired computer to inject remote input.
            prefs.setValue("viewOnly",true);
            prefs.setValue("brightnessKeys",true);
            prefs.sync();
        }
        QMenu menu;
        auto heading=menu.addAction("Wireless Dock  ·  Mac");
        heading->setEnabled(false);
        auto label=menu.addAction(QStringLiteral("Listening"));
        label->setEnabled(false);
        auto location=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        QDir().mkpath(location);
        auto trace=[location](QString line){
            QFile f(location+"/host.log");
            auto flags=QIODevice::WriteOnly | (f.size()>512*1024?QIODevice::Truncate:QIODevice::Append);
            if(f.open(flags)){
                f.write(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toUtf8()+" "+line.toUtf8()+"\n");
            }
        };
        ui::Panel editor(nullptr,true);
        QObject::connect(&host,&Host::streamFormatsChanged,&editor,&ui::Panel::setLiveFormats);
        editor.change("dark",prefs.value("panelDark",true).toBool());
        editor.change("motion",prefs.value("panelMotion",true).toBool());
        QObject::connect(&editor,&ui::Panel::draftChanged,&menu,[&]{
            const auto draft=editor.draft();
            for(auto key:{"dark","motion"}){
                const QString field=QString(key)=="dark"?"panelDark":"panelMotion";
                if(draft.contains(key) && prefs.value(field,true)!=draft[key]) prefs.setValue(field,draft[key]);
            }
        });
        if(app.arguments().contains("--workspace-sharing")){
            editor.setControl("clipboard",1);editor.setControl("files",1);editor.setControl("switchKey",1);
        }
        Workspace workspace(host,editor,menu);
        MacPanel dashboard(editor,[&](const QJsonObject& m){return host.sendPanel(m);});
        QObject::connect(&host,&Host::panelAvailable,&dashboard,&MacPanel::available);
        QObject::connect(&host,&Host::panelMessage,&dashboard,&MacPanel::receive);
        QObject::connect(&host,&Host::panelAvailable,&menu,[&](bool on){
            trace(on?"PC settings linked":"PC settings offline");
            if(!host.active()) label->setText(on?QStringLiteral("PC available"):QStringLiteral("Waiting for PC"));
        });
        auto openEditor=[&]{
            dashboard.reload();
            editor.show();
            if(@available(macOS 14,*)) [NSApp activate];
        };
        auto settingsAction=menu.addAction(QStringLiteral("Display Settings…"),openEditor);
        auto sessionAction=menu.addAction("");
        auto updateAction=[&]{
            const bool connected=editor.connected() || editor.busy() || host.active();
            sessionAction->setText(connected?QStringLiteral("Disconnect displays"):
                                             QStringLiteral("Connect displays"));
            sessionAction->setEnabled((editor.remoteAvailable() && editor.remoteLoaded()) || host.active());
        };
        QObject::connect(&editor,&ui::Panel::stateChanged,&menu,updateAction);
        QObject::connect(sessionAction,&QAction::triggered,&menu,[&]{
            if(!editor.remoteAvailable() && host.active()) host.undock();
            else dashboard.requestSession(!editor.connected() && !editor.busy());
        });
        if(app.arguments().contains("--show-settings")) prefs.setValue("showPanelOnce",true);
        auto showOnce=[&]{
            if(!prefs.value("showPanelOnce",false).toBool() || !editor.remoteAvailable() || !capture::screen_access()) return;
            prefs.remove("showPanelOnce");
            QTimer::singleShot(0,&menu,openEditor);
        };
        QObject::connect(&dashboard,&MacPanel::snapshotLoaded,&menu,[&]{
            trace(QString("Settings loaded: %1 PC displays, %2 audio outputs").arg(editor.displays().size()).arg(editor.outputs().size()));
            updateAction();
            showOnce();
        });
        QObject::connect(&dashboard,&MacPanel::accepted,&menu,[&]{trace("PC confirmed settings command");});
        QObject::connect(&host,&Host::deskMessage,&menu,[trace,&workspace](const QJsonObject& m){
            if(m["op"]=="available")
                trace(QString("Workspace input=%1 sharing=%2").arg(m["input"].toBool()).arg(m["sharing"].toBool()));
            else if(m["op"]=="entered") trace(workspace.focusStatus());
        });
        // Optional initial layout provisioning uses the normal validated panel
        // path, so reconnects and app restarts never replay an edit.
        const auto args=app.arguments();
        const int chosen=args.indexOf("--workspace");
        if(chosen>=0 || args.contains("--prepare-workspaces")){
            QObject::connect(&dashboard,&MacPanel::snapshotLoaded,&menu,[&,args,chosen]{
                QTimer::singleShot(0,&menu,[&,args,chosen]{
                    if(!editor.remoteLoaded() || !editor.remoteAvailable() || editor.busy() || editor.dirty()) return;
                    if(args.contains("--prepare-workspaces") && editor.workspaces().isEmpty()){
                        if(editor.macIndex()<2 || !editor.draftValidation().isEmpty() || !editor.saveWorkspace("Original",0)){
                            trace("Could not save initial workspace");return;
                        }
                        const QStringList names{"Work","Hybrid","Gaming","Windows"};
                        const auto rows=editor.draft()["monitors"].toList();
                        int side=-1;
                        for(int i=0;i<rows.size();++i)
                            if(i!=editor.centerIndex() && (side<0 || rows[i].toMap()["role"]=="left")) side=i;
                        for(int j=0;j<names.size();++j){
                            for(int i=0;i<rows.size();++i){
                                const bool pc=j==3 || (j==1 && i==side) || (j==2 && i==editor.centerIndex());
                                if(!rows[i].toMap()["enabled"].toBool()) editor.edit(i,"enabled",true);
                                editor.edit(i,"source",pc ? "windows" : "mac");
                                editor.edit(i,"macInput",true);
                                editor.edit(i,"suspend",false);
                            }
                            if(!editor.saveWorkspace(names[j],j+1)){
                                trace("Could not save workspace preset");editor.discard();return;
                            }
                        }
                        editor.loadWorkspace("Original");
                    }
                    if(chosen<0 || !editor.loadWorkspace(args.value(chosen+1))) return;
                    const bool start=args.contains("--connect") && !editor.connected();
                    if(!editor.dirty()){
                        if(start) dashboard.requestSession(true);
                        return;
                    }
                    if(start) QObject::connect(&dashboard,&MacPanel::accepted,&menu,[&]{
                        QTimer::singleShot(300,&menu,[&]{
                            if(!editor.connected() && !editor.dirty() && !editor.busy()) dashboard.requestSession(true);
                        });
                    },Qt::SingleShotConnection);
                    editor.apply();
                });
            },Qt::SingleShotConnection);
        }
        QObject::connect(&menu,&QMenu::aboutToShow,&menu,updateAction);
        updateAction();
        menu.addAction(QStringLiteral("Statistics…"),[&]{
            editor.showStats();
            if(@available(macOS 14,*)) [NSApp activate];
        });
        menu.addSeparator();
        auto access=menu.addAction("");
        access->setEnabled(false);
        auto refreshAccess=[&]{
            bool display=capture::screen_access(),control=AXIsProcessTrusted();
            access->setText(QStringLiteral("Screen recording %1   ·   Accessibility %2")
                            .arg(display?"✓":"—",control?"✓":"—"));
            trace(QString("Access screen=%1 input=%2").arg(display).arg(control));
        };
        QObject::connect(&menu,&QMenu::aboutToShow,refreshAccess);
        auto requestScreen=[&]{
            if(!capture::screen_access() && !CGRequestScreenCaptureAccess())
                QDesktopServices::openUrl(QUrl("x-apple.systempreferences:com.apple.preference.security?Privacy_ScreenCapture"));
            refreshAccess();
        };
        auto requestInput=[&]{
            if (!AXIsProcessTrusted()) {
                NSDictionary* options = @{(__bridge NSString*)kAXTrustedCheckOptionPrompt: @YES};
                AXIsProcessTrustedWithOptions((__bridge CFDictionaryRef)options);
            }
            refreshAccess();
        };
        bool requested=false;
        QObject::connect(&host,&Host::status,label,[&](QString text){
            trace(text);
            if(text.startsWith("Allow Screen Recording")){
                label->setText(QStringLiteral("Screen Recording permission required"));
                if(!requested){
                    requested=true;
                    QTimer::singleShot(0,&app,requestScreen);
                }
            }else label->setText(text);
        });
        auto screens=menu.addMenu(QStringLiteral("Displays"));
        QObject::connect(&host,&Host::layoutChanged,&app,trace);
        QMap<QString,QAction*> levels;
        QObject::connect(&host,&Host::displaysChanged,[screens,trace,&levels,&host](QStringList lines){
            screens->clear();
            levels.clear();
            if(!lines.isEmpty()) trace(lines.join(" | "));
            const auto outputs=host.outputs();
            for(int i=0;i<lines.size();++i){
                const auto& device=outputs.at(i);
                if(device.id) trace(QStringLiteral("Capture %1 display=%2 model=%3")
                    .arg(QString::fromStdString(device.spec.role)).arg(device.id)
                    .arg(CGDisplayModelNumber(device.id)));
                auto a=screens->addAction(lines[i]);
                a->setEnabled(false);
                a->setData(lines[i]);
                levels[QString::fromStdString(device.spec.role)]=a;
            }
        });
        QObject::connect(&host,&Host::brightnessChanged,&menu,[&](QString role,int percent){
            if(auto line=levels.value(role)){
                line->setText(line->data().toString()+(percent>=0 ? QString("  ·  ☀ %1%").arg(percent) : QString()));
                trace(QString("DDC %1 %2").arg(role).arg(percent));
            }
        });
        auto keys=menu.addAction(QStringLiteral("Brightness Keys Follow Focus"));
        keys->setCheckable(true);
        keys->setChecked(prefs.value("brightnessKeys",false).toBool());
        host.setBrightnessKeys(keys->isChecked() && AXIsProcessTrusted());
        QObject::connect(&host,&Host::brightnessReadyChanged,&menu,[&](bool ready){
            trace(QString("Brightness keys active=%1").arg(ready));
        });
        QObject::connect(keys,&QAction::triggered,[&](bool on){
            prefs.setValue("brightnessKeys",on);
            host.setBrightnessKeys(on && AXIsProcessTrusted());
            if(on) requestInput();
        });
        QTimer accessChanges;
        bool axGranted=AXIsProcessTrusted();
        trace(QString("Brightness keys enabled=%1 accessibility=%2 viewOnly=%3")
              .arg(keys->isChecked()).arg(axGranted).arg(prefs.value("viewOnly",false).toBool()));
        QObject::connect(&accessChanges,&QTimer::timeout,&menu,[&]{
            showOnce();
            const bool trusted=AXIsProcessTrusted();
            if(trusted==axGranted) return;
            axGranted=trusted;
            refreshAccess();
            host.setBrightnessKeys(trusted && keys->isChecked());
        });
        accessChanges.start(1500);
        auto edges=menu.addAction(QStringLiteral("Move Pointer Across MacBook Edges"));
        edges->setCheckable(true);
        edges->setChecked(prefs.value("sideEdges",true).toBool());
        host.setEdgeTransitions(edges->isChecked());
        QObject::connect(edges,&QAction::triggered,[&](bool on){
            prefs.setValue("sideEdges",on);
            host.setEdgeTransitions(on);
        });
        auto modes=menu.addMenu(QStringLiteral("Display Source"));
        QActionGroup source(modes);
        auto apply=[&](int i){host.useExisting=i==1;host.betterDisplay=i==2;};
        apply(prefs.value("source",0).toInt());
        QStringList names={QStringLiteral("Virtual Displays"),
            QStringLiteral("Existing Displays"),"BetterDisplay · Wireless Dock"};
        for(int i=0;i<names.size();++i){
            auto a=modes->addAction(names[i]);a->setCheckable(true);source.addAction(a);
            a->setChecked(prefs.value("source",0).toInt()==i);
            QObject::connect(a,&QAction::triggered,[&,i]{host.undock();apply(i);prefs.setValue("source",i);});
        }
        auto quality=menu.addMenu(QStringLiteral("Host FPS Limit"));
        QActionGroup rates(quality);
        host.maxFps=prefs.value("maxFps",240).toInt();
        // Preserve legacy host caps until the user removes one. New profiles
        // get their frame rates exclusively from Display Settings.
        quality->menuAction()->setVisible(host.maxFps < 240);
        for(int fps:{60,90,120,144,240}){
            auto a=quality->addAction(fps==240 ? QStringLiteral("Off") : QString::number(fps));a->setCheckable(true);rates.addAction(a);
            a->setChecked(fps==host.maxFps);
            QObject::connect(a,&QAction::triggered,[&,fps]{host.maxFps=fps;prefs.setValue("maxFps",fps);quality->menuAction()->setVisible(fps<240);});
        }
        menu.addSeparator();
        auto view=menu.addAction(QStringLiteral("View only"));
        view->setCheckable(true);view->setChecked(host.viewOnly=prefs.value("viewOnly",false).toBool());
        QObject::connect(view,&QAction::triggered,[&](bool on){host.viewOnly=on;prefs.setValue("viewOnly",on);host.undock();});
        menu.addAction(QStringLiteral("Screen Recording…"),requestScreen);
        menu.addAction(QStringLiteral("Accessibility…"),requestInput);
        auto login=menu.addAction(QStringLiteral("Open at login"));login->setCheckable(true);
        if(@available(macOS 13.0,*)) login->setChecked(SMAppService.mainAppService.status==SMAppServiceStatusEnabled);
        QObject::connect(login,&QAction::triggered,&launchAtLogin);
        menu.addSeparator();
        menu.addAction(QStringLiteral("Forget all clients"),[&]{
            if(QMessageBox::question(nullptr,"Wireless Dock",QStringLiteral("Remove all paired PCs?"))==QMessageBox::Yes) host.revoke();
        });
        menu.addAction(QStringLiteral("Quit"),&app,&QCoreApplication::quit);
        QInputDialog prompt;
        prompt.setWindowTitle("Wireless Dock");
        prompt.setTextEchoMode(QLineEdit::Password);
        QObject::connect(&host,&Host::pinRequested,[&](QString ip){
            prompt.setLabelText(QStringLiteral("PIN displayed on PC ")+ip);
            prompt.setTextValue({});prompt.show();prompt.raise();prompt.activateWindow();
        });
        QObject::connect(&prompt,&QDialog::finished,[&](int ok){host.submitPin(ok?prompt.textValue():QString());});
        QObject::connect(&host,&Host::pairingDone,&prompt,&QDialog::hide);
        QuickBrightness quick(editor,menu,*settingsAction,*sessionAction);
        app.brightness=&quick;
        if(app.pendingBrightness) QTimer::singleShot(180,&quick,&QuickBrightness::show);
        if(!host.listen()) throw std::runtime_error("TCP 49829 is busy");
        trace("Host ready");
        refreshAccess();
        if(app.arguments().contains("--setup") || app.arguments().contains("--setup-brightness")){
            QTimer::singleShot(300,&app,[&]{
                if(!capture::screen_access()){
                    requested=true;
                    requestScreen();
                }else if(app.arguments().contains("--setup-brightness")) requestInput();
            });
        }
        if(app.arguments().contains("--check-host")){
            qInfo()<<"Host listening, screen capture permission"<<capture::screen_access()<<"input permission"<<input::Host::permitted();
            QTimer::singleShot(1250,&app,&QCoreApplication::quit);
        }
        int rc=app.exec();
        host.shutdown();
        return rc;
    } catch(const std::exception& e){
        if(test || checkPanel) qCritical()<<e.what(); else QMessageBox::critical(nullptr,"Wireless Dock",e.what());
        return 2;
    }
}
