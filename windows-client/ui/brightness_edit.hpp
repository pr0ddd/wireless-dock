// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QElapsedTimer>
#include <QTimer>
#include <functional>

namespace wd::ui {
class BrightnessEdit final : public QObject {
    QElapsedTimer sentAt;
    QTimer tick;
    int sent;
    bool released = false;
    static constexpr int interval = 150;
    void flush() {
        tick.stop();
        if (released) tick.start(3000);
        if (target == sent) return;
        sent = target;
        sentAt.start();
        send(target);
    }
public:
    const QString screen;
    int target;
    std::function<void(int)> send;
    std::function<void()> expire;
    BrightnessEdit(QObject* parent, QString output, int initial)
        : QObject(parent), sent(initial), screen(std::move(output)), target(initial) {
        tick.setSingleShot(true);
        tick.setTimerType(Qt::PreciseTimer);
        connect(&tick, &QTimer::timeout, this, [this] {
            if (released) expire(); else flush();
        });
    }
    void move(int percent, bool final) {
        target = percent;
        released = final;
        const auto remaining = sentAt.isValid() ? interval - sentAt.elapsed() : 0;
        if (final || remaining <= 0) flush();
        else tick.start(int(remaining));
    }
    bool confirmed(int actual) const { return released && target == actual; }
    void cancel() { tick.stop(); deleteLater(); }
};
}
