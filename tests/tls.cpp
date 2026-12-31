#include "transport.hpp"
#include <QCoreApplication>
#include <QDebug>
#include <cstdlib>
using namespace wd;
static int nestedClose(QCoreApplication& app){
    auto* a=new Link(pairing::loadIdentity("nested-host",true),&app);
    auto* b=new Link(pairing::loadIdentity("nested-client",true),&app);
    bool returned=false;
    Listener server;
    server.handle=[&](qintptr fd){a->accept(fd);};
    if(!server.listen(QHostAddress::LocalHost)) return 4;
    QObject::connect(b,&Link::connected,&server,[&]{b->send(WD_STOP);});
    QObject::connect(a,&Link::received,&server,[&](Frame h,QByteArray){
        if(h.type!=WD_STOP) return app.exit(3);
        QPointer<Link> lifetime=a;
        a->end("test");
        // Model the nested native event dispatch during display teardown.
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        if(!lifetime) std::_Exit(8); // avoid returning into a freed object
        if(lifetime->open()) return app.exit(9);
        returned=true;
    });
    QObject::connect(a,&QObject::destroyed,&server,[&]{app.exit(returned?0:10);});
    b->dial("127.0.0.1",server.serverPort());
    QTimer::singleShot(12000,&app,[&]{app.exit(6);});
    return app.exec();
}
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    if(!QSslSocket::setActiveBackend("openssl")) return 5;
    if(app.arguments().contains("--nested-close")) return nestedClose(app);
    auto mac=pairing::loadIdentity("test-host",true);
    auto pc=pairing::loadIdentity("test-client",true);
    auto pin=pairing::generatePin();
    Listener server;
    Link a(mac,&app),b(pc,&app);
    server.handle=[&](qintptr fd){a.accept(fd);};
    if(!server.listen(QHostAddress::LocalHost)) return 4;
    std::unique_ptr<pairing::Client> c;
    std::unique_ptr<pairing::Server> s;
    bool received=false;
    int drained=0;
    QObject::connect(&a,&Link::drained,[&]{
        if(++drained>1 || a.pending()) return app.exit(7);
        if(received) app.exit(0);
    });
    QObject::connect(&b,&Link::connected,[&]{
        c=std::make_unique<pairing::Client>(pc,b.cert(),pin);
        b.send(WD_PAIR,c->next().message);
    });
    QObject::connect(&a,&Link::received,[&](Frame h,QByteArray data){
        if(!s) s=std::make_unique<pairing::Server>(mac,a.cert(),pin);
        if(h.type!=WD_PAIR) return app.exit(3);
        auto step=s->next(data);
        a.send(WD_PAIR,step.message);
        if(step.paired){
            a.send(WD_VIDEO,QByteArray(350000,'V'),2,1234567,true);
            a.notifyWhenDrained(0);
        }
    });
    bool paired=false;
    QObject::connect(&b,&Link::received,[&](Frame h,QByteArray data){
        if(h.type==WD_PAIR){
            auto step=c->next(data);
            paired=step.paired;
            if(!paired) b.send(WD_PAIR,step.message);
        }else if(paired && a.cert()==pc.cert && b.cert()==mac.cert && h.type==WD_VIDEO &&
                 h.pts==1234567 && h.track==2 && h.flags==1 && data==QByteArray(350000,'V')){
            received=true;
            if(drained==1) app.exit(0);
        }else app.exit(1);
    });
    for(auto l:{&a,&b}) QObject::connect(l,&Link::closed,[&](QString why){qWarning()<<why;app.exit(2);});
    b.dial("127.0.0.1",server.serverPort());
    QTimer::singleShot(12000,&app,[&]{app.exit(6);});
    return app.exec();
}
