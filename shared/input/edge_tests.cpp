// SPDX-License-Identifier: GPL-3.0-only
// Deliberately test the pure coordinate router. Never start the live cursor timer.
#include "edge_routes.hpp"
#include <wd/edges.hpp>
#include <QCoreApplication>
#include <iostream>
#include <stdexcept>

using namespace wd::input::detail;

#define CHECK(expression) do { if (!(expression)) throw std::runtime_error(\
    QString("line %1: %2").arg(__LINE__).arg(#expression).toStdString()); } while (false)

namespace {
const QRect mac(0, 0, 1512, 982);
const QRect left(-2124, -1080, 1920, 1080);
const QRect center(-204, -1080, 1920, 1080);
const QRect right(1716, -1496, 1080, 1920);

std::optional<EdgeJump> route(QPoint from, QPoint to, qint64 gap = 8) {
    EdgeRoutes routes(mac, left, right, center);
    CHECK(!routes.sample(from, 0));
    return routes.sample(to, gap);
}

void outward() {
    for (int y = 0; y < mac.height(); ++y) {
        const auto l = route({20, y}, {0, y});
        const auto r = route({1495, y}, {1511, y});
        if (y < 12 || y > 969) {
            CHECK(!l && !r);
            continue;
        }
        CHECK(l && r);
        CHECK(l->source == mac && l->destination == left && left.contains(l->target));
        CHECK(r->source == mac && r->destination == right && right.contains(r->target));
        CHECK(l->beyond == QPoint(-1, y) && r->beyond == QPoint(1512, y));
        CHECK(l->target == QPoint(-217, -1080 + qRound(y * 1079.0 / 981)));
        CHECK(r->target == QPoint(1728, -1496 + qRound(y * 1919.0 / 981)));
    }
    const auto bottomRight = route({1510, 900}, {1511, 900});
    CHECK(bottomRight && bottomRight->target.y() > center.bottom());
    CHECK(route({1, 430}, {0, 430}));
    CHECK(!route({0, 500}, {0, 501}));
    CHECK(!route({1511, 320}, {1511, 320}));
    CHECK(!route({1509, 541}, {1511, 490}));
    CHECK(!route({400, 480}, {0, 480}, 101)); // stale after sleep or blocked GUI
    CHECK(!route({100, 440}, {1, 440}));
}

void naturalPaths() {
    for (int x = 0; x < mac.width(); ++x) {
        CHECK(!route({x, 20}, {x, 0}));
        CHECK(!route({x, 4}, {x, -12}));
        CHECK(!route({x, -12}, {x, 4}));
    }
    for (int y = center.top(); y <= center.bottom(); ++y) {
        CHECK(!route({1732, y}, {1716, y}));
        CHECK(!route({1732, y}, {1700, y}));
        CHECK(!route({1700, y}, {1732, y}));
        CHECK(!route({-220, y}, {-205, y}));
        CHECK(!route({-220, y}, {-191, y}));
        CHECK(!route({-191, y}, {-220, y}));
    }
    CHECK(!route({1750, -1300}, {1716, -1300}));
    // Adjacent displays need no shortcut. OS movement must win.
    EdgeRoutes beside(mac, {}, QRect(1512, 0, 1080, 1920), center);
    CHECK(!beside.sample({1462, 100}, 0));
    CHECK(!beside.sample({1511, 100}, 8));
    EdgeRoutes shiftedCenter(mac, {}, right, QRect(1512, 0, 204, 982));
    CHECK(!shiftedCenter.sample({1462, 100}, 0));
    CHECK(!shiftedCenter.sample({1511, 100}, 8));
}

void returns() {
    const auto r = route({1735, 245}, {1716, 245});
    CHECK(r && r->source == right && r->destination == mac && r->beyond == QPoint(1715, 245));
    CHECK(r->target == QPoint(1499, qRound((245 + 1496) * 981.0 / 1919)));
    const auto l = route({-336, -50}, {-336, -1});
    CHECK(l && l->source == left && l->destination == mac && l->beyond == QPoint(-336, 0));
    CHECK(l->target == QPoint(131, 12));
    CHECK(!route({-900, -33}, {-900, -1})); // rest of bottom edge stays native
    CHECK(!route({-320, -3}, {-217, -1})); // horizontal pass toward center
    CHECK(!route({-208, -33}, {-208, -1})); // corner reserved
    CHECK(!route({1740, 0}, {1716, 0})); // next to native seam
    CHECK(!route({1740, 422}, {1716, 422})); // corner reserved
}

void dynamicScreens() {
    CHECK(!EdgeRoutes(mac, std::vector<QRect>{center}, center).enabled());
    EdgeRoutes pair(mac, std::vector<QRect>{right, center}, center);
    CHECK(!pair.sample({1500, 420}, 0));
    const auto toRight = pair.sample({1511, 420}, 8);
    CHECK(toRight && toRight->destination == right);

    const QRect low(1716, 424, 1080, 1000), far(2796, 424, 1080, 1000);
    EdgeRoutes stacked(mac, {far, left, low, center, right}, center);
    CHECK(!stacked.sample({1500, 900}, 0));
    auto toLow = stacked.sample({1511, 900}, 8);
    CHECK(toLow && toLow->destination == low);
    // A newly attached native neighbour takes priority over all shortcuts.
    const QRect adjacent(1512, 0, 204, 982);
    EdgeRoutes native(mac, {far, right, center, adjacent, low, left}, center);
    CHECK(!native.sample({1500, 110}, 0));
    CHECK(!native.sample({1511, 110}, 8));
    CHECK(!native.sample({1750, 110}, 16));
    CHECK(!native.sample({1716, 110}, 24));
}

void lifecycle() {
    EdgeRoutes routes(mac, left, right, center);
    CHECK(!routes.sample({1511, 906}, 0)); // enabling at the edge
    CHECK(!routes.sample({1460, 906}, 8));
    const auto outward = routes.sample({1511, 906}, 16);
    CHECK(outward && right.contains(outward->target));
    CHECK(!routes.sample(outward->target, 24));
    CHECK(!routes.sample({1716, outward->target.y()}, 32)); // no bounce
    CHECK(!routes.sample({1716, outward->target.y()}, 108)); // waiting is not a new gesture
    CHECK(!routes.sample(outward->target, 116));
    CHECK(routes.sample({1716, outward->target.y()}, 124));

    const QPoint offset(-400, 700);
    EdgeRoutes shifted(mac.translated(offset), left.translated(offset), right.translated(offset),
                       center.translated(offset));
    CHECK(!shifted.sample(QPoint(1460, 906) + offset, 0));
    const auto shiftedRight = shifted.sample(QPoint(1511, 906) + offset, 8);
    CHECK(shiftedRight && shiftedRight->target == outward->target + offset);

    CHECK(!EdgeRoutes({}, left, right, center).enabled());
    CHECK(!EdgeRoutes(mac, {}, {}, center).enabled());
    CHECK(!EdgeRoutes(mac, right, left, center).enabled());
    CHECK(!EdgeRoutes(mac, left, right, mac).enabled());
    EdgeRoutes one(mac, {}, right, center);
    CHECK(!one.sample({52, 200}, 0));
    CHECK(!one.sample({0, 200}, 8));
    CHECK(one.sample({1511, 200}, 16));
    // Exercise public linkage without arming a timer or touching the cursor.
    wd::input::EdgeBridge bridge;
    bridge.configure({}, left, right, center);
    bridge.stop();
}
} // namespace

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    try {
        outward();
        naturalPaths();
        returns();
        dynamicScreens();
        lifecycle();
        std::cout << "Local edge paths verified without moving the system cursor\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
