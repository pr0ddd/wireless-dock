// SPDX-License-Identifier: GPL-3.0-only
#include "display_outputs.hpp"
#include "client.hpp"
#include "windows_display.hpp"
#include <wd_ui.hpp>
#include <QGuiApplication>
#include <utility>

namespace wd {
DisplayOutputs::DisplayOutputs(Client& c, ui::Panel& p, Trace log)
    : client(c), panel(p), trace(std::move(log)) {
    connect(&client, &Client::online, this, &DisplayOutputs::refresh);
    connect(&client, &Client::stats, this, &DisplayOutputs::observePresentation);
    connect(&client, &Client::presentationChanged, this, [this](bool on) {
        presentation.clear();
        trace(on ? "Presentation started" : "Presentation released");
    });
    connect(&client, &Client::screensReleased, this, &DisplayOutputs::release);
    connect(&client, &Client::applied, this, &DisplayOutputs::sync);
    connect(&panel, &ui::Panel::devicesChanged, this, &DisplayOutputs::sync, Qt::QueuedConnection);
    auto invalidate = [this] {
        force = true;
        QMetaObject::invokeMethod(this, &DisplayOutputs::sync, Qt::QueuedConnection);
    };
    connect(qGuiApp, &QGuiApplication::screenRemoved, this, invalidate);
    connect(qGuiApp, &QGuiApplication::screenAdded, this, invalidate);
    connect(&client, &Client::brightnessStep, this, [this](int track, int step) {
        if (current(track)) brightness.adjust(track, step);
    });
    connect(&panel, &ui::Panel::brightnessRequested, this, [this](const QString& role, int level) {
        for (int i = 0; i < bound.size(); ++i)
            if (bound[i].role == role && current(i)) return brightness.setPercent(i, level);
    });
    connect(&brightness, &MonitorBrightness::changed, this, &DisplayOutputs::publish);
    connect(&brightness, &MonitorBrightness::failed, this, [this](int track, const QString& why) {
        if (!current(track)) return;
        publish(track, -1);
        trace(QString("DDC %1 %2 unavailable: %3").arg(bound[track].role, bound[track].device, why));
    });
    connect(&brightness, &MonitorBrightness::signalMode, this, [this](int track, const QString& mode) {
        if (current(track))
            trace(QString("Display signal %1 %2 %3").arg(bound[track].role, bound[track].device, mode));
    });
}

bool DisplayOutputs::current(int track) const {
    if (!client.running() || force || track < 0 || track >= bound.size() || track >= client.screenCount())
        return false;
    const auto& output = bound.at(track);
    return output.screen && output.screen == client.outputScreen(track) &&
           output.role == client.screenRole(track);
}

void DisplayOutputs::publish(int track, int level) {
    if (!current(track)) return;
    panel.setBrightness(bound.at(track).role, level);
    client.setBrightnessState(track, level);
}

void DisplayOutputs::observePresentation() {
#ifdef Q_OS_WIN
    if (!client.running() || client.applying() || force) return;
    sync();
    for (int i = 0; i < bound.size(); ++i) {
        if (!current(i)) continue;
        auto* window = client.streamWindow(i);
        if (!window || !window->handle()) continue;
        const auto hwnd = reinterpret_cast<HWND>(window->winId());
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        RECT rect{};
        if (!GetWindowRect(hwnd, &rect) ||
            !GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONULL), &info)) continue;
        const POINT middle{rect.left + (rect.right - rect.left) / 2, rect.top + (rect.bottom - rect.top) / 2};
        const auto device = QString::fromWCharArray(info.szDevice);
        const auto status = QString("device=%1 visible=%2 exposed=%3 fullscreen=%4 centerVisible=%5 assigned=%6")
            .arg(device)
            .arg(IsWindowVisible(hwnd) && !IsIconic(hwnd)).arg(window->isExposed())
            .arg(bool(EqualRect(&rect, &info.rcMonitor))).arg(GetAncestor(WindowFromPoint(middle), GA_ROOT) == hwnd)
            .arg(device.compare(bound.at(i).device, Qt::CaseInsensitive) == 0);
        const auto& role = bound.at(i).role;
        if (presentation.value(role) == status) continue;
        presentation[role] = status;
        trace("Presentation " + role + " " + status);
    }
#endif
}

void DisplayOutputs::release() {
    presentation.clear();
    bound.clear();
    brightness.setScreens({});
    panel.clearBrightness();
}

void DisplayOutputs::refresh() {
    force = true;
    sync();
}

void DisplayOutputs::sync() {
    if (!client.running() || client.applying()) return;
    QList<Output> next;
    QStringList names;
    for (int i = 0; i < client.screenCount(); ++i) {
        auto* screen = client.outputScreen(i);
        QString device;
        quintptr handle = 0;
#ifdef Q_OS_WIN
        const auto native = display::resolve(screen, true);
        device = native.device;
        handle = reinterpret_cast<quintptr>(native.handle);
#endif
        const auto size = screen ? screen->size() * screen->devicePixelRatio() : QSize();
        const auto hz = display::desktopRefresh(screen,device);
        next.append(Output{client.screenRole(i), device, screen, size, hz, handle});
        names << device;
    }
    if (!force && next == bound) return;
    for (const auto& old : std::as_const(bound)) {
        if (!next.contains(old)) {
            panel.setBrightness(old.role, -1);
            trace(QString("Display unbound %1 %2").arg(old.role, old.device));
        }
    }
    for (const auto& output : std::as_const(next)) {
        if (!force && bound.contains(output)) continue;
        trace(QString("Display %1 %2 desktop=%3x%4 refresh=%5 Hz")
                  .arg(output.role, output.device.isEmpty() ? QStringLiteral("unavailable") : output.device)
                  .arg(output.size.width()).arg(output.size.height()).arg(output.hz, 0, 'f', 3));
    }
    bound = std::move(next);
    force = false;
    brightness.setScreens(names);
    panel.refreshDisplaysIfChanged();
}
}
