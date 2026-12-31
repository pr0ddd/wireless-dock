// SPDX-License-Identifier: GPL-3.0-only
#include "client.hpp"
#include <QApplication>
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

int main(int argc, char** argv) {
    if(argc < 2 || QByteArray(argv[1]) != "--trial") return 2;
    const QByteArray mode(argv[argc-1]);
    std::unique_ptr<QCoreApplication> app;
    if(mode == "--preview" || mode == "--screens"){
        app = std::make_unique<QApplication>(argc,argv);
        QApplication::setQuitOnLastWindowClosed(false);
    }else app = std::make_unique<QCoreApplication>(argc,argv);
    app->setOrganizationName("WirelessDock");
    app->setApplicationName("WirelessDockClientTrial");
    qInstallMessageHandler([](QtMsgType,const QMessageLogContext&,const QString& msg){
        fprintf(stderr,"%s\n",msg.toUtf8().constData());fflush(stderr);
    });
    try {
        if(!QSslSocket::setActiveBackend("openssl")) return 2;
        return trial(*app, app->arguments());
    } catch (const std::exception& e) {
        qCritical() << e.what();
        return 2;
    }
}
