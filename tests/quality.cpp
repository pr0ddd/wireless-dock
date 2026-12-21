// SPDX-License-Identifier: GPL-3.0-only
#include "transport.hpp"
#include <cstdio>

#define CHECK(expr) do { if(!(expr)){std::fprintf(stderr,"quality failed at line %d\n",__LINE__);return 1;} } while(false)

int main(){
    auto panel=[](QString role,int x,int y,int width,int height,int rate){
        return QVariantMap{{"enabled",true},{"role",role},{"x",x},{"y",y},
                           {"width",width},{"height",height},{"bitrate",rate*1000000},{"fps",90}};
    };
    auto main=panel("center",0,0,1920,1080,150);
    auto side=panel("left",-1920,0,1920,1080,75);
    auto portrait=panel("right",1920,-416,1080,1920,75);
    auto request=[&](int codec){
        return wd::requestedProfile({{"monitors",QVariantList{side,main,portrait}},{"codec",codec}});
    };
    auto legacy=request(1);
    CHECK(wd::validateProfile(legacy).isEmpty());
    CHECK(!legacy["tracks"].toArray()[1].toObject()["yuv444"].toBool(true));
    main["hidpi"]=true;
    CHECK(wd::validateProfile(request(1)).isEmpty());
    main["yuv444"]=true;
    CHECK(!wd::validateProfile(request(1)).isEmpty());
    CHECK(!wd::validateProfile(request(3)).isEmpty());
    for(int codec:{0,2}){
        auto cfg=wd::object(wd::json(request(codec)));
        CHECK(wd::validateProfile(cfg).isEmpty());
        auto rows=cfg["tracks"].toArray();
        CHECK(rows.size()==3);
        for(int i=0;i<3;++i){
            auto track=rows[i].toObject();
            CHECK(track["hidpi"].toBool()==(i==1) && track["yuv444"].toBool()==(i==1));
            CHECK(track["bitrate"].toInt()==(i==1 ? 150000000 : 75000000));
        }
        for(auto key:{"hidpi","yuv444"}){
            auto bad=rows[1].toObject();
            bad[key]="true";
            auto edited=rows;
            edited[1]=bad;
            cfg["tracks"]=edited;
            CHECK(!wd::validateProfile(cfg).isEmpty());
        }
    }
    side["enabled"]=false;
    CHECK(request(2)["tracks"].toArray().at(0).toObject()["yuv444"].toBool());
    return 0;
}
