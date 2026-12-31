// SPDX-License-Identifier: GPL-3.0-only
#include "host.hpp"
#include "queue_trace.hpp"
#include "live_profile.hpp"
#include <QNetworkDatagram>
#include <QRandomGenerator>
#include <QtEndian>
#include <QDebug>
#include <set>
#include <tuple>
#include <utility>
#include <QScopedValueRollback>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QScreen>
#include <CoreGraphics/CoreGraphics.h>

namespace wd {
Host::Host(bool test,const QString& identityAccount):probe(test),identity(pairing::loadIdentity(identityAccount,test)),executor(new QObject){
    if(!probe) pins=QSettings().value("trusted").toStringList();
    if(!probe && QCoreApplication::arguments().contains("--trace-queue"))
        queueTrace=std::make_unique<QueueTrace>(QCoreApplication::arguments().contains("--compare-queue"));
    executor->moveToThread(&worker);
    connect(&worker,&QThread::finished,executor,&QObject::deleteLater);
    worker.start();
    listener.handle=[this](qintptr fd){incoming(fd);};
    grace.setSingleShot(true);
    connect(&grace,&QTimer::timeout,this,[this]{if(!control)restore();});
    connect(&stats,&QTimer::timeout,this,[this]{report();});
    if(auto app=qobject_cast<QGuiApplication*>(QCoreApplication::instance())){
        auto watch=[this](QScreen* screen){
            connect(screen,&QScreen::geometryChanged,this,&Host::queueDisplayChange);
            connect(screen,&QScreen::refreshRateChanged,this,&Host::queueDisplayChange);
            connect(screen,&QScreen::logicalDotsPerInchChanged,this,&Host::queueDisplayChange);
            queueDisplayChange();
        };
        for(auto* screen:app->screens()) watch(screen);
        connect(app,&QGuiApplication::screenAdded,this,watch);
        connect(app,&QGuiApplication::screenRemoved,this,&Host::queueDisplayChange);
        connect(app,&QGuiApplication::primaryScreenChanged,this,&Host::queueDisplayChange);
    }
    connect(&discovery,&QUdpSocket::readyRead,this,[this]{
        while(discovery.hasPendingDatagrams()){
            auto d=discovery.receiveDatagram(64);
            if(d.data()=="WD01?" && !probe)
                discovery.writeDatagram("WD01!"+identity.cert.digest(QCryptographicHash::Sha256).toHex(),
                                        d.senderAddress(),d.senderPort());
        }
    });
}
Host::~Host(){
    disconnect(this,nullptr,nullptr,nullptr);
    shutdown();
    worker.quit();
    worker.wait();
}
bool Host::listen(QHostAddress peer){
    allowed=peer;
    listener.setListenBacklogSize(WD_TRACKS+10);
    if(!listener.listen(probe && peer.isLoopback()?QHostAddress::LocalHost:QHostAddress::AnyIPv4,probe?0:Port)) return false;
    if(!probe && !discovery.bind(QHostAddress::AnyIPv4,Port)) emit status("LAN discovery unavailable");
    return true;
}
void Host::shutdown(){
    listener.close();
    discovery.close();
    closeSession("Stopped");
    const auto clients=pending;
    for(auto l:clients) l->end();
}
void Host::undock(){
    if(control && authorized) control->send(WD_STOP);
    closeSession("Undocked");
}
void Host::revoke(){
    pins.clear();
    if(panelLink) panelLink->end();
    if(!probe) QSettings().remove("trusted");
    closeSession("Trust revoked");
}
void Host::incoming(qintptr fd){
    // A validated session may bind one media socket per negotiated track.
    // Keep the small pre-authentication allowance for control/panel/handshakes.
    if(pending.size()>=10+(authorized ? qsizetype(tracks.size()) : 0)){
        QTcpSocket rejected;
        rejected.setSocketDescriptor(fd);
        return;
    }
    auto l=new Link(identity,this);
    pending.insert(l);
    connect(l,&Link::received,this,[this,l](Frame h,QByteArray data){
        try { receive(l,h,data); }
        catch(const std::exception& e){ fail(l,QString::fromUtf8(e.what())); }
    });
    connect(l,&Link::closed,this,[this,l](QString why){
        pending.remove(l);
        if(l==panelLink){
            panelLink=nullptr;
            emit panelAvailable(false);
            return;
        }
        if(ending || closing) return;
        if(l==control) return schedule(why,authorized);
        for(int i=0;i<int(tracks.size());++i) if(tracks[i].link==l){
            if(!playing || cfg["updatesVersion"].toInt()!=live::version) return schedule(why,authorized);
            tracks[i].link=nullptr;
            disableTrack(i,"Video channel closed");
            return;
        }
    });
    l->accept(fd);
    if(probe && QHostAddress(l->address())!=allowed) l->end();
}
void Host::schedule(QString why,bool retain){
    if(closing || ending) return;
    closing=true;
    edges.stop();
    emit workspaceChanged({});
    refreshBrightness();
    input.releaseAll();
    QMetaObject::invokeMethod(this,[this,g=generation,why,retain]{
        if(g==generation) closeSession(why,retain);
    },Qt::QueuedConnection);
}
void Host::fail(Link* l,QString message){
    if(l && l->open()) l->send(WD_ERROR,message.toUtf8().left(1024));
    if(l==control) schedule(message,false);
    else if(l) l->end(message,true);
}
void Host::submitPin(QString pin){
    if(!control || pair || authorized || closing) return;
    try {
        if(pin.isEmpty()) return fail(control,"Pairing cancelled");
        pair=std::make_unique<pairing::Server>(identity,control->cert(),pin);
        control->arm(10000);
        control->send(WD_HELLO,"pair");
    }catch(const std::exception& e){fail(control,e.what());}
}
bool Host::sendPanel(QJsonObject message){
    if(!hasPanel()) return false;
    const auto data=json(message);
    return data.size()<=WD_MAX_JSON && panelLink->send(WD_PANEL,data);
}
void Host::receive(Link* l,Frame h,const QByteArray& data){
    // A settings connection can outlive a video session. Never dispatch
    // streaming, pairing or remote input commands on this channel.
    if(l==panelLink){
        if(h.type==WD_PING){
            l->arm(16000);
            l->send(WD_PONG,{},0,h.pts);
        }else if(h.type==WD_PANEL){
            const auto payload=object(data);
            if(payload.isEmpty()) return l->end("Invalid settings message");
            emit panelMessage(payload);
        }else l->end("Invalid settings channel");
        return;
    }
    if(!probe && l!=control && h.type==WD_HELLO && data=="panel-v1"){
        const auto key=l->fingerprint();
        if(!pins.contains(QString::fromLatin1(key)) || (control && control->fingerprint()!=key) ||
           (!owner.isEmpty() && owner!=key) || (panelLink && panelLink->fingerprint()!=key) ||
           std::any_of(tracks.begin(),tracks.end(),[l](const Track& t){return t.link==l;}))
            return fail(l,"Unavailable");
        if(panelLink) panelLink->end();
        panelLink=l;
        l->arm(16000);
        if(l->send(WD_HELLO,"panel-v1")) emit panelAvailable(true);
        return;
    }
    if (ending || closing) {
        return;
    }
    if (transition && !(updating && l == control && authorized)) {
        return;
    }
    if(l!=control){
        if(h.type==WD_BIND && authorized && (!playing || updating) && !token.isEmpty() && data==token &&
           control && l->fingerprint()==control->fingerprint() && h.track<tracks.size() &&
           tracks[h.track].needsLink()){
            for(const auto& t:tracks) if(t.link==l) return fail(l,"Duplicate bind");
            tracks[h.track].link=l;
            l->arm(startupTimeoutMs(int(tracks.size())));
            for(const auto& t:tracks) if(t.needsLink()) return;
            token.clear();
            play();
            return;
        }
        if(control || h.type!=WD_HELLO || (data!="resume" && data!="pair")) return fail(l,"Unavailable");
        bool known=pins.contains(QString::fromLatin1(l->fingerprint()));
        if(data=="resume" && !known) return fail(l,"Pairing required");
        if(data=="pair" && (nowUs()<pairAfter || (!known && pins.size()>=12))) return fail(l,"Try later");
        if(!screens.empty() && owner!=l->fingerprint()) return fail(l,"Reconnecting");
        if(panelLink && panelLink->fingerprint()!=l->fingerprint()) panelLink->end();
        control=l;
        if(data=="resume"){
            authorized=true;
            control->send(WD_HELLO,"resume");
        }else{
            pairAfter=nowUs()+5000000;
            l->arm(90000);
            emit pinRequested(l->address());
        }
        return;
    }
    if(!authorized){
        if(!pair || h.type!=WD_PAIR) return fail(l,"Pairing required");
        auto step=pair->next(data);
        if(!l->send(WD_PAIR,step.message)) return;
        if(step.paired){
            authorized=true;
            auto id=QString::fromLatin1(l->fingerprint());
            if(!pins.contains(id)) pins.append(id);
            if(!probe) QSettings().setValue("trusted",pins);
            pair.reset();
            emit pairingDone();
        }
        return;
    }
    if(h.type==WD_STOP) return schedule("Undocked",false);
    if(h.type==WD_START && (tracks.empty() || (playing && !updating && cfg["updatesVersion"].toInt()==live::version)))
        return begin(object(data));
    if(h.type==WD_PING){
        if(playing && !updating) l->arm(live::heartbeatTimeoutMs(cfg,live::Endpoint::Host));
        l->send(WD_PONG,{},0,h.pts);
        if(!updating) for(auto& t:tracks) if(t.link) t.link->arm(10000);
        return;
    }
    if (h.type == WD_RELEASE && playing) {
        return input.releaseAll();
    }
    if (updating && (!retainingInput || (h.type != WD_DESK && h.type != WD_INPUT))) {
        return;
    }
    if(!playing) return fail(l,"Unexpected request");
    if(h.type==WD_DESK && !probe && cfg["workspaceRequest"].toInt()==1){
        emit deskMessage(object(data));
        return;
    }
    if(h.type==WD_BRIGHTNESS_STATE && !probe && cfg["brightnessRequest"].toInt()==1){
        if(h.track>=tracks.size() || data.size()!=1) return fail(l,"Invalid brightness state");
        const auto level=quint8(data[0]);
        if(level>100 && level!=WD_NO_BRIGHTNESS) return fail(l,"Invalid brightness value");
        auto& current=tracks[h.track].brightness;
        const int percent=level==WD_NO_BRIGHTNESS ? -1 : int(level);
        if(current!=percent){
            current=percent;
            emit brightnessChanged(cfg["tracks"].toArray()[h.track].toObject()["role"].toString(),percent);
            refreshBrightness();
        }
        return;
    }
    if(h.type==WD_INPUT && !cfg["viewOnly"].toBool()){
        input.handle(data);
        return;
    }
    if (h.type == WD_IDR && h.track < tracks.size()) {
        if (tracks[h.track].stream) {
            tracks[h.track].waiting = true;
            forceIdr(h.track);
        }
        return;
    }
    if(h.type==WD_RATE && h.track<tracks.size()){
        updateRate(h.track,qFromBigEndian<quint32>(data.constData()));
        return;
    }
    fail(l,"Unexpected control message");
}

void Host::updateRate(int i,quint32 bps){
    auto& t=tracks[i];
    if(!t.stream || bps<5000000 || bps>200000000 || t.bps==bps) return;
    t.bps=bps;
    QMetaObject::invokeMethod(executor,[this,s=t.stream,q=t.queued,bps]{
        if(!s->set_bitrate(bps)) QMetaObject::invokeMethod(this,[this,q]{
            if(q->slot>=0 && control) emit status("Hardware bitrate adjustment unavailable");
        });
    });
}

void Host::retire(Track& t){
    if(t.queued) t.queued->slot=-1;
    t.queued.reset();
    if(!t.stream) return;
    QMetaObject::invokeMethod(executor,[s=std::move(t.stream)]{s->stop();},Qt::QueuedConnection);
}

void Host::disableTrack(int i,QString why){
    if(!control || closing || ending || i<0 || i>=int(tracks.size())) return;
    if(cfg["updatesVersion"].toInt()!=live::version) return fail(control,why);
    auto& t=tracks[i];
    if(!t.issue.isEmpty()) return;
    if (retainingInput) {
        suspendInput();
    }
    t.issue=why.left(200);
    const bool lostAudio=std::exchange(t.audio,false);
    retire(t);
    if(lostAudio && playing && cfg["audio"].toBool()){
        const auto next=std::find_if(tracks.begin(),tracks.end(),[](const Track& other){
            return other.stream && !other.native && other.issue.isEmpty() && other.link && other.link->open();
        });
        if(next!=tracks.end()) setTrackAudio(*next,true);
    }
    emit status(QString("%1: %2").arg(cfg["tracks"].toArray()[i].toObject()["role"].toString(),why));
    if(playing && !updating) publishDisplays();
}

void Host::suspendInput() {
    retainingInput = false;
    input.releaseAll();
    edges.stop();
    emit workspaceChanged({});
}

bool Host::samePlacement(int macWidth, int macHeight) const {
    const auto previous = cfg["macbook"].toObject();
    if (previous["width"].toInt() != macWidth || previous["height"].toInt() != macHeight) {
        return false;
    }
    const auto oldRows = cfg["tracks"].toArray();
    for (const auto &screen : screens) {
        const auto &d = screen.spec;
        const int slot = live::findRole(oldRows, QString::fromStdString(d.role));
        if (slot < 0 || slot >= int(tracks.size())) {
            return false;
        }
        const auto prior = oldRows[slot].toObject();
        if (prior.value("hostX") != d.x || prior.value("hostY") != d.y ||
            prior.value("width") != d.width || prior.value("height") != d.height ||
            (tracks[slot].cursorHidden && tracks[slot].displayId != screen.id)) {
            return false;
        }
    }
    return true;
}

void Host::begin(QJsonObject request){
    if(transition) return;
    const bool liveChange=playing;
    const bool isolate=request["updatesRequest"].toInt()==live::version && !useExisting && !betterDisplay && !autoPlacement;
    auto reject=[&](QString why) {
        if(liveChange) control->send(WD_READY,json({{"updateError",why.left(256)}}));
        else fail(control,why);
    };
    if(liveChange && !isolate) return reject("Live update capability required");
    auto error=validateProfile(request);
    if(!error.isEmpty()) return reject(error);
    // Server-owned fields cannot be supplied by a client.
    const bool keepInput = request.take("keepInput").toBool();
    for (const auto key : {"updatesVersion", "inputUpdateVersion", "inputRetained", "textModesVersion", "workspaceVersion", "brightnessVersion", "token", "updateError"}) {
        request.remove(key);
    }
    if (isolate && request["inputUpdateRequest"].toInt() == live::inputUpdateVersion) {
        request["inputUpdateVersion"] = live::inputUpdateVersion;
    }
    auto list=request["tracks"].toArray();
    for(int i=0;i<list.size();++i){
        auto row=list[i].toObject();
        for(const auto key:{"reuse","issue","hostX","hostY"}) row.remove(key);
        list[i]=row;
    }
    auto plan = desk::plan(list);
    const bool hybrid=request["workspaceRequest"].toInt()==1;
    if(hybrid && (useExisting || betterDisplay || autoPlacement))
        return reject("Windows desktops require native virtual displays");
    if(plan.sound>=0 && !capture::screen_access()) return reject("Allow Screen Recording for Wireless Dock Host");
    if(plan.sound<0) request["audio"]=false;
    int codec=request["codec"].toInt();
    const bool automatic = codec == 0;
    std::set<std::tuple<int,int,int>> checked;
    auto supported=[&](int c){
        for(auto v:list){
            auto t=v.toObject();
            if(t["native"].toBool()) continue;
            const int w=t["width"].toInt(),h=t["height"].toInt();
            const auto mode=std::make_tuple(c,w,h);
            if(checked.count(mode)) continue;
            if(!capture::hardware_available(capture::Codec(c),w,h)) return false;
            checked.insert(mode);
        }
        return true;
    };
    for(auto entry:list){
        if(!entry.toObject()["native"].toBool() && entry.toObject()["yuv444"].toBool() && !codec) codec=2;
    }
    if (!codec && liveChange && automaticCodec &&
        std::any_of(tracks.cbegin(), tracks.cend(), [](const Track &t) {
            return bool(t.stream);
        })) {
        codec = cfg["codec"].toInt();
    }
    if(!codec) codec=supported(2)?2:1;
    if(!isolate && !supported(codec)) return reject("Hardware encoder unavailable: "+codecName(codec));
    request["codec"]=codec;
    bool allow=!probe && !viewOnly && !request["viewOnly"].toBool() && input::Host::permitted();
    request["viewOnly"]=!allow;
    request["localCursor"]=allow && !request["relative"].toBool() && request["localCursor"].toBool();
    std::vector<DisplaySpec> specs;
    for(int i=0;i<list.size();++i){
        auto t=list[i].toObject();
        t["fps"]=qMin(t["fps"].toInt(),maxFps);
        list[i]=t;
        if(plan.index[i]<0) continue;
        const auto origin=plan.virtuals[plan.index[i]].topLeft();
        specs.push_back({t["role"].toString().toStdString(),origin.x(),origin.y(),
                         t["width"].toInt(),t["height"].toInt(),t["fps"].toInt(),t["hidpi"].toBool()});
    }
    auto laptop=request["macbook"].toObject();
    for(auto& d:specs) if(d.x==0 && d.y==0 && !plan.compact && laptop["enabled"].toBool(true)){
        d.laptopX=laptop["x"].toInt();
        d.laptopY=laptop["y"].toInt();
        d.laptopWidth=laptop["width"].toInt();
        d.laptopHeight=laptop["height"].toInt();
    }
    try { if(!specs.empty()) validateLayout(specs); }
    catch (const std::exception& e) {return reject(e.what());}
    request["tracks"] = list;
    automaticCodec = automatic;
    auto proposedMap = live::inputMap(request);
    const auto oldRows = cfg["tracks"].toArray();
    const int timeout = startupTimeoutMs(int(list.size()));
    bool stopping = false;
    if (liveChange) {
        updating = true;
        retainingInput = keepInput && cfg.value("inputUpdateVersion").toInt() == live::inputUpdateVersion &&
                         request.value("inputUpdateVersion").toInt() == live::inputUpdateVersion && proposedMap == inputMap;
        for (int i = 0; i < int(tracks.size()); ++i) {
            auto &t = tracks[i];
            const auto prior = oldRows[i].toObject();
            const auto index = live::findRole(list, prior["role"].toString());
            if (t.link) {
                t.link->arm(timeout);
            }
            if (!t.issue.isEmpty()) {
                retainingInput = false;
            }
            if (!t.stream) {
                continue;
            }
            if (index >= 0 && live::sameEncoding(prior, list[index].toObject()) &&
                codec == cfg["codec"].toInt() && request["localCursor"] == cfg["localCursor"]) {
                continue;
            }
            if (t.cursorHidden) {
                retainingInput = false;
            }
            retire(t);
            stopping = true;
        }
        if (!retainingInput) {
            suspendInput();
        }
    }
    inputMap = std::move(proposedMap);
    grace.stop();
    control->arm(timeout);
    if (!stopping) {
        return applyDisplays(std::move(request), std::move(specs), std::move(plan), isolate);
    }
    auto apply = [this, g = generation, request = std::move(request), specs = std::move(specs), plan = std::move(plan), isolate]() mutable {
        if (g != generation || !control || closing || ending || !updating) {
            return;
        }
        try {
            applyDisplays(std::move(request), std::move(specs), std::move(plan), isolate);
        } catch (const std::exception &e) {
            if (closing) {
                return closeSession(QString::fromUtf8(e.what()));
            }
            fail(control, QString::fromUtf8(e.what()));
        }
    };
    QMetaObject::invokeMethod(executor, [this, apply = std::move(apply)]() mutable {
        QMetaObject::invokeMethod(this, std::move(apply), Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void Host::applyDisplays(QJsonObject request, std::vector<DisplaySpec> specs, desk::Plan plan, bool isolate) {
    const bool liveChange = playing;
    const bool hybrid = request["workspaceRequest"].toInt() == 1;
    const auto laptop = request["macbook"].toObject();
    auto list = request["tracks"].toArray();
    const auto oldRows = cfg["tracks"].toArray();
    DisplayIssues issues;
    std::vector<QRect> areas;
    if(useExisting){
        if(borrowedCenter && (!probe || list.size()!=1 || list[0].toObject()["role"]!="center" || request["audio"].toBool()))
            return fail(control,"Center comparison is video only");
        auto existing=borrowedCenter ? std::vector<ActiveDisplay>{existingDockCenter()} : existingDisplays();
        screens.clear();
        for(int i=0;i<list.size();++i){
            auto& d=specs[i];
            auto it=std::find_if(existing.begin(),existing.end(),[&](const auto& a){return a.spec.role==d.role;});
            if(it==existing.end()) throw std::runtime_error("Missing virtual display");
            const auto& a=it->spec;
            if(d.hidpi && !a.hidpi) throw std::runtime_error("The existing display is not HiDPI");
            auto row=list[i].toObject();
            row["hidpi"]=a.hidpi;
            row["x"]=a.x; row["y"]=a.y; row["width"]=a.width; row["height"]=a.height;
            list[i]=row;
            screens.push_back({{a.role,a.x,a.y,a.width,a.height,d.fps,a.hidpi},it->id});
        }
        // Normalise the wire layout to the remote center, retaining actual CG offsets for injection.
        int dx=0,dy=0;
        for(auto v:list) if(v.toObject()["role"]=="center"){dx=v.toObject()["x"].toInt();dy=v.toObject()["y"].toInt();}
        for(int i=0;i<list.size();++i){
            auto row=list[i].toObject();
            row["x"]=row["x"].toInt()-dx; row["y"]=row["y"].toInt()-dy; list[i]=row;
        }
        request["tracks"]=list;
        auto invalid=validateProfile(request);
        if(!invalid.isEmpty()) throw std::runtime_error(invalid.toStdString());
    } else if(!liveChange || requestedDisplays!=specs || screens.size()!=specs.size() ||
              std::any_of(screens.begin(),screens.end(),[](const auto& s){return !s.id;})){
        // Audio, input and codec settings do not require a WindowServer
        // transaction. Always revisit missing screens on an explicit retry.
        QScopedValueRollback<bool> lock(transition,true);
        if(specs.empty()){
            displays.stop();
            screens.clear();
        }else screens=screens.empty()?displays.start(specs,autoPlacement ? DisplayBackend::NativeAutoPlacement :
                (betterDisplay?DisplayBackend::BetterDisplay:DisplayBackend::Native),isolate?&issues:nullptr)
                :displays.update(specs,isolate?&issues:nullptr);
        requestedDisplays=specs;
    }
    if(!control || closing){closeSession("Connection lost during display change");return;}
    const auto [macWidth, macHeight] = builtInSize();
    if (retainingInput && (!issues.empty() || !samePlacement(macWidth, macHeight))) {
        suspendInput();
    }
    if(screens.size()+issues.size()!=specs.size()) return fail(control,"Display count changed during setup");
    std::vector<Track> next(list.size());
    for(int i=0;i<list.size();++i){
        auto row=list[i].toObject();
        auto& t=next[i];
        const auto role=row["role"].toString();
        t.native=row.value("native").toBool();
        t.channel=i;
        if(plan.index[i]>=0){
            if(const auto problem=issues.find(role.toStdString());problem!=issues.end()){
                emit status(QString::fromStdString(problem->second));
                t.issue="Display mode unavailable";
                if(!t.native) row["issue"]=t.issue;
            }else{
                const auto display=std::find_if(screens.begin(),screens.end(),[&](const auto& a){
                    return a.spec.role==role.toStdString();
                });
                if(display==screens.end() || !validOrigin(display->spec.x,display->spec.y))
                    return fail(control,"Unexpected display mapping");
                t.display=int(display-screens.begin());
                row["hostX"]=display->spec.x;
                row["hostY"]=display->spec.y;
                areas.emplace_back(display->spec.x,display->spec.y,display->spec.width,display->spec.height);
            }
        }
        const int from=live::findRole(oldRows,role);
        if(liveChange && from>=0 && from<int(tracks.size())){
            auto& previous=tracks[from];
            if(previous.stream && previous.link && previous.link->open() && t.display>=0 && !t.native &&
               previous.issue.isEmpty() && previous.displayId==screens[t.display].id){
                const auto display=t.display;
                t=std::move(previous);
                t.display=display;
                t.queued->slot=i;
                row["reuse"]=true;
            }
        }
        if(t.display>=0) t.displayId=screens[t.display].id;
        list[i]=row;
    }
    for(auto& old:tracks) retire(old);
    tracks=std::move(next);
    if(hybrid) request["laptopAnchor"]=laptop;
    request["macbook"]=QJsonObject{{"width",macWidth},{"height",macHeight},{"enabled",macWidth>0}};
    if (!retainingInput) {
        input.setScreens(areas);
    }
    owner=control->fingerprint();
    cfg=request;
    cfg["tracks"]=list;
    graceMs=qBound(0,request["grace"].toInt(15),120)*1000;
    if(isolate) cfg["updatesVersion"]=live::version;
    token.resize(16);
    for(int i=0;i<16;i+=4) qToBigEndian(QRandomGenerator::system()->generate(),token.data()+i);
    auto reply=cfg;
    if (retainingInput) {
        reply["inputRetained"] = true;
    }
    // Explicit acknowledgment. A WD01 host predating these options echoed
    // unknown fields, so echoing a request alone cannot confirm quality.
    reply["textModesVersion"]=1;
    if(hybrid) reply["workspaceVersion"]=1;
    // This is a separate capability: older hosts echo unknown request fields.
    reply["brightnessVersion"]=!probe && request["brightnessRequest"].toInt()==1 ? 1 : 0;
    reply["token"]=QString::fromLatin1(token.toHex());
    const int setupGeneration = generation;
    emit readyForTest();
    if (setupGeneration != generation || !control || closing) {
        return;
    }
    if(control->send(WD_READY,json(reply)) &&
       std::none_of(tracks.begin(),tracks.end(),[](const Track& t){return t.needsLink();})){
        token.clear();
        play();
    }
}
void Host::forceIdr(int i){
    auto& t=tracks[i];
    if(!t.stream) return;
    const auto now=nowUs();
    constexpr qint64 minKeyframeIntervalUs=120000;
    const auto remaining=minKeyframeIntervalUs-(now-t.lastIdr);
    // Coalesce recovery requests and let the existing backlog drain before
    // generating another large keyframe, including on an idle desktop.
    if(t.waiting && t.refreshScheduled) return;
    const auto budget=VideoBackpressure::softBytes(t.bps);
    if(remaining>0 || (t.waiting && t.link && t.link->pending()>budget)){
        if(!t.waiting) return;
        t.refreshScheduled=true;
        auto resume=[this,q=t.queued]{
            if(q->slot<0 || closing) return;
            auto& track=tracks[q->slot];
            track.refreshScheduled=false;
            if(track.waiting && track.link && track.link->open()) forceIdr(q->slot);
        };
        if(remaining>0)
            QTimer::singleShot(int((remaining+999)/1000),Qt::PreciseTimer,this,resume);
        else{
            connect(t.link,&Link::drained,this,resume,Qt::ConnectionType(Qt::QueuedConnection|Qt::SingleShotConnection));
            t.link->notifyWhenDrained(budget);
        }
        return;
    }
    ++t.refreshes;
    t.lastIdr=now;
    QMetaObject::invokeMethod(executor,[s=t.stream]{s->request_idr();});
}
void Host::postVideo(int i,QByteArray bytes,quint64 pts,bool key,qint64 encodedAt){
    auto& t=tracks[i];
    if(!t.link || !t.link->open()) return;
    const auto pendingBytes=t.link->pending();
    t.peakPending=std::max(t.peakPending,pendingBytes);
    if(pendingBytes>VideoBackpressure::softBytes(t.bps)) ++t.overBudget;
    const auto now=nowUs();
    const bool strict=queueTrace && queueTrace->strict(now);
    const bool drop=strict ? pendingBytes>VideoBackpressure::softBytes(t.bps)
                           : t.pressure.drop(pendingBytes,t.bps,t.fps,now,key ? 0 : bytes.size());
    if(queueTrace) queueTrace->record(*t.link, i,now,encodedAt,pts,bytes.size(),key,
        pendingBytes,VideoBackpressure::softBytes(t.bps),strict,drop ? 1 : (t.waiting && !key ? 2 : 0));
    if(drop){
        t.waiting=true;
        ++t.backlogDrops;
        forceIdr(i);
        return;
    }
    if(t.waiting && !key){++t.keyWaitDrops;forceIdr(i);return;}
    t.waiting=false;
    if(t.link->send(WD_VIDEO,bytes,t.channel,pts,key)){
        ++t.sent;
        if(key && !strict) t.pressure.sentKey(bytes.size());
    }
}
void Host::postAudio(QByteArray bytes,quint64 pts){
    if(control && control->pending()<32768) control->send(WD_AUDIO,bytes,0,pts);
}
void Host::setBrightnessKeys(bool enabled){
    allowBrightness=enabled;
    refreshBrightness();
}
void Host::refreshBrightness(){
    const bool ready=allowBrightness && !probe && playing && !ending && !closing && control && authorized &&
        std::any_of(tracks.begin(),tracks.end(),[](const auto& t){return t.brightness>=0;});
    if(ready==keysActive) return;
    if(!ready) brightnessKeys.stop();
    keysActive=ready && brightnessKeys.start([this](int step){return brightnessStep(step);});
    emit brightnessReadyChanged(keysActive);
}
bool Host::brightnessStep(int direction){
    if(!allowBrightness || !keysActive || !playing || transition || closing || !control || !authorized) return false;
    // Include local panels as candidates so a window on the laptop, or
    // mostly on an unrelated display, is never attributed to a streamed LG.
    uint32_t count=0;
    if(CGGetActiveDisplayList(0,nullptr,&count)!=kCGErrorSuccess || !count) return false;
    // Include a spare slot to detect topology growth between the two calls.
    std::vector<CGDirectDisplayID> ids(size_t(count)+1);
    if(CGGetActiveDisplayList(uint32_t(ids.size()),ids.data(),&count)!=kCGErrorSuccess ||
       count+1!=ids.size()) return false;
    std::vector<QRect> areas;
    for(uint32_t i=0;i<count;++i){
        const auto r=CGDisplayBounds(ids[i]);
        areas.emplace_back(int(r.origin.x),int(r.origin.y),int(r.size.width),int(r.size.height));
    }
    const int focused=input::focusedScreen(areas);
    if(focused<0 || focused>=int(count)) return false;
    for(int i=0;i<int(tracks.size());++i){
        if(tracks[i].native || tracks[i].display<0 || ids[focused]!=screens[tracks[i].display].id || tracks[i].brightness<0) continue;
        const auto step=direction>0 ? WD_BRIGHTER : WD_DIMMER;
        // Never block a system event on the network or a physical DDC read.
        QMetaObject::invokeMethod(this,[this,g=generation,i,step]{
            if(g==generation && playing && !closing && !updating && keysActive && control && i<int(tracks.size()) && tracks[i].brightness>=0)
                control->send(WD_BRIGHTNESS_STEP,QByteArray(1,char(step)),i);
        },Qt::QueuedConnection);
        return true;
    }
    return false;
}
void Host::setEdgeTransitions(bool enabled){
    edgeEnabled=enabled;
    refreshEdges();
}
std::vector<ActiveDisplay> Host::outputs() const{
    std::vector<ActiveDisplay> out;
    auto list=cfg["tracks"].toArray();
    for(int i=0;i<int(tracks.size());++i){
        if(!tracks[i].native && tracks[i].display>=0) out.push_back(screens.at(tracks[i].display));
        else out.push_back({{list[i].toObject()["role"].toString().toStdString(),0,0,0,0,0},0});
    }
    return out;
}
void Host::setStreamCursor(int track,bool visible,qint64 turn){
    if(!playing || probe || closing || ending || cfg["workspaceRequest"].toInt()!=1 ||
       track<0 || track>=int(tracks.size()) || !tracks[track].stream){
        if(!visible) emit streamCursorHidden(turn,false);
        return;
    }
    tracks[track].cursorHidden = !visible;
    QMetaObject::invokeMethod(executor,[this,stream=tracks[track].stream,visible,turn,g=generation]{
        const bool ok=stream->show_cursor(visible);
        QMetaObject::invokeMethod(this,[this,g,visible,turn,ok]{
            if(g!=generation || !playing || closing || ending) return;
            if(!visible) emit streamCursorHidden(turn,ok);
            else if(!ok) emit status("Could not restore the stream cursor");
        },Qt::QueuedConnection);
    });
}
bool Host::sendDesk(const QJsonObject& message){
    if(!control || closing || !playing || !authorized || probe || cfg["workspaceRequest"].toInt()!=1) return false;
    const auto data=json(message);
    return data.size()<=WD_MAX_JSON && control->send(WD_DESK,data);
}
void Host::refreshEdges(){
    edges.stop();
    if(!probe && playing && !closing && authorized && cfg["workspaceRequest"].toInt()==1){
        QVector<desk::Tile> tiles;
        auto list=cfg["tracks"].toArray();
        for(int i=0;i<int(tracks.size());++i){
            const auto t=list[i].toObject();
            QRect area;
            if(tracks[i].display>=0 && screens[tracks[i].display].id){
                const auto& d=screens[tracks[i].display].spec;
                area=QRect(d.x,d.y,d.width,d.height);
            }
            const auto logical=(!tracks[i].native && !tracks[i].issue.isEmpty()) ? QRect() : desk::rect(t);
            tiles.push_back({t["role"].toString(),logical,area,tracks[i].native,t["macInput"].toBool()});
        }
        const auto [w,h]=builtInSize();
        if(w>0 && h>0 && CGDisplayIsBuiltin(CGMainDisplayID())){
            auto laptop=desk::rect(cfg["laptopAnchor"].toObject());
            if(!laptop.isValid() || laptop.size()!=QSize(w,h)){
                const auto a=std::find_if(tiles.begin(),tiles.end(),[](auto& t){return t.role=="center";});
                if(a!=tiles.end()) laptop=QRect((a->logical.width()-w)/2,a->logical.height(),w,h);
            }
            tiles.push_back({"macbook",laptop,QRect(0,0,w,h)});
        }
        emit workspaceChanged(tiles);
        return;
    }
    if(!edgeEnabled || probe || !playing || closing || !authorized || useExisting || betterDisplay ||
       !CGDisplayIsBuiltin(CGMainDisplayID())) return;
    const auto [width,height]=builtInSize();
    QRect center;
    std::vector<QRect> areas;
    for(const auto& active:screens){
        const auto& d=active.spec;
        const QRect rect(d.x,d.y,d.width,d.height);
        areas.push_back(rect);
        if(d.role=="center") center=rect;
    }
    if(!center.isEmpty()) edges.configure({0,0,width,height},areas,center);
}
void Host::publishDisplays(){
    QStringList labels;
    QVariantMap formats;
    const auto list=cfg["tracks"].toArray();
    for(int i=0;i<int(tracks.size());++i){
        const auto row=list[i].toObject();
        const auto& t=tracks[i];
        const auto role=row["role"].toString();
        if(!t.issue.isEmpty()){
            labels<<role+"  ·  "+t.issue;
            formats.insert(role,QVariantMap{{"issue",t.issue}});
        }else if(t.native){
            labels<<role+"  ·  Windows";
            formats.insert(role,QVariantMap{{"native",true},{"park",row["park"].toBool()}});
        }else{
            const auto& d=screens.at(t.display).spec;
            const auto full=row["yuv444"].toBool();
            formats.insert(role,QVariantMap{{"yuv444",full},{"hidpi",d.hidpi},{"fps",d.fps}});
            labels<<QString("%1  ·  %2 × %3  ·  %4 Hz  ·  %5%6").arg(role)
                .arg(d.width).arg(d.height).arg(d.fps).arg(full?"4:4:4":"4:2:0",d.hidpi?"  ·  HiDPI":"");
        }
    }
    emit displaysChanged(labels);
    emit streamFormatsChanged(formats);
}

void Host::setTrackAudio(Track& t,bool enabled){
    if(t.audio==enabled || !t.stream) return;
    t.audio=enabled;
    QMetaObject::invokeMethod(executor,[this,s=t.stream,q=t.queued,enabled]{
        if(!s->set_audio(enabled)) QMetaObject::invokeMethod(this,[this,q,enabled]{
            if(q->slot<0 || tracks[q->slot].audio!=enabled) return;
            tracks[q->slot].audio=false;
            emit status("Could not switch audio capture");
        });
    });
}

void Host::startTrack(int i,bool sound){
    auto& t=tracks[i];
    const auto params=cfg["tracks"].toArray()[i].toObject();
    const auto& d=screens.at(t.display).spec;
    const auto bps=quint32(params["bitrate"].toInt());
    if(t.stream){
        updateRate(i,bps);
        setTrackAudio(t,sound);
        return;
    }
    t.bps=bps;
    t.audio=sound;
    t.fps=d.fps;
    capture::Config c{t.displayId,uint32_t(d.width),uint32_t(d.height),uint32_t(d.fps),
        bps,capture::Codec(cfg["codec"].toInt()),sound,!cfg["localCursor"].toBool()};
    c.yuv444=params["yuv444"].toBool();
    t.stream=std::make_shared<capture::Stream>();
    auto q=t.queued=std::make_shared<Track::Pending>();
    q->slot=i;
    capture::Callbacks cb;
    cb.error=[this,q](const std::string& msg){
        QMetaObject::invokeMethod(this,[this,q,text=QString::fromStdString(msg)]{
            if(q->slot>=0) disableTrack(q->slot,text);
        },Qt::QueuedConnection);
    };
    cb.video=[this,q](const uint8_t* p,size_t size,uint64_t pts,bool key){
        if(q->count.fetch_add(1)>=3){
            --q->count;
            if(q->discarded.fetch_add(1)==0){
                QMetaObject::invokeMethod(this,[this,q]{
                    if(q->slot<0 || closing) return;
                    auto& t=tracks[q->slot];
                    t.callbackDrops+=q->discarded.exchange(0);
                    t.waiting=true;
                    forceIdr(q->slot);
                },Qt::QueuedConnection);
            }
            return;
        }
        const auto encodedAt=nowUs();
        QByteArray bytes(reinterpret_cast<const char*>(p),qsizetype(size));
        QMetaObject::invokeMethod(this,[this,q,bytes,pts,key,encodedAt]{
            --q->count;
            if(q->slot>=0 && !closing) postVideo(q->slot,bytes,pts,key,encodedAt);
        },Qt::QueuedConnection);
    };
    cb.audio=[this,q](const int16_t* p,size_t n,uint64_t pts){
        QByteArray bytes(reinterpret_cast<const char*>(p),qsizetype(n*4));
        QMetaObject::invokeMethod(this,[this,q,bytes,pts]{
            if(q->slot>=0 && !closing && tracks[q->slot].audio) postAudio(bytes,pts);
        },Qt::QueuedConnection);
    };
    QMetaObject::invokeMethod(executor,[s=t.stream,c,cb,cancelled=cancelStart]{
        if(cancelled->load()) return;
        std::string detail;
        if(!s->start(c,cb,detail)) cb.error(detail);
    },Qt::QueuedConnection);
}

void Host::play(){
    playing=true;
    cancelStart=std::make_shared<std::atomic_bool>(false);
    const auto rows=cfg["tracks"].toArray();
    int sound=-1;
    if(cfg["audio"].toBool()){
        for(int i=0;i<int(tracks.size());++i)
            if(!tracks[i].native && tracks[i].issue.isEmpty() && (sound<0 || rows[i].toObject()["role"]=="center"))
                sound=i;
    }
    for(int i=0;i<int(tracks.size());++i){
        if(!tracks[i].native && tracks[i].issue.isEmpty()) startTrack(i,i==sound);
    }
    QMetaObject::invokeMethod(executor,[this,g=generation,cancelled=cancelStart]{
        if(cancelled->load()) return;
        QMetaObject::invokeMethod(this,[this,g]{
            if(g!=generation || closing || !control) return;
            updating=false;
            statsTime=nowUs();
            stats.start(1000);
            control->send(WD_PLAY);
            if (!retainingInput) {
                refreshEdges();
            }
            retainingInput = false;
            refreshBrightness();
            queueDisplayChange();
            emit status(control->address()+" · "+codecName(cfg["codec"].toInt())+(cfg["viewOnly"].toBool()?" · View only":""));
            publishDisplays();
        });
    });
}
void Host::queueDisplayChange(){
    if(!playing || updating || closing || displayChangeQueued) return;
    displayChangeQueued=true;
    QMetaObject::invokeMethod(this,[this]{
        displayChangeQueued=false;
        displayChanged();
    },Qt::QueuedConnection);
}
void Host::displayChanged(){
    if(!control || !playing || closing || transition || updating) return;
    QJsonObject report;
    try {
        if(borrowedCenter && existingDockCenter().id!=screens.front().id) return schedule("Trial display changed",false);
        if(screens.empty() && cfg["workspaceRequest"].toInt()==1){
            auto [w,h]=builtInSize();
            if(w!=cfg["macbook"].toObject()["width"].toInt() || h!=cfg["macbook"].toObject()["height"].toInt()){
                cfg["macbook"]=QJsonObject{{"width",w},{"height",h}};
                report["layout"]=QJsonObject{{"x",0},{"y",0},{"width",w},{"height",h}};
                refreshEdges();
            }
        }
        if(!useExisting && displays.needsUpdate()){
            edges.stop();
            input.releaseAll();
            {
                QScopedValueRollback<bool> lock(transition,true);
                if(!cfg["liveLayout"].toBool() ||
                   (!displays.reflowLaptop(screens) &&
                    (cfg["updatesVersion"].toInt()!=live::version || !displays.observe(screens))))
                    return schedule("Display topology changed",true);
            }
            if(!control || closing) return closeSession("Disconnected during layout change",true);
            std::vector<QRect> areas;
            const auto [width,height]=builtInSize();
            QJsonObject positions;
            for(const auto& active:screens){
                if(!active.id) continue;
                const auto& d=active.spec;
                areas.emplace_back(d.x,d.y,d.width,d.height);
                positions[QString::fromStdString(d.role)]=QJsonObject{{"x",d.x},{"y",d.y}};
                if(d.role=="center" || !report.contains("layout")) report["layout"]=QJsonObject{
                    {"x",d.x},{"y",d.y},{"width",width},{"height",height}};
            }
            for(int i=0;i<int(tracks.size());++i){
                const auto& t=tracks[i];
                if(t.display>=0 && !screens[t.display].id && !t.native)
                    disableTrack(i,"Display no longer active");
            }
            if(!report.contains("layout")) report["layout"]=QJsonObject{{"x",0},{"y",0},{"width",width},{"height",height}};
            report["positions"]=positions;
            input.setScreens(areas);
            refreshEdges();
            emit layoutChanged(width ? "Primary MacBook" : "Primary center");
            for(int i=0;i<int(tracks.size());++i) forceIdr(i);
        }
    }catch(const std::exception& e){
        if(closing) return closeSession(e.what(),true);
        return schedule(e.what(),true);
    }
    if(!report.isEmpty()) this->report(report);
}
void Host::report(QJsonObject report){
    if(!control || !playing || closing || transition || updating) return;
    qint64 now=nowUs();
    double dt=qMax<qint64>(1,now-statsTime)/1e6;
    statsTime=now;
    QJsonArray rows;
    for(auto& t:tracks){
        if(!t.issue.isEmpty()){ rows.append(QJsonObject{{"issue",t.issue}});continue; }
        if(t.native){rows.append(QJsonObject{{"native",true}});continue;}
        auto a=t.stream->stats();
        auto& b=t.last;
        auto captures=a.capture_samples-b.capture_samples;
        auto encoded=a.encoded-b.encoded;
        // Per-stage cumulative counters tolerate a delayed status message.
        // Backlog means a local send queue limit, not measured packet loss.
        const QJsonObject sources{{"preEncode",double(a.superseded)},{"encoder",double(a.encoder_drops)},
            {"handoff",double(t.callbackDrops)},{"sendQueue",double(t.backlogDrops)},
            {"keyWait",double(t.keyWaitDrops)}};
        rows.append(QJsonObject{{"cap",qRound((a.captured-b.captured)/dt)},{"enc",qRound(encoded/dt)},
            {"tx",qRound((t.sent-t.previousSent)/dt)},{"dropSources",sources},
            {"pressure",QJsonObject{{"peakBytes",t.peakPending},{"overBudget",t.overBudget},
                                     {"budget",double(VideoBackpressure::softBytes(t.bps))},{"refreshes",t.refreshes}}},
            {"capMs",captures?(a.capture_us-b.capture_us)/1000./captures:-1.},
            {"encMs",encoded?(a.encode_us-b.encode_us)/1000./encoded:-1.},
            {"dropped",double(a.dropped+t.callbackDrops+t.backlogDrops+t.keyWaitDrops)},
            {"hw",a.hardware},{"audio",double(a.audio_frames)}});
        t.previousSent=t.sent;
        t.peakPending=0;
        t.overBudget=t.refreshes=0;
        b=a;
    }
    report["tracks"]=rows;
    control->send(WD_STATS,json(report));
}
void Host::closeSession(QString why,bool retain){
    if(ending) return;
    edges.stop();
    if(transition){closing=true;return;}
    emit workspaceChanged({});
    ending=true;
    refreshBrightness();
    ++generation;
    stats.stop();
    input.releaseAll();
    pair.reset();
    if(control) control->end(why,true);
    control=nullptr;
    for(auto& t:tracks) if(t.link) t.link->end();
    for(auto& t:tracks) if(t.queued) t.queued->slot=-1;
    if(playing){
        cancelStart->store(true);
        QMetaObject::invokeMethod(executor,[this]{
            for(auto& t:tracks) if(t.stream) t.stream->stop();
        },Qt::BlockingQueuedConnection);
    }
    tracks.clear();
    updating = playing = retainingInput = false;
    inputMap = {};
    token.clear();
    authorized=false;
    if(retain && graceMs && !screens.empty()) grace.start(graceMs);
    else restore();
    closing=ending=false;
    emit pairingDone();
    emit displaysChanged({});
    emit streamFormatsChanged({});
    emit status(why);
}
void Host::restore(){
    QScopedValueRollback<bool> lock(transition,true);
    grace.stop();
    owner.clear();
    requestedDisplays.clear();
    screens.clear();
    try { displays.stop(); }
    catch(const std::exception& e){qWarning()<<"Layout restore failed"<<e.what();emit status(e.what());}
}
}
