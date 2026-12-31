// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <wd_ui.hpp>
#include <QJsonObject>
#include <QDeadlineTimer>
#include <QTimer>
#include <functional>
#include <chrono>

namespace wd {
using PanelSend=std::function<bool(const QJsonObject&)>;

// The signed-in Windows session owns the inventory and the applied profile.
// Both bridges run on their own application's GUI thread.
class DesktopPanel final : public QObject {
    Q_OBJECT
public:
    DesktopPanel(ui::Panel& panel,PanelSend send);
    // Only the explicit --tray --connect invocation requests a start.
    void startOnFirstLink(QDeadlineTimer deadline){ startBy=deadline; }
    void available(bool connected);
    void receive(const QJsonObject& message);
    void setDesktopLocked(bool locked);
    void refresh();
signals:
    void startRequested();
    void retryRequested();
    void stopRequested();
private:
    void publish();
    QJsonObject snapshot();
    ui::Panel& panel;
    PanelSend send;
    QJsonObject previous;
    QString revision;
    QString saving;
    QDeadlineTimer startBy;
    bool pending=false;
    bool online=false;
};

class MacPanel final : public QObject {
    Q_OBJECT
public:
    MacPanel(ui::Panel& panel,PanelSend send,
             std::chrono::milliseconds waitLimit=std::chrono::minutes(5));
    void setTrustedPeers(const QStringList& peers);
    void available(bool connected);
    void receive(const QJsonObject& message);
    bool requestPending() const { return !requestId.isEmpty(); }
    void requestSession(bool connect);
    void reload();
signals:
    void snapshotLoaded();
    void accepted();
private:
    void stopWaiting(const QString& status);
    void request(QString op,QJsonObject message={});
    ui::Panel& panel;
    PanelSend send;
    QTimer timeout;
    QTimer waitForPC;
    QString singlePeer;
    qint64 waitUntil = 0;
    QString revision,requestId,pendingOp;
    QJsonObject previous;
    bool online=false;
};
}
