// SPDX-License-Identifier: GPL-3.0-only
#include "workspace.hpp"
#include "focus_panel.hpp"
#include "host.hpp"
#include "exchange.hpp"
#include "wd_ui.hpp"
#include <QApplication>
#include <QCursor>
#include <QMenu>
#include <QScreen>
#include <QElapsedTimer>
#include <QDebug>
#include <optional>
#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>

namespace wd {
using namespace desk;
namespace {
constexpr UInt32 signature=0x57444b56;
}
struct Workspace::Impl : QObject {
    Host& host;
    ui::Panel& panel;
    QMenu* menu;
    Exchange exchange;
    DropShelf shelf;
    FocusPanel focus;
    QVector<Tile> tiles;
    QTimer poll,keep;
    QElapsedTimer wait,sinceWarp;
    QPoint last,cursor,back;
    int previous=-1,active=-1,originIndex=-1;
    bool enabled=false,ready=false,jumps=true;
    bool hadKey=false;
    QList<EventHotKeyRef> keys;
    QHash<int,QString> shortcuts;
    EventHandlerRef handler=nullptr;
    EventHotKeyRef rescue=nullptr;
    Impl(Host& h,ui::Panel& p,QMenu& parent):host(h),panel(p),menu(parent.addMenu("Workspaces")),
        exchange([this](auto m){return host.sendDesk(m);}),shelf(exchange,"Windows"){
        poll.setTimerType(Qt::PreciseTimer);
        connect(&poll,&QTimer::timeout,this,[this]{tick();});
        connect(&keep,&QTimer::timeout,this,[this]{
            if(active<0) return;
            hadKey|=focus.key();
            if((hadKey && !focus.key()) || wait.elapsed()>2000) return leave();
            send({{"op","keep"}});
        });
        focus.leave=[this]{leave();};
        focus.input=[this](auto m){if(ready) send(m);};
        focus.motion=[this](auto d,bool drag){move(d,drag);};
        exchange.clipboardRevision=[]{return quint64(NSPasteboard.generalPasteboard.changeCount);};
        exchange.notify=[this](QString s){shelf.message(s,QGuiApplication::primaryScreen()->geometry());};
        connect(&host,&Host::workspaceChanged,this,[this](auto list){configure(std::move(list));});
        connect(&host,&Host::deskMessage,this,[this](const QJsonObject& m){receive(m);});
        connect(&panel,&ui::Panel::windowsRequested,this,[this](const QString& role){manual(role);});
        connect(&panel,&ui::Panel::clipboardRequested,this,[this](bool toWindows){
            if(!enabled) return;
            if(toWindows) exchange.pushClipboard(true);
            else host.sendDesk({{"op","clipboard"}});
        });
        connect(&panel,&ui::Panel::controlsChanged,this,[this]{configure(tiles);registerKeys();});
        connect(&panel,&ui::Panel::workspacesChanged,this,[this]{registerKeys();});
        connect(menu,&QMenu::aboutToShow,this,[this]{buildMenu();});
        EventTypeSpec hot={kEventClassKeyboard,kEventHotKeyPressed};
        InstallApplicationEventHandler(&onShortcut,1,&hot,this,&handler);
        registerKeys();
    }
    ~Impl() override {
        configure({});
        for(auto ref:keys) UnregisterEventHotKey(ref);
        if(handler) RemoveEventHandler(handler);
    }
    static OSStatus onShortcut(EventHandlerCallRef,EventRef e,void* context){
        EventHotKeyID id{};
        if(GetEventParameter(e,kEventParamDirectObject,typeEventHotKeyID,nullptr,sizeof(id),nullptr,&id)!=noErr ||
           id.signature!=signature) return eventNotHandledErr;
        auto self=static_cast<Impl*>(context);
        QTimer::singleShot(0,self,[self,id]{self->select(id.id);});
        return noErr;
    }
    void registerKeys(){
        for(auto ref:keys) UnregisterEventHotKey(ref);
        keys.clear();shortcuts.clear();
        const UInt32 digits[]={kVK_ANSI_W,kVK_ANSI_1,kVK_ANSI_2,kVK_ANSI_3,kVK_ANSI_4,kVK_ANSI_5,kVK_ANSI_6,kVK_ANSI_7,kVK_ANSI_8,kVK_ANSI_9};
        for(auto name:panel.workspaces()){
            auto n=panel.workspaceShortcut(name);
            if(n>=1 && n<=9) shortcuts[n]=name;
        }
        if(panel.controls()["switchKey"].toBool()) shortcuts[0]={};
        for(auto n:shortcuts.keys()){
            EventHotKeyRef ref=nullptr;
            if(RegisterEventHotKey(digits[n],controlKey|optionKey,{signature,UInt32(n)},GetApplicationEventTarget(),0,&ref)==noErr)
                keys<<ref;
            else panel.setStatus("Workspace shortcut unavailable");
        }
    }
    void buildMenu(){
        menu->clear();
        for(const auto& name:panel.workspaces()){
            auto key=panel.workspaceShortcut(name);
            QString title=name;title.replace("&","&&");
            auto a=menu->addAction(title+(key ? QString("    ⌃⌥%1").arg(key) : QString()),this,[this,name]{apply(name);});
            a->setEnabled(panel.remoteAvailable() && !panel.busy() && !panel.dirty());
        }
        if(!panel.workspaces().isEmpty()) menu->addSeparator();
        for(auto m:panel.settings()["monitors"].toList()){
            auto r=m.toMap();
            if(!r["enabled"].toBool()) continue;
            const auto role=r["role"].toString();
            auto title=role+"    →    "+(r["source"]=="windows" ? "macOS" : "Windows");
            auto a=menu->addAction(title,this,[this,role]{toggle(role);});
            a->setEnabled(panel.remoteAvailable() && !panel.busy() && !panel.dirty());
        }
        if(enabled){
            menu->addSeparator();
            for(auto& t:tiles) if(t.native && t.input)
                menu->addAction("Control Windows · "+t.role,this,[this,role=t.role]{QTimer::singleShot(120,this,[this,role]{manual(role);});});
        }
        if(menu->actions().isEmpty()) menu->addAction("Waiting for PC")->setEnabled(false);
    }
    void apply(const QString& name){
        if(panel.busy() || panel.dirty() || !panel.remoteAvailable() || !panel.remoteLoaded()) return;
        leave();
        if(panel.loadWorkspace(name)) panel.apply();
    }
    void toggle(QString role){
        if(panel.busy() || panel.dirty() || !panel.remoteAvailable() || !panel.remoteLoaded()) return;
        leave();
        auto rows=panel.settings()["monitors"].toList();
        for(int i=0;i<rows.size();++i){
            auto m=rows[i].toMap();
            if(m["role"]!=role || !m["enabled"].toBool()) continue;
            panel.edit(i,"source",m["source"]=="windows" ? "mac" : "windows");panel.apply();return;
        }
    }
    void select(int n){
        if(n==10){leave();return;}
        if(!shortcuts.contains(n)) return;
        if(n) return apply(shortcuts[n]);
        if(active>=0) return toggle(tiles[active].role);
        auto p=QCursor::pos();
        for(auto& screen:host.activeScreens()){
            const auto& d=screen.spec;
            if(QRect(d.x,d.y,d.width,d.height).contains(p)) return toggle(QString::fromStdString(d.role));
        }
    }
    void configure(QVector<Tile> list){
        leave();
        poll.stop();shelf.hide();exchange.reset();tiles=std::move(list);previous=-1;enabled=false;
        if(tiles.isEmpty()) return;
        jumps=QSettings().value("sideEdges",true).toBool();
        focus.options=panel.controls();
        host.sendDesk({{"op","setup"},{"clipboard",focus.options["clipboard"].toBool()},{"files",focus.options["files"].toBool()}});
        poll.start(8);
    }
    void receive(const QJsonObject& m){
        if(tiles.isEmpty()) return;
        const auto op=m["op"].toString();
        if(op=="reset") return configure(tiles);
        if(op=="available"){
            enabled=m["input"].toBool() && std::any_of(tiles.cbegin(),tiles.cend(),[](const auto& t){return t.input && t.native;});
            const bool share=enabled && m["sharing"].toBool();
            exchange.enable(share && focus.options["clipboard"].toBool(),share && focus.options["files"].toBool());
            if(!enabled && std::any_of(tiles.cbegin(),tiles.cend(),[](const auto& t){return t.input && t.native;}))
                panel.setStatus("Allow Windows control in the PC tray");
        }else if(op=="leave") leave({},false);
        else if((op=="entered" || op=="alive") && active>=0 && m["role"]==tiles[active].role){
            wait.restart();ready=true;
        }else if(enabled) exchange.receive(m);
    }
    int at(QPoint p) const {
        for(int i=0;i<tiles.size();++i) if(tiles[i].actual.contains(p)) return i;
        return -1;
    }
    void warp(QPoint where){
        previous=-1;sinceWarp.restart();QCursor::setPos(where);
    }
    void leave(std::optional<QPoint> landing={},bool copy=true){
        if(active<0) return;
        active=-1;ready=false;keep.stop();
        if(rescue){UnregisterEventHotKey(rescue);rescue=nullptr;}
        host.sendDesk({{"op","leave"},{"copy",copy}});
        focus.hide();
        host.showStreamCursor(true);
        warp(landing.value_or(back));
    }
    void send(QJsonObject m){
        if(active<0) return;
        const auto& t=tiles[active];
        auto r=t.logical;
        m["role"]=t.role;
        m["x"]=qRound(65535.*(cursor.x()-r.left())/(r.width()-1));
        m["y"]=qRound(65535.*(cursor.y()-r.top())/(r.height()-1));
        if(!host.sendDesk(m)) leave({},false);
    }
    void manual(const QString& role){
        if(active>=0 || !enabled) return;
        for(int i=0;i<tiles.size();++i){
            if(tiles[i].role!=role || !tiles[i].input || !tiles[i].native) continue;
            const int src=at(QCursor::pos());
            for(int j=0;j<tiles.size();++j){
                if(tiles[j].native || (src>=0 && !tiles[src].native && j!=src)) continue;
                enter(i,tiles[i].logical.center(),j,QCursor::pos());return;
            }
        }
    }
    void enter(int target,QPoint pos,int origin,QPoint returnPoint){
        const auto& t=tiles[target];
        if(!enabled || !t.native || !t.input || origin<0) return;
        if(active<0){
            originIndex=origin;
            const auto r=tiles[origin].actual;
            back=clampPoint(r.adjusted(12,12,-12,-12),returnPoint);
            shelf.hide();
            host.showStreamCursor(false);
            focus.show(r,t.role);
            RegisterEventHotKey(kVK_Escape,controlKey|optionKey,{signature,10},GetApplicationEventTarget(),0,&rescue);
            hadKey=focus.key();
            exchange.pushClipboard();
        }
        active=target;cursor=clampPoint(t.logical.adjusted(20,12,-20,-12),pos);ready=false;focus.rename(t.role);
        wait.restart();keep.start(400);
        send({{"op","enter"}});
    }
    void move(QPoint delta,bool dragging){
        if(active<0 || !ready) return;
        const auto a=tiles[active].logical;
        if(!dragging && jumps && originIndex>=0 && tiles[originIndex].role=="macbook"){
            const auto laptop=tiles[originIndex].logical;
            const auto x=cursor.x()+delta.x();
            if((x>a.right() && a.right()<laptop.left()) || (x<a.left() && a.left()>laptop.right()))
                return leave();
        }
        auto next=cross(tiles,active,cursor,delta,jumps);
        if(!dragging && next.index>=0){
            const auto& tile=tiles[next.index];
            if(!tile.native) return leave(next.point-tile.logical.topLeft()+tile.actual.topLeft());
            if(tile.input) return enter(next.index,next.point,active,back);
        }
        cursor=clampPoint(tiles[active].logical,cursor+delta);
        send({{"op","move"}});
    }
    void tick(){
        if(active>=0){focus.sample();return;}
        auto p=QCursor::pos();
        const int index=at(p);
        const bool held=CGEventSourceButtonState(kCGEventSourceStateCombinedSessionState,kCGMouseButtonLeft);
        shelf.updateDrag(held,index>=0 && !tiles[index].native ? tiles[index].actual : QRect());
        if(index<0 || held || (sinceWarp.isValid() && sinceWarp.elapsed()<130)){
            previous=-1;return;
        }
        const int origin=previous;
        const auto delta=p-last;
        const auto prior=last;
        last=p;previous=index;
        if(tiles[index].native){
            int src=origin;
            if(src<0 || tiles[src].native){
                for(int i=0;i<tiles.size();++i) if(!tiles[i].native){src=i;break;}
            }
            if(src<0 || tiles[src].native) return;
            if(enabled && tiles[index].input)
                return enter(index,p-tiles[index].actual.topLeft()+tiles[index].logical.topLeft(),src,prior);
            return warp(tiles[src].actual.center());
        }
        if(origin<0 || tiles[origin].native || delta.isNull()) return;
        auto a=tiles[origin];
        auto end=p-a.actual.topLeft()+a.logical.topLeft();
        QPoint extra;
        if(delta.x()<0 && p.x()<=a.actual.left()) extra.rx()=-1;
        if(delta.x()>0 && p.x()>=a.actual.right()) extra.rx()=1;
        if(delta.y()<0 && p.y()<=a.actual.top()) extra.ry()=-1;
        if(delta.y()>0 && p.y()>=a.actual.bottom()) extra.ry()=1;
        if(extra.isNull()) return;
        auto next=cross(tiles,origin,clampPoint(a.logical,end),extra,jumps);
        if(next.index<0) return;
        const auto& t=tiles[next.index];
        if(t.native) enter(next.index,next.point,origin,prior);
        else if(origin==index) warp(next.point-t.logical.topLeft()+t.actual.topLeft());
    }
};
Workspace::Workspace(Host& h,ui::Panel& p,QMenu& m):d(std::make_unique<Impl>(h,p,m)){}
Workspace::~Workspace()=default;
QString Workspace::focusStatus() const {
    return QString("Windows focus acknowledged · key=%1 hidden=%2 relative=%3")
        .arg(d->focus.key()).arg(d->focus.hidden()).arg(d->focus.relative());
}
}
