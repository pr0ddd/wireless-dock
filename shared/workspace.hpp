// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QRect>
#include <QVector>
#include <algorithm>
#include "pointer_layout.hpp"

namespace wd::desk {
// Compare without operator[] on a mutable object. Reading a missing key
// that way inserts JSON null and turns a legacy Mac track into a mismatch.
inline bool sameSource(const QJsonObject& requested,const QJsonObject& ready){
    for(auto key:{"native","park","macInput"})
        if(requested.value(key)!=ready.value(key)) return false;
    return true;
}
inline QRect rect(const QJsonObject& m){
    return {m["x"].toInt(),m["y"].toInt(),m["width"].toInt(),m["height"].toInt()};
}

// Keep the physical workspace in profile coordinates. WindowServer requires
// a connected set of remaining Mac displays with an origin at (0,0).
struct Plan {
    QVector<int> index;
    QVector<QRect> virtuals;
    int primary=-1;
    int sound=-1;
    bool compact=false;
};
inline Plan plan(const QJsonArray& rows){
    Plan p;
    for(int i=0;i<rows.size();++i){
        auto t=rows[i].toObject();
        const bool native=t["native"].toBool();
        if(!native && (p.sound<0 || t["role"]=="center")) p.sound=i;
        if(native && !t["park"].toBool()){p.index<<-1;continue;}
        const int n=int(p.virtuals.size());
        p.index<<n;
        p.virtuals<<rect(t);
        if(p.primary<0 || t["role"]=="center") p.primary=n;
    }
    if(p.virtuals.isEmpty()) return p;
    if(p.sound>=0 && rows[p.sound].toObject()["role"]!="center"){
        for(int i=0;i<rows.size();++i)
            if(p.index[i]==p.primary && rows[i].toObject()["native"].toBool()){
                p.primary=p.index[p.sound];break;
            }
    }
    QVector<int> order{p.primary};
    for(int j=0;j<order.size();++j){
        auto a=p.virtuals[order[j]];
        for(int k=0;k<p.virtuals.size();++k) if(!order.contains(k)){
            const auto b=p.virtuals[k];
            if(a.adjusted(-1,0,1,0).intersects(b) || a.adjusted(0,-1,0,1).intersects(b)) order<<k;
        }
    }
    p.compact=order.size()!=p.virtuals.size() || p.virtuals[p.primary].topLeft()!=QPoint();
    if(order.size()!=p.virtuals.size()){
        order.clear();
        for(int i=0;i<p.virtuals.size();++i) order<<i;
        std::stable_sort(order.begin(),order.end(),[&](int a,int b){return p.virtuals[a].x()<p.virtuals[b].x();});
        int x=0;
        for(int k:order){p.virtuals[k].moveTo(x,0);x+=p.virtuals[k].width();}
    }
    const auto offset=p.virtuals[p.primary].topLeft();
    for(auto& r:p.virtuals) r.translate(-offset);
    return p;
}

// Permit switching to a covered application and moving its window. Keep
// ordinary typing scoped to the currently controlled Windows display.
inline bool windowShortcut(int vk,bool alt,bool win,bool shift,bool ctrl){
    constexpr int tab=9,left=0x25,right=0x27;
    if(ctrl) return false;
    if(vk==0x10 || vk==0x12 || vk==0x5b) return true;
    if(vk==tab) return alt && !win;
    if(vk==0x20) return win && !alt && !shift;
    return (vk==left || vk==right) && win && shift && !alt;
}
} // namespace wd::desk
