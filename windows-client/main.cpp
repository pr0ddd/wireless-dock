// SPDX-License-Identifier: GPL-3.0-only
#include "client.hpp"
#include "presence.hpp"
#include "rate_study.hpp"
#include "panel_bridge.hpp"
#include <QNetworkInterface>
#include <QNetworkDatagram>
#include <wd_ui.hpp>
#include <QApplication>
#include <QFile>
#include <QMessageBox>
#include <QStandardPaths>
#include <QLockFile>
#include <QDir>
#include <QScreen>
#ifdef Q_OS_WIN
#include <wd/monitor_brightness.hpp>
#include "workspace_receiver.hpp"
#endif
#include <cstdio>
#include <QKeyEvent>
class TrialEscape final : public QObject {
    bool eventFilter(QObject*,QEvent* e) override{
        if(e->type()==QEvent::KeyPress && static_cast<QKeyEvent*>(e)->key()==Qt::Key_Escape){
            QCoreApplication::exit(7);return true;
        }
        return false;
    }
};
using namespace wd;
constexpr int textCenterBps=150000000;
constexpr int textSideBps=75000000;

static int trial(QCoreApplication& app,QStringList args){
    // Intended for the local test driver. PIN travels only via the private process pipe.
    QString host=args.value(2);
    int port=args.value(3).toInt(),n=args.value(4).toInt(),fps=args.value(5).toInt(),seconds=args.value(6).toInt();
    bool borrowed=args.contains("--borrow-center");
    if(port<=0 || port>65535 || n<1 || n>3 || (borrowed && n!=1) || seconds<3 || seconds>180) return 2;
    QVariantList list;
    for(int i=0;i<n;++i){
        QString role=n==1?"center":QStringList{"left","center","right"}[i];
        bool portrait=i==2 && args.contains("--portrait");
        bool main=role=="center";
        const int bitrate=args.contains("--desk-rate") ? (main ? textCenterBps : textSideBps) : 45000000;
        list<<QVariantMap{{"yuv444",main && args.contains("--444")},{"hidpi",main && args.contains("--hidpi")},{"rotation",portrait?90:0},{"role",role},{"enabled",true},{"width",portrait?1080:1920},{"height",portrait?1920:1080},{"fps",fps},
             {"bitrate",bitrate},{"x",n==1?0:1920*(i-1)},{"y",portrait?-416:0}};
    }
    QVariantMap config{{"host",host},{"port",port},{"monitors",list},{"codec",2},{"borrowedCenter",borrowed},{"audio",!borrowed},{"viewOnly",true},{"grace",0}};
    bool reconnect=args.contains("--reconnect");
    if(reconnect) config["grace"]=10;
    bool screens=args.contains("--screens");
    config["fullscreen"]=screens;
    TrialEscape escape;
    if(screens || args.contains("--preview")) app.installEventFilter(&escape);
    Client client(true,screens || args.contains("--preview"));
    QObject::connect(&client,&Client::pin,[](QString pin){if(!pin.isEmpty()){fprintf(stdout,"PAIR %s\n",qPrintable(pin));fflush(stdout);}});
    QObject::connect(&client,&Client::offline,[&](QString why,bool){qWarning()<<why;app.exit(3);});
    QObject::connect(&client,&Client::stats,[](QString s){qInfo().noquote()<<s;});
    QObject::connect(&client,&Client::online,[&]{
        QTimer::singleShot(seconds*1000,&app,[&]{
            bool ok=client.verified();
            qInfo().noquote()<<client.summary()<<"verified="<<ok;
            if(ok && reconnect){
                reconnect=false;
                client.stop(false);
                QTimer::singleShot(1200,&app,[&]{
                    qInfo()<<"Resuming with paired certificate";
                    client.start(config,false);
                });
                return;
            }
            client.stop();
            QTimer::singleShot(200,&app,[&app,ok]{app.exit(ok?0:4);});
        });
    });
    QTimer::singleShot((seconds+42)*1000,&app,[&]{app.exit(5);});
    client.start(config,true);
    return app.exec();
}
int main(int argc,char** argv){
    bool test=argc>1 && QByteArray(argv[1])=="--trial";
    bool preview=argc>2 && (QByteArray(argv[argc-1])=="--preview" || QByteArray(argv[argc-1])=="--screens");
    std::unique_ptr<QCoreApplication> app;
    if(test && !preview) app=std::make_unique<QCoreApplication>(argc,argv);
    else {
        app=std::make_unique<QApplication>(argc,argv);
        QApplication::setQuitOnLastWindowClosed(false);
    }
    QCoreApplication::setOrganizationName("WirelessDock");
    QCoreApplication::setApplicationName("WirelessDockClient");
    try{
        if(!QSslSocket::setActiveBackend("openssl")) throw std::runtime_error("Qt TLS OpenSSL plugin unavailable");
        if(test) {
            qInstallMessageHandler([](QtMsgType,const QMessageLogContext&,const QString& msg){
                fprintf(stderr,"%s\n",msg.toUtf8().constData());fflush(stderr);
            });
            return trial(*app,app->arguments());
        }
        auto root=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        QDir().mkpath(root);
        QLockFile lock(root+"/client.lock");
        if(!lock.tryLock(0)) return 0;
        const bool agent=app->arguments().contains("--tray");
        // Explicit per-user provisioning for an already PIN-paired installation.
        if(app->arguments().contains("--allow-paired-mac")){
            QSettings store;
            const auto peer=store.value("trusted").toByteArray();
            if(peer.isEmpty()) return 3;
            store.setValue("workspacePeer",peer);
            if(app->arguments().contains("--allow-sharing")) store.setValue("sharingPeer",peer);
            store.sync();
            if(store.status()!=QSettings::NoError) return 4;
        }
        ui::Panel panel(nullptr,false,agent);
        // Create a separate comparison profile without modifying the current one.
        if(app->arguments().contains("--try-444")){
            const bool hidpi=app->arguments().contains("--hidpi");
            const QString name=hidpi ? "HEVC 4:4:4 + HiDPI" : "HEVC 4:4:4";
            if(panel.profiles().contains(name)) panel.selectProfile(name);
            else {
                if(!panel.saveAs(name)) throw std::runtime_error("Cannot create 4:4:4 comparison profile");
                panel.change("codec",2);
                const auto monitors=panel.draft()["monitors"].toList();
                for(int i=0;i<monitors.size();++i){
                    const auto row=monitors[i].toMap();
                    const bool center=row["role"].toString()=="center";
                    if(center){
                        panel.edit(i,"yuv444",true);
                        panel.edit(i,"hidpi",hidpi);
                    }
                    panel.edit(i,"bitrate",qMax(center ? textCenterBps : textSideBps,row["bitrate"].toInt()));
                }
            }
            if(!panel.apply()) throw std::runtime_error("Cannot apply 4:4:4 comparison profile");
        }
#ifdef Q_OS_WIN
        MonitorBrightness brightness;
#endif
        Client client;
#ifdef Q_OS_WIN
        desk::Receiver receiver(client,panel);
#endif
        DesktopPanel desktop(panel,[&client](const QJsonObject& m){return client.sendPanel(m);});
        QObject::connect(&client,&Client::panelAvailable,&desktop,&DesktopPanel::available);
        QObject::connect(&client,&Client::panelMessage,&desktop,&DesktopPanel::receive);
        QTimer retry,apply,discovery;
        QUdpSocket beacon;
        Presence presence;
        QMessageBox offer;
        offer.setWindowTitle("Wireless Dock");
        offer.setStandardButtons(QMessageBox::Yes|QMessageBox::No);
        offer.setDefaultButton(QMessageBox::No);
        offer.setModal(false);
        retry.setSingleShot(true);
        apply.setSingleShot(true);
        auto last=panel.settings();
        bool autoOn=!agent && last["autoConnect"].toBool();
        qint64 deadline=0;
        bool remapping=false;
        // Only a live session can request an inventory-driven reconnect.
        // A settings-only or manually disconnected client stays disconnected.
        QObject::connect(&client,&Client::selectedOutputRemoved,&panel,[&]{
            remapping=true;
        });
        auto connectNow=[&](bool manual){
            retry.stop();
            if(client.active()) return;
            if(remapping && !manual && nowUs()<deadline && !panel.validation().isEmpty()){
                // The old display disappeared before Windows exposed its
                // replacement. Keep the configured grace period bounded.
                retry.start(500);
                return;
            }
            remapping=false;
            if(!panel.validation().isEmpty()){panel.setBusy(false);panel.show();return panel.setStatus(panel.validation());}
            if(!manual && !client.trusted()) return;
            offer.hide();
            panel.setBusy(true);
            // A second hotplug can beat the debounce timer. Compare future
            // changes against what this connection actually requested.
            last=panel.settings();
            client.configure(last);
            client.start(last,manual);
        };
        auto stop=[&]{
            retry.stop();apply.stop();deadline=0;remapping=false;
            client.stop();
            panel.setConnected(false);panel.setBusy(false);panel.setStatus("Offline");
        };
        QObject::connect(&desktop,&DesktopPanel::startRequested,&panel,[&]{connectNow(false);});
        QObject::connect(&desktop,&DesktopPanel::stopRequested,&panel,stop);
        auto scan=[&]{
            if((!autoOn && !agent) || !client.trusted()) return;
            const auto cfg=panel.settings();
            if(agent){
                if(client.panelActive()) return;
                QString endpoint=client.currentAddress();
                if(endpoint.isEmpty()) endpoint=cfg["host"].toString().trimmed();
                if(!endpoint.isEmpty()) return client.openPanel(endpoint,cfg["port"].toUInt());
            }else if(client.active() || retry.isActive()){
                presence.seen(nowUs()/1000);
                return;
            }
            if(presence.expire(nowUs()/1000)) offer.hide();
            if(beacon.state()!=QAbstractSocket::BoundState && !beacon.bind(QHostAddress::AnyIPv4,0)) return;
            for(auto& iface:QNetworkInterface::allInterfaces()){
                auto flags=iface.flags();
                if(!flags.testFlag(QNetworkInterface::IsUp) || !flags.testFlag(QNetworkInterface::CanBroadcast)) continue;
                if(iface.type()!=QNetworkInterface::Ethernet && iface.type()!=QNetworkInterface::Wifi) continue;
                for(auto& net:iface.addressEntries()){
                    if(net.ip().protocol()!=QAbstractSocket::IPv4Protocol || net.broadcast().isNull()) continue;
                    beacon.writeDatagram("WD01?",net.broadcast(),cfg["port"].toUInt());
                }
            }
        };
        discovery.setInterval(4000);
        QObject::connect(&discovery,&QTimer::timeout,scan);
        QObject::connect(&beacon,&QUdpSocket::readyRead,[&]{
            while(beacon.hasPendingDatagrams()){
                auto d=beacon.receiveDatagram(100);
                if(!client.recognizes(d.data())) continue;
                auto cfg=panel.settings();
                if(d.senderPort()!=cfg["port"].toInt()) continue;
                const QHostAddress saved(cfg["host"].toString());
                if(!saved.isNull() && saved!=d.senderAddress()) continue;
                if(agent){
                    if(cfg["host"].toString().trimmed().isEmpty())
                        client.openPanel(d.senderAddress().toString(),d.senderPort());
                    continue;
                }
                if(!autoOn || client.active() || retry.isActive()) continue;
                if(!presence.seen(nowUs()/1000)) continue;
                offer.setText("Your MacBook is on this network. Connect your displays?");
                offer.setInformativeText(panel.profile());
                offer.show();
            }
        });
        QObject::connect(&offer,&QMessageBox::finished,[&](int result){
            if(result==QMessageBox::Yes && autoOn && presence.nearby && client.trusted() && !client.active())
                connectNow(false);
        });
        QObject::connect(&retry,&QTimer::timeout,[&]{connectNow(false);});
        QObject::connect(&panel,&ui::Panel::connectRequested,[&]{connectNow(true);});
        QObject::connect(&panel,&ui::Panel::disconnectRequested,stop);
        QObject::connect(&panel,&ui::Panel::forgetRequested,[&]{stop();client.forget();});
        auto trace=[&](const QString& message){
            QFile f(root+"/client.log");
            if(f.open(QIODevice::WriteOnly | (f.size()>524288 ? QIODevice::Truncate : QIODevice::Append)))
                f.write(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toUtf8()+" "+message.toUtf8()+"\n");
        };
#ifdef Q_OS_WIN
        receiver.diagnostics=[root](QString message){
            QFile f(root+"/client.log");
            if(f.open(QIODevice::WriteOnly | (f.size()>524288 ? QIODevice::Truncate : QIODevice::Append)))
                f.write(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toUtf8()+" "+message.toUtf8()+"\n");
        };
#endif
        auto report=[&](QString message){
            trace(message);
            panel.setStatus(message);
        };
        QObject::connect(&client,&Client::status,&panel,report);
        QObject::connect(&client,&Client::panelAvailable,&panel,[trace](bool on){
            trace(on?"Mac settings connected":"Mac settings offline");
        });
        QObject::connect(&client,&Client::stats,&panel,&ui::Panel::setStats);
        bool reportSurfaces=true;
        QObject::connect(&client,&Client::stats,&panel,[&](QString){
            if(!reportSurfaces || !client.running()) return;
            auto summary=client.summary();
            if(summary.contains("decoded=0 ")) return;
            QFile f(root+"/client.log");
            if(f.open(QIODevice::WriteOnly | QIODevice::Append)) f.write(summary.toUtf8()+"\n");
            reportSurfaces=false;
        });
        QObject::connect(&client,&Client::pin,&panel,[&](QString code){panel.setPin(code);if(!code.isEmpty())panel.show();});
        QObject::connect(&client,&Client::online,[&]{reportSurfaces=true;deadline=0;presence.seen(nowUs()/1000);panel.setBusy(false);panel.setConnected(true);});
        if(agent) QObject::connect(&client,&Client::online,&panel,scan);
#ifdef Q_OS_WIN
        bool brightnessInventoryChanged=false;
        auto bindBrightness=[&]{
            brightnessInventoryChanged=false;
            QStringList outputs;
            for(int i=0;i<client.screenCount();++i)
                outputs<<MonitorBrightness::deviceName(client.outputScreen(i));
            brightness.setScreens(outputs);
        };
        QObject::connect(&client,&Client::online,&brightness,bindBrightness);
        QObject::connect(&panel,&ui::Panel::devicesChanged,&brightness,[&]{
            if(client.running()) brightnessInventoryChanged=true;
        });
        QObject::connect(&client,&Client::screensReleased,&brightness,[&brightness,&panel,&brightnessInventoryChanged]{
            brightnessInventoryChanged=false;
            brightness.setScreens({});
            panel.clearBrightness();
        });
        QObject::connect(&client,&Client::brightnessStep,&brightness,&MonitorBrightness::adjust);
        QObject::connect(&panel,&ui::Panel::brightnessRequested,&brightness,[&](QString role,int percent){
            if(!client.running()) return;
            for(int i=0;i<client.screenCount();++i)
                if(client.screenRole(i)==role && client.outputScreen(i)) brightness.setPercent(i,percent);
        });
        auto displayLevel=[&](int i,int level){
            if(!client.running() || i<0 || i>=client.screenCount()) return;
            panel.setBrightness(client.screenRole(i),level);
            client.setBrightnessState(i,level);
        };
        QObject::connect(&brightness,&MonitorBrightness::changed,&client,[=](int i,int level){
            displayLevel(i,level);
        });
        QObject::connect(&brightness,&MonitorBrightness::failed,&client,[&,displayLevel](int i,QString why){
            displayLevel(i,-1);
            trace(QString("DDC track %1 unavailable: %2").arg(i).arg(why));
        });
#endif
        if(app->arguments().contains("--diagnose")){
            // Local, opt-in performance counters only. Keep at most two
            // segments and never write frame data or the paired profile.
            const auto path=root+"/performance.jsonl";
            QObject::connect(&client,&Client::measured,&panel,[path](QJsonObject row) {
                row["time"]=QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
                const auto data=json(row)+'\n';
                QFile log(path);
                constexpr qint64 limit=4*1024*1024;
                if(data.size()>limit) return;
                if(log.size()+data.size()>limit){
                    const QString archive=path+".previous";
                    if(QFile::exists(archive) && !QFile::remove(archive)) return;
                    if(!QFile::rename(path,archive)) return;
                }
                if(log.open(QIODevice::WriteOnly | QIODevice::Append)) log.write(data);
            });
        }
        if(app->arguments().contains("--measure-fps")){
            QObject::connect(&client,&Client::stats,&panel,[trace,remaining=30](QString report) mutable {
                if(remaining<=0) return;
                QStringList fps;
                for(const auto& line:report.split('\n')) if(line.startsWith("FPS ")) fps<<line.simplified();
                if(!fps.isEmpty()){ trace("Measured "+fps.join(" | ")); --remaining; }
            });
        }
        QObject::connect(&client,&Client::offline,[&](QString e,bool again){
            panel.setBusy(false);panel.setConnected(false);report(e);
            auto settings=panel.settings();
            if(!deadline && presence.nearby) deadline=nowUs()+1000000LL*settings["grace"].toInt();
            if(again && remapping){
                panel.setBusy(true);
                retry.start(650);
            }else if(again && nowUs()<deadline) retry.start(1250);
            else {
                remapping=false;
                panel.show();
                if(!agent && e.startsWith("Allow Screen Recording")){
                    QMessageBox::information(nullptr,"Wireless Dock","Pairing saved. Allow Screen Recording for Wireless Dock Host on the Mac. Restart the host if requested and click Connect again.");
                }
            }
        });
        QObject::connect(&client,&Client::shortcut,[&](input::Action a){
            using A=input::Action;
            if(a==A::ToggleControl) client.toggle();
            if(a==A::ToggleConnection){if(client.active() || retry.isActive())stop();else connectNow(true);}
            if(agent && (a==A::Settings || a==A::ToggleStats)){
                client.sendPanel({{"op","show"},{"statistics",a==A::ToggleStats}});
            }else if(a==A::Settings) panel.show();
            else if(a==A::ToggleStats) panel.showStats();
        });
        RateStudy study;
        QFile studyLog(root+"/rate-study.jsonl");
        QTimer studyLimit;
        studyLimit.setSingleShot(true);
        if(app->arguments().contains("--rate-study") && app->arguments().contains("--connect") &&
           study.begin(last)){
            if(!studyLog.open(QIODevice::Truncate|QIODevice::WriteOnly)) study.active=false;
            auto finishStudy=[&]{
                if(!study.active) return;
                study.active=false;
                client.setBitrates(panel.settings());
                studyLog.close();
                trace("Rate study stopped, using saved profile");
            };
            QObject::connect(&client,&Client::screensReleased,&studyLog,finishStudy);
            QObject::connect(&panel,&ui::Panel::applyRequested,&studyLog,finishStudy);
            QObject::connect(&panel,&ui::Panel::settingsChanged,&studyLog,finishStudy);
            QObject::connect(&studyLimit,&QTimer::timeout,&studyLog,finishStudy);
            studyLimit.start(115000);
            QObject::connect(&client,&Client::measured,&studyLog,[&,finishStudy](QJsonObject row){
                if(!study.active) return;
                row["sample"]=study.elapsed;
                row["block"]=study.block();
                row["include"]=study.include();
                row["time"]=QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
                const auto data=json(row)+'\n';
                if(studyLog.write(data)!=data.size() || !studyLog.flush()) return finishStudy();
                const auto options=study.next(panel.settings());
                if(!options.isEmpty()) client.setBitrates(options);
                if(!study.active){
                    studyLimit.stop();
                    studyLog.close();
                    trace("Rate study complete, using saved profile");
                }
            });
        }
        QObject::connect(&client,&Client::laptopSize,&panel,[&](int w,int h){
            panel.setMacSize(w,h);
            last["macbook"]=panel.settings()["macbook"];
            desktop.refresh();
        });
        auto topology=[](QVariantMap cfg){
            auto p=requestedProfile(cfg);
            QJsonArray rows;
            for(auto item:cfg.value("monitors").toList()){
                auto row=item.toMap();
                row.remove("bitrate");
                if(row["enabled"].toBool()) rows.append(QJsonObject::fromVariantMap(row));
            }
            p["tracks"]=rows;
            p["output"]=cfg["outputId"].toString();
            p["host"]=cfg["host"].toString();
            p["port"]=cfg["port"].toInt();
            return p;
        };
        QObject::connect(&panel,&ui::Panel::settingsChanged,[&]{apply.start(500);});
        QObject::connect(&panel,&ui::Panel::applyRequested,[&]{apply.start(0);});
        QObject::connect(&apply,&QTimer::timeout,[&]{
            auto options=panel.settings();
            // The profile can change during decoder/virtual display setup.
            // Compare against the actual session once setup has settled.
            if(client.active() && !client.running() && topology(options)!=topology(last)){
                apply.start(500);
                return;
            }
            const bool restart=client.running() && topology(options)!=topology(last);
#ifdef Q_OS_WIN
            // An unselected screen can hotplug without changing the streamed
            // profile. The DDC bindings were still invalidated by Windows.
            if(client.running() && !restart && brightnessInventoryChanged) bindBrightness();
#endif
            if(client.running() && onlyBitratesChanged(last,options)){
                client.setBitrates(options);
                last=options;
                return;
            }
            if(restart){
                remapping=true;
                deadline=nowUs()+1000000LL*qBound(0,options["grace"].toInt(),120);
                client.stop(false);
                panel.setConnected(false);
            }
            client.configure(options);
            if(restart){
                // Finish closing the previous channels before resuming the same
                // paired session. The host retains unchanged virtual displays.
                panel.setBusy(true);
                report("Applying display profile…");
                retry.start(350);
            }
            autoOn=!agent && options["autoConnect"].toBool();
            if((autoOn || agent) && !discovery.isActive()){discovery.start();scan();}
            if(!autoOn && !agent){
                discovery.stop();beacon.close();offer.hide();
                if(!client.active() && !retry.isActive()) presence={};
            }
            last=options;
        });
        client.configure(last);
        if(app->arguments().contains("--check-ui")){
            panel.show();
            QTimer::singleShot(1500,app.get(),[&]{
                app->exit(panel.validation().isEmpty() && !panel.displays().isEmpty()?0:9);
            });
            return app->exec();
        }
        if(autoOn || agent) discovery.start();
        if(app->arguments().contains("--connect") && client.trusted()) connectNow(false);
        else {if(!agent)panel.show();if(autoOn || agent)scan();}
        int rc=app->exec();
        client.closePanel();
        stop();
        return rc;
    } catch(const std::exception& e){
        if(test || app->arguments().contains("--check-ui")) qCritical()<<e.what();
        else QMessageBox::critical(nullptr,"Wireless Dock",e.what());
        return 2;
    }
}
