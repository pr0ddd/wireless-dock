// SPDX-License-Identifier: GPL-3.0-only
#include "../windows-client/rate_study.hpp"
int main(){
    wd::RateStudy run;
    QVariantList list;
    for(auto role:{"left","center","right"})
        list.append(QVariantMap{{"role",role},{"enabled",true},{"fps",144},{"yuv444",QString(role)=="center"}});
    const auto config=wd::withBitrates({{"monitors",list}},75);
    if(run.begin({}) || run.begin(wd::withBitrates(config,60)) || !run.begin(config))return 1;
    auto changed=wd::withBitrates(config,45);
    if(!wd::onlyBitratesChanged(config,changed) || wd::onlyBitratesChanged(config,config))return 5;
    changed["codec"]=1;
    if(wd::onlyBitratesChanged(config,changed))return 6;
    auto current=config;
    QMap<int,int> samples;
    for(int i=0;i<run.duration;++i){
        auto rows=current["monitors"].toList();
        if(run.include()){
            const int rate=rows[0].toMap()["bitrate"].toInt()/1000000;
            if(rows[2].toMap()["bitrate"].toInt()!=rate*1000000 ||
               rows[1].toMap()["bitrate"].toInt()!=rate*2000000 ||
               !rows[1].toMap()["yuv444"].toBool() || rows[2].toMap()["fps"]!=144)return 2;
            ++samples[rate];
        }
        auto next=run.next(config);
        if(!next.isEmpty()) current=next;
    }
    if(run.active || current!=config || !run.next(config).isEmpty())return 3;
    for(int rate:{30,45,60,75}) if(samples.value(rate)!=16)return 4;
    return 0;
}
