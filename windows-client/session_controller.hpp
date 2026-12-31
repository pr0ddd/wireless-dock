// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "desktop_session.hpp"
#include "mac_discovery.hpp"
#include "output_recovery.hpp"
#include "panel_bridge.hpp"

namespace wd {
class SessionController final : public QObject {
public:
    using Trace = std::function<void(const QString&)>;
    SessionController(Client&, ui::Panel&, DesktopSession&, bool agent, Trace);
    void start(bool connectOnLaunch);
    void stop();
    void setAvailable(bool ready);
    std::function<void()> checkDesktop;
    std::function<void()> wakeDisplays;

private:
    void connectNow(bool manual, qint64 retryUntil = 0);
    void online();
    void offline(QString error, bool again);
    void report(const QString&);
    void retryOutputs();
    void updateOutputs(QVariantMap options);
    void applied(const QString& error);
    void reconcile();
    void queueReconcile();
    void waitForDisplays();
    void updateDiscovery();

    Client& client;
    ui::Panel& panel;
    DesktopSession& session;
    const bool agent;
    Trace trace;
    DesktopPanel desktop;
    MacDiscovery discovery;
    QTimer retry;
    OutputRecovery recovery;
    QVariantMap activeProfile, staged;
    bool pending = false;
    bool remapping = false;
    qint64 deadline = 0;
};
}
