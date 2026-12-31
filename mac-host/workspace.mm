// SPDX-License-Identifier: GPL-3.0-only
#include "workspace.hpp"
#include "pointer_controller.hpp"
#include "host.hpp"
#include "exchange.hpp"
#include "wd_ui.hpp"
#include <QApplication>
#include <QMenu>
#include <QScreen>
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
    PointerController pointer;
    QVariantMap controls;
    QList<EventHotKeyRef> keys;
    QHash<int,QString> shortcuts;
    EventHandlerRef handler=nullptr;
    EventHotKeyRef rescue=nullptr;
    Impl(Host& h,ui::Panel& p,QMenu& parent,std::function<void(QString)> log)
        :host(h),panel(p),menu(parent.addMenu("Workspaces")),
         exchange([this](auto m){return host.sendDesk(m);}),shelf(exchange,"Windows"),
         pointer(host,panel,exchange,shelf,std::move(log)),controls(p.controls()){
        pointer.captureChanged=[this](bool on){
            if(on && !rescue)
                RegisterEventHotKey(kVK_Escape,controlKey|optionKey,{signature,10},GetApplicationEventTarget(),0,&rescue);
            if(!on && rescue){UnregisterEventHotKey(rescue);rescue=nullptr;}
        };
        auto motion = [this]{shelf.setMotion(panel.draft()["motion"].toBool());};
        motion();
        connect(&panel,&ui::Panel::draftChanged,this,motion);
        exchange.clipboardRevision=[]{return quint64(NSPasteboard.generalPasteboard.changeCount);};
        exchange.notify=[this](QString s){shelf.message(s,QGuiApplication::primaryScreen()->geometry());};
        connect(&host,&Host::workspaceChanged,this,[this](auto list){configure(std::move(list));});
        connect(&host,&Host::deskMessage,this,[this](const QJsonObject& m){receive(m);});
        connect(&panel,&ui::Panel::clipboardRequested,this,[this](bool toWindows){
            if(!pointer.enabled()) return;
            if(toWindows) exchange.pushClipboard(true);
            else host.sendDesk({{"op","clipboard"}});
        });
        connect(&panel,&ui::Panel::controlsChanged,this,[this]{
            const auto prior=std::exchange(controls,panel.controls());
            pointer.setControls(controls);
            if(prior.value("switchKey")!=controls.value("switchKey")) registerKeys();
            if(prior.value("clipboard")!=controls.value("clipboard") ||
               prior.value("files")!=controls.value("files")) configure(pointer.layout());
        });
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
        if(pointer.enabled()){
            menu->addSeparator();
            for(const auto& t:pointer.layout()) if(t.native && t.input)
                menu->addAction("Control Windows · "+t.role,this,[this,role=t.role]{
                    QMetaObject::invokeMethod(this,[this,role]{pointer.select(role);},Qt::QueuedConnection);
                });
        }
        if(menu->actions().isEmpty()) menu->addAction("Waiting for PC")->setEnabled(false);
    }
    void apply(const QString& name){
        if(panel.busy() || panel.dirty() || !panel.remoteAvailable() || !panel.remoteLoaded()) return;
        pointer.cancel();
        if(panel.loadWorkspace(name)) panel.apply();
    }
    void toggle(QString role){
        if(panel.busy() || panel.dirty() || !panel.remoteAvailable() || !panel.remoteLoaded()) return;
        pointer.cancel();
        auto rows=panel.settings()["monitors"].toList();
        for(int i=0;i<rows.size();++i){
            auto m=rows[i].toMap();
            if(m["role"]!=role || !m["enabled"].toBool()) continue;
            panel.edit(i,"source",m["source"]=="windows" ? "mac" : "windows");panel.apply();return;
        }
    }
    void select(int n){
        if(n==10){pointer.cancel();return;}
        if(!shortcuts.contains(n)) return;
        if(n) return apply(shortcuts[n]);
        if(const auto role=pointer.activeRole();!role.isEmpty()) return toggle(role);
        auto p=containingPoint(desktopPointer());
        for(auto& screen:host.activeScreens()){
            const auto& d=screen.spec;
            if(QRect(d.x,d.y,d.width,d.height).contains(p)) return toggle(QString::fromStdString(d.role));
        }
    }
    void configure(QVector<Tile> list){
        shelf.dismiss();
        exchange.reset();
        pointer.configure(std::move(list));
    }
    void receive(const QJsonObject& m){
        const auto& tiles=pointer.layout();
        if(tiles.isEmpty() || pointer.receive(m)) return;
        const auto op=m["op"].toString();
        if(op=="reset") return configure(tiles);
        if(op=="available"){
            pointer.allowControl(m["input"].toBool(),m["windowMoveVersion"].toInt()==1,
                                 m["panVersion"].toInt()==1);
            const bool share=pointer.enabled() && m["sharing"].toBool();
            exchange.enable(share && controls.value("clipboard").toBool(),share && controls.value("files").toBool());
            if(m["locked"].toBool()) panel.setStatus("Windows is locked. Control will resume after unlock.");
            else if(!pointer.enabled() && std::any_of(tiles.cbegin(),tiles.cend(),[](const auto& t){return t.input && t.native;}))
                panel.setStatus("Allow Windows control in the PC tray");
        }else if(pointer.enabled()) exchange.receive(m);
    }
};
Workspace::Workspace(Host& h,ui::Panel& p,QMenu& m,std::function<void(QString)> trace)
    :d(std::make_unique<Impl>(h,p,m,std::move(trace))){}
Workspace::~Workspace()=default;
}
