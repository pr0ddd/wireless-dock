// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <wd/monitor_brightness.hpp>
#include <QPointer>
#include <QHash>
#include <QScreen>
#include <functional>

namespace wd {
class Client;
namespace ui { class Panel; }

class DisplayOutputs final : public QObject {
public:
    using Trace = std::function<void(const QString&)>;
    DisplayOutputs(Client&, ui::Panel&, Trace);
    void refresh();

private:
    struct Output {
        QString role;
        QString device;
        QPointer<QScreen> screen;
        QSize size;
        double hz;
        quintptr monitor = 0;
        bool operator==(const Output& b) const {
            return role == b.role && device == b.device && screen == b.screen &&
                   size == b.size && hz == b.hz && monitor == b.monitor;
        }
    };
    void release();
    void sync();
    void observePresentation();
    void publish(int track, int level);
    bool current(int track) const;

    Client& client;
    ui::Panel& panel;
    Trace trace;
    MonitorBrightness brightness;
    QList<Output> bound;
    QHash<QString, QString> presentation;
    bool force = false;
};
}
