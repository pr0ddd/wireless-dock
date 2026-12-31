// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cstdint>
#include <optional>

namespace wd::desk {
class ReceiverTurn final {
public:
    using Id = std::int64_t;
    using WireId = std::optional<Id>;
    using Millis = std::int64_t;
    enum class Phase { Disabled, Idle, Entering, Active, Returning };
    enum class Entry { Ignore, Reject, Start, Switch };
    struct Ticket { Id id; std::uint64_t generation; };

    Ticket ticket() const { return {latest, generation}; }
    bool current(Ticket t) const { return t.id == latest && t.generation == generation; }
    bool in(Ticket t, Phase expected) const { return phase == expected && current(t); }
    bool ownsPointer() const { return phase == Phase::Entering || phase == Phase::Active; }
    bool confirmed() const { return phase == Phase::Active; }
    int output() const { return selected; }

    // Only a new transport may reuse a turn number. Rebinding outputs or
    // unlocking the desktop invalidates callbacks but preserves the wire order.
    void newSession() {
        latest = 0;
        numbered = false;
        disable();
    }
    void disable() {
        ++generation;
        phase = Phase::Disabled;
        selected = -1;
        outputs = 0;
    }
    bool setup(WireId used, int count) {
        if (used && *used < latest) return false;
        disable();
        if (used) {
            latest = *used;
            numbered = true;
        }
        outputs = count;
        if (outputs > 0) phase = Phase::Idle;
        return true;
    }
    Entry enter(WireId next, int output, Millis now) {
        if (phase == Phase::Disabled || (next && *next <= latest)) return Entry::Ignore;
        if (!next && (numbered || ownsPointer())) return Entry::Ignore;
        const bool switching = ownsPointer();
        if (next) {
            latest = *next;
            numbered = true;
        }
        ++generation;
        if (output < 0 || output >= outputs) {
            phase = Phase::Idle;
            selected = -1;
            return Entry::Reject;
        }
        selected = output;
        begin(Phase::Entering, now);
        return switching ? Entry::Switch : Entry::Start;
    }
    bool confirm(Ticket t, Millis now) {
        if (!in(t, Phase::Entering)) return false;
        phase = Phase::Active;
        lastActivity = now;
        return true;
    }
    bool accept(WireId id, int output, Millis now) {
        if (!confirmed() || !matches(id) || output != selected) return false;
        lastActivity = now;
        return true;
    }
    bool leave(WireId id, Millis now) {
        if (!ownsPointer() || !matches(id)) return false;
        ++generation;
        begin(Phase::Returning, now);
        return true;
    }
    bool finish(Ticket t) {
        if (!in(t, Phase::Returning)) return false;
        selected = -1;
        phase = Phase::Idle;
        return true;
    }

    int nextCheck(Ticket t, Millis now) {
        if (!current(t) || (phase != Phase::Entering && phase != Phase::Returning)) return 0;
        constexpr Millis times[] = {4, 12, 24, 40};
        const int limit = phase == Phase::Entering ? 4 : 3;
        const auto elapsed = now - started;
        while (checks < limit && times[checks] <= elapsed) ++checks;
        return checks < limit ? int(times[checks++] - elapsed) : 0;
    }
    int watchdog(Ticket t, Millis now) const {
        if (!in(t, Phase::Active)) return -1;
        return int(std::max<Millis>(0, 1800 - (now - lastActivity)));
    }

private:
    bool matches(WireId id) const { return numbered ? id == latest : id.value_or(0) == 0; }
    void begin(Phase state, Millis now) {
        phase = state;
        started = now;
        checks = 0;
    }
    Phase phase = Phase::Disabled;
    std::uint64_t generation = 0;
    Id latest = 0;
    bool numbered = false;
    int outputs = 0, selected = -1, checks = 0;
    Millis started = 0, lastActivity = 0;
};
}
