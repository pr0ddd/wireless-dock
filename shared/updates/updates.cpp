// SPDX-License-Identifier: GPL-3.0-only
#include "updates.hpp"
#include "package.hpp"
#include <QApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QMessageBox>
#include <QNetworkReply>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <memory>

namespace wd::updates {
namespace {
QByteArray key() {
#ifdef WD_UPDATE_KEY
    return QByteArray::fromHex(WD_UPDATE_KEY);
#else
    return {};
#endif
}
const auto checkOption = "updates/checkDaily";
const auto downloadOption = "updates/download";
const auto checkedAt = "updates/checkedAt";
}

Menu::Menu(Mode kind, std::function<bool()> inUse)
    : QMenu("Updates"), mode(kind), busy(std::move(inUse)) {
    const bool managed = mode != Mode::Manual && !key().isEmpty();
    status = addAction("Installed: " + qApp->applicationVersion());
    status->setEnabled(false);
    refresh = addAction("Check for Updates…", this, [this] { check(true); });
    primary = addAction(QString(), this, [this] {
        interactive = true;
        if (ready) install();
        else if (verified) download();
    });
    primary->setVisible(false);
    addAction("View Releases on GitHub", this, [] { QDesktopServices::openUrl(releases()); });
    addSeparator();
    daily = addAction("Check daily on GitHub");
    daily->setCheckable(true);
    daily->setChecked(QSettings().value(checkOption, mode != Mode::Manual).toBool());
    automatic = addAction("Download updates automatically");
    automatic->setCheckable(true);
    automatic->setVisible(managed);
    automatic->setEnabled(daily->isChecked());
    automatic->setChecked(daily->isChecked() && QSettings().value(downloadOption, false).toBool());
    connect(daily, &QAction::toggled, this, [this](bool on) {
        QSettings().setValue(checkOption, on);
        automatic->setEnabled(on);
        if (!on) automatic->setChecked(false);
        else schedule();
    });
    connect(automatic, &QAction::toggled, this, [this](bool on) {
        QSettings().setValue(downloadOption, on);
        if (on && verified && !ready && refresh->isEnabled() && !busy()) download();
    });
    auto* timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &Menu::schedule);
    timer->start(15 * 60 * 1000);
    QTimer::singleShot(60000, this, &Menu::schedule);
}

void Menu::schedule() {
    if (!daily->isChecked() || !refresh->isEnabled()) return;
    if (verified && automatic->isChecked() && !ready && !busy()) {
        interactive = false;
        download();
        return;
    }
    const auto now = QDateTime::currentSecsSinceEpoch();
    const auto last = QSettings().value(checkedAt, 0).toLongLong();
    if (last > now || now - last >= 86400) check(false);
}

void Menu::fetch(const QUrl& url, qint64 limit, Success done,
                 std::shared_ptr<Package> output, bool redirected) {
    QNetworkRequest req(url);
    req.setRawHeader("User-Agent", "WirelessDock-Update");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    req.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    req.setTransferTimeout(30000);
    auto* reply = network.get(req);
    reply->setReadBufferSize(512 * 1024);
    QTimer::singleShot(300000, reply, [reply] { if (reply->isRunning()) reply->abort(); });
    auto body = std::make_shared<QByteArray>();
    auto read = [reply, limit, body, output] {
        if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200) {
            reply->readAll();
            return true;
        }
        if (output) return output->write(reply->readAll());
        if (reply->bytesAvailable() > limit - body->size()) return false;
        body->append(reply->readAll());
        return body->size() <= limit;
    };
    connect(reply, &QNetworkReply::readyRead, this, [reply, read] {
        if (!read()) reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, read, body, limit, done, output, redirected] {
        reply->deleteLater();
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto location = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
        if (!redirected && code >= 300 && code < 400 && permittedRedirect(location) &&
            reply->error() == QNetworkReply::NoError) {
            fetch(location, limit, done, output, true);
            return;
        }
        if (code != 200 || reply->error() != QNetworkReply::NoError || !read()) {
            failed("Update request failed. Try again later.");
            return;
        }
        done(std::move(*body));
    });
}

