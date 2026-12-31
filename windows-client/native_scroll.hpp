// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "precision_pad.hpp"
#include "native_input.hpp"
#include "input/scroll_phase.hpp"
#include <QTimer>

namespace wd::desk {
class NativeScroll final {
public:
    NativeScroll() {
        finish.setSingleShot(true);
        QObject::connect(&finish,&QTimer::timeout,&finish,[this]{ interrupt(); });
    }

    bool available() { return pad.available(); }
    bool usedTouchpad() const { return usedPan; }
    bool usedWheel() const { return usedFallback; }
    void reset() {
        gesture.interrupt();
        finish.stop();
        pad.close();
        usedPan = usedFallback = false;
    }
    void interrupt() {
        gesture.interrupt();
        finish.stop();
        pad.stop(true);
    }
    bool deliver(const QJsonObject& message) {
        const auto phase = ScrollPhase(message.value("pan").toInt());
        if (phase==ScrollPhase::Began) interrupt();
        if (!gesture.accepts(phase)) return true;
        if (phase==ScrollPhase::Cancelled || phase==ScrollPhase::MomentumEnd) {
            interrupt();
            return true;
        }
        if (phase==ScrollPhase::Began || phase==ScrollPhase::Changed ||
            (pad.active() && (phase==ScrollPhase::Ended || phase==ScrollPhase::Momentum))) {
            const auto dx=message.value("dx").toDouble();
            const auto dy=message.value("dy").toDouble();
            if (dx==0 && dy==0) {
                if (phase==ScrollPhase::Ended) finish.start(50);
                return true;
            }
            if (pad.pan(dx,dy,message.value("ms").toInt(8))) {
                finish.start(phase==ScrollPhase::Ended ? 50 : 240);
                usedPan = true;
                return true;
            }
        } else if (phase==ScrollPhase::None) interrupt();
        usedFallback = true;
        return NativeInput::wheel(message.value("horizontal").toInt(),message.value("vertical").toInt());
    }
private:
    ScrollGesture gesture;
    PrecisionPad pad;
    QTimer finish;
    bool usedPan = false, usedFallback = false;
};
}
