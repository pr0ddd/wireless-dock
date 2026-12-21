// SPDX-License-Identifier: GPL-3.0-only
#include "input_state.hpp"

#include <QtEndian>
#include <algorithm>
#include <limits>

namespace wd::input::detail {

QByteArray Event::pack() const {
    QByteArray data(12, Qt::Uninitialized);
    data[0] = 1;
    data[1] = static_cast<char>(kind);
    data[2] = static_cast<char>(code);
    data[3] = static_cast<char>((down ? 1 : 0) | (repeat ? 2 : 0));
    qToBigEndian<qint32>(value.x(), data.data() + 4);
    qToBigEndian<qint32>(value.y(), data.data() + 8);
    return data;
}

std::optional<Event> Event::unpack(const QByteArray &data) {
    if (data.size() != 12 || data[0] != 1) return {};
    const auto flags = quint8(data[3]);
    if (flags != 0 && flags != 1 && flags != 3) return {};
    Event e{Kind(quint8(data[1])),
            {qFromBigEndian<qint32>(data.constData() + 4), qFromBigEndian<qint32>(data.constData() + 8)},
            quint8(data[2]), flags != 0, flags == 3};
    switch (e.kind) {
    case Kind::Key:
        if (!e.value.isNull() || macKey(e.code) < 0) return {};
        break;
    case Kind::Button:
        if (!e.value.isNull() || e.code >= 5 || e.repeat) return {};
        break;
    case Kind::Reset:
        if (!e.value.isNull()) return {};
        [[fallthrough]];
    case Kind::Relative:
    case Kind::Wheel:
        // Bound deltas before any arithmetic, including INT_MIN.
        if (e.value.x() < -32767 || e.value.x() > 32767 ||
            e.value.y() < -32767 || e.value.y() > 32767) return {};
        [[fallthrough]];
    case Kind::Absolute:
        if (e.code || flags) return {};
        break;
    default:
        return {};
    }
    return e;
}

std::optional<QPoint> mapPoint(QPointF local, QSize viewport, QSize video, QRect host, bool clamp,
                               int clockwiseDegrees) {
    if (host.isEmpty() || viewport.isEmpty() || video.isEmpty()) return {};
    if (clockwiseDegrees == 90 || clockwiseDegrees == 270) video.transpose();
    auto fitted = video.scaled(viewport, Qt::KeepAspectRatio);
    if (fitted.isEmpty()) return {};
    const QPoint offset((viewport.width() - fitted.width()) / 2, (viewport.height() - fitted.height()) / 2);
    local -= offset;
    if (!clamp && (local.x() < 0 || local.y() < 0 ||
                   local.x() >= fitted.width() || local.y() >= fitted.height())) return {};
    // Undo exactly the rotation applied to the aspect-fitted image. In a CW90
    // presentation, the top row of the native image is the left portrait edge.
    const auto x = local.x(), y = local.y();
    switch (clockwiseDegrees) {
    case 0: break;
    case 90:
        local = {y, fitted.width() - 1 - x};
        fitted.transpose();
        break;
    case 180:
        local = {fitted.width() - 1 - x, fitted.height() - 1 - y};
        break;
    case 270:
        local = {fitted.height() - 1 - y, x};
        fitted.transpose();
        break;
    default:
        return {};
    }
    auto axis = [](qreal p, int source, int destination) {
        if (source == 1) return 0;
        return qRound(std::clamp(p / (source - 1), 0.0, 1.0) * (destination - 1));
    };
    return host.topLeft() + QPoint(axis(local.x(), fitted.width(), host.width()),
                                   axis(local.y(), fitted.height(), host.height()));
}

QPoint advanceCursor(QPoint start, QPoint delta, const std::vector<QRect> &screens) {
    // Movement is in upright desk coordinates regardless of the native rotation.
    // The usual case stays on one screen. At an edge walk the path one point
    // at a time, retaining motion along a blocked edge and never bridging gaps.
    delta.setX(std::clamp(delta.x(), -32767, 32767));
    delta.setY(std::clamp(delta.y(), -32767, 32767));
    const QRect *current = nullptr;
    const auto inside = [&](QPoint p) {
        if (current && current->contains(p)) return true;
        for (const auto &screen : screens) {
            if (!screen.contains(p)) continue;
            current = &screen;
            return true;
        }
        return false;
    };
    if (!inside(start)) return start;
    if (current->contains(start + delta)) return start + delta;
    const int steps = std::max(std::abs(delta.x()), std::abs(delta.y()));
    const int sx = (delta.x() > 0) - (delta.x() < 0);
    const int sy = (delta.y() > 0) - (delta.y() < 0);
    int ex = steps / 2, ey = steps / 2;
    for (int i = 0; i < steps; ++i) {
        ex += std::abs(delta.x());
        ey += std::abs(delta.y());
        const auto before = start;
        const bool stepX = ex >= steps, stepY = ey >= steps;
        if (stepX) {
            ex -= steps;
            if (inside(start + QPoint(sx, 0))) start.rx() += sx;
        }
        if (stepY) {
            ey -= steps;
            if (inside(start + QPoint(0, sy))) start.ry() += sy;
        }
        if (before == start && (!sx || stepX) && (!sy || stepY)) break;
    }
    return start;
}

// Windows virtual key -> physical ANSI/ISO key position (HIToolbox Events.h).
// macOS applies its own active layout, including for non-Latin text.
int macKey(int vk) {
    static constexpr int letters[] = {
        0x00,0x0b,0x08,0x02,0x0e,0x03,0x05,0x04,0x22,0x26,0x28,0x25,0x2e,
        0x2d,0x1f,0x23,0x0c,0x0f,0x01,0x11,0x20,0x09,0x0d,0x07,0x10,0x06
    };
    static constexpr int digits[] = {0x1d,0x12,0x13,0x14,0x15,0x17,0x16,0x1a,0x1c,0x19};
    static constexpr int function[] = {
        0x7a,0x78,0x63,0x76,0x60,0x61,0x62,0x64,0x65,0x6d,
        0x67,0x6f,0x69,0x6b,0x71,0x6a,0x40,0x4f,0x50,0x5a
    };
    static constexpr int numpad[] = {0x52,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5b,0x5c};
    if (vk >= 'A' && vk <= 'Z') return letters[vk - 'A'];
    if (vk >= '0' && vk <= '9') return digits[vk - '0'];
    if (vk >= 0x70 && vk <= 0x83) return function[vk - 0x70];
    if (vk >= 0x60 && vk <= 0x69) return numpad[vk - 0x60];
    switch (vk) {
    case 0x08: return 0x33; // backspace
    case 0x09: return 0x30;
    case 0x0d: return 0x24;
    case 0x14: return 0x39; // caps lock
    case 0x1b: return 0x35;
    case 0x20: return 0x31;
    case 0x21: return 0x74;
    case 0x22: return 0x79;
    case 0x23: return 0x77;
    case 0x24: return 0x73;
    case 0x25: return 0x7b;
    case 0x26: return 0x7e;
    case 0x27: return 0x7c;
    case 0x28: return 0x7d;
    case 0x2d: return 0x72;
    case 0x2e: return 0x75;
    case 0x5b: return 0x37; // left/right Command
    case 0x5c: return 0x36;
    case 0x5d: return 0x6e;
    case 0x6a: return 0x43;
    case 0x6b: return 0x45;
    case 0x6d: return 0x4e;
    case 0x6e: return 0x41;
    case 0x6f: return 0x4b;
    case 0x90: return 0x47;
    case 0xa0: return 0x38; // shift
    case 0xa1: return 0x3c;
    case 0xa2: return 0x3b; // control
    case 0xa3: return 0x3e;
    case 0xa4: return 0x3a; // option
    case 0xa5: return 0x3d;
    case 0xad: return 0x4a;
    case 0xae: return 0x49;
    case 0xaf: return 0x48;
    case 0xba: return 0x29;
    case 0xbb: return 0x18;
    case 0xbc: return 0x2b;
    case 0xbd: return 0x1b;
    case 0xbe: return 0x2f;
    case 0xbf: return 0x2c;
    case 0xc0: return 0x32;
    case 0xdb: return 0x21;
    case 0xdc: return 0x2a;
    case 0xdd: return 0x1e;
    case 0xde: return 0x27;
    case 0xe2: return 0x0a;
    default: return -1;
    }
}

int simpleVk(int key) {
    if ((key >= Qt::Key_A && key <= Qt::Key_Z) || (key >= Qt::Key_0 && key <= Qt::Key_9)) return key;
    if (key >= Qt::Key_F1 && key <= Qt::Key_F24) return key - Qt::Key_F1 + 0x70;
    return 0;
}

bool validShortcut(const QKeySequence &sequence) {
    if (sequence.count() != 1 || !simpleVk(sequence[0].key())) return false;
    const auto mods = sequence[0].keyboardModifiers();
    return mods && !(mods & ~(Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier));
}

static QPoint project(QPoint point, const std::vector<QRect> &screens) {
    QPoint closest;
    auto distance = std::numeric_limits<qint64>::max();
    for (const auto &screen : screens) {
        const QPoint clamped(std::clamp(point.x(), screen.left(), screen.right()),
                             std::clamp(point.y(), screen.top(), screen.bottom()));
        const qint64 dx = point.x() - clamped.x(), dy = point.y() - clamped.y();
        if (dx * dx + dy * dy < distance) {
            closest = clamped;
            distance = dx * dx + dy * dy;
        }
    }
    return closest;
}

void State::configure(const std::vector<QRect> &requested, QPoint current) {
    screens.clear();
    constexpr int limit = 1 << 24;
    for (const QRect &screen : requested) {
        if (screen.left() >= -limit && screen.top() >= -limit && screen.right() <= limit &&
            screen.bottom() <= limit && screen.isValid()) screens.push_back(screen);
    }
    if (!QRect(-limit, -limit, limit * 2, limit * 2).contains(current)) current = {};
    cursor = project(current, screens);
}

int State::dragButton() const {
    for (int i = 0; i < 5; ++i) if (buttons[i]) return i;
    return -1;
}

bool State::apply(Event event, const Sink &post) {
    if (event.kind == Kind::Reset) {
        release(post);
        return true;
    }
    if (screens.empty()) return false;
    switch (event.kind) {
    case Kind::Key:
        if (event.repeat && !keys[event.code]) return false;
        if (!event.repeat && keys[event.code] == event.down) return true;
        keys[event.code] = event.down;
        break;
    case Kind::Button:
        if (buttons[event.code] == event.down) return true;
        buttons[event.code] = event.down;
        break;
    case Kind::Absolute:
        if (std::none_of(screens.begin(), screens.end(),
                         [&](QRect rect) { return rect.contains(event.value); })) return false;
        event.value -= cursor;
        cursor += event.value;
        break;
    case Kind::Relative: {
        const QPoint next = advanceCursor(cursor, event.value, screens);
        event.value = next - cursor;
        cursor = next;
        break;
    }
    case Kind::Wheel: break;
    case Kind::Reset: break;
    }
    post(event, *this);
    return true;
}

void State::release(const Sink &post) {
    for (int i = 0; i < 5; ++i) {
        if (buttons[i]) apply({Kind::Button, {}, i}, post);
    }
    // Send ordinary key-ups before releasing modifiers.
    for (int pass = 0; pass <= 1; ++pass) {
        for (int i = 0; i < 256; ++i) {
            const bool modifier = (i >= 0xa0 && i <= 0xa5) || i == 0x5b || i == 0x5c;
            if (keys[i] && pass == int(modifier)) apply({Kind::Key, {}, i}, post);
        }
    }
}

} // namespace wd::input::detail
