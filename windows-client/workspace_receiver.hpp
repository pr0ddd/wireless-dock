// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "client.hpp"
#include "exchange.hpp"
#include "workspace.hpp"
#include <QElapsedTimer>
#include <wd_ui.hpp>
#include <QApplication>
#include <algorithm>
#include <utility>
#include <QCursor>
#include <QMessageBox>
#include <QSettings>
#include <QScreen>
#include <QtGui/qscreen_platform.h>
#include <windows.h>

namespace wd::desk {
class Receiver final:public QObject {
    Client& client;
    ui::Panel& panel;
    Exchange exchange;
    DropShelf shelf;
    QElapsedTimer duration;
    int moves=0;
    bool nativeVisible=false;
    QHash<QString,QPointer<QScreen>> screens;
    QSet<int> held,buttons;
    QString active;
    QTimer watchdog,drag;
    bool shared=false;
    static QRect physical(QScreen* screen){
        if(!screen) return {};
        auto* native=screen->nativeInterface<QNativeInterface::QWindowsScreen>();
        MONITORINFO info{};
        info.cbSize=sizeof(info);
        if(!native || !GetMonitorInfoW(native->handle(),&info)) return {};
        const auto& r=info.rcMonitor;
        return {r.left,r.top,r.right-r.left,r.bottom-r.top};
    }
    static bool key(int vk,bool press){
        INPUT e{};
        e.type=INPUT_KEYBOARD;
        e.ki.wVk=WORD(vk);
        e.ki.dwFlags=press ? 0 : KEYEVENTF_KEYUP;
        if((vk>=VK_PRIOR && vk<=VK_DELETE) || vk==VK_LWIN || vk==VK_RWIN ||
           vk==VK_RCONTROL || vk==VK_RMENU || vk==VK_DIVIDE) e.ki.dwFlags|=KEYEVENTF_EXTENDEDKEY;
        return SendInput(1,&e,sizeof(e))==1;
    }
    static bool mouse(DWORD flags,int data=0){
        INPUT e{};e.type=INPUT_MOUSE;e.mi.dwFlags=flags;e.mi.mouseData=DWORD(data);
        return SendInput(1,&e,sizeof(e))==1;
    }
    static bool button(int index,bool press){
        constexpr DWORD flags[][2]={{MOUSEEVENTF_LEFTUP,MOUSEEVENTF_LEFTDOWN},{MOUSEEVENTF_RIGHTUP,MOUSEEVENTF_RIGHTDOWN},
            {MOUSEEVENTF_MIDDLEUP,MOUSEEVENTF_MIDDLEDOWN},{MOUSEEVENTF_XUP,MOUSEEVENTF_XDOWN},{MOUSEEVENTF_XUP,MOUSEEVENTF_XDOWN}};
        return index>=0 && index<5 && mouse(flags[index][press],index<3 ? 0 : index-2);
    }
    void release(){
        watchdog.stop();
        if(!active.isEmpty() && diagnostics)
            diagnostics(QString("Windows control · %1 ms · %2 position changes · native cursor=%3")
                        .arg(duration.isValid()?duration.elapsed():0).arg(moves).arg(nativeVisible));
        moves=0;nativeVisible=false;
        for(int b:std::as_const(buttons)) button(b,false);
        for(int k:std::as_const(held)) key(k,false);
        held.clear();buttons.clear();active.clear();
    }
    void abortInput(){
        release();
        client.sendDesk({{"op","leave"}});
    }
    void clear(){
        release();drag.stop();shelf.hide();exchange.reset();screens.clear();shared=false;
    }
    static bool consoleActive(){
        DWORD session=0;
        if(!ProcessIdToSessionId(GetCurrentProcessId(),&session) || session!=WTSGetActiveConsoleSessionId()) return false;
        HDESK desktop=OpenInputDesktop(0,FALSE,DESKTOP_READOBJECTS);
        if(!desktop) return false;
        wchar_t name[128]={};
        DWORD size=0;
        const bool ok=GetUserObjectInformationW(desktop,UOI_NAME,name,sizeof(name),&size) && !_wcsicmp(name,L"Default");
        CloseDesktop(desktop);
        return ok;
    }
    bool allowed() const {
        const auto peer=QSettings().value("trusted").toByteArray();
        return !peer.isEmpty() && QSettings().value("workspacePeer").toByteArray()==peer;
    }
    void bind(){
        clear();
        const auto rows=panel.settings()["monitors"].toList();
        if(!allowed() || !consoleActive()) return;
        for(int i=0;i<client.screenCount();++i){
            for(const auto& item:rows){
                const auto m=item.toMap();
                if(m["role"]==client.screenRole(i) && m["enabled"].toBool() && m["source"]=="windows" &&
                   m["macInput"].toBool() && client.outputScreen(i) && client.outputScreen(i)->name()==m["screen"].toString())
                    screens.insert(client.screenRole(i),client.outputScreen(i));
            }
        }
        if(!screens.isEmpty()) drag.start(40);
    }
    QRect currentScreen() const{
        const auto p=QCursor::pos();
        for(const auto& screen:screens)
            if(screen && screen->geometry().contains(p)) return screen->geometry();
        return {};
    }
    bool position(const QJsonObject& m){
        const int x=m["x"].toInt(-1),y=m["y"].toInt(-1);
        auto r=physical(screens.value(active));
        if(x<0 || y<0 || x>65535 || y>65535 || r.isEmpty()) return false;
        const int px=r.x()+MulDiv(x,r.width()-1,65535);
        const int py=r.y()+MulDiv(y,r.height()-1,65535);
        INPUT e{};
        e.type=INPUT_MOUSE;
        e.mi.dwFlags=MOUSEEVENTF_MOVE|MOUSEEVENTF_ABSOLUTE|MOUSEEVENTF_VIRTUALDESK;
        e.mi.dx=normalized(px,GetSystemMetrics(SM_XVIRTUALSCREEN),GetSystemMetrics(SM_CXVIRTUALSCREEN));
        e.mi.dy=normalized(py,GetSystemMetrics(SM_YVIRTUALSCREEN),GetSystemMetrics(SM_CYVIRTUALSCREEN));
        if(e.mi.dx<0 || e.mi.dy<0) return false;
        POINT before{},after{};
        GetCursorPos(&before);
        // A pointer warp leaves Windows in the CURSOR_SUPPRESSED state.
        // Generate a genuine mouse move in the same input queue as clicks.
        if(SendInput(1,&e,sizeof(e))!=1 || !GetCursorPos(&after)) return false;
        if(!r.contains(after.x,after.y)) return false;
        if(before.x!=after.x || before.y!=after.y) ++moves;
        if(!nativeVisible) checkCursor();
        return true;
    }
    void checkCursor(){
        CURSORINFO ci{sizeof(CURSORINFO)};
        if(GetCursorInfo(&ci) && (ci.flags&CURSOR_SHOWING) && ci.hCursor) nativeVisible=true;
    }
    void receive(const QJsonObject& m){
        const QString op=m["op"].toString();
        if(op=="setup"){
            bind();
            const auto peer=QSettings().value("trusted").toByteArray();
            shared=!screens.isEmpty() && QSettings().value("sharingPeer").toByteArray()==peer;
            exchange.enable(shared && m["clipboard"].toBool(),shared && m["files"].toBool());
            client.sendDesk({{"op","available"},{"input",!screens.isEmpty()},{"sharing",shared}});
            return;
        }
        if(screens.isEmpty() || !client.running()) return;
        if(shared && exchange.receive(m)) return;
        if(op=="clipboard" && shared){exchange.pushClipboard(true);return;}
        if(op=="leave"){
            if(!active.isEmpty() && shared && m["copy"].toBool()) exchange.pushClipboard();
            release();return;
        }
        if(op=="enter"){
            if(!consoleActive()) return abortInput();
            bool first=active.isEmpty();
            release();
            duration.restart();
            active=m["role"].toString();
            if(!screens.value(active) || !position(m)) return abortInput();
            if(first) exchange.baseline();
            watchdog.start(1800);
            client.sendDesk({{"op","entered"},{"role",active}});
            return;
        }
        if(active.isEmpty() || !screens.value(active) || m["role"]!=active) return abortInput();
        watchdog.start(1800);
        if(op=="keep"){client.sendDesk({{"op","alive"},{"role",active}});return;}
        if(op=="move"){
            if(!position(m)) abortInput();
            return;
        }
        if(op=="key"){
            const int vk=m["vk"].toInt();
            if(vk<8 || vk>222 || !m["down"].isBool()) return abortInput();
            const bool down=m["down"].toBool();
            if(!down && !held.contains(vk)) return;
            if(down){
                const auto foreground=GetForegroundWindow();
                RECT bounds{};
                if(!foreground || !GetWindowRect(foreground,&bounds) ||
                   !physical(screens.value(active)).intersects(QRect(bounds.left,bounds.top,bounds.right-bounds.left,bounds.bottom-bounds.top)))
                    return;
            }
            if(!key(vk,down)) return abortInput();
            if(down) held.insert(vk);else held.remove(vk);
            return;
        }
        if(op=="button"){
            const int b=m["button"].toInt(-1);
            if(!m["down"].isBool() || b<0 || b>4) return abortInput();
            const bool down=m["down"].toBool();
            if(down==buttons.contains(b)) return;
            if(down && !position(m)) return abortInput();
            if(!button(b,down)) return abortInput();
            if(down) buttons.insert(b);else buttons.remove(b);
        }else if(op=="wheel"){
            for(auto axis:{"horizontal","vertical"}){
                const int amount=std::clamp(m[axis].toInt(),-2400,2400);
                if(amount && !mouse(axis[0]=='h'?MOUSEEVENTF_HWHEEL:MOUSEEVENTF_WHEEL,amount)) return abortInput();
            }
        }else abortInput();
    }
public:
    std::function<void(QString)> diagnostics;
    Receiver(Client& c,ui::Panel& p):client(c),panel(p),exchange([this](auto m){return client.sendDesk(m);}),shelf(exchange,"Mac"){
        exchange.clipboardRevision=[]{return quint64(GetClipboardSequenceNumber());};
        watchdog.setSingleShot(true);
        connect(&watchdog,&QTimer::timeout,this,[this]{abortInput();});
        connect(&client,&Client::deskReleased,this,[this]{clear();});
        connect(&client,&Client::deskMessage,this,[this](QJsonObject m){receive(m);});
        connect(&drag,&QTimer::timeout,this,[this]{
            if(!consoleActive()){
                abortInput();clear();return;
            }
            if(!active.isEmpty()){
                auto* screen=screens.value(active).data();
                const auto r=physical(screen);
                if(r.isEmpty()) return abortInput();
                if(!nativeVisible) checkCursor();
            }
            if(!exchange.available()) return;
            shelf.updateDrag((GetAsyncKeyState(VK_LBUTTON)&0x8000)!=0,currentScreen());
        });
        exchange.notify=[this](QString s){
            auto r=currentScreen();
            if(r.isEmpty() && !screens.isEmpty() && screens.begin().value()) r=screens.begin().value()->geometry();
            shelf.message(s,r);
        };
        connect(&panel,&ui::Panel::workspacePermissionChanged,this,[this]{
            abortInput();clear();
            if(client.running()) client.sendDesk({{"op","reset"}});
        });
    }
    ~Receiver() override {clear();}
};
}
