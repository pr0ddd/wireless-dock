// SPDX-License-Identifier: GPL-3.0-only
#include "pointer_handoff.hpp"
#include <cstdio>
#include <cstdlib>

using namespace wd::desk;
using Phase = PointerHandoff::Phase;
#define CHECK(test) do { if (!(test)) { std::fprintf(stderr,"handoff:%d: %s\n",__LINE__,#test); std::exit(1); } } while (false)

namespace {
const QVector<Tile> desk = {
    {"left", {-1920,0,1920,1080}, {}, true, true},
    {"center", {0,0,1920,1080}, {-204,-1080,1920,1080}},
    {"right", {1920,0,1920,1080}, {1716,-1080,1920,1080}},
    {"macbook", {204,1080,1512,982}, {0,0,1512,982}},
    {"west", {-3840,0,1920,1080}, {}, true, true}
};
constexpr QPoint edge{-204,-540};
const QJsonObject down{{"op","button"},{"button",1},{"down",true}};
const QJsonObject up{{"op","button"},{"button",1},{"down",false}};

struct Rig final : PointerPort {
    PointerHandoff handoff{*this};
    QVector<QJsonObject> sent;
    int captures = 0, releases = 0, waits = 0;
    int stream = -1;
    bool connected = true;
    std::optional<QPoint> landing, jumped;

