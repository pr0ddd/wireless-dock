// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <CoreGraphics/CoreGraphics.h>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QPointF>
#include <QVariantMap>
#include "../shared/input/scroll_phase.hpp"

namespace wd {
class WindowsInput {
public:
    struct Key {
        CGEventType type;
        unsigned code;
        CGEventFlags flags;
        bool repeat = false;
        double time = 0;
    };
    using Messages = QList<QJsonObject>;
    using Pan = desk::ScrollPhase;

    bool shortcut(CGEventType, CGEventRef, const QVariantMap&, Messages&);
    bool keyboard(Key, const QVariantMap&, Messages&);
    void includeHeldModifiers(CGEventFlags flags, const QVariantMap& options);
    void pointer(Messages&);
    void scroll(QPointF delta, bool precise, double time, const QVariantMap&, Messages&, Pan phase = Pan::None);
    void magnify(double scale, Messages&);
    void reset();

private:
    enum class State { Deferred, Sent, Consumed };
    struct Press {
        int vk;
        State state = State::Deferred;
        bool equivalent = false;
    };
    QHash<unsigned, Press> pressed;
    bool fnPending = false;
    double fnStart = 0;
    bool spaceCaptured = false;
    double layoutShortcutTime = 0;

    QPointF residual;
    double zoomResidual = 0;
    double lastScroll = 0;
    double velocity = 0;
    int lastStep = 0;

    bool down(int vk) const;
    void flush(Messages&);
    void release(unsigned code, Messages&);
    void releaseEquivalents(Messages&);
    void consumeModifiers(CGEventFlags mask, Messages&);
    void chord(CGEventFlags source, int modifier, int key, Messages&);
};
}