void Menu::check(bool manual) {
    interactive = manual;
    candidate = {};
    sums.clear();
    ready = verified = false;
    primary->setVisible(false);
    refresh->setEnabled(false);
    setTitle("Updates");
    status->setText("Checking GitHub…");
    QSettings().setValue(checkedAt, QDateTime::currentSecsSinceEpoch());
    fetch(latest(), 512 * 1024, [this](const QByteArray& response) {
        candidate = parseRelease(response, qApp->applicationVersion());
        if (candidate.status == Status::Invalid) return failed("The release is incomplete or invalid.");
        if (candidate.status == Status::Current) return finish("Up to date · " + qApp->applicationVersion());
        setTitle("Update available · " + candidate.version);
        if (mode == Mode::Manual || key().isEmpty() || !candidate.signature.size)
            return finish("Update both devices from GitHub Releases.");
        fetch(candidate.url(candidate.sums), 32768, [this](QByteArray data) {
            sums = std::move(data);
            fetch(candidate.url(candidate.signature), 128, [this](const QByteArray& signature) {
                if (!verifyPair(candidate, sums, signature, key()))
                    return failed("Release signature verification failed.");
                verified = true;
                ready = matchesFile();
                if (!ready && automatic->isChecked() && !busy()) download();
                else offer();
            });
        });
    });
}

void Menu::finish(const QString& message) {
    refresh->setEnabled(true);
    status->setText(message);
    if (interactive) QMessageBox::information(nullptr, "Wireless Dock", message);
    interactive = false;
}

void Menu::failed(const QString& message) {
    primary->setVisible(false);
    verified = ready = false;
    setTitle("Updates");
    finish(message);
}

const Asset& Menu::package() const {
    return mode == Mode::Mac ? candidate.mac : candidate.windows;
}
QString Menu::destination() const {
    const auto root = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    return root.isEmpty() ? QString() : QDir(root).filePath("Updates/" + package().name);
}
bool Menu::matchesFile() const {
    const QFileInfo info(destination());
    if (!info.isFile() || info.isSymLink() || info.size() != package().size) return false;
    QFile file(info.filePath());
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return file.open(QIODevice::ReadOnly) && hash.addData(&file) && hash.result() == package().digest;
}

void Menu::offer() {
    const QString label = ready ? "Install and Restart…" : "Download Update";
    primary->setText(label);
    primary->setVisible(true);
    finish("Version " + candidate.version + (ready ? " is ready to install." : " is available."));
}

void Menu::download() {
    if (!verified || candidate.status != Status::Available || ready) return;
    auto output = std::make_shared<Package>(destination(), package());
    if (!output->open()) return failed("Could not save the update.");
    refresh->setEnabled(false);
    primary->setVisible(false);
    status->setText("Downloading " + candidate.version + "…");
    fetch(candidate.url(package()), package().size, [this, output](const QByteArray&) {
        if (!output->commit()) return failed("The package could not be verified and saved.");
        ready = true;
        offer();
    }, output);
}

void Menu::install() {
    interactive = false;
    if (!verified || !ready || mode == Mode::Manual) return;
    if (busy()) {
        QMessageBox::information(nullptr, "Wireless Dock",
            "Finish any settings changes and disconnect the displays before installing.");
        return;
    }
    const auto answer = QMessageBox::question(nullptr, "Wireless Dock",
        "Install " + candidate.version + " and restart this app? Update the other computer to the same build.",
        QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
    if (answer != QMessageBox::Yes || busy()) return;
    interactive = true;
    if (!matchesFile()) return failed("The saved package changed. Check for updates again.");
    bool launched = false;
#ifdef Q_OS_MACOS
    const auto app = QDir::cleanPath(qApp->applicationDirPath() + "/../..");
    const auto helper = app + "/Contents/Resources/update-macos.sh";
    if (QFileInfo(helper).isFile() && QFileInfo(QFileInfo(app).absolutePath()).isWritable()) {
        launched = QProcess::startDetached("/bin/bash",
            {helper, "--restart-after", QString::number(qApp->applicationPid()), destination(), app});
    }
#elif defined(Q_OS_WIN)
    const auto modeFlag = mode == Mode::Tray ? "/WDUPDATE=tray" : "/WDUPDATE=editor";
    launched = QProcess::startDetached(destination(),
        {"/SP-", "/SILENT", "/NORESTART", "/NOCLOSEAPPLICATIONS", modeFlag,
         "/DIR=" + QDir::toNativeSeparators(qApp->applicationDirPath())});
#endif
    if (!launched) return failed("Could not start setup. Open the release on GitHub.");
    qApp->quit();
}
}
