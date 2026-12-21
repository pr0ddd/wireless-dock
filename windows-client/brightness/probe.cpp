// SPDX-License-Identifier: GPL-3.0-only
#include "ddc.hpp"
#include <wd/monitor_brightness.hpp>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QScreen>
#include <QTextStream>

int main(int argc, char** argv) {
#ifdef Q_OS_WIN
    QGuiApplication app(argc, argv);
#else
    QCoreApplication app(argc, argv);
#endif
    const auto args = app.arguments();
    const bool readAll = args.size() == 2 && args.at(1) == QStringLiteral("read-all");
    const bool roundtrip = args.size() == 3 && args.at(1) == QStringLiteral("roundtrip");
    const bool burst = args.size() == 3 && args.at(1) == QStringLiteral("repeat");
    bool validTarget=false,validCurrent=false;
    const int target=args.value(3).toInt(&validTarget);
    const int expected=args.value(4).toInt(&validCurrent);
    const bool set=args.size()==5 && args.at(1)==QStringLiteral("set") && validTarget && validCurrent &&
                   target>=0 && target<=100 && expected>=0 && expected<=100;
    QTextStream log(stdout);
    if (!readAll && !roundtrip && !set && !burst) {
        log << "wd_brightness_probe read-all | roundtrip <GDI> | repeat <GDI> | set <GDI> <new percent> <expected percent>" << Qt::endl;
        return 2;
    }
    QString error;
    const auto list = wd::ddc::monitors(error);
    if (!error.isEmpty() || list.empty()) {
        log << "ERROR " << (error.isEmpty() ? QStringLiteral("No desktop monitors") : error) << Qt::endl;
        return 3;
    }
    if (!readAll && std::count_if(list.begin(), list.end(), [&](const auto& b) {
            return b.gdi == args.at(2).toUpper();
        }) != 1) {
        log << "ERROR select exactly one GDI name from read-all" << Qt::endl;
        return 4;
    }
    const auto active = std::make_shared<std::atomic_bool>(true);
    bool ok = true;
    for (const auto& b : list) {
        if (!readAll && b.gdi != args.at(2).toUpper()) continue;
        log << b.gdi;
#ifdef Q_OS_WIN
        int matches = 0;
        for (auto* screen : app.screens()) {
            if (wd::MonitorBrightness::deviceName(screen) != b.gdi) continue;
            log << " qt=" << screen->name();
            ++matches;
        }
        if (matches != 1) {
            log << " ERROR ambiguous Qt binding" << Qt::endl;
            ok = false;
            continue;
        }
#endif
        const auto mode = roundtrip ? wd::ddc::Action::Roundtrip : wd::ddc::Action::Read;
        auto result = wd::ddc::execute(b, {0, mode}, active);
        if(burst){
            if(!result.verified || !result.error.isEmpty() || result.level.low!=0 || result.level.high!=100){
                log<<" ERROR requires a verified 0..100 range "<<result.error<<Qt::endl;
                return 6;
            }
            const int start=result.level.percent();
            const auto original=result.binding;
            int count=0;
            for(;count<12;++count){
                const int next=count%2 ? start : start==100 ? 99 : start+1;
                result=wd::ddc::execute(result.binding,{0,wd::ddc::Action::Absolute,next},active);
                if(!result.verified || !result.error.isEmpty() || result.level.percent()!=next) break;
            }
            if(count!=12){
                auto restore=original;
                restore.lastRead={};
                result=wd::ddc::execute(restore,{0,wd::ddc::Action::Absolute,start},active);
            }
            log<<" original="<<start<<" verifiedSteps="<<count<<" restored="
               <<int(result.verified && result.level.percent()==start);
            ok=count==12 && result.verified && result.level.percent()==start;
        }
        if(set){
            if(!result.verified || !result.error.isEmpty() || result.level.percent()!=expected){
                log<<" ERROR initial brightness not confirmed, leaving unchanged "<<result.error<<Qt::endl;
                return 5;
            }
            result=wd::ddc::execute(result.binding,{0,wd::ddc::Action::Absolute,target},active);
            log<<" original="<<result.original<<" requested="<<result.requested<<" verified="<<int(result.verified);
        }
        const auto& value = result.level;
        log << " method=" << (result.binding.direct ? "VCP-0x10" : "Dxva2-high");
        if (value.valid())
            log << " min=" << value.low << " value=" << value.current << " max=" << value.high
                << " percent=" << value.percent();
        if (roundtrip)
            log << " original=" << result.original << " requested=" << result.requested << " verified=" << int(result.verified)
                << " restored=" << int(result.restored);
        if (!result.error.isEmpty() || !result.verified || (roundtrip && !result.restored)) {
            log << " ERROR " << result.error;
            ok = false;
        }
        log << Qt::endl;
    }
    return ok ? 0 : 1;
}
