// SPDX-License-Identifier: GPL-3.0-only
#include "client.hpp"
#include "session_controller.hpp"
#ifdef WD_BENCHMARK
#include "../tests/client_benchmark.hpp"
#endif
#include <wd_ui.hpp>
#include <QApplication>
#include <QFile>
#include <QMessageBox>
#include <QStandardPaths>
#include <QLockFile>
#include <QDir>
#include <QProcess>
#ifdef Q_OS_WIN
#include "display_outputs.hpp"
#if !defined(WD_BENCHMARK) && !defined(WD_DEVELOPMENT_CLIENT)
#include "updates/updates.hpp"
#include <QFileInfo>
#include <QSettings>
#include <windows.h>
#endif
#include "windows_desktop.hpp"
#include "workspace_receiver.hpp"
#endif
using namespace wd;

int main(int argc,char** argv){
    auto app=std::make_unique<QApplication>(argc,argv);
    QApplication::setQuitOnLastWindowClosed(false);
#ifdef WD_VERSION
    QCoreApplication::setApplicationVersion(WD_VERSION);
#endif
    QCoreApplication::setOrganizationName("WirelessDock");
    QCoreApplication::setApplicationName("WirelessDockClient");
    QStringList restart;
    try{
        if(!QSslSocket::setActiveBackend("openssl")) throw std::runtime_error("Qt TLS OpenSSL plugin unavailable");
        auto root=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        QDir().mkpath(root);
        QLockFile lock(root+"/client.lock");
        if(!lock.tryLock(0)) return 0;
#ifdef WD_DEVELOPMENT_CLIENT
        // Both variants own the same displays and must share the instance lock.
        app->setApplicationName("WirelessDockClientDev");
        root=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        if(root.isEmpty() || !QDir().mkpath(root)) throw std::runtime_error("Cannot create development profile");
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, root + "/preferences");
#endif
        const bool agent=app->arguments().contains("--tray");
        // Explicit per-user provisioning for an already PIN-paired installation.
        if(app->arguments().contains("--allow-paired-mac")){
            QSettings store;
            const auto peer=store.value("trusted").toByteArray();
            if(peer.isEmpty()) return 3;
            store.setValue("workspacePeer",peer);
            if(app->arguments().contains("--allow-sharing")) store.setValue("sharingPeer",peer);
            store.sync();
            if(store.status()!=QSettings::NoError) return 4;
        }
        ui::Panel panel(nullptr,false,agent);
#if defined(Q_OS_WIN) && !defined(WD_BENCHMARK) && !defined(WD_DEVELOPMENT_CLIENT)
        const auto mutex = CreateMutexW(nullptr, FALSE, L"Local\\WirelessDockClient.Running");
        const QSettings installation(
            "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\{678750C7-B2AB-4DBB-B176-AC3BB64C5858}_is1",
            QSettings::Registry64Format);
        const auto location = QDir::fromNativeSeparators(installation.value("InstallLocation").toString());
        const bool installed = mutex && !location.isEmpty() && QDir(location) == QDir(app->applicationDirPath())
            && QFileInfo::exists(app->applicationDirPath() + "/unins000.exe");
        const auto mode = agent ? updates::Mode::Tray : updates::Mode::Editor;
        updates::Menu updatesMenu(installed ? mode : updates::Mode::Manual,
            [&]{return panel.connected() || panel.busy() || panel.desktopLocked() || (!agent && panel.dirty());});
        panel.addUpdatesMenu(&updatesMenu);
#endif
#ifdef WD_BENCHMARK
        benchmark::prepareProfile(panel, app->arguments());
#endif
        auto trace=[root](const QString& message){
            QFile f(root+"/client.log");
            if(f.open(QIODevice::WriteOnly | (f.size()>524288 ? QIODevice::Truncate : QIODevice::Append)))
                f.write(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toUtf8()+" "+message.toUtf8()+"\n");
        };
#ifdef Q_OS_WIN
        WindowsDesktop windowsDesktop;
        DesktopSession session([&](bool on){windowsDesktop.requestPower(on);});
        QObject::connect(&windowsDesktop,&WindowsDesktop::diagnostic,&panel,trace);
#else
        DesktopSession session;
#endif
        Client client;
#ifdef Q_OS_WIN
        desk::Receiver receiver(client,panel,windowsDesktop);
        receiver.diagnostics=trace;
        DisplayOutputs outputs(client,panel,trace);
#endif
        SessionController controller(client, panel, session, agent, trace);
#ifdef Q_OS_WIN
        controller.checkDesktop = [&]{ windowsDesktop.readyForInput(); };
        controller.wakeDisplays = [&]{ windowsDesktop.wakeDisplays(); };
        QObject::connect(&windowsDesktop, &WindowsDesktop::availabilityChanged, &controller, [&](bool ready) {
            if (!ready) receiver.setDesktopAvailable(false);
            controller.setAvailable(ready);
            if (ready) {
                if (client.running()) outputs.refresh();
                receiver.setDesktopAvailable(true);
            }
        });
        windowsDesktop.start();
#endif
        bool reportSurfaces=true;
        QObject::connect(&client,&Client::online,&controller,[&]{reportSurfaces=true;});
        QObject::connect(&client,&Client::applied,&controller,[&](const QString& error){
            if(error.isEmpty()) reportSurfaces=true;
        });
        QObject::connect(&client,&Client::stats,&controller,[&](QString){
            if(!reportSurfaces || !client.running()) return;
            auto summary=client.summary();
            if(summary.contains("decoded=0 ")) return;
            trace(summary);
            reportSurfaces=false;
        });
        if(app->arguments().contains("--diagnose")){
            // Local, opt-in performance counters only. Keep at most two
            // segments and never write frame data or the paired profile.
            const auto path=root+"/performance.jsonl";
            QObject::connect(&client,&Client::measured,&panel,[path](QJsonObject row) {
                row["time"]=QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
                const auto data=json(row)+'\n';
                QFile log(path);
                constexpr qint64 limit=4*1024*1024;
                if(data.size()>limit) return;
                if(log.size()+data.size()>limit){
                    const QString archive=path+".previous";
                    if(QFile::exists(archive) && !QFile::remove(archive)) return;
                    if(!QFile::rename(path,archive)) return;
                }
                if(log.open(QIODevice::WriteOnly | QIODevice::Append)) log.write(data);
            });
        }
#ifdef WD_BENCHMARK
        benchmark::Session benchmarkSession(client, panel, root, app->arguments());
        if(app->arguments().contains("--check-ui")){
            panel.show();
            QTimer::singleShot(1500,app.get(),[&]{
                app->exit(panel.validation().isEmpty() && !panel.displays().isEmpty()?0:9);
            });
            return app->exec();
        }
#endif
        QObject::connect(&panel, &ui::Panel::restartRequested, app.get(), [&] {
            restart = QStringList{"--tray"};
            if (panel.connected() || panel.busy()) restart << "--connect";
            app->quit();
        });
        controller.start(app->arguments().contains("--connect"));
        int rc=app->exec();
        client.closePanel();
        controller.stop();
        if (restart.isEmpty()) return rc;
    } catch(const std::exception& e){
        QMessageBox::critical(nullptr,"Wireless Dock",e.what());
        return 2;
    }
    // The session, tray and single-instance lock have been released.
    if (QProcess::startDetached(app->applicationFilePath(), restart, app->applicationDirPath())) return 0;
    QMessageBox::warning(nullptr, "Wireless Dock", "Restart failed. Open Wireless Dock again.");
    return 3;
}
