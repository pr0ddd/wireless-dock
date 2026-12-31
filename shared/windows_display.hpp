// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QRect>
#include <QScreen>
#include <cmath>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace wd::display {
inline bool matchesScreen(QRect logical, qreal scale, QRect actual) {
    if (logical.isEmpty() || actual.isEmpty() || logical.topLeft() != actual.topLeft() ||
        !std::isfinite(scale) || scale <= 0.) return false;
    const auto pixels = logical.size() * scale;
    const int tolerance = qCeil(scale / 2);
    return qAbs(pixels.width() - actual.width()) <= tolerance &&
           qAbs(pixels.height() - actual.height()) <= tolerance;
}

#ifdef Q_OS_WIN
struct Output {
    HMONITOR handle = nullptr;
    QRect bounds;
    QString device;
};

inline Output resolve(QScreen* selected, bool name = false) {
    if (!selected) return {};
    const auto logical = selected->geometry();
    if (logical.isEmpty()) return {};
    // Qt preserves Windows desktop origins across DPI scales. The native
    // handle can expire on wake even if the same QScreen survives.
    const auto monitor = MonitorFromPoint({logical.x(), logical.y()}, MONITOR_DEFAULTTONULL);
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!monitor || !GetMonitorInfoW(monitor, &info)) return {};
    const auto& r = info.rcMonitor;
    const QRect bounds(r.left, r.top, r.right - r.left, r.bottom - r.top);
    if (!matchesScreen(logical, selected->devicePixelRatio(), bounds)) return {};
    return {monitor, bounds, name ? QString::fromWCharArray(info.szDevice).toUpper() : QString()};
}
#endif

inline qreal desktopRefresh(QScreen* screen, const QString& device = {}) {
    if (!screen) return 0.;
    const auto reported = screen->refreshRate();
#ifdef Q_OS_WIN
    const auto output = device.isEmpty() ? resolve(screen,true).device : device;
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    if (!output.isEmpty() &&
        EnumDisplaySettingsW(reinterpret_cast<LPCWSTR>(output.utf16()),ENUM_CURRENT_SETTINGS,&mode) &&
        mode.dmDisplayFrequency>1 && std::abs(reported-mode.dmDisplayFrequency)>1.)
        return mode.dmDisplayFrequency;
#else
    Q_UNUSED(device);
#endif
    return reported;
}
}
