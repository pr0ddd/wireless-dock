// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QVariantMap>
#include <array>

namespace wd {
constexpr std::array<int,4> sideMbps={30,45,60,75};

inline QVariantMap withBitrates(QVariantMap options,int mbps){
    auto screens=options["monitors"].toList();
    for(int i=0;i<screens.size();++i){
        auto row=screens.at(i).toMap();
        row["bitrate"]=mbps*1000000*(row["role"]=="center" ? 2 : 1);
        screens[i]=row;
    }
    options["monitors"]=screens;
    return options;
}

inline bool onlyBitratesChanged(const QVariantMap& previous,const QVariantMap& next){
    // Both maps are either draft profiles or resolved panel settings.
    // Normalize only bitrate, retaining every other option and screen binding.
    return previous!=next && withBitrates(previous,0)==withBitrates(next,0);
}
}
