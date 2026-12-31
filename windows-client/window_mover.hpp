// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "window_launch.hpp"
#include "window_placement.hpp"
#include "windows_display.hpp"
#include "client.hpp"
#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>
#include <QWindow>
#include <functional>

namespace wd::desk {
class WindowMover final {
public:
    explicit WindowMover(Client& client): client(client) {
        clock.start();
        timer.setInterval(32);
        QObject::connect(&timer,&QTimer::timeout,&timer,[this]{ check(); });
    }
    std::function<bool()> allowed;
    std::function<void(bool)> moved;

    void cancel() {
        timer.stop();
        launch = {};
        target.clear();
        clicked = nullptr;
    }
    void bring(QScreen* screen) {
        cancel();
        if (!allowed || !allowed()) return;
        const auto monitor = destination(screen);
        const auto window = AppWindow::from(GetForegroundWindow());
        if (monitor && window.handle && window.handle==GetForegroundWindow() &&
            window.moveTo(monitor) && moved) moved(false);
    }
    void press(QScreen* screen) {
        cancel();
        const auto monitor = destination(screen);
        if (!monitor || !GetCursorPos(&point)) return;
        clicked = GetAncestor(WindowFromPoint(point),GA_ROOT);
        if (!clicked) return;
        target = screen;
        process = 0;
        GetWindowThreadProcessId(clicked,&process);
        wchar_t name[96]{};
        GetClassNameW(clicked,name,96);
        const bool launcher = !wcscmp(name,L"Shell_TrayWnd") || !wcscmp(name,L"Shell_SecondaryTrayWnd") ||
            !wcscmp(name,L"TaskListThumbnailWnd") || !wcscmp(name,L"Progman") || !wcscmp(name,L"WorkerW") ||
            !wcscmp(name,L"Windows.UI.Core.CoreWindow");
        if (MonitorFromWindow(clicked,MONITOR_DEFAULTTONULL)!=monitor && !launcher) return cancel();
        launch.press(id(GetForegroundWindow()),id(clicked),launcher);
    }
    void release() {
        POINT end{};
        const auto dpi = target ? qRound(96*target->devicePixelRatio()) : 96;
        if (!target || !GetCursorPos(&end) ||
            std::abs(point.x-end.x) >= GetSystemMetricsForDpi(SM_CXDRAG,dpi) ||
            std::abs(point.y-end.y) >= GetSystemMetricsForDpi(SM_CYDRAG,dpi) ||
            !launch.release(clock.elapsed())) return cancel();
        timer.start();
    }
private:
    static WindowLaunch::Id id(HWND w) { return reinterpret_cast<WindowLaunch::Id>(w); }
    static HMONITOR destination(QScreen* screen) {
        POINT p{};
        const auto output = display::resolve(screen);
        return output.handle && GetCursorPos(&p) && output.bounds.contains(p.x,p.y) ? output.handle : nullptr;
    }
    bool covered(HMONITOR monitor) const {
        if (!monitor) return false;
        for (int i=0;i<client.screenCount();++i) {
            auto* w=client.streamWindow(i);
            if (!w || !w->handle() || !w->isVisible() || w->visibility()==QWindow::Minimized) continue;
            if (MonitorFromWindow(reinterpret_cast<HWND>(w->winId()),MONITOR_DEFAULTTONULL)==monitor)
                return true;
        }
        return false;
    }
    void check() {
        if (!target || !allowed || !allowed()) return cancel();
        const auto monitor = destination(target);
        if (!monitor) return cancel();
        const auto focus = GetForegroundWindow();
        const auto window = AppWindow::from(focus);
        const auto source = window.handle ? window.display() : nullptr;
        const bool related = window.process==process || !IsWindowVisible(clicked);
        const auto action = launch.observe(clock.elapsed(), id(focus), source!=nullptr,
                                            source==monitor, related, source!=monitor && covered(source));
        if (action==WindowLaunch::Action::Wait) return;
        cancel();
        if (action==WindowLaunch::Action::Move && focus==GetForegroundWindow() &&
            window.moveTo(monitor) && moved) moved(true);
    }
    Client& client;
    QTimer timer;
    QElapsedTimer clock;
    WindowLaunch launch;
    QPointer<QScreen> target;
    HWND clicked = nullptr;
    DWORD process = 0;
    POINT point{};
};
}
