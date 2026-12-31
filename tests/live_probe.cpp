// SPDX-License-Identifier: GPL-3.0-only
// Run explicitly on a Mac with a signed, capture-authorized host.
// All media stays on loopback. The pairing exchange only uses process pipes.
#include "client.hpp"
#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QProcess>
#include <QThread>
#include <QDir>
#include <CoreGraphics/CoreGraphics.h>
#include <stdexcept>
#include <cstdio>

namespace {
void require(bool ok,const char* why){if(!ok) throw std::runtime_error(why);}
template<typename Test>
void waitFor(Test ready,int budget,const char* why){
    QDeadlineTimer deadline(budget);
    while(!ready() && !deadline.hasExpired()){
        QCoreApplication::processEvents(QEventLoop::AllEvents,15);
        QThread::msleep(3);
    }
    require(ready(),why);
}
QVariantMap row(QString role,int x,int y,int width,int height,int fps){
    return {{"role",role},{"enabled",true},{"source","mac"},{"x",x},{"y",y},{"width",width},
            {"height",height},{"fps",fps},{"bitrate",60000000},{"yuv444",false},{"hidpi",false}};
}
bool singleScreen(){
    uint32_t count=0;
    return CGGetActiveDisplayList(0,nullptr,&count)==kCGErrorSuccess && count==1 && CGDisplayIsBuiltin(CGMainDisplayID());
}
int run(QProcess& host,const QString& path){
    require(singleScreen(),"Disconnect displays before the hardware test");
    require(QSslSocket::setActiveBackend("openssl"),"TLS unavailable");
    host.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    host.start(path,{"--trial","127.0.0.1","4","--native","--layout"});
    require(host.waitForStarted(4000),"Could not launch host");
    while(!host.canReadLine()) require(host.waitForReadyRead(7000),"Host did not bind to loopback");
    const auto line=host.readLine().trimmed();
    const auto port=line.mid(5).toUShort();
    require(line.startsWith("PORT ") && port,"Invalid test port");
    int online=0,updates=0,reports=0;
    QJsonArray rows;
    QString error;
    wd::Client pc(true);
    QObject::connect(&pc,&wd::Client::pin,[&](QString code){
        if(!code.isEmpty()) host.write(code.toLatin1()+'\n');
    });
    QObject::connect(&pc,&wd::Client::online,[&]{++online;});
    QObject::connect(&pc,&wd::Client::offline,[&](QString why,bool){error=why;});
    QObject::connect(&pc,&wd::Client::applied,[&](QString why){error=why;++updates;});
    QObject::connect(&pc,&wd::Client::measured,[&](QJsonObject m){rows=m["tracks"].toArray();++reports;});
    auto left=row("left",-1920,0,1920,1080,120), center=row("center",0,0,1920,1080,120);
    auto right=row("right",1920,0,1920,1080,120),tv=row("display4",3840,-540,3840,2160,60);
    QVariantMap opts{{"host","127.0.0.1"},{"port",int(port)},{"codec",2},{"audio",false},{"viewOnly",true},{"grace",0}};
    QMap<QString,int> stable;
    auto check=[&](QString stage){
        const int before=updates;
        opts["monitors"]=QVariantList{left,center,right,tv};
        if(!online) pc.start(opts,true);
        else pc.updateSession(opts);
        waitFor([&]{return !error.isEmpty() || (pc.running() && (!reports || updates>before));},34000,"Handshake timed out");
        if(!error.isEmpty()) throw std::runtime_error(error.toStdString());
        require(online==1 && pc.supportsUpdates(),"Session restarted or missing live capability");
        const auto boundary=reports;
        waitFor([&]{return !error.isEmpty() || reports>=boundary+2;},6000,"No live statistics");
        if(!error.isEmpty()) throw std::runtime_error(error.toStdString());
        require(rows.size()==4,"Incomplete statistics");
        for(const auto& item:rows){
            const auto m=item.toObject();
            const auto role=m["role"].toString();
            if(m["native"].toBool()){
                require(role=="display4" && tv["source"]=="windows","Unexpected native display");
                continue;
            }
            const auto channel=m["port"].toInt();
            qInfo().noquote()<<stage<<role<<"port"<<channel<<"capture"<<m["capture"].toInt()
                             <<"encode"<<m["encode"].toInt()<<"decoded"<<m["decoded"].toInt()<<m["issue"].toString();
            require(channel>0 && m["hardware"].toBool() && m["decoded"].toInt()>0,"Video did not flow over hardware");
            if(role!="display4"){
                if(!stable.contains(role)) stable.insert(role,channel);
                require(stable[role]==channel,"A healthy socket was replaced");
            }
        }
        require(stable.size()==3,"Missing a neighboring display");
    };
    tv["source"]="windows";
    check("Windows");
    tv["source"]="mac";
    for(int hz:{60,120,144}){tv["fps"]=hz;check(QString("4K @ %1").arg(hz));}
    opts["audio"]=true;
    check("Audio on");
    require(!pc.summary().contains("audioFrames=0"),"Audio did not start");
    opts["audio"]=false;
    tv["source"]="windows";
    check("Return to Windows");
    pc.stop();
    // Keep servicing TLS until the queued WD_STOP is delivered. A blocking
    // process wait here would force the remote watchdog to end the trial.
    waitFor([&]{return host.state()==QProcess::NotRunning;},10000,"Host did not stop");
    require(host.exitStatus()==QProcess::NormalExit && host.exitCode()==0,"Host did not shut down cleanly");
    require(singleScreen(),"Unreleased test displays");
    qInfo()<<"Live hardware checks passed with one control session";
    return 0;
}
}
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    if(argc!=3 || app.arguments()[1]!="--exercise-live") return 2;
    QProcess host;
    try{return run(host,app.arguments()[2]);}
    catch(const std::exception& e){
        qWarning()<<e.what();
        if(host.state()!=QProcess::NotRunning && !host.waitForFinished(4000)){
            host.terminate(); host.waitForFinished(3000);
        }
        return 1;
    }
}
