// SPDX-License-Identifier: GPL-3.0-only
#include "../windows-client/desktop_session.hpp"
#include <cstdio>
#include <vector>

#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #condition); return 1; } } while (false)

int main() {
    std::vector<bool> power;
    {
        wd::DesktopSession desktop([&](bool on) { power.push_back(on); });
        CHECK(desktop.available() && !desktop.pending());
        CHECK(!desktop.setAvailable(false));
        CHECK(!desktop.requestStart(false));
        CHECK(!desktop.requestStart(false));
        CHECK(!desktop.setAvailable(false));
        CHECK(desktop.pending() && power.empty());
        auto start = desktop.setAvailable(true);
        CHECK(start && !start->manual && !desktop.pending());
        CHECK(!desktop.setAvailable(true) && power.empty());
        desktop.setPresenting(true);
        desktop.setPresenting(true);
        CHECK(power == std::vector<bool>({true}));
        CHECK(!desktop.setAvailable(false));
        CHECK(!desktop.setAvailable(true));
        CHECK(power == std::vector<bool>({true, false, true}));
        desktop.setPresenting(false);
        desktop.stop();
        CHECK(power == std::vector<bool>({true, false, true, false}));
        power.clear();

        desktop.setAvailable(false);
        CHECK(!desktop.requestStart(true));
        CHECK(!desktop.requestStart(false));
        start = desktop.setAvailable(true);
        CHECK(start && start->manual);
        desktop.setAvailable(false);
        CHECK(!desktop.requestStart(false));
        desktop.stop();
        CHECK(!desktop.pending() && !desktop.setAvailable(true));
        CHECK(power.empty());

        desktop.setAvailable(false);
        CHECK(!desktop.requestStart(false,100));
        start=desktop.setAvailable(true);
        CHECK(start && !start->expired(99) && start->expired(100));
        desktop.setAvailable(false);
        CHECK(!desktop.requestStart(false,100));
        CHECK(!desktop.requestStart(false));
        start=desktop.setAvailable(true);
        CHECK(start && !start->expired(1000));
        CHECK(desktop.requestStart(false));
        desktop.setAvailable(false);
        desktop.setPresenting(true);
        CHECK(power.empty());
        desktop.stop();
        CHECK(!desktop.setAvailable(true) && power.empty());
        desktop.setPresenting(true);
    }
    CHECK(power == std::vector<bool>({true, false}));
    return 0;
}