    Rig() {
        handoff.configure(desk, edge);
        handoff.allowControl(true);
    }
    void capture(qint64 turn, QRect frame, int track) override {
        CHECK(handoff.turn()==turn && handoff.phase()==Phase::Preparing);
        CHECK(frame==handoff.layout()[handoff.source()].actual);
        stream=track;
        ++captures;
    }
    void release(qint64 turn, std::optional<QPoint> point, int track) override {
        CHECK(handoff.turn()==turn && handoff.phase()==Phase::Restoring);
        CHECK(stream==track);
        landing=point;
        ++releases;
    }
    void jump(QPoint point) override { jumped=point; }
    bool send(QJsonObject message) override {
        CHECK(message["turn"].toInteger()==handoff.turn());
        sent.append(message);
        return connected;
    }
    void awaitParking(qint64 turn) override {
        CHECK(handoff.turn()==turn && handoff.phase()==Phase::Parking);
        ++waits;
    }
    void enterCenter(int y=540) {
        const QPointF at(-204, y-1080);
        handoff.localMotion(at, {-1,0}, true);
        const auto turn=handoff.turn();
        handoff.captured(turn);
        handoff.streamHidden(turn,true);
        CHECK(handoff.entered(turn,"left"));
    }
};

void focusAndComposition() {
    for(bool focusFirst:{false,true}){
        Rig r;
        auto& h=r.handoff;
        h.localMotion(edge,{0,1},true);
        h.localMotion(edge,{-2,0},false);
        h.localMotion(edge,{1,0},true);
        CHECK(r.captures==0);
        h.localMotion(edge,{-0.125,0},true);
        CHECK(r.captures==1 && r.stream==1 && h.phase()==Phase::Preparing);
        const auto turn=h.turn();
        h.captured(turn-1);
        h.streamHidden(turn-1,true);
        CHECK(h.awaitingCapture() && h.waitingForStream());
        if(focusFirst) h.captured(turn);
        else h.streamHidden(turn,true);
        CHECK(h.phase()==Phase::Preparing && r.sent.isEmpty());
        h.streamHidden(turn,true);
        h.captured(turn);
        h.captured(turn);
        h.streamHidden(turn,false);
        CHECK(r.sent.size()==1 && r.sent.first()["op"]=="enter");
        CHECK(!h.entered(turn-1,"left") && !h.entered(turn,"center"));
        CHECK(h.entered(turn,"left") && !h.entered(turn,"left"));
        h.motion({13,0},false);
        CHECK(h.phase()==Phase::Parking && r.waits==1 && r.sent.last()["op"]=="leave");
        h.parked(turn-1);
        CHECK(r.releases==0);
        h.parked(turn);
        h.parked(turn);
        CHECK(r.releases==1 && r.landing==QPoint(-192,-540));
        h.restored(turn-1,edge);
        CHECK(h.phase()==Phase::Restoring);
        h.restored(turn,*r.landing);
        CHECK(h.phase()==Phase::Local && !h.entered(turn,"left"));
    }
}

void refusalsAndReset() {
    Rig r;
    auto& h=r.handoff;
    h.localMotion(edge,{-1,0},true);
    h.input(down);
    const auto rejected=h.turn();
    h.streamHidden(rejected,false);
    CHECK(!r.landing && r.releases==1 && r.sent.isEmpty());
    h.captured(rejected);
    h.restored(rejected,edge);
    h.localMotion(edge+QPoint(0,4),{0,4},true);
    CHECK(h.phase()==Phase::Local);
    r.enterCenter();
    CHECK(r.sent.size()==1 && r.sent.first()["op"]=="enter");
    const auto accepted=h.turn();
    CHECK(accepted>rejected);
    h.cancel();
    CHECK(r.landing==QPoint(-192,-540));
    h.restored(accepted,edge);
    h.localMotion(edge+QPoint(0,3),{0,3},true);
    CHECK(h.phase()==Phase::Local);
    h.localMotion(edge,{-0.02,0},true);
    CHECK(h.phase()==Phase::Preparing);
    h.configure({},edge);
    const auto aborted=h.turn();
    h.restored(aborted,edge);
    h.configure(desk,edge);
    h.allowControl(false);
    h.localMotion(edge,{-1,0},true);
    CHECK(h.phase()==Phase::Local && h.turn()==aborted);
    h.allowControl(true);
    r.connected=false;
    h.localMotion(edge,{-1,0},true);
    h.captured(h.turn());
    h.streamHidden(h.turn(),true);
    CHECK(h.phase()==Phase::Restoring && r.releases==4);
}

void delayedInput() {
    Rig r;
    auto& h=r.handoff;
    h.localMotion(edge,{-2,0},true);
    const auto turn=h.turn();
    for(int i=0;i<1800;++i) h.motion({-1,0},false);
    CHECK(h.position()==QPoint(-1813,540));
    h.input(down);
    h.motion({100,0},true);
    h.captured(turn);
    h.streamHidden(turn,true);
    h.motion({50,20},true);
    h.input(up);
    h.input({{"op","key"},{"vk",65},{"down",true}});
    CHECK(r.sent.size()==1);
    CHECK(h.entered(turn,"left") && r.sent.size()==5);
    CHECK(r.sent[0]["x"]==r.sent[1]["x"] && r.sent[1]["op"]=="button");
    CHECK(r.sent[2]["op"]=="move" && r.sent[2]["x"]==r.sent[3]["x"]);
    CHECK(r.sent[2]["x"]!=r.sent[1]["x"] && r.sent[3]["down"]==false && r.sent[4]["op"]=="key");
    const auto start=h.position();
    for(int i=0;i<1000;++i) h.motion({0.25,-0.5},false);
    CHECK(h.position()==start+QPoint(250,-500));
    h.motion({-5000,0},true);
    CHECK(h.position().x()==-1920 && h.destination()==0);
    h.motion({-2,0},false);
    CHECK(h.destination()==4 && h.phase()==Phase::Entering && r.captures==1);
    CHECK(!h.entered(turn,"left") && h.entered(h.turn(),"west"));
    h.motion({14,0},false);
    CHECK(h.destination()==0 && r.captures==1 && h.entered(h.turn(),"left"));
    h.allowControl(false);
    CHECK(h.phase()==Phase::Restoring && r.releases==1);
    Rig overflow;
    auto& waiting=overflow.handoff;
    waiting.localMotion(edge,{-1,0},true);
    for(int i=0;i<256;++i) waiting.input(down);
    CHECK(waiting.phase()==Phase::Preparing);
    waiting.input(up);
    CHECK(overflow.sent.isEmpty() && waiting.phase()==Phase::Restoring);
}

void fractionalMotion() {
    for (double half : {-.5, .5}) {
        Rig r;
        r.enterCenter();
        auto& h = r.handoff;
        h.motion({half,0},false);
        const auto start = h.position();
        for (int i=1; i<=8; ++i) {
            h.motion({0,1},true);
            CHECK(h.position()==start+QPoint(0,i));
        }
    }
}

void compactCrossing() {
    // Releasing the Windows center makes the two Mac surfaces adjacent in WindowServer.
    const QVector<Tile> compact = {
        {"left", {-1920,0,1920,1080}, {0,0,1920,1080}},
        {"center", {0,0,1920,1080}, {}, true, true},
        {"right", {1920,0,1920,1080}, {1920,0,1920,1080}}
    };
    for (bool tap : {true,false}) for (int direction : {-1,1}) for (int speed : {9,24,80}) {
        Rig r;
        auto& h = r.handoff;
        const QPoint start(direction>0 ? 1913 : 1926,540);
        const QPoint delta(speed*direction,3);
        h.configure(compact,start);
        h.allowControl(true);
        if (tap) CHECK(h.interceptBoundary(start+delta,delta,4));
        else h.localMotion(start+delta,delta,true);
        CHECK(r.captures==1 && h.role(h.destination())=="center");
        const int distance = std::max(12,speed-7);
        CHECK(h.position()==QPoint(direction>0 ? distance : 1919-distance,543));
        CHECK(r.stream==displayAt(compact,tap ? start : start+delta));
    }
}

void reversals() {
    Rig r;
    auto& h = r.handoff;
    r.enterCenter();
    for(int i=0;i<1000;++i){
        const auto prev=h.turn();
        h.motion({13,0},false);
        CHECK(h.phase()==Phase::Parking);
        h.motion({-4,0},false);
        const auto now=h.turn();
        CHECK(now>prev && h.phase()==Phase::Entering);
        h.parked(prev);
        h.restored(prev,edge);
        CHECK(!h.entered(prev,"left") && h.entered(now,"left"));
    }
    CHECK(r.captures==1 && r.releases==0 && r.waits==1000);
    const auto prev=h.turn();
    h.motion({13,0},false);
    h.parked(prev);
    h.localMotion(edge,{-4,0},true);
    CHECK(r.captures==1 && h.phase()==Phase::Restoring);
    h.restored(prev,edge);
    CHECK(r.captures==2 && h.phase()==Phase::Preparing);
    h.cancel();
    h.restored(h.turn(),edge);
    h.localMotion(edge,{-1,0},true);
    h.captured(h.turn());
    h.motion({14,0},false);
    CHECK(h.phase()==Phase::Restoring && r.releases==3);
    h.streamHidden(h.turn(),true);
    CHECK(h.phase()==Phase::Restoring);
}

void geometry() {
    for(int y=0;y<982;++y){
        for(int speed:{1,13,57,144}){
            Rig r;
            auto& h=r.handoff;
            const QPoint start(0,y);
            h.localMotion(start,{},false);
            h.localMotion(start,{-0.125,0},true);
            CHECK(h.phase()==Phase::Preparing && r.stream==-1);
            h.captured(h.turn());
            CHECK(h.entered(h.turn(),"left"));
            const int height=h.position().y();
            CHECK(height==qRound(y*1079./981.));
            for(int x=0;x<13;x+=speed) h.motion({double(speed),0},false);
            CHECK(h.phase()==Phase::Parking);
            h.parked(h.turn());
            CHECK(r.landing && desk[1].actual.contains(*r.landing) && r.landing->y()==height-1080);
        }
    }
    for(int y=0;y<1080;++y) {
        Rig r;
        auto& h=r.handoff;
        r.enterCenter(y);
        const int row=h.position().y();
        CHECK(row==y);
        h.motion({13,0},false);
        h.parked(h.turn());
        CHECK(r.landing==QPoint(-192,row-1080));
        h.restored(h.turn(),*r.landing);
        h.localMotion(edge,{-1,0},true);
        CHECK(r.captures==2);
    }
}
void returnEdges() {
    struct Route { int source; QRect windows; QPoint edge, outward; };
    const Route routes[] = {
        {2, {3840,0,3840,2160}, {3635,-1080}, {1,0}},
        {2, {3840,0,3840,2160}, {3635,-1}, {1,0}},
        {1, {0,-1080,1920,1080}, {-203,-1080}, {0,-1}},
        {2, {1920,1080,1920,1080}, {3634,-1}, {0,1}},
    };
    for (const auto& route : routes) {
        for (int extra : {0, 5, 24, 132}) {
            Rig r;
            auto& h = r.handoff;
            auto layout = desk;
            layout.append(Tile{"tv",route.windows,{},true,true});
            const auto normal = route.outward;
            const auto start = route.edge - normal * 2;
            h.configure(layout,start);
            h.allowControl(true);
            CHECK(h.interceptBoundary(start,normal,4));
            const auto turn = h.turn();
            CHECK(h.source()==route.source && h.role(h.destination())=="tv");
            h.captured(turn);
            h.streamHidden(turn,true);
            CHECK(h.entered(turn,"tv"));
            h.motion(-normal*13,false);
            CHECK(h.phase()==Phase::Parking && !r.landing);
            h.motion(normal*4,false);
            CHECK(h.turn()>turn && h.phase()==Phase::Entering);
            h.parked(turn);
            CHECK(h.entered(h.turn(),"tv") && !r.landing);
            h.motion(-normal*13,false);
            CHECK(h.phase()==Phase::Parking);
            h.motion(-normal*extra,false);
            h.parked(h.turn());
            CHECK(r.landing==route.edge-normal*std::max(12,3+extra));
            CHECK(r.captures==1 && r.releases==1);
        }
    }
}

void boundary() {
    for (bool outside : {false,true}) {
        Rig right;
        auto layout = desk;
        layout.append(Tile{"tv",{3840,0,3840,2160},{},true,true});
        auto& h=right.handoff;
        h.configure(layout,{3634.95,-502});
        h.allowControl(true);
        CHECK(!h.interceptBoundary({3634.95,-501},{0,1},4));
        CHECK(!h.interceptBoundary({3638,-501},{4,0},4));
        CHECK(h.interceptBoundary(outside?QPointF(3636,-501):QPointF(3635.025,-501),
                                  outside?QPointF(1,1):QPointF(0,1),4));
        CHECK(h.role(h.destination())=="tv" && h.position().y()==579);
    }
    for (int y=0;y<1080;++y) {
        const auto location=edge+QPoint(0,y-540);
        for(int offset=0;offset<4;++offset) {
            Rig r;
            auto& h=r.handoff;
            const auto at=QPointF(location)+QPointF(offset+.5, .5);
            CHECK(!h.interceptBoundary(at, {1,0},4));
            const auto outward=QPointF(-.5,0);
            CHECK(!h.interceptBoundary(at, {0,1},4));
            if (offset > 0) CHECK(!h.interceptBoundary(at, {-.01,5},4));
            CHECK(h.interceptBoundary(at,outward,4) && r.captures==1);
            CHECK(h.position().y()==y && h.destination()==0 && r.stream==1);
            CHECK(!h.interceptBoundary(at,outward,4));
        }
    }
    Rig r;
    auto& h=r.handoff;
    CHECK(!h.interceptBoundary(edge+QPoint(4,0),{-2,0},4));
    CHECK(!h.interceptBoundary({1511,460},{3,0},4));
    CHECK(!h.interceptBoundary({0,0},{0,-4},4));
    h.setSideEdges(false);
    CHECK(!h.interceptBoundary({1,460},{-1,0},4));
    h.setSideEdges(true);
    h.allowControl(false);
    CHECK(!h.interceptBoundary({0,460},{-5,0},4));
    h.allowControl(true);
    CHECK(h.interceptBoundary({0,460},{-5,0},4));
    CHECK(h.destination()==0 && h.source()==3 && h.position().y()==qRound(460*1079./981.));
}
}

int main(){
    focusAndComposition();
    refusalsAndReset();
    delayedInput();
    compactCrossing();
    fractionalMotion();
    reversals();
    geometry();
    returnEdges();
    boundary();
    std::puts("Pointer handoff verified");
}
