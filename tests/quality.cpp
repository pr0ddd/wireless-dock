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
    // The highest valid channel index is 255, regardless of center's position.
    // 256 UHD screens also exercise the removed aggregate pixel limit.
    QVariantList inventory;
    for(int i=0;i<WD_TRACKS;++i){
        auto role=i==255 ? QStringLiteral("center") : QString("display%1").arg(i+2);
        inventory << panel(role,(i%16-15)*3840,(i/16-15)*2160,3840,2160,150);
    }
    const auto configFor=[](const QVariantList& monitors){
        return wd::requestedProfile({{"monitors",monitors},{"codec",2}});
    };
    auto full=configFor(inventory);
    CHECK(full["tracks"].toArray().size()==WD_TRACKS);
    CHECK(wd::validateProfile(wd::object(wd::json(full))).isEmpty());
    CHECK(wd::json(full).size()<=WD_MAX_JSON);
    auto extra=inventory;
    extra << panel("display1",3840,0,1920,1080,30);
    CHECK(!wd::validateProfile(configFor(extra)).isEmpty());
    CHECK(!wd::validateProfile(configFor({})).isEmpty());
    CHECK(!wd::validateProfile(configFor({portrait})).isEmpty());
    for(const char* role:{"left","right","display1","display4","display255","display256"}){
        auto row=panel(role,65535,-65535,1920,1080,75);
        CHECK(wd::validateProfile(configFor({main,row})).isEmpty());
        row["x"]=-65535; row["y"]=65535;
        CHECK(wd::validateProfile(configFor({row,main})).isEmpty());
        auto other=row;
        other["x"]=1920;
        CHECK(!wd::validateProfile(configFor({row,other,main})).isEmpty());
    }
    for(const char* role:{"","center","display","display0","display01","display-1","display+1","display257","Display4"})
        CHECK(!wd::validateProfile(configFor({main,panel(role,1920,0,1920,1080,75)})).isEmpty());
    auto fourth=panel("display4",3000,0,1920,1080,75);
    for(const auto key:{"x","y"}){
        auto row=fourth;
        for(int coord:{-65536,65536}){
            row[key]=coord;
            CHECK(!wd::validateProfile(configFor({main,row})).isEmpty());
        }
        row.remove(key);
        CHECK(!wd::validateProfile(configFor({main,row})).isEmpty());
    }
    for(int width:{641,5000})
        CHECK(!wd::validateProfile(configFor({main,panel("display4",1920,0,width,1080,75)})).isEmpty());
    CHECK(!wd::validateProfile(configFor({main,panel("display4",1920,0,3840,3840,75)})).isEmpty());
    CHECK(!wd::validateProfile(configFor({main,panel("display4",1919,0,1920,1080,75)})).isEmpty());
    auto pair=configFor({main,fourth});
    auto rows=pair["tracks"].toArray();
    auto shifted=rows[1].toObject();
    shifted["hostX"]=65535;
    rows[1]=shifted;pair["tracks"]=rows;
    CHECK(!wd::validateProfile(pair).isEmpty());
    shifted["hostY"]=-65535;
    rows[1]=shifted;pair["tracks"]=rows;
    CHECK(wd::validateProfile(pair).isEmpty());
    shifted["hostX"]=65536;
    rows[1]=shifted;pair["tracks"]=rows;
    CHECK(!wd::validateProfile(pair).isEmpty());
    return 0;
}
