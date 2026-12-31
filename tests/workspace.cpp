// SPDX-License-Identifier: GPL-3.0-only
#include "exchange.hpp"
#include "workspace.hpp"
#include "input/click_latency.hpp"
#include "transport.hpp"
#include <QApplication>
#include <QClipboard>
#include <QDeadlineTimer>
#include <QDir>
#include <QTemporaryDir>
#include <QMimeData>
#include <QImage>
#include <cstdio>

#define CHECK(expr) do{ if(!(expr)){std::fprintf(stderr,"workspace check failed at %d: %s\n",__LINE__,#expr);return 1;} }while(false)

using namespace wd;
using namespace wd::desk;
static QJsonObject row(QString role,int x,int y,int w,int h){
    return {{"role",role},{"x",x},{"y",y},{"width",w},{"height",h},{"fps",120},{"bitrate",60000000}};
}
int main(int argc,char** argv){
    {
        wd::desk::ClickLatency clicks;
        const auto id = clicks.begin(1, 200);
        CHECK(!clicks.confirm(id, 1, 201));
        clicks.dispatched(id, 250);
        CHECK(!clicks.confirm(id, 2, 400));
        const auto sample = clicks.confirm(id, 1, 500);
        CHECK(sample && sample->queuedUs == 50 && sample->roundTripUs == 250);
        CHECK(!clicks.confirm(id, 1, 501));
        const auto stale = clicks.begin(2, 800);
        clicks.dispatched(stale, 820);
        for (int i = 0; i < 10; ++i) clicks.begin(2, 830 + i);
        CHECK(!clicks.confirm(stale, 2, 900));
    }

    qputenv("QT_QPA_PLATFORM","offscreen");
    QApplication app(argc,argv);
    CHECK(app.platformName()=="offscreen");
    const auto left=row("left",-1920,0,1920,1080),center=row("center",0,0,1920,1080),right=row("right",1920,-416,1080,1920);
    for(int combination=0;combination<27;++combination){
        int n=combination,count=0,sound=-1;
        QVariantList rows;
        for(auto t:{left,center,right}){
            const int mode=n%3;n/=3;
            t["enabled"]=true;
            t["source"]=mode ? "windows" : "mac";
            t["suspend"]=mode==2;
            t["macInput"]=true;
            if(mode!=1) ++count;
            if(!mode && (sound<0 || t["role"]=="center")) sound=int(rows.size());
            rows<<t.toVariantMap();
        }
        auto request=requestedProfile({{"monitors",rows},{"codec",2}});
        CHECK(validateProfile(request).isEmpty());
        auto tracks=request["tracks"].toArray();
        for(auto t:tracks){
            const auto sent=t.toObject();
            auto received=object(json(sent));
            received["hostX"]=123;
            CHECK(sameSource(sent,received));
            CHECK(received.contains("native")==sent.contains("native"));
            received["native"]=!sent.value("native").toBool();
            CHECK(!sameSource(sent,received));
        }
        const auto p=plan(tracks);
        CHECK(p.virtuals.size()==count && p.sound==sound);
        CHECK(!count || (p.primary>=0 && p.virtuals[p.primary].topLeft()==QPoint()));
        for(int i=0;i<3;++i){
            auto t=tracks[i].toObject();
            CHECK((p.index[i]<0)==(t["native"].toBool() && !t["park"].toBool()));
            if(p.index[i]<0) continue;
            for(int j=0;j<i;++j) if(p.index[j]>=0) CHECK(!p.virtuals[p.index[i]].intersects(p.virtuals[p.index[j]]));
        }
        if(combination){
            CHECK(request["viewOnly"].toBool());
            request["viewOnly"]=false;
            CHECK(!validateProfile(request).isEmpty());
        }
    }
    const QVector<Tile> tiles={{"left",rect(left),{},true,true},{"center",rect(center),rect(center)},
        {"right",rect(right),{},true,true},{"macbook",{204,1080,1512,982},{0,0,1512,982}}};
    CHECK(cross(tiles,1,{0,940},{-1,0},false).index==0);
    CHECK(cross(tiles,1,{1919,800},{2,0},false).index==2);
    CHECK(cross(tiles,2,{1920,800},{-2,0},true).index==1);
    CHECK(cross(tiles,3,{204,1210},{-1,0},true).index==0);
    CHECK(cross(tiles,3,{1715,1790},{1,0},true).index==2);
    CHECK(cross(tiles,3,{1715,1790},{1,0},false).index<0);
    CHECK(cross(tiles,3,{500,1080},{0,-1},true).index==1);
    const QVector<Tile> stacked={
        {"left",{-1920,-1080,1920,1080},{},true,true},
        {"display4",{-1920,0,1920,1080},{},true,true},
        {"macbook",{20,-491,1512,982},{0,0,1512,982}}};
    CHECK(cross(stacked,2,{20,-200},{-1,0},true).index==0);
    CHECK(cross(stacked,2,{20,200},{-1,0},true).index==1);
    CHECK(cross(stacked,2,{20,0},{-1,0},true).index==1);
    // The last measured point on the right LG was 3635.984375, not 3636.
    const QVector<Tile> tvDesk={
        {"right",{1920,0,1920,1080},{1716,-1080,1920,1080}},
        {"display4",{3840,-540,3840,2160},{},true,true}};
    const auto r=tvDesk.first().actual;
    for (int y=0;y<1080;++y) {
        const QPointF sample(3635.984375,-1080+y+0.875);
        CHECK(r.contains(containingPoint(sample)));
        const auto logical=containingPoint(sample)-r.topLeft()+tvDesk.first().logical.topLeft();
        for(double speed:{0.125,1.,230.}) {
            const auto step=edgeStep(r,sample,sample-QPointF(speed,0));
            auto hit=cross(tvDesk,0,logical,step,true);
            CHECK(hit.index==1 && hit.point==QPoint(3843,y));
            const auto back=cross(tvDesk,1,hit.point,{-4,0},true);
            CHECK(back.index==0 && back.point==QPoint(3836,y));
        }
        CHECK(edgeStep(r,sample,sample+QPointF(0,1)).x()==0);
    }
    CHECK(containingPoint({-0.01,-0.01})==QPoint(-1,-1));
    CHECK(edgeStep(r,{1800,-0.01},{1800,-0.2})==QPoint(0,1));
    CHECK(edgeStep(r,{1800,-1080},{1800,-1079.5})==QPoint(0,-1));
    CHECK(edgeStep(r,{1716,-850},{1716.1,-850})==QPoint(-1,0));
    // A disconnected LG leaves the TV immediately next to the center.
    const QVector<Tile> compactDesk={
        {"left",{-1920,0,1920,1080},{-2124,-1080,1920,1080}},
        {"center",{0,0,1920,1080},{-204,-1080,1920,1080}},
        {"right",{1920,-540,3840,2160},{},true,true}};
    const auto src=compactDesk[1].actual;
    for(int y=0;y<1080;++y){
        const QPointF atEdge(src.right()+0.984375,src.top()+y+0.875);
        const auto delta=edgeStep(src,atEdge,atEdge-QPointF(.125,0));
        const auto toTV=cross(compactDesk,1,containingPoint(atEdge)-src.topLeft(),delta,true);
        CHECK(toTV.index==2 && toTV.point==QPoint(1923,y));
        const auto toLG=cross(compactDesk,2,toTV.point,{-4,0},true);
        CHECK(toLG.index==1 && localPoint(compactDesk[1],toLG.point)==QPoint(src.right()-3,src.top()+y));
    }
    CHECK(originStream(tiles,3)==-1);
    CHECK(originStream(tiles,1)==1);
    CHECK(originStream({tiles[0],tiles[3]},1)==-1);
    auto mixed=tiles;
    mixed[2].native=false;
    mixed[2].actual={1716,-1496,1080,1920};
    CHECK(originStream(mixed,3)==-1);
    CHECK(originStream(mixed,2)==2);
    mixed[1].native=true;
    CHECK(originStream(mixed,3)==-1);
    CHECK(cross(tiles,0,{-4,520},{77,0},true).point==QPoint(73,520));
    const auto laptop=tiles[3].actual;
    for(int y=0;y<laptop.height();++y){
        for(int x : {laptop.left(), laptop.right()}){
            const auto exit = QPoint(x,y);
            const auto inside = entryPoint(laptop,exit);
            CHECK(laptop.adjusted(12,12,-12,-12).contains(inside));
        }
    }
    const auto win=tiles[0].logical;
    for(int y=0;y<laptop.height();++y){
        const auto there=sideLanding(laptop,win,{-1,y},-1);
        const auto back=sideLanding(win,laptop,{win.right()+1,there.y()},1);
        CHECK(there.x()==win.right()-4 && back==QPoint(4,y));
    }
    CHECK(sideLanding(win,laptop,{58,1079},1)==QPoint(58,981));
    CHECK(sideLanding(rect(right),laptop,{1919,-416},-1)==QPoint(1507,0));
    CHECK(nearestLocal(tvDesk,{3740,-200})==0);
    CHECK(nearestLocal(compactDesk,{1800,-300})==1);
    CHECK(nearestLocal({tiles[0],tiles[2]},{20,20})==-1);
    CHECK(canPark(win,{-31,65},{-31,65}));
    CHECK(!canPark(win,{-31,65},{-30,65}));
    CHECK(!canPark(win,{30,65},{30,65}));
    CHECK(streamBoundary(rect(center),{-1,633})==QPoint(16,633));
    CHECK(streamBoundary(rect(center),{1920,-10})==QPoint(1903,16));
    CHECK(streamBoundary(win,{20,540})==QPoint(-17,540));
    CHECK(streamBoundary(rect(center),{650,1100})==QPoint(650,1063));
    CHECK(windowShortcut(0x25,false,true,true,false));
    CHECK(windowShortcut(0x27,false,true,true,false));
    CHECK(windowShortcut(9,true,false,false,false));
    CHECK(windowShortcut(0x20,false,true,false,false));
    CHECK(!windowShortcut(0x20,false,false,false,false));
    CHECK(!windowShortcut(0x20,false,true,true,false));
    CHECK(!windowShortcut(0x20,false,true,false,true));
    CHECK(!windowShortcut(0x20,true,true,false,false));
    CHECK(!windowShortcut(0x25,false,true,false,false));
    CHECK(!windowShortcut('C',false,false,false,true));
    CHECK(!windowShortcut('A',false,true,true,false));
    for(const int start:{0,-1920,-3840}){
        for(int x=start;x<start+5760;++x){
            int unit=normalized(x,start,5760);
            CHECK(unit>=0 && unit<=65535 && start+unit*5760/65536==x);
        }
        CHECK(normalized(start-1,start,5760)==-1 && normalized(start+5760,start,5760)==-1);
    }
    CHECK(normalized(0,0,0)==-1);
    for(QString s:{"..","a/b","a\\b","foo:bar","COM1.dat","NUL"," .","bad.","",".hidden"})
        CHECK(!Exchange::validName(s));
    QTemporaryDir root;
    CHECK(root.isValid());
    QQueue<QJsonObject> ab,ba;
    auto enqueue=[](QQueue<QJsonObject>& to,const QJsonObject& m){
        auto wire=json(m);
        if(wire.size()>WD_MAX_JSON) return false;
        to.enqueue(object(wire));return true;
    };
    Exchange a([&](auto m){return enqueue(ab,m);},root.filePath("local"));
    Exchange b([&](auto m){return enqueue(ba,m);},root.filePath("remote"));
    int saved=0;
    b.notify=[&](QString text){if(text.startsWith("Saved")) ++saved;};
    auto pump=[&](int count){
        QDeadlineTimer until(3000);
        while(!until.hasExpired()){
            QCoreApplication::processEvents(QEventLoop::AllEvents,3);
            while(!ab.isEmpty()) b.receive(ab.dequeue());
            while(!ba.isEmpty()) a.receive(ba.dequeue());
            if(saved>=count) return true;
        }
        return false;
    };
    const QString path=root.filePath("example.txt");
    QByteArray payload(512*1024,'x');payload[399998]='.';
    QFile out(path);
    CHECK(out.open(QIODevice::WriteOnly) && out.write(payload)==payload.size());out.close();
    a.sendFiles({path}); CHECK(ab.isEmpty());
    a.enable(true,true);b.enable(true,true);
    a.sendFiles({path,path});CHECK(pump(2));
    for(auto leaf:{"example.txt","example (2).txt"}){
        QFile in(root.filePath(QString("remote/")+leaf));
        CHECK(in.open(QIODevice::ReadOnly) && in.readAll()==payload);
    }
    auto clipboard=app.clipboard();
    clipboard->setText("test");
    a.pushClipboard();
    CHECK(ab.size()==1);
    auto text=ab.dequeue();
    clipboard->clear();
    CHECK(b.receive(text) && clipboard->text()=="test");
    b.pushClipboard();CHECK(ba.isEmpty());
    QImage image(5,9,QImage::Format_RGB32);image.fill(Qt::red);
    clipboard->setImage(image);a.pushClipboard();CHECK(ab.size()==1);
    clipboard->clear();CHECK(b.receive(ab.dequeue()) && clipboard->image()==image);
    auto data=new QMimeData;data->setText("test");data->setData("org.nspasteboard.ConcealedType","1");
    clipboard->setMimeData(data);a.pushClipboard();CHECK(ab.isEmpty());
    a.sendFiles({path});CHECK(!ab.isEmpty());
    CHECK(b.receive(ab.dequeue()));
    b.reset();
    CHECK(QDir(root.filePath("remote")).entryList(QDir::Files|QDir::Hidden).size()==2);
    CHECK(b.receive(text) && clipboard->text()=="test");
    return 0;
}
