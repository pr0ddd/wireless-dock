// SPDX-License-Identifier: GPL-3.0-only
#include "ddc.hpp"
#include "../../shared/windows_display.hpp"
#include <wd/monitor_brightness.hpp>
#include <QCoreApplication>
#include <QTimer>

using namespace wd::ddc;
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    using wd::display::matchesScreen;
    const QRect center{1920,0,1920,1080}, tv{5760,0,3840,2160};
    if (!matchesScreen(center,1,center) || matchesScreen(center,1,tv)) return 15;
    if (!matchesScreen({5760,0,1280,720},3,tv) || matchesScreen({5760,0,1280,720},1,tv)) return 16;
    if (!matchesScreen({-2560,-20,1707,960},1.5,{-2560,-20,2560,1440})) return 17;
    if (matchesScreen({},1,{}) || matchesScreen(center,1,center.translated(1,0))) return 18;
    const Level standard{0, 50, 100}, narrow{40, 45, 50}, offset{20, 70, 220};
    if (standard.percent() != 50 || narrow.percent() != 50 || offset.percent() != 25) return 1;
    if (standard.requested(Action::Adjust, 1) != 56 || standard.requested(Action::Adjust, -1) != 44) return 2;
    if (offset.requested(Action::Adjust, 1) != 82 || offset.requested(Action::Absolute, 30) != 80) return 3;
    if (narrow.requested(Action::Adjust, 1) != 46 || narrow.requested(Action::Adjust, -1) != 44) return 4;
    if (offset.requested(Action::Adjust, -100) != 20 || offset.requested(Action::Adjust, 100) != 220) return 5;
    if (Level{0, 0, 0}.valid() || Level{5, 0, 10}.valid() || Level{0, 12, 10}.percent() != -1) return 6;
    if (Level{5, 5, 7}.requested(Action::Roundtrip, 0) != 6 ||
        Level{5, 7, 7}.requested(Action::Roundtrip, 0) != 6) return 7;
    const Level largest{0, 0xffffffffu, 0xffffffffu};
    if (largest.percent() != 100 || largest.requested(Action::Absolute, 50) != 0x80000000u) return 8;
    if (largest.requested(Action::Adjust, -100) != 0) return 9;

    if (!Level{0, 61, 100}.validVcp() || !Level{0, 0, 255}.validVcp() ||
        Level{0, 101, 100}.validVcp() || Level{0, 0, 0}.validVcp() ||
        Level{0, 50, 0xffff}.validVcp() || Level{1, 50, 100}.validVcp()) return 11;

    // No physical display access. Superseded callbacks must not reach a new session.
    wd::MonitorBrightness control;
    Binding state;
    state.target="test"; state.maximum=100; state.lastConfirmed=0;
    state.lastRead=std::chrono::steady_clock::now();
    if(!state.fresh() || Level{0,state.lastConfirmed,100}.requested(Action::Adjust,1)!=6) return 12;
    state.lastRead-=std::chrono::seconds(3);
    if(state.fresh()) return 13;
    state.lastConfirmed=101; state.lastRead=std::chrono::steady_clock::now();
    if(state.fresh()) return 14;
    int errors = 0;
    QObject::connect(&control, &wd::MonitorBrightness::failed, &app, [&](int t, QString reason) {
        errors += t == 2 && !reason.isEmpty() ? 1 : 100;
    });
    QObject::connect(&control, &wd::MonitorBrightness::changed, &app, [&](int, int) { errors += 100; });
    control.setScreens({QStringLiteral("unavailable"), QStringLiteral("unavailable")});
    control.adjust(0, 1);
    control.setScreens({});
    control.setPercent(2, 101);
    control.adjust(2, -1);
    QTimer::singleShot(10, &app, &QCoreApplication::quit);
    app.exec();
    return errors == 2 ? 0 : 10;
}
