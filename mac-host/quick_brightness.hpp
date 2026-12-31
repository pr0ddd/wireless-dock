// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QObject>
#include <QUrl>
#include <memory>

class QMenu;
class QAction;
namespace wd {
namespace ui { class Panel; }

enum class TrayCommand { Offline, Pending, Review, Connect, Cancel, Disconnect, Undock };
TrayCommand updateConnectionAction(QAction& action, const ui::Panel& panel, bool hostActive, bool pending);

inline bool brightnessLink(const QUrl& url, const QString& bundleId) {
    return url.isValid() && url == QUrl(bundleId.toLower() + "://brightness");
}

class QuickBrightness final : public QObject {
    struct Impl;
    std::unique_ptr<Impl> d;
public:
    QuickBrightness(ui::Panel& panel, QMenu& menu, QAction& settings, QAction& connection);
    ~QuickBrightness() override;
    void show();
    bool isVisible() const;
    void sync();
};
}
