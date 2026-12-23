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
    void show(QRect where,QString role);
    static QPoint guardPoint(QRect display,bool dockBelow);
    void rename(QString role);
    void hide(std::optional<QPoint> landing={});
    bool key() const;
    bool activating() const;
    bool hidden() const;
    bool relative() const;
    bool exclusive() const;
    bool acquire();
#ifdef WD_HANDOFF_CHECK
    void replayMotion(QPointF d);
#endif
    QVariantMap options;
    std::function<void()> leave;
    std::function<void(QPointF,bool)> motion;
    std::function<void(QJsonObject)> input;
};
}
