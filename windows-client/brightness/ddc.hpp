// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QStringList>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>

namespace wd::ddc {
enum class Action { Read, Adjust, Absolute, Roundtrip };
struct Command {
    int track;
    Action action;
    int amount = 0;
};
using Token = std::shared_ptr<std::atomic_bool>;
struct Binding {
    QString gdi;
    quintptr monitor = 0;
    QString target; // DisplayConfig path, private to the current session.
    bool direct = false;
    quint32 minimum = 0, maximum = 0;
    quint32 lastConfirmed = 0;
    std::chrono::steady_clock::time_point lastRead{};
    bool fresh() const {
        return !target.isEmpty() && minimum<maximum && minimum<=lastConfirmed && lastConfirmed<=maximum &&
               std::chrono::steady_clock::now()-lastRead<std::chrono::seconds(2);
    }
};

struct Level {
    quint32 low = 0, current = 0, high = 0;
    bool valid() const { return low < high && low <= current && current <= high; }
    bool validVcp() const { return valid() && !low && high < 0xffffu; }
    int percent() const {
        if (!valid()) return -1;
        const qint64 span = high - low;
        return int(((current - low) * 100LL + span / 2) / span);
    }
    quint32 requested(Action action, int amount) const {
        if (!valid()) return current;
        const qint64 span = high - low;
        if (action == Action::Roundtrip) return current < high ? current + 1 : current - 1;
        if (action == Action::Absolute)
            return low + quint32((span * std::clamp(amount, 0, 100) + 50) / 100);
        if (action == Action::Adjust) {
            const qint64 step = std::max<qint64>(1, (span * 6 + 50) / 100);
            return quint32(std::clamp<qint64>(current + step * std::clamp(amount, -100, 100), low, high));
        }
        return current;
    }
};
struct Result {
    Binding binding;
    Level level;
    QString error;
    QString signalMode;
    bool restored = false;
    bool verified = false;
    quint32 original = 0, requested = 0;
};

QList<Binding> monitors(QString& error);
Result execute(Binding binding, Command command, const Token& active);
} // namespace wd::ddc
