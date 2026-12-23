// SPDX-License-Identifier: GPL-3.0-only
#include "workspace.hpp"
#include "host.hpp"
#include "exchange.hpp"
#include "wd_ui.hpp"
#include <QApplication>
#include <QCursor>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QMenu>
#include <QPainter>
#include <QScreen>
#include <QWheelEvent>
#include <QNativeGestureEvent>
#include <QElapsedTimer>
#include <QDebug>
#include <optional>
#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>

namespace wd {
using namespace desk;
namespace {
constexpr UInt32 signature=0x57444b56;
int winKey(QKeyEvent* event,const QVariantMap& options){
    const int key=event->key();
    auto modifier=[&](const QString& name){
        constexpr int codes[]={0x11,0x12,0x5b};
        return codes[std::clamp(options[name].toInt(),0,2)];
    };
    // Qt's macOS mapping exposes Command as Control and Control as Meta.
    if(key==Qt::Key_Control) return modifier("cmd");
    if(key==Qt::Key_Meta) return modifier("ctrl");
    if(key==Qt::Key_Alt || key==Qt::Key_AltGr) return modifier("option");
    if(key==Qt::Key_Shift) return 0x10;
    if(key>=Qt::Key_F1 && key<=Qt::Key_F20) return 0x70+key-Qt::Key_F1;
    // ANSI positions let Windows apply its own active keyboard layout.
    static constexpr int positions[]={
        'A','S','D','F','H','G','Z','X','C','V',0xe2,'B','Q','W','E','R',
        'Y','T','1','2','3','4','6','5',0xbb,'9','7',0xbd,'8','0',0xdd,'O',
        'U',0xdb,'I','P',0x0d,'L','J',0xde,'K',0xba,0xdc,0xbc,0xbf,'N','M',0xbe,
        9,32,0xc0,8,0,27
    };
    const unsigned code=event->nativeVirtualKey();
    if(code<std::size(positions)) return positions[code];
    if(key>=Qt::Key_0 && key<=Qt::Key_9) return key;
    switch(key){
    case Qt::Key_Enter:case Qt::Key_Return:return 13;
    case Qt::Key_Home:return 36;case Qt::Key_End:return 35;
    case Qt::Key_PageUp:return 33;case Qt::Key_PageDown:return 34;
    case Qt::Key_Left:return 37;case Qt::Key_Up:return 38;
    case Qt::Key_Right:return 39;case Qt::Key_Down:return 40;
    case Qt::Key_Insert:return 45;case Qt::Key_Delete:return 46;
    case Qt::Key_Asterisk:return 106;case Qt::Key_Plus:return 107;
    case Qt::Key_Minus:return 109;case Qt::Key_Period:return 110;
    case Qt::Key_Slash:return 111;
    default:return 0;
    }
}
// This is an ordinary focused window. It does not subscribe to global
// keyboard events, install a background key filter or record typed data.
class Focus : public QWidget {
public:
    std::function<void()> leave;
    std::function<void(QPoint,bool)> motion;
    std::function<void(QJsonObject)> input;
    QVariantMap options;
    QString role;
    QHash<unsigned,int> pressed;
    QElapsedTimer escape;
    QPointF residual;
    Focus():QWidget(nullptr,Qt::Tool|Qt::FramelessWindowHint|Qt::WindowStaysOnTopHint){
        setAttribute(Qt::WA_TranslucentBackground);
        setMouseTracking(true);setCursor(Qt::BlankCursor);setFocusPolicy(Qt::StrongFocus);
        setWindowTitle("Wireless Dock · Windows control");
    }
    void closeEvent(QCloseEvent* e) override {e->ignore();leave();}
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);p.fillRect(rect(),QColor(6,23,37,5));p.setRenderHint(QPainter::Antialiasing);
        QRect badge((width()-364)/2,44,364,42);
        p.setBrush(QColor("#102735"));p.setPen(QColor("#76dfff"));p.drawRoundedRect(badge,12,12);
        p.drawText(badge,Qt::AlignCenter,"Windows · "+role+"     ⌃⌥ Esc  ·  Return to Mac");
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        const auto local=e->position();
        const auto center=rect().center();
        const auto ns=NSApp.currentEvent;
        if(!ns) return;
        const auto type=ns.type;
        if(type!=NSEventTypeMouseMoved && type!=NSEventTypeLeftMouseDragged &&
           type!=NSEventTypeRightMouseDragged && type!=NSEventTypeOtherMouseDragged) return;
        residual+=QPointF(ns.deltaX,ns.deltaY);
        auto delta=residual.toPoint();
        residual-=delta;
        if(!rect().adjusted(72,72,-72,-72).contains(local.toPoint())) QCursor::setPos(mapToGlobal(center));
        if(!delta.isNull()) motion(delta,e->buttons()!=Qt::NoButton);
    }
    void mouseButton(QMouseEvent* e,bool down){
        const auto b=e->button();
        int n=b==Qt::LeftButton ? 0 : b==Qt::RightButton ? 1 : b==Qt::MiddleButton ? 2 :
              b==Qt::BackButton ? 3 : b==Qt::ForwardButton ? 4 : -1;
        if(n>=0) input({{"op","button"},{"button",n},{"down",down}});
    }
    void mousePressEvent(QMouseEvent* e) override {mouseButton(e,true);}
    void mouseDoubleClickEvent(QMouseEvent* e) override {mouseButton(e,true);}
    void mouseReleaseEvent(QMouseEvent* e) override {mouseButton(e,false);}
    void wheelEvent(QWheelEvent* e) override {
        auto d=e->angleDelta();
        if(d.isNull()) d=e->pixelDelta()*3;
        if(options["scroll"].toBool()) d=-d;
        input({{"op","wheel"},{"vertical",d.y()},{"horizontal",-d.x()}});
    }
    bool event(QEvent* e) override {
        if(e->type()==QEvent::WindowDeactivate && isVisible()) leave();
        if(e->type()==QEvent::ShortcutOverride){e->accept();return true;}
        if(e->type()==QEvent::NativeGesture){
            const auto g=static_cast<QNativeGestureEvent*>(e);
            if(g->gestureType()==Qt::ZoomNativeGesture && !pressed.values().contains(0x11)){
                input({{"op","key"},{"vk",0x11},{"down",true}});
                input({{"op","wheel"},{"vertical",qRound(g->value()*1200)}});
                input({{"op","key"},{"vk",0x11},{"down",false}});
                return true;
            }
        }
        if(e->type()!=QEvent::KeyPress && e->type()!=QEvent::KeyRelease) return QWidget::event(e);
        auto k=static_cast<QKeyEvent*>(e);
        const bool down=e->type()==QEvent::KeyPress;
        if(down && k->key()==Qt::Key_Escape && !k->isAutoRepeat()){
            const auto combo=Qt::MetaModifier|Qt::AltModifier;
            if((k->modifiers()&combo)==combo || (escape.isValid() && escape.elapsed()<400)){
                leave();return true;
            }
            escape.start();
        }
        if(!down && k->isAutoRepeat()) return true;
        const auto id=k->nativeVirtualKey();
        const int vk=down ? winKey(k,options) : pressed.take(id);
        if(!vk) return true;
        if(down) pressed.insert(id,vk);
        if(down || !pressed.values().contains(vk)) input({{"op","key"},{"vk",vk},{"down",down}});
        return true;
    }
};
}
struct Workspace::Impl : QObject {
    Host& host;
    ui::Panel& panel;
    QMenu* menu;
    Exchange exchange;
    DropShelf shelf;
    Focus focus;
    QVector<Tile> tiles;
    QTimer poll,keep;
    QElapsedTimer wait,sinceWarp;
    QPoint last,cursor,back;
    int previous=-1,active=-1,originIndex=-1;
    bool enabled=false,ready=false,jumps=true;
    pid_t priorApp=0;
    QList<EventHotKeyRef> keys;
    QHash<int,QString> shortcuts;
    EventHandlerRef handler=nullptr;
    Impl(Host& h,ui::Panel& p,QMenu& parent):host(h),panel(p),menu(parent.addMenu("Workspaces")),
        exchange([this](auto m){return host.sendDesk(m);}),shelf(exchange,"Windows"){
        poll.setTimerType(Qt::PreciseTimer);
        connect(&poll,&QTimer::timeout,this,[this]{tick();});
        connect(&keep,&QTimer::timeout,this,[this]{
            if(active<0) return;
            if(!focus.isActiveWindow() || wait.elapsed()>2000) return leave();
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
        host.sendDesk({{"op","leave"},{"copy",copy}});
        focus.hide();focus.pressed.clear();focus.residual={};focus.escape.invalidate();
        warp(landing.value_or(back));
        if(priorApp && priorApp!=getpid() && NSApp.active){
            auto app=[NSRunningApplication runningApplicationWithProcessIdentifier:priorApp];
            [app activateWithOptions:0];
        }
        priorApp=0;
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
            priorApp=NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier;
            const auto r=tiles[origin].actual;
            back=clampPoint(r.adjusted(12,12,-12,-12),returnPoint);
            focus.setGeometry(r);focus.show();focus.raise();
            [NSApp activate];
            focus.activateWindow();focus.setFocus();
            QCursor::setPos(r.center());
            exchange.pushClipboard();
        }
        active=target;cursor=pos;ready=false;focus.role=t.role;focus.update();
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
        if(active>=0) return;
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
}
