// SPDX-License-Identifier: GPL-3.0-only
#include "../windows-client/session_controller.hpp"
#include "client.hpp"
#include <QApplication>
#include <QTemporaryDir>
#include <cstdio>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("QT_QUICK_BACKEND", "software");
    QApplication app(argc, argv);
    QTemporaryDir preferences;
    CHECK(preferences.isValid());
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, preferences.path());
    CHECK(QSslSocket::setActiveBackend("openssl"));
    wd::ui::Panel panel(nullptr, false, true);
    {
        wd::OutputRecovery recovery;
        auto desk = [](bool left, bool tv) {
            QVariantList monitors;
            for (const auto& role : {"left", "center", "right", "display4"})
                monitors.append(QVariantMap{{"role", role}, {"enabled", true},
                    {"present", QString(role)=="left" ? left : QString(role)=="display4" ? tv : true}});
            return QVariantMap{{"monitors", monitors}};
        };
        recovery.removed("left");
        CHECK(!recovery.returned(desk(false, true)));
        CHECK(!recovery.returned(desk(false, true)));
        recovery.removed("display4");
        CHECK(!recovery.returned(desk(false, false)));
        CHECK(!recovery.returned(desk(true, false)));
        CHECK(recovery.returned(desk(true, true)));
        CHECK(!recovery.returned(desk(true, true)));
        recovery.removed("center");
        recovery.clear();
        CHECK(!recovery.returned(desk(true, true)));
    }
    wd::Client client(true);
    QList<bool> requests;
    wd::DesktopSession desktop([&](bool on){ requests << on; });
    wd::SessionController controller(client, panel, desktop, true, [](const QString&){});
    controller.start(false);
    CHECK(!client.active() && !panel.connected() && !panel.busy());

    controller.setAvailable(false);
    panel.connectRequested();
    CHECK(panel.desktopLocked() && desktop.pending() && panel.busy() && !client.active());
    panel.disconnectRequested();
    controller.setAvailable(true);
    app.processEvents();
    CHECK(!desktop.pending() && !panel.busy() && !client.active());

    controller.setAvailable(false);
    CHECK(!desktop.requestStart(false,1));
    panel.setBusy(true);
    controller.setAvailable(true);
    CHECK(!desktop.pending() && !panel.busy() && panel.status()=="Reconnect interval expired");

    client.online();
    client.presentationChanged(true);
    controller.setAvailable(false);
    controller.setAvailable(true);
    client.presentationChanged(false);
    CHECK(requests == QList<bool>({true, false, true, false}));
    CHECK(panel.connected() && !panel.busy());
    client.offline("Test disconnect", false);
    CHECK(!panel.connected() && panel.status() == "Test disconnect");

    controller.checkDesktop = [&]{ controller.setAvailable(false); };
    panel.connectRequested();
    CHECK(desktop.pending() && panel.busy());
    client.shortcut(wd::input::Action::ToggleConnection);
    CHECK(!desktop.pending() && !panel.busy());
    controller.stop();
    app.processEvents();
    CHECK(!client.active() && !panel.connected() && !panel.busy());
}
