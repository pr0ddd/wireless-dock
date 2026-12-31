// SPDX-License-Identifier: GPL-3.0-only
#include "client.hpp"
#include "workspace.hpp"
#include "drop_summary.hpp"
#include "live_profile.hpp"
#include <QMediaDevices>
#include <QAudioDevice>
#include <QScreen>
#include <QGuiApplication>
#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QtEndian>
#include <QDebug>
#include <cmath>
#include <algorithm>

namespace wd {
static QString ms(double v){return v>=0 ? QString::number(v,'f',2):QStringLiteral("—");}
Client::Client(bool test,bool show):probe(test),preview(show),identity(pairing::loadIdentity("client",test)){
    if(!test){
        peer=QSettings().value("trusted").toByteArray();
        keyboard=std::make_unique<input::Client>(
            [this](const QByteArray& p){if(control && playing && !cfg["viewOnly"].toBool()) control->send(WD_INPUT,p);},
            [this](input::Action a){QTimer::singleShot(0,this,[this,a]{emit shortcut(a);});});
        keyboard->onFocusLost([this]{ if(controlled) release(); });
        auto devices=new QMediaDevices(this);
        connect(devices,&QMediaDevices::audioOutputsChanged,this,[this]{
            if(playing && !updating && !closing) syncAudio(settings);
        });
        connect(qGuiApp,&QGuiApplication::screenRemoved,this,&Client::outputRemoved);
    }
    search.setSingleShot(true);
    connect(&search,&QTimer::timeout,this,[this]{quit("Mac not found",true);});
    connect(&udp,&QUdpSocket::readyRead,this,[this]{
        while(udp.hasPendingDatagrams()){
            auto d=udp.receiveDatagram(100);
            if(!search.isActive() || d.data().size()!=69 || !d.data().startsWith("WD01!")) continue;
            if(!peer.isEmpty() && d.data().mid(5)!=peer) continue;
            search.stop();
            dial(d.senderAddress().toString());
        }
    });
    connect(&panelHeartbeat,&QTimer::timeout,this,[this]{
        if(panelReady()) panelLink->send(WD_PING,{},0,nowUs());
    });
    ping.setTimerType(Qt::PreciseTimer);
    connect(&ping,&QTimer::timeout,this,[this]{
        // A ping after WD_START tells a host that has sent WD_PLAY to shorten
        // its setup deadline. Wait until local output setup and WD_PLAY finish.
        if(!control || closing || updating) return;
        const auto now=nowUs();
        maxPingGap=qMax(maxPingGap,now-lastPing);
        lastPing=now;
        control->send(WD_PING,{},0,now);
    });
}
Client::~Client(){closePanel();stop();}
void Client::outputRemoved(QScreen* removed){
    if(!removed || !playing || closing || ending) return;
    for(auto& track:tracks){
        if(track.output!=removed) continue;
        if(!supportsUpdates()){
            quit("Display removed",true);
        }else{
            track.awaitingScreen=track.video && track.issue.isEmpty() && track.link && track.link->open();
            if(!track.awaitingScreen) emit deskReleased();
            track.output=nullptr;
            track.issue="Display removed";
            track.brightness=-1;
            if(track.video) track.video->detachOutput();
            publishIssues();
        }
        emit selectedOutputRemoved();
        return;
    }
}
void Client::openPanel(const QString& address,quint16 port){
    if(probe || !trusted() || panelLink || address.isEmpty() || !port) return;
    Link* link=panelLink=new Link(identity,this);
    connect(link,&Link::connected,this,[this,link]{
        if(link!=panelLink || !trusted() || link->fingerprint()!=peer) return link->end("Unpaired");
        link->send(WD_HELLO,"panel-v1");
    });
    connect(link,&Link::closed,this,[this,link]{
        if(link!=panelLink) return;
        panelLink=nullptr;
        panelHeartbeat.stop();
        if(panelConnected){
            panelConnected=false;
            emit panelAvailable(false);
        }
    });
    connect(link,&Link::received,this,[this,link](Frame h,QByteArray bytes){
        if(link!=panelLink || !trusted() || link->fingerprint()!=peer) return link->end("Unpaired");
        if(!panelConnected){
            if(h.type!=WD_HELLO || bytes!="panel-v1") return link->end("Panel unavailable");
            panelConnected=true;
            link->arm(16000);
            panelHeartbeat.start(4000);
            emit panelAvailable(true);
        }else if(h.type==WD_PONG){
            link->arm(16000);
        }else if(h.type==WD_PANEL){
            const auto message=object(bytes);
            if(message.isEmpty()) return link->end("Invalid settings request");
            emit panelMessage(message);
        }else link->end("Invalid settings channel");
    });
    link->dial(address,port);
}
bool Client::sendPanel(QJsonObject message){
    if(!panelReady()) return false;
    const auto data=json(message);
    if(data.size()>WD_MAX_JSON) return panelLink->send(WD_PANEL,json({{"op","error"},{"error","Settings payload too large"}}));
    return panelLink->send(WD_PANEL,data);
}
void Client::closePanel(){
    if(panelLink) panelLink->end();
}
bool Client::sendDesk(const QJsonObject& message){
    if(!control || closing || !playing || probe || cfg["workspaceVersion"].toInt()!=1) return false;
    const auto data=json(message);
    return data.size()<=WD_MAX_JSON && control->send(WD_DESK,data);
}
void Client::configure(QVariantMap options){
    if(keyboard && (!playing || settings["hotkeys"]!=options["hotkeys"] || settings["remap"]!=options["remap"])){
        auto keys=options["hotkeys"].toStringList();
        if(!keys.isEmpty() && !keyboard->setHotkeys(keys)) emit status(keyboard->hotkeyErrors().join(" · "));
        QHash<int,int> remap;
        auto map=options["remap"].toMap();
        for(auto i=map.begin();i!=map.end();++i) remap.insert(i.key().toInt(),i.value().toInt());
        keyboard->setRemap(remap);
    }
    if(!playing || updating) return;
    syncAudio(options);
    setBitrates(options);
    settings=options;
}
void Client::publishIssues(){
    if(!playing || updating || closing || ending) return;
    QVariantMap issues;
    if(!audioIssue.isEmpty()) issues.insert("audio",audioIssue);
    for(const auto& t:tracks) if(!t.issue.isEmpty()){
        auto name=t.output ? t.output->model().trimmed() : QString();
        if(name.isEmpty()) name=t.role;
        issues.insert(t.role,name+" · "+t.issue);
    }
    emit issuesChanged(issues);
}
void Client::syncAudio(const QVariantMap& options){
    if(probe || !cfg["audio"].toBool()){
        audio.reset();
        audioDevice.clear();
        audioIssue.clear();
        publishIssues();
        return;
    }
    const auto selected=QByteArray::fromBase64(options["outputId"].toByteArray());
    const auto device=selected.isEmpty()?QMediaDevices::defaultAudioOutput().id():selected;
    const auto volume=options["volume"].toFloat();
    const auto available=QMediaDevices::audioOutputs();
    const bool present=std::any_of(available.begin(),available.end(),[&](const auto& d){return d.id()==device;});
    if(audio && audioDevice==device && present){
        audio->setVolume(volume);
        return;
    }
    auto candidate=std::make_unique<render::Audio>();
    candidate->setVolume(volume);
    QString why;
    if(!present || !candidate->start(why,device)){
        audio.reset();
        audioDevice.clear();
        audioIssue="Audio output unavailable";
        emit status(audioIssue+" · "+why);
        publishIssues();
        return;
    }
    connect(candidate.get(),&render::Audio::error,this,[this,sink=QPointer<render::Audio>(candidate.get())](const QString& e){
        if(!sink || sink!=audio.get()) return;
        audio.reset();
        audioDevice.clear();
        audioIssue="Audio output stopped";
        emit status(e);
        publishIssues();
    },Qt::QueuedConnection);
    audio=std::move(candidate);
    audioDevice=device;
    audioIssue.clear();
    publishIssues();
    emit status("Audio output active");
}
bool Client::supportsUpdates() const{
    return playing && !closing && control && cfg["updatesVersion"].toInt()==live::version;
}
void Client::suspendInput(){
    retainingInput=false;
    sendDesk({{"op","leave"}});
    emit deskReleased();
    if(keyboard) keyboard->setActive(false);
}
void Client::finishUpdate(const QString& error){
    const bool resetDesk=!error.isEmpty() && !retainingInput && controlled;
    updating=retainingInput=false;
    proposed.clear();
    if(resetDesk) sendDesk({{"op","reset"}});
    if(keyboard) keyboard->setActive(controlled && !cfg["viewOnly"].toBool());
    for(int i=0;i<int(tracks.size());++i){
        auto& track=tracks[i];
        if(track.requestKey){
            track.requestKey=false;
            control->send(WD_IDR,{},i);
        }
        if(track.brightness>=0) setBrightnessState(i,track.brightness);
    }
    emit applied(error);
}
void Client::updateSession(const QVariantMap& options){
    if(!supportsUpdates() || updating) return;
    auto profile=live::request(options);
    const auto why=validateProfile(profile);
    if(!why.isEmpty()){emit applied(why);return;}
    proposed=options;
    updating=true;
    retainingInput=cfg.value("inputUpdateVersion").toInt()==live::inputUpdateVersion &&
        live::samePeer(settings,options) &&
        live::inputMap(live::topology(settings))==live::inputMap(live::topology(options)) &&
        std::all_of(tracks.cbegin(),tracks.cend(),[](const Track& t){return t.issue.isEmpty() || t.awaitingScreen;});
    if(!retainingInput) suspendInput();
    configure(options);
    request();
}
void Client::setBitrates(const QVariantMap& options){
    if(!playing || !control || closing) return;
    auto requested=requestedProfile(options)["tracks"].toArray();
    if(requested.size()!=int(tracks.size())) return;
    for(int i=0;i<requested.size();++i){
        auto row=requested[i].toObject();
        int bps=row["bitrate"].toInt();
        if(!tracks[i].video) continue;
        if(row["role"].toString()!=tracks[i].role || tracks[i].target==bps || bps<5000000 || bps>200000000) continue;
        QByteArray payload(4,0);
        qToBigEndian(quint32(bps),payload.data());
        if(!control->send(WD_RATE,payload,i)) return;
        tracks[i].target=bps;
    }
}
void Client::start(QVariantMap options,bool byUser){
    if(active() || closing) return;
    settings=options;
    manual=byUser;
    if(!manual && peer.isEmpty()) return quit("Pair manually first");
    auto why=validateProfile(requestedProfile(settings));
    if(!why.isEmpty()) return quit(why);
    emit status("Connecting…");
    auto host=settings["host"].toString().trimmed();
    if(!host.isEmpty()) return dial(host);
    if(panelReady()) return dial(panelLink->address());
    search.start(2500);
    if(udp.state()!=QAbstractSocket::BoundState && !udp.bind(QHostAddress::AnyIPv4,0))
        return quit(udp.errorString());
    for(const auto& iface:QNetworkInterface::allInterfaces()){
        if(!iface.flags().testFlag(QNetworkInterface::IsUp) || !iface.flags().testFlag(QNetworkInterface::CanBroadcast)) continue;
        for(const auto& addr:iface.addressEntries()) if(!addr.broadcast().isNull())
            udp.writeDatagram("WD01?",addr.broadcast(),settings["port"].toUInt());
    }
}
void Client::dial(QString host){
    Link* l=control=new Link(identity,this);
    connect(l,&Link::connected,this,[this,l]{
        if(!peer.isEmpty() && l->fingerprint()!=peer) return quit("Host certificate changed");
        if(peer.isEmpty() && !manual) return quit("Manual pairing required");
        l->arm(95000);
        if(peer.isEmpty()){
            try{
                auto code=pairing::generatePin();
                pair=std::make_unique<pairing::Client>(identity,l->cert(),code);
                emit pin(code);
            }catch(const std::exception& e){return quit(e.what());}
        }
        l->send(WD_HELLO,peer.isEmpty()?"pair":"resume");
    });
    connect(l,&Link::closed,this,[this](QString why){quit(why,true);});
    connect(l,&Link::received,this,[this](Frame h,QByteArray bytes){
        try { if(!closing) receive(h,bytes); }
        catch(const std::exception& e){quit(e.what());}
    });
    l->dial(host,settings["port"].toUInt());
}
void Client::request(){
    emit pin({});
    auto profile=live::request(updating ? proposed : settings);
    const int timeout=startupTimeoutMs(int(profile["tracks"].toArray().size()));
    control->arm(timeout);
    for(auto& t:tracks) if(t.link) t.link->arm(timeout);
    profile["liveLayout"]=true;
    if(!probe) profile["brightnessRequest"]=1;
    profile["updatesRequest"]=live::version;
    profile["inputUpdateRequest"]=live::inputUpdateVersion;
    if(updating && retainingInput) profile["keepInput"]=true;
    awaitingReady=true;
    control->send(WD_START,json(profile));
}
void Client::receive(Frame h,QByteArray data){
    if(h.type==WD_ERROR) return quit(QString::fromUtf8(data),data=="Unavailable");
    if(h.type==WD_STOP) return quit("Undocked");
    if(pair){
        if(h.type!=WD_PAIR && !(h.type==WD_HELLO && data=="pair")) return quit("Pairing interrupted");
        auto step=pair->next(h.type==WD_HELLO ? QByteArray() : data);
        if(!step.paired){control->send(WD_PAIR,step.message);return;}
        peer=control->fingerprint();
        if(!probe) QSettings().setValue("trusted",peer);
        pair.reset();
        return request();
    }
    if(peer.isEmpty() || peer!=control->fingerprint()) return quit("Unpaired");
    if(h.type==WD_HELLO && data=="resume" && tracks.empty()) return request();
    if(h.type==WD_READY && awaitingReady){
        awaitingReady=false;
        auto ready=object(data);
        if(updating && ready.contains("updateError"))
            return finishUpdate(ready["updateError"].toString());
        prepare(ready);
        return;
    }
    if(h.type==WD_PLAY && !awaitingReady && !tracks.empty() && (!playing || updating)){
        playing=true;
        control->arm(live::heartbeatTimeoutMs(cfg,live::Endpoint::Client));
        ping.start(500);
        prevReport=lastPing=nowUs();
        maxPingGap=0;
        peakRtt=-1;
        if(updating){
            finishUpdate({});
        }else{
            emit status(codecName(cfg["codec"].toInt())+(cfg["viewOnly"].toBool()?" · View only":" · Connected"));
            emit online();
            if(!probe) toggle();
        }
        for(auto& t:tracks) if(!t.issue.isEmpty() && t.link) t.link->end("Output unavailable");
        publishIssues();
        return;
    }
    if(h.type==WD_DESK && updating && !retainingInput) return;
    if(h.type==WD_DESK && playing && !probe && cfg["workspaceVersion"].toInt()==1){
        if(controlled) emit deskMessage(object(data));
        else sendDesk({{"op","leave"}});
        return;
    }
    if(h.type==WD_PONG && playing){
        rtt=(nowUs()-qint64(h.pts))/1000.;
        peakRtt=qMax(peakRtt,rtt);
        if(!updating){
            control->arm(live::heartbeatTimeoutMs(cfg,live::Endpoint::Client));
            for(auto& t:tracks) if(t.link) t.link->arm(10000);
        }
        return;
    }
    if(updating && (h.type==WD_STATS || h.type==WD_BRIGHTNESS_STEP ||
                    (h.type==WD_AUDIO && !cfg["audio"].toBool()))) return;
    if(h.type==WD_BRIGHTNESS_STEP && playing && !probe && cfg["brightnessVersion"].toInt()==1){
        if(h.track>=tracks.size() || data.size()!=1 || quint8(data[0])>WD_BRIGHTER)
            return quit("Invalid brightness step");
        const auto& t=tracks[h.track];
        if(controlled && t.output && t.brightness>=0)
            emit brightnessStep(h.track,data[0]==WD_BRIGHTER ? 1 : -1);
        return;
    }
    if(h.type==WD_STATS && playing){
        const auto report=object(data);
        auto list=report["tracks"].toArray();
        if(list.size()!=int(tracks.size())) return quit("Invalid statistics");
        // A lid change translates all screens by the same offset. Keep
        // decoders and windows alive, update the absolute input coordinates.
        if(report.contains("layout")){
            const auto layout=report["layout"].toObject();
            const int x=layout["x"].toInt(65536),y=layout["y"].toInt(65536);
            const int w=layout["width"].toInt(-1),h=layout["height"].toInt(-1);
            if(!validOrigin(x,y) ||
               w<0 || h<0 || w>16384 || h>16384 || bool(w)!=bool(h)) return quit("Invalid desktop offset");
            const auto rows=cfg["tracks"].toArray();
            bool moved=false;
            const auto positions=report["positions"].toObject();
            for(int i=0;i<int(tracks.size()) && cfg["workspaceVersion"].toInt()!=1;++i){
                auto& t=tracks[i];
                if(t.area<0 || !t.issue.isEmpty()) continue;
                const auto row=rows[i].toObject();
                const auto p=positions[t.role].toObject();
                if(!positions.isEmpty() && p.isEmpty()) continue;
                const QPoint origin(p["x"].toInt(row["x"].toInt()+x),p["y"].toInt(row["y"].toInt()+y));
                if(!validOrigin(origin.x(),origin.y())) return quit("Invalid translated display origin");
                moved|=areas.at(t.area).host.topLeft()!=origin;
                areas.at(t.area).host.moveTo(origin);
            }
            if(keyboard && moved) keyboard->setScreens(areas);
            emit laptopSize(w,h);
        }
        for(int i=0;i<list.size();++i){
            auto& t=tracks[i];
            t.remote=list[i].toObject();
            if(t.issue.isEmpty() && !t.remote["issue"].toString().isEmpty())
                videoError(t.role,t.remote["issue"].toString());
        }
        publish();
        return;
    }
    if(h.type==WD_AUDIO && !tracks.empty() && cfg["audio"].toBool()){
        audioFrames+=data.size()/4;
        if(audio) audio->submit(data);
        return;
    }
    quit("Unexpected host response");
}
void Client::prepare(QJsonObject ready){
    auto why=validateProfile(ready);
    auto token=QByteArray::fromHex(ready["token"].toString().toLatin1());
    auto list=ready["tracks"].toArray();
    auto request=live::request(updating ? proposed : settings);
    if(!why.isEmpty() || ready["codec"].toInt()==0 || token.size()!=16 ||
       list.size()!=request["tracks"].toArray().size() ||
       (request["viewOnly"].toBool() && !ready["viewOnly"].toBool()) ||
       (ready["audio"].toBool() && !request["audio"].toBool()) ||
       (request["codec"].toInt() && request["codec"]!=ready["codec"])) return quit("Unexpected negotiated profile");
    if(control->fingerprint()!=peer) return quit("Unpaired");
    if(request["workspaceRequest"].toInt()==1){
        if(ready["workspaceVersion"].toInt()!=1 || !ready["viewOnly"].toBool())
            return quit("Update the Mac host for Windows desktops");
    }else if(ready.contains("workspaceVersion")) return quit("Unexpected workspace");
    const auto previous=cfg;
    const auto oldRows=previous["tracks"].toArray();
    const auto canUpdate=ready["updatesVersion"].toInt()==live::version;
    if(updating && !canUpdate) return quit("Live update capability lost");
    if(updating){
        if(retainingInput && !ready.value("inputRetained").toBool()) suspendInput();
        settings=std::move(proposed);
        if(keyboard && !retainingInput) keyboard->setScreens({});
    }
    cfg=ready;
    if(ready["macbook"].isObject()){
        const auto size=ready["macbook"].toObject();
        emit laptopSize(size["width"].toInt(),size["height"].toInt());
    }
    auto oldAreas=std::move(areas);
    areas.clear();
    QSet<QScreen*> used;
    auto old=std::move(tracks);
    tracks.clear();
    tracks.resize(list.size());
    syncAudio(settings);
    for(int i=0;i<list.size();++i){
        const auto row=list[i].toObject();
        auto& t=tracks[i];
        t.role=row["role"].toString();
        const auto requested=request["tracks"].toArray()[i].toObject();
        if(requested["role"]!=t.role) return quit("Role mismatch");
        if(!desk::sameSource(requested,row)) return quit("Unexpected display source for "+t.role);
        if(!row["native"].toBool() && (requested["yuv444"].toBool() || requested["hidpi"].toBool())){
            if(ready["textModesVersion"].toInt()!=1) return quit("Update the Mac host for text quality modes");
            if(requested["yuv444"].toBool()!=row["yuv444"].toBool() ||
               (requested["hidpi"].toBool() && !row["hidpi"].toBool())) return quit("Display quality mismatch");
        }
        t.target=row["bitrate"].toInt();
        t.hidpi=row["hidpi"].toBool();
        QScreen* display=nullptr;
        if(!probe){
            QString name;
            for(auto item:settings["monitors"].toList()){
                auto m=item.toMap();
                if(m["role"].toString()==t.role) name=m["screen"].toString();
            }
            for(auto s:QGuiApplication::screens()){
                if(s->name()!=name) continue;
                if(display){display=nullptr;break;}
                display=s;
            }
            if(!display || used.contains(display)){
                if(!canUpdate) return quit("Unavailable display: "+t.role);
                // The device may have disappeared while the host was preparing
                // the profile. Never open its window on the primary display.
                display=nullptr;
                t.issue="Display unavailable";
                emit status(t.role+" · "+t.issue);
            }else used.insert(display);
        }else if(preview){
            display=QGuiApplication::primaryScreen();
            if(settings["fullscreen"].toBool()){
                auto outputs=QGuiApplication::screens();
                std::sort(outputs.begin(),outputs.end(),[](auto a,auto b){return a->geometry().x()<b->geometry().x();});
                if(outputs.size()<list.size()) return quit("Physical displays unavailable");
                if(settings["borrowedCenter"].toBool() && outputs.size()!=3)
                    return quit("Need exactly three monitors for the center comparison");
                display=outputs[list.size()==1 && outputs.size()==3 ? 1 : i];
                qInfo()<<t.role<<display->name()<<display->geometry()<<"DPR"<<display->devicePixelRatio()<<"Hz"<<display->refreshRate();
            }
        }
        const int from=live::findRole(oldRows,t.role);
        if(from>=0 && from<int(old.size()) && old[from].output==display)
            t.brightness=old[from].brightness;
        t.output=display;
        if(row["native"].toBool()) continue;
        if(canUpdate && !row["issue"].toString().isEmpty()){
            t.issue=row["issue"].toString();
            emit status(t.role+" · "+t.issue);
            continue;
        }
        render::VideoConfig vc{ready["codec"].toInt(),row["width"].toInt(),row["height"].toInt(),row["fps"].toInt(),probe && !preview,false};
        vc.require444=row["yuv444"].toBool();
        if(display){
            for(auto m:settings["monitors"].toList()){
                auto local=m.toMap();
                if(local["role"].toString()!=t.role) continue;
                int angle=local["rotation"].toInt();
                if(angle<0 || angle>=360 || angle%90) return quit("Invalid rotation");
                // A portrait Windows desktop already compensates a 90° turn.
                bool portrait=display->geometry().width()<display->geometry().height();
                vc.clockwiseDegrees=(angle+(portrait?270:0))%360;
            }
            if(probe) qInfo()<<"GPU rotation"<<vc.clockwiseDegrees;
        }
        if(preview && display && !settings["fullscreen"].toBool()){
            auto a=display->availableGeometry();
            int w=qMin(480,(a.width()-60)/3);
            int height=qMin(a.height()-80,w*vc.height/vc.width);
            vc.previewGeometry=QRect(a.left()+12+i*(w+12),a.top()+60,w,height);
        }
        const bool reuse=row["reuse"].toBool();
        if(reuse){
            if(!updating || from<0 || from>=int(old.size()) ||
               !live::sameEncoding(oldRows[from].toObject(),row) || previous["codec"]!=cfg["codec"])
                return quit("Invalid retained video channel");
            auto& prior=old[from];
            // A media socket may fail after the host selected it for reuse.
            // Preserve a diagnosed local loss until Retry negotiates a new bind.
            if(!prior.link || !prior.link->open()){
                if(prior.issue.isEmpty() || oldRows[from].toObject().contains("issue"))
                    return quit("Invalid retained video channel");
                t.issue=prior.issue;
                continue;
            }
            const bool rebound=prior.awaitingScreen && prior.video && display && t.issue.isEmpty() &&
                prior.angle==vc.clockwiseDegrees && prior.video->rebindOutput(display);
            if(rebound){
                prior.output=display;
                prior.issue.clear();
                prior.awaitingScreen=false;
                prior.requestKey=true;
                prior.arrival=0;
            }
            if(prior.video && prior.output==display && prior.angle==vc.clockwiseDegrees &&
               prior.issue.isEmpty() && t.issue.isEmpty()){
                t=std::move(prior);
                t.target=row["bitrate"].toInt();
                if(controlled && (rebound || previous["viewOnly"]!=cfg["viewOnly"]))
                    t.video->showStream(cfg["viewOnly"].toBool());
            }else{
                t.link=prior.link;
            }
            prior.link=nullptr;
        }
        // A missing physical output still completes the media handshake.
        // WD_PLAY retires just that channel and leaves the other links live.
        if(!t.issue.isEmpty()) continue;
        if(!t.video){
            t.angle=vc.clockwiseDegrees;
            t.video=std::make_unique<render::Video>();
            const auto role=t.role;
            connect(t.video.get(),&render::Video::error,this,[this,role,v=QPointer<render::Video>(t.video.get())](QString e){
                if(!v) return;
                for(const auto& current:tracks) if(current.video.get()==v && current.role==role){
                    videoError(role,e);return;
                }
            },Qt::QueuedConnection);
            connect(t.video.get(),&render::Video::requestIdr,this,[this,role]{
                const int slot=live::findRole(cfg["tracks"].toArray(),role);
                if(slot<0 || slot>=int(tracks.size()) || !control || !playing) return;
                if(updating) tracks[slot].requestKey=true;
                else control->send(WD_IDR,{},slot);
            });
            QString err;
            auto prior=retainingInput && from>=0 && from<int(old.size()) && old[from].output==display ?
                old[from].video.get() : nullptr;
            auto priorWindow=prior ? prior->window() : nullptr;
            if(!t.video->start(vc,display,err,prior)){
                if(!canUpdate) return quit(err);
                t.issue=err;
                t.video.reset();
                emit status(role+" · "+err);
                continue;
            }
            if(updating && !probe && t.video->window()!=priorWindow){
                if(controlled) t.video->showStream(cfg["viewOnly"].toBool());
                else if(t.video->window()) t.video->window()->hide();
            }
            if(reuse) t.requestKey=true;
        }
        t.area=int(areas.size());
        areas.push_back({t.video->window(),QRect(row["hostX"].toInt(row["x"].toInt()),row["hostY"].toInt(row["y"].toInt()),vc.width,vc.height),QSize(vc.width,vc.height),vc.clockwiseDegrees});
    }
    const bool sameViews=retainingInput && std::equal(oldAreas.cbegin(),oldAreas.cend(),areas.cbegin(),areas.cend(),
        [](const input::Screen& a,const input::Screen& b){
            return a.window==b.window && a.host==b.host && a.video==b.video && a.clockwiseDegrees==b.clockwiseDegrees;
        });
    if(keyboard && !sameViews && retainingInput) keyboard->setScreens({});
    for(auto& retired:old) if(retired.link) retired.link->end("Output changed");
    old.clear();
    for(int i=0;i<int(tracks.size());++i){
        auto row=list[i].toObject();
        if(!row["native"].toBool() && !row["reuse"].toBool() && row["issue"].toString().isEmpty()) bindVideo(i,token);
    }
    if(keyboard && !sameViews){
        keyboard->setScreens(areas);
        keyboard->setRelative(cfg["relative"].toBool());
        keyboard->setLocalCursor(cfg["localCursor"].toBool());
    }
}

Client::Track* Client::byLink(Link* l){
    for(auto& t:tracks) if(t.link==l) return &t;
    return nullptr;
}

void Client::videoError(const QString& role,QString why){
    if(ending || closing) return;
    if(cfg.value("updatesVersion").toInt()!=live::version) return quit(why);
    for(auto& t:tracks) if(t.role==role){
        if(!t.issue.isEmpty()) return;
        t.issue=why.left(200);
        if(t.video && t.video->window()) t.video->window()->hide();
        emit status(role+" · "+t.issue);
        publishIssues();
        // A first frame can fail before WD_PLAY. Keep the negotiated bind
        // alive until the normal WD_PLAY cleanup retires failed outputs.
        if(playing && t.link) t.link->end("Output unavailable");
        return;
    }
}

void Client::bindVideo(int i,const QByteArray& token){
    Link* l=tracks[i].link=new Link(identity,this);
    connect(l,&Link::connected,this,[this,i,l,token]{
        if(closing || !control) return;
        if(l->fingerprint()!=peer) return quit("Track identity mismatch");
        l->arm(startupTimeoutMs(int(tracks.size())));
        l->send(WD_BIND,token,i);
    });
    connect(l,&Link::received,this,[this,i,l](Frame h,QByteArray data){
        if(closing) return;
        if(h.type!=WD_VIDEO || h.track!=i) return quit("Unexpected video packet");
        auto* bound=byLink(l);
        if(!bound || !bound->video || bound->requestKey || !bound->issue.isEmpty()) return;
        auto& t=*bound;
        qint64 now=nowUs();
        if(t.arrival && h.pts>=t.prevPts){
            const double gap=double(now-t.arrival)/1000., ptsGap=double(h.pts-t.prevPts)/1000.;
            double delta=std::abs(gap-ptsGap);
            t.gapMs=qMax(t.gapMs,gap);
            t.ptsGapMs=qMax(t.ptsGapMs,ptsGap);
            t.extraMs=qMax(t.extraMs,gap-ptsGap);
            if(gap<1 && ptsGap>3) ++t.bursts;
            t.jitter=t.jitter<0?delta:t.jitter+(delta-t.jitter)/16;
        }
        t.arrival=now;t.prevPts=h.pts;
        t.video->submit(std::move(data),h.pts,h.flags==WD_KEY);
    });
    connect(l,&Link::closed,this,[this,l](QString e){
        auto* t=byLink(l);
        if(!t || ending || closing) return;
        if(supportsUpdates()){
            t->link=nullptr;
            videoError(t->role,e);
            return;
        }
        quit(e,true);
    });
    const int timeout=startupTimeoutMs(int(tracks.size()));
    if(timeout>30000) l->arm(timeout);
    l->dial(control->address(),settings["port"].toUInt());
}
void Client::publish(){
    const auto now=nowUs();
    double dt=(now-prevReport)/1e6;
    if(dt<=0) return;
    prevReport=now;
    QStringList lines;
    if(!probe && cfg["audio"].toBool() && !audio) lines<<"Audio unavailable";
    QJsonArray rows;
    for(auto& t:tracks){
        if(!t.issue.isEmpty()){
            lines<<t.role+" · "+t.issue;
            rows.append(QJsonObject{{"role",t.role},{"issue",t.issue}});
            continue;
        }
        if(!t.video){
            lines<<t.role+" · Windows";
            rows.append(QJsonObject{{"role",t.role},{"native",true}});
            continue;
        }
        render::Peaks peaks;
        auto a=t.video->takeStats(peaks);
        const auto& b=t.previous;
        auto m=t.remote;
        auto line=QString("%1 · %2 · %3 · %4\nFPS   capture %5   encode %6   sent %7   receive %8   render %9\nms   capture %10   encode %11   decode %12   render %13\n%14 Mbps   jitter %15 ms")
            .arg(t.role,codecName(cfg["codec"].toInt())+(a.decoded?(a.fullChroma?" 4:4:4":" 4:2:0"):"")+
                 (t.hidpi?" HiDPI":""),a.backend,
                 a.hardware && m["hw"].toBool()?"HW":"HW —")
            .arg(m["cap"].toInt()).arg(m["enc"].toInt())
            .arg(m["tx"].isDouble()?QString::number(m["tx"].toInt()):QStringLiteral("—"))
            .arg(qRound((a.received-b.received)/dt))
            .arg(probe && !preview ? QString("—"):QString::number(qRound((a.rendered-b.rendered)/dt)))
            .arg(ms(m["capMs"].toDouble(-1)),ms(m["encMs"].toDouble(-1)),ms(a.decodeMs),ms(a.renderMs))
            .arg((a.bytes-b.bytes)*8/1e6/dt,0,'f',1).arg(ms(t.jitter));
        const auto hostDrops=quint64(qMax(qint64(0),m["dropped"].toInteger()));
        const auto source=m["dropSources"].toObject();
        const auto pcCounters=[](const render::Stats& s){
            return QJsonObject{{"queue",double(s.queueDrops)},{"wait",double(s.waitDrops)},
                               {"replace",double(s.replaced)},{"recover",double(s.recoveries)}};
        };
        line+=QString("\nDrops   Mac %1   PC %2   (+ last %3 s)")
            .arg(diagnostics::count(hostDrops,t.hostDrops),diagnostics::count(a.dropped,b.dropped))
            .arg(dt,0,'f',1);
        const auto macDetail=diagnostics::breakdown(source,t.previousHostSources);
        const auto pcDetail=diagnostics::breakdown(pcCounters(a),pcCounters(b));
        if(!macDetail.isEmpty()) line+="\nMac   "+macDetail;
        if(!pcDetail.isEmpty()) line+="\nPC    "+pcDetail;
        const auto pressure=m["pressure"].toObject();
        if(pressure["overBudget"].toInt()>0)
            line+=QString("\nSend queue   %1 KiB peak   ·   %2 KiB target   ·   %3 refresh requests")
                .arg(pressure["peakBytes"].toInt()/1024).arg(pressure["budget"].toInt()/1024)
                .arg(pressure["refreshes"].toInt());
        lines<<line;
        rows.append(QJsonObject{{"role",t.role},{"target",t.target/1000000},{"capture",m["cap"]},
            {"encode",m["enc"]},{"encMs",m["encMs"]},{"rx",double(a.received-b.received)},
            {"decoded",double(a.decoded-b.decoded)},{"rendered",double(a.rendered-b.rendered)},
            {"bytes",double(a.bytes-b.bytes)},{"drops",double(a.dropped-b.dropped)},
            {"sentFps",m["tx"]},{"hostDropSources",diagnostics::interval(source,t.previousHostSources)},
            {"pressure",m["pressure"]},
            {"hostDrops",hostDrops>=t.hostDrops?double(hostDrops-t.hostDrops):double(hostDrops)},{"jitter",t.jitter},
            {"port",int(t.link ? t.link->localPort() : 0)},{"capMs",m["capMs"]},
            {"decodeMax",peaks.decodeMs},{"presentMax",peaks.renderMs},{"guiMax",peaks.guiMs},
            {"queueMax",peaks.queueMs},{"queueDepth",int(peaks.queued)},
            {"beforeGui",double(a.beforeGui-b.beforeGui)},{"beforePresent",double(a.beforePresent-b.beforePresent)},
            {"extraMs",t.extraMs},{"gapMs",t.gapMs},{"ptsGapMs",t.ptsGapMs},{"bursts",t.bursts},
            {"queue",double(a.queueDrops-b.queueDrops)},{"wait",double(a.waitDrops-b.waitDrops)},
            {"replace",double(a.replaced-b.replaced)},{"busy",double(a.busy-b.busy)},
            {"recover",double(a.recoveries-b.recoveries)},{"idr",double(a.idrRequests-b.idrRequests)},
            {"hardware",a.hardware && m["hw"].toBool()},{"format",a.pixelFormat}});
        t.hostDrops=hostDrops;
        t.extraMs=t.gapMs=t.ptsGapMs=0;
        t.bursts=0;
        t.previousHostSources=source;
        t.previous=a;
    }
    lines<<"RTT "+ms(rtt)+" ms   ·   loss —   ·   end-to-end —";
    emit stats(lines.join("\n\n"));
    emit measured(QJsonObject{{"seconds",dt},{"rtt",rtt},{"peakRtt",peakRtt},
                              {"pingGapMs",maxPingGap/1000.},{"tracks",rows}});
    maxPingGap=0;
    peakRtt=-1;
}
bool Client::verified() const {
    QSet<QByteArray> samples;
    if(!playing || tracks.empty()) return false;
    for(const auto& t:tracks){
        if(!t.video) return false;
        auto a=t.video->stats();
        if(!a.decoded || !a.hardware || !t.remote["hw"].toBool() || (preview && !a.rendered)) return false;
        if(!preview && !a.sampleHash.isEmpty()) samples.insert(a.sampleHash);
    }
    return preview || samples.size()==int(tracks.size());
}
QString Client::summary() const{
    QStringList rows;
    for(const auto& t:tracks){
        if(!t.issue.isEmpty()){rows<<t.role+" unavailable: "+t.issue;continue;}
        if(!t.video){rows<<t.role+" native";continue;}
        auto a=t.video->stats();
        rows<<QString("%1 received=%2 decoded=%3 rendered=%4 dropped=%5 backend=%6 hw=%7")
            .arg(t.role).arg(a.received).arg(a.decoded).arg(a.rendered).arg(a.dropped).arg(a.backend).arg(a.hardware)
            +QString(" surface=%1 fullChroma=%2 hidpi=%3 targetMbps=%4")
                .arg(a.pixelFormat).arg(a.fullChroma).arg(t.hidpi).arg(t.target/1000000);
    }
    rows<<"audioFrames="+QString::number(audioFrames);
    return rows.join("\n");
}
void Client::setBrightnessState(int index,int percent){
    if(index<0 || index>=int(tracks.size()) || !playing || !control || closing || probe) return;
    auto& t=tracks[index];
    t.brightness=t.output && percent>=0 && percent<=100 ? percent : -1;
    if(cfg["brightnessVersion"].toInt()!=1) return;
    const int value=controlled && t.brightness>=0 ? t.brightness : WD_NO_BRIGHTNESS;
    control->send(WD_BRIGHTNESS_STATE,QByteArray(1,char(value)),index);
}
void Client::release(){
    sendDesk({{"op","leave"}});
    emit deskReleased();
    controlled=false;
    emit presentationChanged(false);
    for(int i=0;i<int(tracks.size());++i) if(tracks[i].brightness>=0) setBrightnessState(i,tracks[i].brightness);
    if(keyboard) keyboard->setActive(false);
    if(control && playing) control->send(WD_RELEASE);
    for(auto& t:tracks) if(t.video && t.video->window()) t.video->window()->hide();
}
void Client::toggle(){
    if(!playing || !keyboard) return;
    if(controlled) return release();
    if(cfg.contains("workspaceVersion")) sendDesk({{"op","reset"}});
    controlled=true;
    for(int i=0;i<int(tracks.size());++i) if(tracks[i].brightness>=0) setBrightnessState(i,tracks[i].brightness);
    for(auto& t:tracks) if(t.video && t.issue.isEmpty()) t.video->showStream(cfg["viewOnly"].toBool());
    for(auto& t:tracks) if(t.video && t.role=="center" && !cfg.contains("workspaceVersion")) t.video->window()->requestActivate();
    keyboard->setActive(!cfg["viewOnly"].toBool());
    emit presentationChanged(true);
}
void Client::quit(QString error,bool retry){
    if(ending || closing) return;
    closing=true;
    emit deskReleased();
    if(keyboard) keyboard->setActive(false);
    QTimer::singleShot(0,this,[this,g=generation,error,retry]{
        if(g!=generation) return;
        stop(false);
        emit offline(error,retry && trusted());
    });
}
void Client::stop(bool graceful){
    if(ending) return;
    ending=true;
    if(controlled) emit presentationChanged(false);
    emit deskReleased();
    ++generation;
    ping.stop();search.stop();
    if(keyboard){keyboard->setActive(false);keyboard->setScreens({});}
    areas.clear();
    if(control){
        if(graceful && control->open()) control->send(WD_STOP);
        control->end({},graceful);
    }
    control=nullptr;
    for(auto& t:tracks) if(t.link) t.link->end();
    if(!tracks.empty()) emit screensReleased();
    tracks.clear();
    audio.reset();audioDevice.clear();audioIssue.clear();pair.reset();
    proposed.clear();cfg={};updating=awaitingReady=retainingInput=false;
    closing=playing=controlled=ending=false;
    audioFrames=0;rtt=-1;
    emit pin({});
}
void Client::forget(){
    closePanel();
    stop();
    peer.clear();
    if(!probe){
        QSettings prefs;
        prefs.remove("trusted");prefs.remove("workspacePeer");prefs.remove("sharingPeer");
    }
}
}
