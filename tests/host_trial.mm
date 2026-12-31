// SPDX-License-Identifier: GPL-3.0-only
#import <CoreGraphics/CoreGraphics.h>
#include "host.hpp"
#include <QApplication>
#include <QWidget>
#include <QPainter>
#include <QScreen>
#include <QSocketNotifier>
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
        p.fillRect(rect(),QColor::fromHsv((196+index*52)%360,140,80+(index%3)*60));
        p.setPen(Qt::white);
        p.setFont(QFont("Helvetica Neue",60,QFont::DemiBold));
        p.drawText(rect(),Qt::AlignCenter,QStringList{"Left","Center","Right"}.value(index,QString("Display %1").arg(index+1)));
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
            cards.clear();
            QTimer::singleShot(240,&host,[&]{
                int i=0;
                for(auto& d:host.activeScreens()){
                    if(!d.id) continue;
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

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    app.setOrganizationName("WirelessDock");
    app.setApplicationName("WirelessDockHostTrial");
    if (app.arguments().value(1) != "--trial" || !QSslSocket::setActiveBackend("openssl")) return 2;
    try {
        return trial(app, app.arguments());
    } catch (const std::exception& e) {
        qCritical() << e.what();
        return 2;
    }
}
