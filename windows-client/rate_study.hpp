// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "bitrates.hpp"

namespace wd {
// Off by default. Change only the encoder rates inside the authenticated
// session. Never write trial values to any saved profile.
struct RateStudy {
    static constexpr int warmup=10, span=10, settle=2;
    static constexpr std::array<int,8> side={75,45,30,60,45,75,60,30};
    static constexpr int duration=warmup+span*int(side.size());
    int elapsed=0;
    bool active=false;
    bool begin(const QVariantMap& options){
        const auto monitors=options["monitors"].toList();
        if(monitors.size()!=3) return false;
        const QStringList roles={"left","center","right"};
        for(int i=0;i<3;i++){
            const auto m=monitors.at(i).toMap();
            if(!m["enabled"].toBool() || m["role"]!=roles.at(i) ||
               m["bitrate"].toInt()!=(i==1?150:75)*1000000) return false;
        }
        elapsed=0;
        active=true;
        return true;
    }
    int block() const { return elapsed<warmup ? -1 : (elapsed-warmup)/span; }
    bool include() const {return active && block()>=0 && elapsed%span>=settle;}
    QVariantMap next(const QVariantMap& original){
        if(!active) return {};
        ++elapsed;
        if(elapsed>=duration){active=false;return original;}
        if(block()<0 || elapsed%span) return {};
        return withBitrates(original,side.at(block()));
    }
};
}
