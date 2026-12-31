// SPDX-License-Identifier: GPL-3.0-only
#include "panel_bridge.hpp"
#include "display_roles.hpp"
#include <QDateTime>
#include <QUuid>

namespace wd {
namespace {
QString tag(){return QUuid::createUuid().toString(QUuid::WithoutBraces);}
QJsonObject configuration(QJsonObject snapshot){
    snapshot.remove("brightness");
    return snapshot;
}
}

DesktopPanel::DesktopPanel(ui::Panel& p,PanelSend fn):panel(p),send(std::move(fn)){
    connect(&panel,&ui::Panel::settingsChanged,this,&DesktopPanel::refresh);
    connect(&panel,&ui::Panel::devicesChanged,this,&DesktopPanel::refresh);
    connect(&panel,&ui::Panel::brightnessChanged,this,&DesktopPanel::refresh);
    connect(&panel,&ui::Panel::stateChanged,this,&DesktopPanel::refresh);
    connect(&panel,&ui::Panel::statsChanged,this,[this]{
        if(online && panel.connected()) send({{"op","stats"},{"text",panel.stats().left(256 * 1024)}});
    });
}
void DesktopPanel::available(bool connected){
    pending=false;
    saving.clear();
    online=connected;
    previous={};
    revision.clear();
    if(!online) return;
    // The pinned settings channel already knows the host address. Consume
    // the launch request once, even if the agent later changes networks.
    const auto launch=startBy;
    startBy=QDeadlineTimer();
    if(!launch.hasExpired() && !panel.busy() && !panel.connected())
        emit startRequested();
    publish();
}
void DesktopPanel::setDesktopLocked(bool locked){
    panel.setDesktopLocked(locked);
}
void DesktopPanel::refresh(){
    if(!online || pending) return;
    pending=true;
    QMetaObject::invokeMethod(this,[this]{
        if(pending) publish();
    },Qt::QueuedConnection);
}
QJsonObject DesktopPanel::snapshot(){
    const auto data=QJsonObject::fromVariantMap(panel.remoteSnapshot());
    const auto edit=configuration(data);
    if(previous!=edit || revision.isEmpty()){
        previous=edit;
        revision=tag();
    }
    QJsonObject state{{"op","state"},{"rev",revision},{"connected",panel.connected()},
                      {"busy",panel.busy()},{"locked",panel.desktopLocked()},{"data",data}};
    if(panel.connected() && !panel.issues().isEmpty())
        state["issues"]=QJsonObject::fromVariantMap(panel.issues());
    if(!panel.connected() && !panel.busy() && panel.status()!="Offline" && panel.pin().isEmpty())
        state["status"]=panel.status().left(200);
    return state;
}
void DesktopPanel::publish(){
    pending=false;
    if(online && saving.isEmpty()) send(snapshot());
}
void DesktopPanel::receive(const QJsonObject& message){
    if(!online) return;
    const auto op=message["op"].toString();
    if(op=="get") return publish();
    const auto id=message["id"].toString();
    auto reject=[&](QString why){
        send({{"op","error"},{"id",id.left(40)},{"error",why.left(300)}});
    };
    if(op!="brightness" && (id.isEmpty() || id.size()>40)) return;
    // Disconnect is always available to the paired Mac, including while
    // waiting for an earlier start or if a display disappears.
    if(op=="disconnect"){
        emit stopRequested();
    }else{
        snapshot();
        if(message["rev"].toString()!=revision)
            return reject("Settings changed on the PC. Discard edits to reload.");
        if(panel.busy() || !saving.isEmpty()) return reject("PC is busy.");
        if(op=="connect"){
            if(!panel.desktopLocked() && !panel.validation().isEmpty()) return reject(panel.validation());
            if(!panel.connected()) emit startRequested();
        }else if(op=="retry"){
            if(!panel.connected()) return reject("Session ended");
            if(panel.issues().isEmpty()) return reject("Already up to date");
            emit retryRequested();
        }else if(op=="apply"){
            QString why;
            if(!panel.applyRemote(message["config"].toObject().toVariantMap(),why)) return reject(why);
            // The profile is saved synchronously but the display update starts
            // on the next event-loop turn. Include its busy state in the ACK.
            saving=id;
            QMetaObject::invokeMethod(this,[this,id]{
                if(!online || saving!=id) return;
                saving.clear();
                pending=false;
                auto state=snapshot();
                state["id"]=id;
                send(state);
            },Qt::QueuedConnection);
            return;
        }else if(op=="brightness"){
            const auto role=message["role"].toString();
            const int percent=message["value"].toInt(-1);
            if(!panel.connected() || percent<0 || percent>100 || !panel.brightness().contains(role)) return;
            panel.requestBrightness(role,percent);
            return;
        }else return;
    }
    auto reply=snapshot();
    reply["id"]=id;
    send(reply);
}

MacPanel::MacPanel(ui::Panel& p,PanelSend fn,std::chrono::milliseconds waitLimit):panel(p),send(std::move(fn)){
    waitForPC.setSingleShot(true);
    waitForPC.setTimerType(Qt::PreciseTimer);
    waitForPC.setInterval(waitLimit);
    connect(&waitForPC,&QTimer::timeout,this,[this]{stopWaiting("Connection request expired");});
    timeout.setSingleShot(true);
    connect(&timeout,&QTimer::timeout,this,[this]{
        requestId.clear();
        panel.setBusy(false);
        panel.setStatus("No response from the PC.");
        reload();
    });
    connect(&panel,&ui::Panel::connectRequested,this,[this]{requestSession(true);});
    connect(&panel,&ui::Panel::retryRequested,this,[this]{request("retry");});
    connect(&panel,&ui::Panel::disconnectRequested,this,[this]{requestSession(false);});
    connect(&panel,&ui::Panel::remoteReloadRequested,this,&MacPanel::reload);
    connect(&panel,&ui::Panel::remoteApplyRequested,this,[this](const QVariantMap& config){
        request("apply",{{"config",QJsonObject::fromVariantMap(config)}});
    });
    connect(&panel,&ui::Panel::brightnessRequested,this,[this](QString role,int percent){
        if(online && !revision.isEmpty() && requestId.isEmpty())
            send({{"op","brightness"},{"rev",revision},{"role",role},{"value",percent}});
    });
    available(false);
}
void MacPanel::setTrustedPeers(const QStringList& peers){
    const auto peer=peers.size()==1 ? peers.first() : QString();
    if (peer==singlePeer) return;
    if (waitForPC.isActive()) stopWaiting("Connection request cancelled");
    singlePeer=peer;
    panel.setCanQueueConnection(!singlePeer.isEmpty());
}
void MacPanel::stopWaiting(const QString& status){
    waitForPC.stop();
    waitUntil=0;
    panel.setBusy(false);
    panel.setStatus(status);
}
void MacPanel::available(bool connected){
    online=connected;
    timeout.stop();
    requestId.clear();
    revision.clear();
    panel.setRemoteAvailable(false);
    panel.setDesktopLocked(false);
    panel.setConnected(false);
    panel.setBusy(waitForPC.isActive());
    panel.setStats({});
    panel.setStatus(online ? "Loading settings…" : waitForPC.isActive() ? "Connecting when PC is ready…" : "Waiting for PC");
}
void MacPanel::requestSession(bool start){
    if (!start && waitForPC.isActive()) return stopWaiting("Connection request cancelled");
    if (start && panel.canQueueConnection() && !panel.busy() && !panel.dirty() && !singlePeer.isEmpty()) {
        waitUntil=QDateTime::currentMSecsSinceEpoch()+waitForPC.interval();
        waitForPC.start();
        panel.setBusy(true);
        panel.setStatus("Connecting when PC is ready…");
        return;
    }
    request(start ? "connect" : "disconnect");
}
void MacPanel::reload(){if(online) send({{"op","get"}});}
void MacPanel::request(QString op,QJsonObject message){
    const bool cancelStart = op=="disconnect" && pendingOp=="connect";
    if(!online || revision.isEmpty() || (!requestId.isEmpty() && !cancelStart)) return;
    requestId=tag();
    pendingOp=op;
    message["op"]=op;
    message["id"]=requestId;
    message["rev"]=revision;
    panel.setBusy(true);
    timeout.start(8000);
    if(!send(message)){
        timeout.stop();
        requestId.clear();
        panel.setBusy(false);
        panel.setStatus("Could not send settings.");
    }
}
void MacPanel::receive(const QJsonObject& message){
    if(!online) return;
    const auto op=message["op"].toString();
    if(op=="stats"){
        if(panel.connected()) panel.setStats(message["text"].toString().left(256 * 1024));
        return;
    }
    if(op=="show"){
        if(message["statistics"].toBool()) panel.showStats(); else panel.show();
        return;
    }
    const auto id=message["id"].toString();
    const bool acknowledged=!id.isEmpty() && id==requestId;
    if(!id.isEmpty() && !acknowledged) return;
    if(op=="error"){
        if(acknowledged){
            requestId.clear();
            timeout.stop();
            panel.setBusy(false);
        }
        panel.setStatus(message["error"].toString().left(300));
        return;
    }
    if(op!="state" || !message["connected"].isBool() || !message["busy"].isBool()) return;
    const auto rev=message["rev"].toString();
    const auto data=message["data"].toObject();
    if(rev.isEmpty() || rev.size()>40 || data.isEmpty()) return;
    panel.setDesktopLocked(message["locked"].toBool());
    const bool saved=acknowledged && pendingOp=="apply";
    if(acknowledged){
        requestId.clear();
        timeout.stop();
    }
    const auto model=configuration(data);
    const bool waiting=revision.isEmpty() && waitForPC.isActive();
    const bool startOnArrival=waiting && QDateTime::currentMSecsSinceEpoch()<waitUntil;
    if (waiting) {
        waitForPC.stop();
        waitUntil=0;
    }
    // Keep an unsaved draft intact across brightness updates, link loss and
    // a concurrent edit on Windows. The revision is committed only on success.
    if(model!=previous || !panel.remoteLoaded() || saved){
        if(!panel.loadRemote(data.toVariantMap(),saved)){
            panel.setBusy(false);
            panel.setConnected(message["connected"].toBool());
            panel.setStatus(panel.dirty() ? "Settings changed on the PC. Discard edits to reload."
                                          : "Could not load settings.");
            return;
        }
        previous=model;
    }
    const bool first=revision.isEmpty();
    revision=rev;
    panel.setRemoteAvailable(true);
    const bool playing=message["connected"].toBool();
    panel.setConnected(playing);
    panel.setBusy(!requestId.isEmpty() || message["busy"].toBool());
    const auto status=message["status"].toString().left(200);
    QVariantMap issues;
    const auto incoming=message["issues"].toObject();
    if(playing) for(auto it=incoming.begin();it!=incoming.end();++it){
        if((validDisplayRole(it.key()) || it.key()=="audio" || it.key()=="session") && it.value().isString())
            issues.insert(it.key(),it.value().toString().left(200));
    }
    panel.setIssues(issues);
    if(panel.desktopLocked() && requestId.isEmpty()){
        panel.setStatus(!playing && panel.busy() ? "Waiting for Windows to unlock…" : "Windows locked");
    }else if(panel.busy()) panel.setStatus(playing || (!requestId.isEmpty() && pendingOp=="apply") ? "Applying…" : "Connecting…");
    else if(playing) panel.setStatus(issues.isEmpty()?QStringLiteral("Connected"):issues.first().toString());
    else panel.setStatus(!status.isEmpty()?status:("PC available"));
    if(!playing) panel.setStats({});
    const auto levels=data["brightness"].toObject();
    for(const auto& item:panel.settings()["monitors"].toList()){
        const auto role=item.toMap()["role"].toString();
        const int percent=levels[role].toInt(-1);
        panel.setBrightness(role,percent>=0 && percent<=100 ? percent : -1);
    }
    if (startOnArrival && !playing && !panel.busy() && !panel.dirty() &&
        (panel.desktopLocked() || panel.validation().isEmpty())) requestSession(true);
    if(first) emit snapshotLoaded();
    if(acknowledged) emit accepted();
}
}
