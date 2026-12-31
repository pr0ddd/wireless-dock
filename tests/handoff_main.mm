// SPDX-License-Identifier: GPL-3.0-only
#include <QDir>
#include <QGuiApplication>
#include <QLockFile>
#include <QStandardPaths>
#include <QTimer>

int checkHandoff(QGuiApplication&);

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    if (app.arguments().value(1) != "--check-handoff") return 2;
    const auto root = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/WirelessDock";
    QLockFile lock(root + "/host.lock");
    lock.setStaleLockTime(0);
    if (!QDir().mkpath(root) || !lock.tryLock()) {
        qCritical("Quit Wireless Dock Host before running the handoff probe.");
        return 3;
    }
    app.setQuitOnLastWindowClosed(false);
    QTimer::singleShot(250, &app, [&app]{ app.exit(checkHandoff(app)); });
    return app.exec();
}
