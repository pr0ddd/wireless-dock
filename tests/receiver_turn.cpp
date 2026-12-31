// SPDX-License-Identifier: GPL-3.0-only
#include "../windows-client/receiver_turn.hpp"
#include <cstdio>

using Turn = wd::desk::ReceiverTurn;
using Entry = Turn::Entry;
using Phase = Turn::Phase;
#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "%d: %s\n", __LINE__, #expr); return 1; } } while (false)

int main() {
    Turn turn;
    CHECK(turn.enter(1, 0, 0) == Entry::Ignore);
    CHECK(turn.setup(4, 2));
    CHECK(turn.enter(3, 0, 0) == Entry::Ignore);
    CHECK(turn.enter(4, 0, 0) == Entry::Ignore);
    CHECK(turn.enter(5, 0, 0) == Entry::Start);
    const auto first = turn.ticket();
    CHECK(!turn.accept(5, 0, 0));
    CHECK(turn.nextCheck(first, 0) == 4);
    CHECK(turn.enter(6, 1, 2) == Entry::Switch);
    const auto second = turn.ticket();
    CHECK(!turn.confirm(first, 4));
    CHECK(!turn.leave(5, 4));
    CHECK(!turn.setup(5, 0));
    CHECK(turn.confirm(second, 5));
    CHECK(!turn.confirm(second, 6));
    CHECK(!turn.accept(5, 1, 7));
    CHECK(!turn.accept(6, 0, 8));
    CHECK(!turn.accept({}, 1, 9));
    CHECK(turn.watchdog(second, 105) == 1700);
    CHECK(turn.accept(6, 1, 105));
    CHECK(turn.watchdog(second, 1805) == 100);
    CHECK(turn.watchdog(second, 1905) == 0);

    CHECK(turn.leave(6, 1905));
    const auto pending = turn.ticket();
    CHECK(!turn.leave(6, 1906));
    CHECK(turn.in(pending, Phase::Returning));
    CHECK(turn.nextCheck(pending, 1906) == 3);
    CHECK(turn.enter(7, 0, 1907) == Entry::Start);
    const auto reversed = turn.ticket();
    CHECK(!turn.finish(pending));
    CHECK(!turn.leave(6, 1908));
    CHECK(turn.nextCheck(pending, 1910) == 0);
    CHECK(turn.watchdog(second, 1910) == -1);
    CHECK(turn.confirm(reversed, 1911));
    CHECK(turn.leave(7, 1912));
    const auto released = turn.ticket();
    CHECK(turn.finish(released));
    CHECK(!turn.finish(released));
    CHECK(turn.enter(7, 0, 1913) == Entry::Ignore);
    CHECK(turn.enter(8, 2, 1914) == Entry::Reject);
    CHECK(turn.enter(8, 0, 1915) == Entry::Ignore);

    // Hide, desktop loss or reset can interrupt any stage of a turn.
    for (int stage = 0; stage < 3; ++stage) {
        turn.newSession();
        CHECK(turn.setup(0, 1));
        CHECK(turn.enter(1, 0, 0) == Entry::Start);
        const auto lease = turn.ticket();
        if (stage == 1) CHECK(turn.confirm(lease, 1));
        if (stage == 2) CHECK(turn.leave(1, 1));
        const auto old = turn.ticket();
        turn.disable();
        CHECK(!turn.ownsPointer() && !turn.current(old));
        CHECK(turn.enter(2, 0, 2) == Entry::Ignore);
        CHECK(turn.setup({}, 1));
        CHECK(turn.enter(1, 0, 3) == Entry::Ignore);
        CHECK(turn.setup(2, 1));
        CHECK(turn.enter(2, 0, 4) == Entry::Ignore);
        CHECK(turn.enter(3, 0, 5) == Entry::Start);
        CHECK(!turn.confirm(lease, 6) && !turn.finish(old));
        turn.newSession();
        CHECK(turn.setup(0, 1));
        CHECK(turn.enter(1, 0, 7) == Entry::Start);
        CHECK(!turn.confirm(lease, 8) && !turn.finish(old));
    }

    turn.newSession();
    CHECK(turn.setup({}, 1));
    CHECK(turn.enter({}, 0, 0) == Entry::Start);
    CHECK(turn.confirm(turn.ticket(), 1) && turn.leave({}, 2));
    CHECK(turn.finish(turn.ticket()));
    CHECK(turn.enter(1, 0, 3) == Entry::Start);
    CHECK(!turn.leave({}, 4));
    CHECK(turn.setup(1, 0));
    CHECK(turn.enter(2, 0, 5) == Entry::Ignore);

    CHECK(turn.setup(1, 2));
    for (int n = 2; n < 10002; ++n) {
        const auto old = turn.ticket();
        CHECK(turn.enter(n, n % 2, 0) == Entry::Start);
        CHECK(!turn.finish(old));
        const auto next = turn.ticket();
        CHECK(turn.nextCheck(next, 0) == 4 && turn.nextCheck(next, 4) == 8);
        CHECK(turn.nextCheck(next, 12) == 12 && turn.nextCheck(next, 39) == 1);
        CHECK(turn.nextCheck(next, 40) == 0);
        CHECK(turn.leave(n, 40));
        const auto parking = turn.ticket();
        CHECK(turn.nextCheck(parking, 40) == 4 && turn.nextCheck(parking, 44) == 8);
        CHECK(turn.nextCheck(parking, 52) == 12 && turn.nextCheck(parking, 64) == 0);
    }
}
