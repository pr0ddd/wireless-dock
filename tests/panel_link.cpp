// SPDX-License-Identifier: GPL-3.0-only
#include "panel_bridge.hpp"
#include "transport.hpp"
#include <QApplication>
#include <QTemporaryDir>
#include <cstdio>

using namespace wd;
#define CHECK(expr) do { if(!(expr)){std::fprintf(stderr,"panel link check %d: %s\n",__LINE__,#expr);return 1;} } while(false)

int main(int argc,char** argv){
    qputenv("QT_QPA_PLATFORM","offscreen");
    qputenv("QT_QUICK_BACKEND","software");
    QApplication app(argc,argv);
    QTemporaryDir preferences;
    CHECK(preferences.isValid());
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,preferences.path());
    CHECK(QSslSocket::setActiveBackend("openssl"));
    // Both endpoints use temporary test identities. Only the inventory and
    // media profile traverse the loopback link. No physical display control.
    ui::Panel pc(nullptr,false,true),mac(nullptr,true);
    pc.change("host","test-local.invalid");
    CHECK(pc.apply());
    {
        int starts=0;
        DesktopPanel agent(pc,[](QJsonObject){return true;});
        QObject::connect(&agent,&DesktopPanel::startRequested,&pc,[&]{++starts;});
        agent.available(true); // ordinary --tray must stay idle
        CHECK(starts==0);
        agent.available(false);
        agent.startOnFirstLink(QDeadlineTimer(startupTimeoutMs(1)));
        CHECK(starts==0);
        agent.available(true);
        CHECK(starts==1);
        agent.available(false);
        agent.available(true); // reconnection cannot replay a launch command
        CHECK(starts==1);
        agent.available(false);
        agent.startOnFirstLink(QDeadlineTimer(0));
        agent.available(true);
        CHECK(starts==1);
    }
    auto a=pairing::loadIdentity("panel-mac",true);
    auto b=pairing::loadIdentity("panel-pc",true);
    Link server(a,&app),client(b,&app);
    Listener listener;
    listener.handle=[&](qintptr fd){server.accept(fd);};
    CHECK(listener.listen(QHostAddress::LocalHost));
    bool privateData=false;
    DesktopPanel desktop(pc,[&](QJsonObject m){
        const auto bytes=json(m);
        privateData|=bytes.contains("test-local.invalid") || bytes.contains("hotkeys");
        return client.send(WD_PANEL,bytes);
    });
    MacPanel editor(mac,[&](QJsonObject m){return server.send(WD_PANEL,json(m));});
    QObject::connect(&client,&Link::connected,&app,[&]{
        if(client.cert()==a.cert) client.send(WD_HELLO,"panel-v1");
    });
    QObject::connect(&server,&Link::received,&app,[&](Frame h,QByteArray bytes){
        if(server.cert()!=b.cert) return;
        if(h.type==WD_HELLO && bytes=="panel-v1"){
            editor.available(true);
            server.send(WD_HELLO,"panel-v1");
        }else if(h.type==WD_PANEL) editor.receive(object(bytes));
    });
    QObject::connect(&client,&Link::received,&app,[&](Frame h,QByteArray bytes){
        if(client.cert()!=a.cert) return;
        if(h.type==WD_HELLO && bytes=="panel-v1") desktop.available(true);
        else if(h.type==WD_PANEL) desktop.receive(object(bytes));
    });
    QObject::connect(&desktop,&DesktopPanel::startRequested,&pc,[&]{
        if(pc.desktopLocked()){pc.setBusy(true);return;}
        pc.setConnected(true);pc.setBrightness("center",60);
    });
    QObject::connect(&desktop,&DesktopPanel::stopRequested,&pc,[&]{pc.setBusy(false);pc.setConnected(false);});
    QObject::connect(&pc,&ui::Panel::brightnessRequested,&app,[&](QString role,int amount){
        pc.setBrightness(role,amount);
    });
    auto until=[](auto ready){
        QDeadlineTimer deadline(2500);
        while(!ready() && !deadline.hasExpired()) QCoreApplication::processEvents(QEventLoop::AllEvents,15);
        return ready();
    };
    {
        ui::Panel other(nullptr,true);
        MacPanel shortWait(other,[](const QJsonObject&){return false;},std::chrono::milliseconds(30));
        shortWait.setTrustedPeers({"pc"});
        CHECK(other.canQueueConnection());
        other.toggle();
        CHECK(other.busy() && !shortWait.requestPending());
        CHECK(until([&]{return !other.busy();}) && other.status()=="Connection request expired");
    }
    editor.setTrustedPeers({"pc","second"});
    mac.toggle();
    CHECK(!mac.busy() && !mac.canQueueConnection());
    editor.setTrustedPeers({"pc"});
    mac.toggle();
    CHECK(mac.canQueueConnection() && mac.busy() && !editor.requestPending());
    editor.setTrustedPeers({"other"});
    CHECK(!mac.busy());
    editor.setTrustedPeers({"pc"});
    mac.toggle();
    mac.toggle();
    CHECK(!mac.busy() && !editor.requestPending());
    mac.toggle();
    editor.available(false);
    CHECK(mac.busy() && !editor.requestPending());
    client.dial("127.0.0.1",listener.serverPort());
    CHECK(until([&]{return mac.remoteLoaded();}));
    CHECK(until([&]{return mac.connected() && !editor.requestPending();}));
    CHECK(!mac.canQueueConnection());
    editor.requestSession(false);
    CHECK(until([&]{return !mac.connected() && !editor.requestPending();}));
    editor.available(false);
    editor.available(true);
    editor.reload();
    CHECK(until([&]{return mac.remoteAvailable();}));
    CHECK(!mac.connected() && !privateData && mac.displays()==pc.displays());
    editor.requestSession(true);
    CHECK(editor.requestPending());
    editor.requestSession(false);
    CHECK(until([&]{return !editor.requestPending();}));
    CHECK(!mac.connected() && !pc.connected() && !mac.busy());
    desktop.setDesktopLocked(true);
    CHECK(until([&]{return mac.desktopLocked() && mac.status()=="Windows locked";}));
    mac.toggle();
    CHECK(editor.requestPending());
    CHECK(until([&]{return !editor.requestPending() && mac.busy() && !mac.connected() &&
                            mac.status()=="Waiting for Windows to unlock…";}));
    mac.toggle();
    CHECK(until([&]{return !editor.requestPending() && !mac.busy() && !pc.busy();}));
    desktop.setDesktopLocked(false);
    CHECK(until([&]{return !mac.desktopLocked() && !mac.connected();}));
    editor.requestSession(true);
    CHECK(until([&]{return mac.connected() && mac.brightness().value("center").toInt()==60;}));
    desktop.setDesktopLocked(true);
    CHECK(until([&]{return mac.connected() && mac.desktopLocked() && mac.status()=="Windows locked";}));
    desktop.setDesktopLocked(false);
    CHECK(until([&]{return !mac.desktopLocked() && mac.status()=="Connected";}));
    int retries=0;
    QObject::connect(&desktop,&DesktopPanel::retryRequested,&pc,[&]{
        ++retries;
        pc.setIssues({});
    });
    pc.setIssues({{"center","Center unavailable"}});
    CHECK(until([&]{return mac.issues()["center"]=="Center unavailable";}));
    CHECK(mac.connected() && mac.status()=="Center unavailable" && !mac.dirty());
    mac.retryOutputs();
    CHECK(until([&]{return retries==1 && !mac.busy() && mac.issues().isEmpty();}));
    CHECK(pc.connected() && mac.connected() && !mac.dirty());
    bool busyAtSave = false;
    auto queuedUpdate=QObject::connect(&pc, &ui::Panel::applyRequested, &app, [&] {
        QMetaObject::invokeMethod(&pc, [&]{ pc.setBusy(true); }, Qt::QueuedConnection);
    });
    auto saved=QObject::connect(&editor, &MacPanel::accepted, &app, [&]{
        busyAtSave = mac.busy();
    });
    mac.selectBitrate(1);
    CHECK(mac.dirty() && mac.apply());
    CHECK(until([&]{return !editor.requestPending();}));
    CHECK(busyAtSave && !mac.dirty());
    QObject::disconnect(queuedUpdate);
    QObject::disconnect(saved);
    pc.setBusy(false);
    CHECK(until([&]{return !mac.busy() && !mac.dirty() && pc.bitrateIndex()==1;}));
    const auto previous = pc.settings()["monitors"].toList();
    mac.setRates(-1,120,60);
    CHECK(mac.dirty() && mac.apply());
    CHECK(until([&]{return !mac.busy() && !mac.dirty();}));
    const auto applied = pc.settings()["monitors"].toList();
    for (int i = 0; i < applied.size(); ++i) {
        auto expected = previous.at(i).toMap();
        if (expected["enabled"].toBool()) {
            expected["fps"] = 120;
            expected["bitrate"] = 60000000;
        }
        CHECK(applied.at(i).toMap() == expected);
    }
    CHECK(pc.settings()["host"]=="test-local.invalid");
    mac.requestBrightness("center",66);
    CHECK(until([&]{return mac.brightness()["center"]==66;}));
    pc.setStats("FPS render 120");
    CHECK(until([&]{return mac.stats()=="FPS render 120";}));
    // Simultaneous edits must not clobber either side.
    // On the single offscreen output, preset 0 is already 60 Mbps.
    mac.selectBitrate(1);
    CHECK(mac.dirty());
    pc.selectBitrate(3);
    CHECK(pc.apply());
    CHECK(mac.apply());
    CHECK(until([&]{return !mac.busy();}));
    CHECK(mac.dirty() && pc.bitrateIndex()==3 && mac.bitrateIndex()==1);
    mac.discard();
    CHECK(until([&]{return mac.bitrateIndex()==3;}));
    mac.selectBitrate(2);
    editor.requestSession(false);
    CHECK(until([&]{return !mac.connected() && !pc.connected() && !mac.busy();}));
    CHECK(server.open() && client.open() && !privateData);
    CHECK(mac.dirty() && mac.bitrateIndex()==2 && pc.bitrateIndex()==3);
    CHECK(mac.apply() && until([&]{return !mac.dirty() && pc.bitrateIndex()==2;}));
    editor.requestSession(true);
    CHECK(until([&]{return mac.connected() && pc.connected();}));
    editor.available(false);
    CHECK(!mac.remoteAvailable() && !mac.connected() && !mac.apply());
    return 0;
}
