// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <wd/input.hpp>
#include <bitset>
#include <optional>

namespace wd::input::detail {

enum class Kind : quint8 { Reset, Absolute, Relative, Button, Wheel, Key };
struct Event {
    Kind kind = Kind::Reset;
    QPoint value; // absolute Mac point, relative delta, or pixel scroll delta
    int code = 0; // CG button 0..4, or Windows VK
    bool down = false;
    bool repeat = false;
    QByteArray pack() const;
    static std::optional<Event> unpack(const QByteArray &);
};

// Both the pointer and viewport MUST be in the same local coordinate system.
std::optional<QPoint> mapPoint(QPointF local, QSize viewport, QSize video, QRect host, bool clamp,
                               int clockwiseDegrees = 0);
// Advance the absolute cursor in the physical desktop layout. Only shared edges are traversable.
QPoint advanceCursor(QPoint start, QPoint delta, const std::vector<QRect> &screens);
int macKey(int virtualKey);
int simpleVk(int qtKey);
bool validShortcut(const QKeySequence &);

struct State {
    using Sink = std::function<void(const Event &, const State &)>;
    std::vector<QRect> screens;
    QPoint cursor;
    std::bitset<256> keys;
    std::bitset<5> buttons;
    void configure(const std::vector<QRect> &, QPoint current);
    bool apply(Event, const Sink &);
    void release(const Sink &);
    int dragButton() const;
};

} // namespace wd::input::detail
