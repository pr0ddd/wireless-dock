// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QJsonObject>
#include <QRect>
#include <QVariantMap>
#include <functional>
#include <memory>
#include <optional>

namespace wd {
class FocusPanel {
    struct Impl;
    std::unique_ptr<Impl> d;
public:
    FocusPanel();
    ~FocusPanel();
    bool show(QRect where,QString role);
    bool park();
    void rename(QString role);
    void hide(std::optional<QPoint> landing={});
    QString takeMotionStats();
    qint64 eventAgeUs() const;
    bool key() const;
    bool activating() const;
    bool hidden() const;
    bool relative() const;
    bool exclusive() const;
    QVariantMap options;
    std::function<void()> leave;
    std::function<void(QPointF,bool)> motion;
    std::function<void(QJsonObject)> input;
};
}
