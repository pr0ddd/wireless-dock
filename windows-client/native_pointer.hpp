// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "client.hpp"
#include "pointer_layout.hpp"
#include "windows_display.hpp"
#include <QScreen>
#include <QWindow>
#include <windows.h>
#include <optional>

namespace wd::desk {
class NativePointer {
    std::optional<QPoint> lastTarget;
    int movements = 0;

    static std::optional<QPoint> current() {
        POINT p{};
        if (!GetCursorPos(&p)) return {};
        return QPoint(p.x, p.y);
    }

    static HWND visibleWindow(QWindow* window) {
        if (!window || !window->handle() || !window->isVisible() ||
            window->visibility() == QWindow::Minimized) return nullptr;
        const auto hwnd = reinterpret_cast<HWND>(window->winId());
        return hwnd && IsWindowVisible(hwnd) && !IsIconic(hwnd) ? hwnd : nullptr;
    }

    static QString offset(const char* reason, QPoint difference) {
        return QString("%1 dx=%2 dy=%3").arg(reason).arg(difference.x()).arg(difference.y());
    }

public:
    enum class Action { Enter, Move, Press };

    static QRect physical(QScreen* screen) {
        return wd::display::resolve(screen).bounds;
    }

    bool position(QScreen* screen, const QJsonObject& message, Action action) {
        const auto area = physical(screen);
        const int x = message["x"].toInt(-1), y = message["y"].toInt(-1);
        if (x < 0 || y < 0 || x > 65535 || y > 65535 || area.isEmpty()) return false;
        const QPoint target(area.x() + MulDiv(x, area.width()-1, 65535),
                            area.y() + MulDiv(y, area.height()-1, 65535));
        const auto before = current();
        if (action == Action::Press && lastTarget == target && before == target) return true;
        INPUT event{};
        event.type = INPUT_MOUSE;
        event.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
        event.mi.dx = normalized(target.x(), GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_CXVIRTUALSCREEN));
        event.mi.dy = normalized(target.y(), GetSystemMetrics(SM_YVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN));
        if (event.mi.dx < 0 || event.mi.dy < 0 || SendInput(1, &event, sizeof(event)) != 1) return false;
        lastTarget = target;
        if (before != target) ++movements;
        if (action == Action::Enter) return true;
        const auto actual = current();
        return actual && area.contains(*actual) && (action != Action::Press || *actual == target);
    }

    bool visibleAtTarget() const {
        CURSORINFO ci{};
        ci.cbSize = sizeof(ci);
        return lastTarget && GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING) && ci.hCursor &&
               QPoint(ci.ptScreenPos.x, ci.ptScreenPos.y) == *lastTarget;
    }

    struct Landing {
        int track;
        HWND hwnd;
        QPoint from, to;
    };
    struct Parking {
        bool parked = false;
        QString reason = "not-requested";
        std::optional<Landing> pending = {};
    };

    // The stream's WM_SETCURSOR may run after SetCursorPos returns. A late
    // check only observes the original destination and cannot move the mouse.
    enum class Check { Initial, Retry };
    static Parking verify(const Client& client, const Landing& target, Check check) {
        const auto wait = [&](QString reason) {
            return Parking{false, std::move(reason), target};
        };
        const auto actual = current();
        if (!actual) return {false, "position-unavailable"};
        if (*actual == target.from) return wait("position-stale");
        if (*actual != target.to) return {false, offset("landed-elsewhere", *actual - target.to)};
        if (target.track >= client.screenCount() ||
            visibleWindow(client.streamWindow(target.track)) != target.hwnd ||
            WindowFromPoint({target.to.x(), target.to.y()}) != target.hwnd)
            return {false, "surface-changed"};
        if (check == Check::Initial) SetCursor(nullptr);
        CURSORINFO ci{};
        ci.cbSize = sizeof(ci);
        if (!GetCursorInfo(&ci)) return wait(QString("cursor-info error=%1").arg(GetLastError()));
        const QPoint reported(ci.ptScreenPos.x, ci.ptScreenPos.y);
        if (reported != target.to) return wait(offset("cursor-stale", reported - target.to));
        if ((ci.flags & CURSOR_SHOWING) && ci.hCursor) return wait("cursor-visible");
        return {true, "hidden"};
    }

    Parking park(const Client& client, QScreen* source) const {
        if (!lastTarget) return {false, "no-position"};
        const auto area = physical(source);
        if (!area.contains(*lastTarget)) return {false, "source-changed"};
        const auto actual = current();
        if (!actual) return {false, "position-unavailable"};
        if (!canPark(area, *lastTarget, *actual)) return {false, offset("moved", *actual - *lastTarget)};
        RECT clip{};
        const bool clipped = GetClipCursor(&clip);
        std::optional<Landing> target;
        qint64 nearest = std::numeric_limits<qint64>::max();
        int visible = 0, covering = 0, inBounds = 0;
        for (int i=0; i<client.screenCount(); ++i) {
            const auto hwnd = visibleWindow(client.streamWindow(i));
            if (!hwnd) continue;
            ++visible;
            const auto screen = physical(client.outputScreen(i));
            if (screen.isEmpty() || screen.intersects(area)) continue;
            RECT rect{};
            POINT origin{};
            if (!GetClientRect(hwnd, &rect) || !ClientToScreen(hwnd, &origin) ||
                !QRect(origin.x, origin.y, rect.right, rect.bottom).contains(screen)) continue;
            ++covering;
            for (const auto& candidate : {streamBoundary(screen, *lastTarget),
                                         insetPoint(screen, *lastTarget, 48),
                                         insetPoint(screen, *lastTarget, 96), screen.center()}) {
                const POINT pos{candidate.x(), candidate.y()};
                if (clipped && !PtInRect(&clip, pos)) continue;
                ++inBounds;
                const auto d = candidate - *lastTarget;
                const auto distance = qint64(d.x())*d.x() + qint64(d.y())*d.y();
                if (distance >= nearest || WindowFromPoint(pos) != hwnd) continue;
                nearest = distance;
                target = Landing{i, hwnd, *lastTarget, candidate};
                break;
            }
        }
        if (!target) {
            const auto why = !visible ? "no-surface" : !covering ? "geometry" :
                             !inBounds ? "clipped" : "occluded";
            return {false, QString("%1 visible=%2 covering=%3 probes=%4")
                    .arg(why).arg(visible).arg(covering).arg(inBounds)};
        }
        if (WindowFromPoint({target->to.x(), target->to.y()}) != target->hwnd)
            return {false, "surface-changed"};
        const auto before = current();
        if (!before) return {false, "position-unavailable"};
        if (*before != target->from) return {false, offset("moved-before-park", *before - target->from)};
        if (!SetCursorPos(target->to.x(), target->to.y()))
            return {false, QString("move-failed error=%1").arg(GetLastError())};
        return verify(client, *target, Check::Initial);
    }

    int moves() const { return movements; }
};
}
