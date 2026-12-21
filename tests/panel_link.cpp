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
        pc.setConnected(true);pc.setBrightness("center",60);
    });
    QObject::connect(&desktop,&DesktopPanel::stopRequested,&pc,[&]{pc.setConnected(false);});
    QObject::connect(&pc,&ui::Panel::brightnessRequested,&app,[&](QString role,int amount){
        pc.setBrightness(role,amount);
    });
    auto until=[](auto ready){
        QDeadlineTimer deadline(2500);
        while(!ready() && !deadline.hasExpired()) QCoreApplication::processEvents(QEventLoop::AllEvents,15);
        return ready();
    };
    client.dial("127.0.0.1",listener.serverPort());
    CHECK(until([&]{return mac.remoteLoaded();}));
    CHECK(!mac.connected() && !privateData && mac.displays()==pc.displays());
    editor.requestSession(true);
    CHECK(until([&]{return mac.connected() && mac.brightness().value("center").toInt()==60;}));
    mac.selectBitrate(1);
    CHECK(mac.dirty() && mac.apply());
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
