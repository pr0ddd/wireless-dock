// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <wd_ui.hpp>
#include <QJsonObject>
#include <QTimer>
#include <functional>

namespace wd {
using PanelSend=std::function<bool(const QJsonObject&)>;

// The signed-in Windows session owns the inventory and the applied profile.
// Both bridges run on their own application's GUI thread.
class DesktopPanel final : public QObject {
    Q_OBJECT
public:
    DesktopPanel(ui::Panel& panel,PanelSend send);
    void available(bool connected);
    void receive(const QJsonObject& message);
    void refresh();
signals:
    void startRequested();
    void stopRequested();
private:
    void publish();
    QJsonObject snapshot();
    ui::Panel& panel;
    PanelSend send;
    QJsonObject previous;
    QString revision;
    QTimer pending;
    bool online=false;
};

class MacPanel final : public QObject {
    Q_OBJECT
public:
    MacPanel(ui::Panel& panel,PanelSend send);
    void available(bool connected);
    void receive(const QJsonObject& message);
    void requestSession(bool connect);
    void reload();
signals:
    void snapshotLoaded();
    void accepted();
private:
    void request(QString op,QJsonObject message={});
    ui::Panel& panel;
    PanelSend send;
    QTimer timeout;
    QString revision,requestId,pendingOp;
    QJsonObject previous;
    bool online=false;
};
}
