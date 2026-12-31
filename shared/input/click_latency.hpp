// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtGlobal>
#include <array>
#include <optional>

namespace wd::desk {
class ClickLatency {
    struct Pending {
        qint64 id = 0, turn = 0, received = 0, sent = -1;
    };
    qint64 sequence = 0;
    std::array<Pending, 8> pending{};

public:
    struct Sample { qint64 queuedUs, roundTripUs; };

    qint64 begin(qint64 turn, qint64 now) {
        const auto id = ++sequence;
        pending[id % pending.size()] = {id, turn, now, -1};
        return id;
    }

    void dispatched(qint64 id, qint64 now) {
        if (id <= 0) return;
        auto& event = pending[id % pending.size()];
        if (event.id == id && event.sent < 0 && now >= event.received) event.sent = now;
    }

    std::optional<Sample> confirm(qint64 id, qint64 turn, qint64 now) {
        if (id <= 0) return {};
        auto& event = pending[id % pending.size()];
        if (event.id != id || event.turn != turn || event.sent < 0 || now < event.sent) return {};
        event.id = 0;
        return Sample{event.sent - event.received, now - event.sent};
    }
};
}
