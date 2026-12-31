// SPDX-License-Identifier: GPL-3.0-only
#include "session_controller.hpp"
#include "client.hpp"
#include "live_profile.hpp"

namespace wd {
SessionController::SessionController(Client& c, ui::Panel& p, DesktopSession& s, bool background, Trace log)
    : client(c), panel(p), session(s), agent(background), trace(std::move(log)),
      desktop(p, [this](const QJsonObject& m){ return client.sendPanel(m); }),
      discovery(c, p, background), activeProfile(p.settings()) {
    retry.setSingleShot(true);
    connect(&retry, &QTimer::timeout, this, [this]{
        connectNow(false, remapping ? 0 : deadline);
    });
    connect(&client, &Client::panelAvailable, &desktop, &DesktopPanel::available);
    connect(&client, &Client::panelMessage, &desktop, &DesktopPanel::receive);
    connect(&client, &Client::panelAvailable, this, [this](bool on) {
        panel.setTrayPeer(client.running() ? client.currentAddress() : client.panelAddress());
        trace(on ? "Mac settings connected" : "Mac settings offline");
    });
    connect(&desktop, &DesktopPanel::startRequested, this, [this]{ connectNow(false); });
    connect(&desktop, &DesktopPanel::stopRequested, this, &SessionController::stop);
    connect(&desktop, &DesktopPanel::retryRequested, this, &SessionController::retryOutputs);
    connect(&discovery, &MacDiscovery::accepted, this, [this]{ connectNow(false); });
    connect(&panel, &ui::Panel::connectRequested, this, [this]{ connectNow(true); });
    connect(&panel, &ui::Panel::disconnectRequested, this, &SessionController::stop);
    connect(&panel, &ui::Panel::retryRequested, this, &SessionController::retryOutputs);
    connect(&panel, &ui::Panel::forgetRequested, this, [this]{ stop(); client.forget(); });
    connect(&panel, &ui::Panel::settingsChanged, this, &SessionController::queueReconcile);
    connect(&client, &Client::online, this, &SessionController::online);
    connect(&client, &Client::offline, this, &SessionController::offline);
    connect(&client, &Client::applied, this, &SessionController::applied);
    connect(&client, &Client::online, this, &SessionController::reconcile, Qt::QueuedConnection);
    connect(&client, &Client::offline, this, &SessionController::reconcile, Qt::QueuedConnection);
    connect(&client, &Client::applied, this, &SessionController::reconcile, Qt::QueuedConnection);
    connect(&client, &Client::selectedOutputRemoved, this, [this] {
        if (!client.supportsUpdates()) {
            remapping = true;
            return;
        }
        for (int i = 0; i < client.screenCount(); ++i)
            if (!client.outputScreen(i)) recovery.removed(client.screenRole(i));
        queueReconcile();
    });
    connect(&client, &Client::presentationChanged, this, [this](bool on){ session.setPresenting(on); });
    connect(&client, &Client::status, this, &SessionController::report);
    connect(&client, &Client::issuesChanged, &panel, &ui::Panel::setIssues);
    connect(&client, &Client::stats, &panel, &ui::Panel::setStats);
    connect(&client, &Client::pin, &panel, &ui::Panel::setPin);
    connect(&client, &Client::laptopSize, this, [this](int width, int height) {
        panel.setMacSize(width, height);
        activeProfile["macbook"] = panel.settings()["macbook"];
        if (!staged.isEmpty()) staged["macbook"] = activeProfile["macbook"];
        desktop.refresh();
    });
    connect(&client, &Client::shortcut, this, [this](input::Action action) {
        using A = input::Action;
        if (action == A::ToggleControl && session.available()) client.toggle();
        if (action == A::ToggleConnection) {
            if (client.active() || session.pending() || retry.isActive()) stop();
            else connectNow(true);
        }
        if (agent && (action == A::Settings || action == A::ToggleStats))
            client.sendPanel({{"op","show"}, {"statistics",action == A::ToggleStats}});
        else if (action == A::Settings) panel.show();
        else if (action == A::ToggleStats) panel.showStats();
    });
}

void SessionController::start(bool connectOnLaunch) {
    client.configure(activeProfile);
    const bool requested = connectOnLaunch && client.trusted();
    if (agent && requested)
        desktop.startOnFirstLink(QDeadlineTimer(startupTimeoutMs(int(activeProfile["monitors"].toList().size()))));
    if (!agent && requested) connectNow(false);
    else if (!agent) panel.show();
    updateDiscovery();
}

void SessionController::updateDiscovery() {
    discovery.setPaused(!session.available() || session.pending() || retry.isActive());
    discovery.configure();
}

void SessionController::setAvailable(bool ready) {
    const auto start = session.setAvailable(ready);
    desktop.setDesktopLocked(!ready);
    trace(ready ? "Windows desktop ready" : "Windows desktop unavailable");
    discovery.setPaused(!ready || retry.isActive());
    if (!ready) return;
    panel.refreshDisplaysIfChanged();
    reconcile();
    if (start) {
        if (!start->manual && !start->retryUntil && !panel.validation().isEmpty()) waitForDisplays();
        connectNow(start->manual, start->retryUntil);
    }
}

void SessionController::waitForDisplays() {
    remapping = true;
    deadline = nowUs() + 1000000LL * qBound(0, panel.settings()["grace"].toInt(), 120);
    panel.setStatus("Waiting for displays…");
}

void SessionController::connectNow(bool manual, qint64 retryUntil) {
    retry.stop();
    if (client.active()) return;
    if (DesktopSession::Start{manual,retryUntil}.expired(nowUs())) {
        stop();
        return report("Reconnect interval expired");
    }
    if (!manual && !client.trusted()) return;
    if (checkDesktop) checkDesktop();
    discovery.setPaused(true);
    if (!session.requestStart(manual,retryUntil)) {
        panel.setBusy(true);
        panel.setStatus("Waiting for Windows to unlock…");
        return;
    }
    const auto error = panel.validation();
    if (remapping && !manual && nowUs() < deadline && !error.isEmpty()) {
        retry.start(500);
        return;
    }
    remapping = false;
    discovery.setPaused(false);
    if (!error.isEmpty()) {
        panel.setBusy(false);
        panel.show();
        return panel.setStatus(error);
    }
    panel.setBusy(true);
    activeProfile = panel.settings();
    recovery.clear();
    staged.clear();
    pending = false;
    if (wakeDisplays) wakeDisplays();
    client.configure(activeProfile);
    client.start(activeProfile, manual);
}

void SessionController::stop() {
    retry.stop();
    pending = remapping = false;
    recovery.clear();
    staged.clear();
    deadline = 0;
    session.stop();
    client.stop();
    panel.setTrayPeer(client.panelAddress());
    discovery.setPaused(!session.available());
    panel.setConnected(false);
    panel.setBusy(false);
    panel.setStatus("Offline");
}

void SessionController::report(const QString& message) {
    trace(message);
    panel.setStatus(message);
}

void SessionController::online() {
    panel.setTrayPeer(client.currentAddress());
    deadline = 0;
    panel.setBusy(false);
    panel.setConnected(true);
}

void SessionController::offline(QString error, bool again) {
    panel.setTrayPeer(client.panelAddress());
    recovery.clear();
    session.setPresenting(false);
    panel.setBusy(false);
    panel.setConnected(false);
    report(error);
    if (!deadline && discovery.nearby())
        deadline = nowUs() + 1000000LL * panel.settings()["grace"].toInt();
    if (again && (remapping || nowUs() < deadline)) {
        if (remapping) panel.setBusy(true);
        retry.start(remapping ? 650 : 1250);
        discovery.setPaused(true);
        return;
    }
    remapping = false;
    deadline = 0;
    discovery.setPaused(!session.available());
    if (!agent && session.available()) {
        panel.show();
        if (error.startsWith("Allow Screen Recording"))
            QMessageBox::information(nullptr,"Wireless Dock","Pairing saved. Allow Screen Recording for Wireless Dock Host on the Mac. Restart the host if requested and click Connect again.");
    }
}

void SessionController::retryOutputs() {
    if (!session.available() || !client.supportsUpdates() || client.applying()) return;
    const auto error = panel.validation();
    if (!error.isEmpty()) return report(error);
    updateOutputs(panel.settings());
}

void SessionController::updateOutputs(QVariantMap options) {
    staged = std::move(options);
    panel.setBusy(true);
    report("Updating displays…");
    client.updateSession(staged);
}

void SessionController::applied(const QString& error) {
    panel.setBusy(false);
    if (!error.isEmpty()) {
        staged.clear();
        panel.setIssues({{"session",error}});
        return report("Could not apply changes · " + error);
    }
    activeProfile = std::move(staged);
    report("Connected");
    trace("Updated active session without reconnecting");
}

void SessionController::queueReconcile() {
    if (pending) return;
    pending = true;
    QMetaObject::invokeMethod(this, &SessionController::reconcile, Qt::QueuedConnection);
}

void SessionController::reconcile() {
    if (!pending || (client.active() && (!client.running() || client.applying()))) return;
    if (!session.available() && client.running()) return;
    pending = false;
    const auto options = panel.settings();
    const bool samePeer = live::samePeer(activeProfile, options);
    const bool restored = client.running() && client.supportsUpdates() && recovery.returned(options);
    const bool changed = client.running() && (restored || !samePeer ||
                                             live::topology(options) != live::topology(activeProfile));
    updateDiscovery();
    if (changed && samePeer && client.supportsUpdates()) {
        const auto error = panel.validation();
        if (!error.isEmpty()) return report(error);
        return updateOutputs(options);
    }
    if (changed) {
        waitForDisplays();
        client.stop(false);
        panel.setConnected(false);
    }
    client.configure(options);
    activeProfile = options;
    if (changed) {
        panel.setBusy(true);
        report("Applying display profile…");
        retry.start(350);
        discovery.setPaused(true);
    }
}
}
