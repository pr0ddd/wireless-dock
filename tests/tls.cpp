#include "transport.hpp"
#include <QCoreApplication>
#include <QDebug>
using namespace wd;
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    if(!QSslSocket::setActiveBackend("openssl")) return 5;
    auto mac=pairing::loadIdentity("test-host",true);
    auto pc=pairing::loadIdentity("test-client",true);
    auto pin=pairing::generatePin();
    Listener server;
    Link a(mac,&app),b(pc,&app);
    server.handle=[&](qintptr fd){a.accept(fd);};
    if(!server.listen(QHostAddress::LocalHost)) return 4;
    std::unique_ptr<pairing::Client> c;
    std::unique_ptr<pairing::Server> s;
    QObject::connect(&b,&Link::connected,[&]{
        c=std::make_unique<pairing::Client>(pc,b.cert(),pin);
        b.send(WD_PAIR,c->next().message);
    });
    QObject::connect(&a,&Link::received,[&](Frame h,QByteArray data){
        if(!s) s=std::make_unique<pairing::Server>(mac,a.cert(),pin);
        if(h.type!=WD_PAIR) return app.exit(3);
        auto step=s->next(data);
        a.send(WD_PAIR,step.message);
        if(step.paired) a.send(WD_VIDEO,QByteArray(350000,'V'),2,1234567,true);
    });
    bool paired=false;
    QObject::connect(&b,&Link::received,[&](Frame h,QByteArray data){
        if(h.type==WD_PAIR){
            auto step=c->next(data);
            paired=step.paired;
            if(!paired) b.send(WD_PAIR,step.message);
        } else app.exit(paired && a.cert()==pc.cert && b.cert()==mac.cert && h.type==WD_VIDEO &&
            h.pts==1234567 && h.track==2 && h.flags==1 && data==QByteArray(350000,'V') ? 0 : 1);
    });
    for(auto l:{&a,&b}) QObject::connect(l,&Link::closed,[&](QString why){qWarning()<<why;app.exit(2);});
    b.dial("127.0.0.1",server.serverPort());
    QTimer::singleShot(12000,&app,[&]{app.exit(6);});
    return app.exec();
}
