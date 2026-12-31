// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "presence.hpp"
#include <QMessageBox>
#include <QTimer>
#include <QUdpSocket>

namespace wd {
class Client;
namespace ui { class Panel; }

class MacDiscovery final : public QObject {
    Q_OBJECT
public:
    MacDiscovery(Client&, ui::Panel&, bool agent);
    void configure();
    void setPaused(bool paused);
    bool nearby() const { return presence.nearby; }

signals:
    void accepted();

private:
    void scan();
    void receive();

    Client& client;
    ui::Panel& panel;
    const bool agent;
    bool paused = false;
    QTimer discovery;
    QUdpSocket beacon;
    Presence presence;
    QMessageBox offer;
};
}
