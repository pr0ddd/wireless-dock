// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QJsonObject>
#include <QRect>
#include <QVariantMap>
#include <functional>
#include <memory>

namespace wd {
class FocusPanel {
    struct Impl;
    std::unique_ptr<Impl> d;
public:
    FocusPanel();
    ~FocusPanel();
    void show(QRect where,QString role);
    void rename(QString role);
    void hide();
    bool key() const;
    bool activating() const;
    bool hidden() const;
    bool relative() const;
    void sample();
    QVariantMap options;
    std::function<void()> leave;
    std::function<void(QPoint,bool)> motion;
    std::function<void(QJsonObject)> input;
};
}
