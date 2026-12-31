// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "release.hpp"
#include <QMenu>
#include <QNetworkAccessManager>
#include <functional>
#include <memory>

namespace wd::updates {
class Package;
enum class Mode { Mac, Tray, Editor, Manual };

class Menu final : public QMenu {
public:
    explicit Menu(Mode mode, std::function<bool()> busy);
private:
    using Success = std::function<void(QByteArray)>;
    void fetch(const QUrl&, qint64 limit, Success done,
               std::shared_ptr<Package> package = {}, bool redirected = false);
    void check(bool manual);
    void schedule();
    void failed(const QString& message);
    void finish(const QString& message);
    void offer();
    void download();
    void install();
    const Asset& package() const;
    QString destination() const;
    bool matchesFile() const;

    Mode mode;
    std::function<bool()> busy;
    QNetworkAccessManager network;
    Release candidate;
    QByteArray sums;
    QAction *status, *refresh, *primary, *daily, *automatic;
    bool interactive = false;
    bool ready = false;
    bool verified = false;
};
}
