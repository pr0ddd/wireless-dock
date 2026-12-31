// SPDX-License-Identifier: GPL-3.0-only
#include "transport.hpp"
#include <QJsonDocument>
#include <QSslConfiguration>
#include <QCryptographicHash>
#include <QRect>
#include <QSet>
#include <chrono>

namespace wd {
qint64 nowUs() {
    using namespace std::chrono;
    return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}
QByteArray json(const QJsonObject& o){ return QJsonDocument(o).toJson(QJsonDocument::Compact); }
QJsonObject object(const QByteArray& data){ return QJsonDocument::fromJson(data).object(); }
QString codecName(int codec){
    return codec==1 ? "H.264" : codec==2 ? "HEVC" : codec==3 ? "AV1" : "Auto";
}
QJsonObject requestedProfile(const QVariantMap& settings){
    QJsonObject profile;
    for(const auto key: {"codec","audio","grace","viewOnly","localCursor","relative","macbook"})
        profile[key]=QJsonValue::fromVariant(settings.value(key));
    QJsonArray tracks;
    for(const auto& item: settings.value("monitors").toList()){
        auto screen=item.toMap();
        if(!screen.value("enabled").toBool()) continue;
        QJsonObject track;
        for(const auto k: {"role","x","y","width","height","fps","bitrate"})
            track[k]=QJsonValue::fromVariant(screen.value(k));
        track["yuv444"]=screen.value("yuv444",false).toBool();
        track["hidpi"]=screen.value("hidpi",false).toBool();
        if(screen["source"]=="windows"){
            profile["workspaceRequest"]=1;
            profile["viewOnly"]=true;
            profile["localCursor"]=false;
            track["native"]=true;
            track["park"]=screen["suspend"].toBool();
            track["macInput"]=screen["macInput"].toBool();
        }
        tracks.append(track);
    }
    profile["tracks"]=tracks;
    return profile;
}
QString validateProfile(const QJsonObject& cfg){
    auto tracks=cfg["tracks"].toArray();
    int codec=cfg["codec"].toInt(-1);
    if(codec<0 || codec>3 || tracks.isEmpty() || tracks.size()>maxDisplayTracks) return "Unsupported codec or track count";
    QSet<QString> roles;
    QList<QRect> taken;
    for(auto v:tracks){
        auto t=v.toObject();
        auto role=t["role"].toString();
        int x=t["x"].toInt(CoordinateLimit+1),y=t["y"].toInt(CoordinateLimit+1),w=t["width"].toInt(),h=t["height"].toInt();
        int fps=t["fps"].toInt(),bps=t["bitrate"].toInt();
        if(!validDisplayRole(role) || roles.contains(role) || (role=="center" && (x||y)) ||
            !validOrigin(x,y) ||
            w<640 || w>3840 || h<640 || h>3840 || w%2 || h%2 || w*h>8300000 ||
            fps<24 || fps>240 || bps<5000000 || bps>200000000) return "Invalid track parameters";
        if((t.contains("hostX") || t.contains("hostY")) &&
           !validOrigin(t["hostX"].toInt(CoordinateLimit+1),t["hostY"].toInt(CoordinateLimit+1)))
            return "Invalid host coordinates";
        for(auto key:{"yuv444","hidpi"})
            if(t.contains(key) && !t[key].isBool()) return "Invalid display quality option";
        for(auto key:{"native","park","macInput"})
            if(t.contains(key) && !t[key].isBool()) return "Invalid workspace option";
        if(t["native"].toBool()){
            if(cfg["workspaceRequest"].toInt()!=1 || !cfg["viewOnly"].toBool())
                return "Invalid workspace request";
        }else if(t.contains("park") || t.contains("macInput")) return "Invalid input destination";
        if(!t["native"].toBool() && t["yuv444"].toBool() && codec!=0 && codec!=2) return "4:4:4 requires HEVC or Auto";
        QRect rect(x,y,w,h);
        for(auto r:taken) if(r.intersects(rect)) return "Overlapping monitors";
        roles.insert(role);
        taken.append(rect);
    }
    if(!roles.contains("center")) return "Missing center display";
    return {};
}

Link::Link(const pairing::Identity& id,QObject* parent):QObject(parent){
    auto ssl=socket.sslConfiguration();
    ssl.setProtocol(QSsl::TlsV1_3OrLater);
    ssl.setLocalCertificate(id.cert);
    ssl.setPrivateKey(id.key);
    // Peer identity comes from the exact PIN-paired certificate, not public CAs.
    // Ask both sides to present a certificate, then bind it at the session layer.
    ssl.setPeerVerifyMode(QSslSocket::QueryPeer);
    ssl.setSslOption(QSsl::SslOptionDisableSessionTickets,true);
    socket.setSslConfiguration(ssl);
    socket.setReadBufferSize(9*1024*1024);
    watchdog.setSingleShot(true);
    connect(&watchdog,&QTimer::timeout,this,[this]{end("Timeout");});
    connect(&socket,&QSslSocket::encrypted,this,[this]{
        if(ended) return;
        auto c=cert();
        auto now=QDateTime::currentDateTimeUtc();
        if(c.isNull() || c.effectiveDate()>now || c.expiryDate()<=now || c.isBlacklisted())
            return end("Missing or invalid TLS identity");
        socket.setSocketOption(QAbstractSocket::LowDelayOption,1);
        arm(10000);
        emit connected();
        read();
    });
    connect(&socket,&QSslSocket::readyRead,this,&Link::read);
    connect(&socket,&QSslSocket::encryptedBytesWritten,this,[this]{
        if(drainLimit>=0) notifyWhenDrained(drainLimit);
    });
    connect(&socket,&QSslSocket::disconnected,this,[this]{end("Disconnected");});
    connect(&socket,&QSslSocket::errorOccurred,this,[this]{end(socket.errorString());});
    arm(6000);
}
void Link::arm(int ms){ if(!ended) watchdog.start(ms); }
void Link::notifyWhenDrained(qint64 limit){
    if(ended) return;
    if(pending()>limit){drainLimit=limit;return;}
    drainLimit=-1;
    emit drained();
}
QByteArray Link::fingerprint() const { return cert().digest(QCryptographicHash::Sha256).toHex(); }
void Link::dial(QString host,quint16 port){ socket.connectToHostEncrypted(host,port); }
void Link::accept(qintptr fd){
    if(!socket.setSocketDescriptor(fd)) return end("Invalid descriptor");
    socket.startServerEncryption();
}
void Link::end(const QString& why,bool graceful){
    if(ended) return;
    ended=true;
    gracefulClose=graceful;
    watchdog.stop();
    // A received command can close this link and pump the native run loop
    // while removing displays. Do not schedule socket destruction until
    // the outer read has returned from that callback.
    if(!reading) closeSocket();
    emit closed(why);
}
void Link::closeSocket(){
    if(gracefulClose && socket.state()==QAbstractSocket::ConnectedState){
        connect(&socket,&QSslSocket::disconnected,this,&QObject::deleteLater);
        socket.disconnectFromHost();
        QTimer::singleShot(600,this,&QObject::deleteLater);
    }else{
        socket.abort();
        deleteLater();
    }
}
bool Link::send(int type,const QByteArray& payload,int track,quint64 pts,bool key){
    // Reject invalid caller indices before narrowing. Track 255 is a valid
    // display index; neither -1 nor 256 may wrap onto an existing display.
    if(!open()) return false;
    if(track<0 || track>=WD_TRACKS || type<WD_HELLO || type>WD_DESK || payload.size()>WD_MAX_VIDEO){
        end("Invalid WD01 message");
        return false;
    }
    Frame h{quint8(type),quint8(track),quint8(key),quint32(payload.size()),seqOut++,pts};
    uint8_t bytes[WD_HEADER];
    if(!wd_pack(bytes,&h) || pending()>12*1024*1024 ||
       socket.write(reinterpret_cast<const char*>(bytes),WD_HEADER)!=WD_HEADER ||
       (!payload.isEmpty() && socket.write(payload)!=payload.size())){
        end("Send error or excessive backlog");
        return false;
    }
    return true;
}
void Link::read(){
    if(reading || !open()) return;
    reading=true;
    while(open() && socket.bytesAvailable()>=WD_HEADER){
        Frame h{};
        auto head=socket.peek(WD_HEADER);
        if(head.size()!=WD_HEADER || !wd_unpack(&h,reinterpret_cast<const uint8_t*>(head.constData())) || h.serial!=seqIn){
            end("Invalid WD01 header");
            break;
        }
        if(socket.bytesAvailable()<WD_HEADER+h.size) break;
        socket.read(WD_HEADER);
        auto data=h.size ? socket.read(h.size) : QByteArray();
        if(data.size()!=h.size){end("Truncated message");break;}
        ++seqIn;
        emit received(h,data);
    }
    reading=false;
    if(ended) closeSocket();
}
}
