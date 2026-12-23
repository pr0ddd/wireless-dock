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
#include <utility>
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
    QElapsedTimer wait;
    Pointer pointer;
    int holding=-1;
    bool preparing=false,streamReady=false;
    bool pendingMotion=false;
    QPoint last,back;
    int previous=-1;
    bool enabled=false,jumps=true;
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
            if(pointer.local() || pointer.returning()) return;
            hadKey|=focus.key();
            if((hadKey && !focus.key()) || wait.elapsed()>2000){
                if(preparing)
                    emit host.status(!streamReady ? "Waiting for stream cursor timed out" :
                                     !focus.key() ? "Windows control could not get keyboard focus" :
                                                    "Windows control could not capture the pointer");
                return leave();
            }
            if(!preparing) send({{"op","keep"}});
        });
        focus.leave=[this]{leave();};
        focus.input=[this](auto m){if(pointer.ready()) send(m);};
        focus.motion=[this](auto d,bool drag){move(d,drag);};
        exchange.clipboardRevision=[]{return quint64(NSPasteboard.generalPasteboard.changeCount);};
        exchange.notify=[this](QString s){shelf.message(s,QGuiApplication::primaryScreen()->geometry());};
        connect(&host,&Host::workspaceChanged,this,[this](auto list){configure(std::move(list));});
        connect(&host,&Host::deskMessage,this,[this](const QJsonObject& m){receive(m);});
        connect(&host,&Host::streamCursorHidden,this,[this](qint64 turn,bool applied){
            if(turn!=pointer.turn || !preparing || pointer.local() || pointer.returning()) return;
            if(!applied){
                panel.setStatus("Could not hide the stream cursor");
                return leave({},false);
            }
            streamReady=true;
            tryEnter();
        });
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
        if(!pointer.local()) return toggle(tiles[pointer.display].role);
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
        }else if(op=="returned"){
            finishReturn(m["turn"].toInteger());
        }else if(op=="leave"){
            if(!m.contains("turn") || m["turn"].toInteger()==pointer.turn) leave({},false);
        }else if(op=="entered" || op=="alive"){
            if(pointer.local() || pointer.returning() || m["role"]!=tiles[pointer.display].role) return;
            const auto turn=m["turn"].toInteger(pointer.turn);
            if(turn!=pointer.turn) return;
            wait.restart();
            if(op=="entered" && pointer.confirm(turn) && pendingMotion) sendMotion();
        }else if(enabled) exchange.receive(m);
    }
    int at(QPoint p) const {
        for(int i=0;i<tiles.size();++i) if(tiles[i].actual.contains(p)) return i;
        return -1;
    }
    void warp(QPoint where){
        previous=-1;QCursor::setPos(where);
    }
    void finishReturn(qint64 turn){
        if(!pointer.finish(turn)) return;
        const auto target=pointer.position;
        previous=-1;
        focus.hide(target);
        if(holding>=0) host.setStreamCursor(holding,true,turn);
        holding=-1;
    }
    void leave(std::optional<QPoint> landing={},bool copy=true){
        if(pointer.local()) return;
        if(pointer.returning()) return finishReturn(pointer.turn);
        pendingMotion=false;keep.stop();
        if(rescue){UnregisterEventHotKey(rescue);rescue=nullptr;}
        const auto turn=pointer.turn;
        // A denied activation never moved the local pointer. An old
        // pre-crossing sample may be far inside the screen on a fast swipe.
        if(preparing && !focus.relative()) landing=QCursor::pos();
        pointer.requestReturn(landing.value_or(back));
        const bool sent=!preparing && host.sendDesk({{"op","leave"},{"turn",turn},{"copy",copy}});
        preparing=false;
        // Complete normal crossings only after Windows has parked its
        // pointer. Always release locally on an emergency or a lost peer.
        if(!landing || !sent) return finishReturn(turn);
        QTimer::singleShot(60,this,[this,turn]{finishReturn(turn);});
    }
    void sendMotion(){
        pendingMotion=false;
        send({{"op","move"}});
    }
    void send(QJsonObject m){
        if(pointer.local() || pointer.returning() || preparing) return;
        const auto& t=tiles[pointer.display];
        auto r=t.logical;
        m["role"]=t.role;
        m["turn"]=pointer.turn;
        m["x"]=qRound(65535.*(pointer.position.x()-r.left())/(r.width()-1));
        m["y"]=qRound(65535.*(pointer.position.y()-r.top())/(r.height()-1));
        if(!host.sendDesk(m)) leave({},false);
    }
    void manual(const QString& role){
        if(!pointer.local() || !enabled) return;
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
        const bool first=pointer.local();
        if(first){
            const auto r=tiles[origin].actual;
            back=clampPoint(r.adjusted(12,12,-12,-12),returnPoint);
            shelf.hide();
            holding=originStream(tiles,origin);
            focus.show(r);
            if(holding<0 && !focus.exclusive()){
                focus.hide();
                panel.setStatus("Cannot capture the pointer. Check Accessibility for Wireless Dock Host.");
                return;
            }
            RegisterEventHotKey(kVK_Escape,controlKey|optionKey,{signature,10},GetApplicationEventTarget(),0,&rescue);
            hadKey=focus.key();
        }
        pointer.enter(origin,target,clampPoint(t.logical,pos));
        pendingMotion=false;
        wait.restart();keep.start(400);
        if(!first) return beginControl(false);
        preparing=true;
        streamReady=holding<0;
        if(!streamReady) host.setStreamCursor(holding,false,pointer.turn);
        tryEnter();
    }
    void tryEnter(){
        if(!preparing || !streamReady || !focus.acquire()) return;
        preparing=false;
        beginControl(true);
    }
    void beginControl(bool first){
        pendingMotion=false;
        send({{"op","enter"}});
        if(first && !pointer.local()) exchange.pushClipboard();
    }
    void move(QPointF motion,bool dragging){
        if(pointer.local()) return;
        const auto delta=pointer.delta(motion);
        if(delta.isNull()) return;
        if(pointer.returning()){
            const auto target=at(pointer.position);
            if(target>=0) pointer.position=clampPoint(tiles[target].actual,pointer.position+delta);
            return;
        }
        const auto i=pointer.display;
        const auto a=tiles[i].logical;
        const auto dest=pointer.position+delta;
        if(!pointer.ready()){
            pointer.position=clampPoint(a,dest);
            pendingMotion=true;return;
        }
        if(!dragging){
            const auto& origin=tiles[pointer.origin];
            const int direction=dest.x()>a.right() ? 1 : dest.x()<a.left() ? -1 : 0;
            if(jumps && origin.role=="macbook" &&
                ((direction>0 && a.right()<origin.logical.left()) ||
                 (direction<0 && a.left()>origin.logical.right())))
                return leave(sideLanding(a,origin.actual,dest,direction));
            const auto next=cross(tiles,i,pointer.position,delta,jumps);
            if(next.index>=0){
                const auto& tile=tiles[next.index];
                if(!tile.native) return leave(next.point-tile.logical.topLeft()+tile.actual.topLeft());
                if(tile.input) return enter(next.index,next.point,i,back);
            }
        }
        pointer.position=clampPoint(a,dest);
        sendMotion();
    }
    void tick(){
        if(!pointer.local()) return tryEnter();
        auto p=QCursor::pos();
        const int index=at(p);
        const bool held=CGEventSourceButtonState(kCGEventSourceStateCombinedSessionState,kCGMouseButtonLeft);
        shelf.updateDrag(held,index>=0 && !tiles[index].native ? tiles[index].actual : QRect());
        if(index<0 || held){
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
            return warp(clampPoint(tiles[src].actual.adjusted(4,4,-4,-4),origin==src ? prior : p));
        }
        if(origin<0 || tiles[origin].native || origin!=index) return;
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
        else warp(next.point-t.logical.topLeft()+t.actual.topLeft());
    }
};
Workspace::Workspace(Host& h,ui::Panel& p,QMenu& m):d(std::make_unique<Impl>(h,p,m)){}
Workspace::~Workspace()=default;
QString Workspace::focusStatus() const {
    const auto at=d->at(QCursor::pos());
    const bool parked=at>=0 && at==d->pointer.origin;
    const auto origin=d->pointer.origin;
    const auto role=origin>=0 && origin<d->tiles.size() ? d->tiles[origin].role : QStringLiteral("unknown");
    return QString("Windows focus acknowledged · key=%1 hidden=%2 relative=%3 exclusive=%4 onOrigin=%5 from=%6 active=%7")
        .arg(d->focus.key()).arg(d->focus.hidden()).arg(d->focus.relative()).arg(d->focus.exclusive()).arg(parked)
        .arg(role).arg(NSApp.isActive);
}
}
