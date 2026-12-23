// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QRect>
#include <QVector>
#include <algorithm>
#include <limits>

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

struct Tile {
    QString role;
    QRect logical, actual;
    bool native=false, input=false;
};
// A transition only changes cursor composition on the originating stream.
inline int originStream(const QVector<Tile>& tiles,int origin){
    if(origin<0 || origin>=tiles.size()) return -1;
    const auto& t=tiles[origin];
    return t.native || t.role=="macbook" || !t.actual.isValid() ? -1 : origin;
}
// SendInput's absolute mouse coordinates address the full Windows desktop.
// Aim at the middle of the target pixel, including on negative-origin screens.
inline int normalized(int pixel,int origin,int extent){
    if(extent<=0 || extent>65536 || pixel<origin || qint64(pixel)-origin>=extent) return -1;
    return int(((qint64(pixel)-origin)*65536+32768)/extent);
}
// A single owner, position and ordered exchange for each crossing.
struct Pointer {
    enum class Phase { Local, Entering, Remote, Returning };
    Phase phase=Phase::Local;
    qint64 turn=0;
    QPoint position;
    QPointF residual;
    int display=-1,origin=-1;
    bool local() const {return phase==Phase::Local;}
    bool ready() const {return phase==Phase::Remote;}
    bool returning() const {return phase==Phase::Returning;}
    void enter(int from,int to,QPoint start){
        if(local()){origin=from;residual={};}
        ++turn;
        display=to;position=start;phase=Phase::Entering;
    }
    bool confirm(qint64 token){
        if(token!=turn || phase!=Phase::Entering) return false;
        phase=Phase::Remote;return true;
    }
    QPoint delta(QPointF d){
        residual+=d;
        const auto whole=residual.toPoint();
        residual-=whole;
        return whole;
    }
    void requestReturn(QPoint target){
        position=target;phase=Phase::Returning;
    }
    bool finish(qint64 token){
        if(!returning() || turn!=token) return false;
        phase=Phase::Local;
        display=origin=-1;residual={};
        return true;
    }
};
// Clock offsets cancel when comparing successive intervals.
struct MotionStats {
    qint64 lastTx=0,lastRx=0,txGap=0,rxGap=0,extra=0,inject=0,dispatch=0;
    int count=0,late=0;
    void observe(qint64 tx,qint64 rx,qint64 cost,qint64 age){
        ++count;
        inject=std::max(inject,cost);
        dispatch=std::max(dispatch,age);
        if(lastRx && rx>=lastRx){
            const auto dt=rx-lastRx;
            // Exclude pauses between gestures from the cadence figures.
            if(dt<=80000) rxGap=std::max(rxGap,dt);
            if(lastTx>0 && tx>=lastTx){
                const auto sent=tx-lastTx;
                if(sent<=80000){
                    txGap=std::max(txGap,sent);
                    extra=std::max(extra,dt-sent);
                    if(dt-sent>8000) ++late;
                }
            }
        }
        lastTx=tx;
        lastRx=rx;
    }
};
inline bool canPark(const QRect& source,QPoint last,QPoint current){
    return source.contains(current) && current==last;
}
// Permit switching to a covered application and moving its window. Keep
// ordinary typing scoped to the currently controlled Windows display.
inline bool windowShortcut(int vk,bool alt,bool win,bool shift,bool ctrl){
    constexpr int tab=9,left=0x25,right=0x27;
    if(ctrl) return false;
    if(vk==0x10 || vk==0x12 || vk==0x5b) return true;
    if(vk==tab) return alt && !win;
    return (vk==left || vk==right) && win && shift && !alt;
}
struct Crossing { int index=-1; QPoint point; };
inline QPoint clampPoint(const QRect& r,QPoint p){
    return {std::clamp(p.x(),r.left(),r.right()),std::clamp(p.y(),r.top(),r.bottom())};
}
// Keep the physical cursor clear of all Dock positions and hot corners
// while the remote pointer owns motion. Never use this as a landing point.
inline QPoint holdPoint(QRect r,QPoint start){
    const int dx=std::min(224,r.width()/3),dy=std::min(224,r.height()/3);
    return clampPoint(r.adjusted(dx,dy,-dx,-dy),start);
}
// The WindowServer may have queued ordinary events before the movement
// containing our relocation. Remove one matching displacement at most.
class InitialMotion {
    QPointF offset;
    int remaining=0;
public:
    void arm(QPointF d){offset=d;remaining=d.manhattanLength()>=64 ? 4 : 0;}
    QPointF take(QPointF d){
        if(!remaining) return d;
        --remaining;
        const auto difference=d-offset;
        if(QPointF::dotProduct(difference,difference)*9>=QPointF::dotProduct(offset,offset)) return d;
        remaining=0;
        return difference;
    }
};
// A laptop shortcut joins two edges even though they don't touch in the
// desktop layout. Map both endpoints exactly and keep any horizontal travel
// beyond the seam. Coordinates stay in the shared layout until handoff.
inline QPoint sideLanding(QRect from,QRect to,QPoint dest,int direction){
    const int height=std::max(1,from.height()-1);
    const int y=std::clamp(dest.y()-from.top(),0,height);
    const int excess=direction<0 ? from.left()-dest.x() : dest.x()-from.right();
    const int inset=std::max(4,excess-1);
    return clampPoint(to,{direction<0 ? to.right()-inset : to.left()+inset,
                          to.top()+int((qint64(y)*(to.height()-1)+height/2)/height)});
}
// Source and destination can have different heights. Map shared edges
// directly. The laptop also has shortcuts to the outer sides of the desk.
inline Crossing cross(const QVector<Tile>& tiles,int from,QPoint point,QPoint delta,bool jumps){
    if(from<0 || from>=tiles.size()) return {};
    const auto& t=tiles[from];
    const QRect a=t.logical;
    const auto dest=point+delta;
    const int dx=dest.x()<a.left() ? -1 : dest.x()>a.right() ? 1 : 0;
    const int dy=dest.y()<a.top() ? -1 : dest.y()>a.bottom() ? 1 : 0;
    if(!dx && !dy) return {};
    const auto end=clampPoint(a,dest);
    for(const auto step : {QPoint(dx,0),QPoint(0,dy)}){
        if(step.isNull()) continue;
        for(int i=0;i<tiles.size();++i){
            if(i==from || !tiles[i].logical.contains(end+step)) continue;
            const auto target=tiles[i].logical;
            const int beyond=step.x() ? std::abs(dest.x()-end.x()) : std::abs(dest.y()-end.y());
            return {i,clampPoint(target,end+step*std::max(4,beyond))};
        }
    }
    if(jumps && dx && t.role=="macbook"){
        int target=-1, distance=std::numeric_limits<int>::max();
        for(int i=0;i<tiles.size();++i){
            const auto r=tiles[i].logical;
            if((dx<0 && r.right()>=a.center().x()) || (dx>0 && r.left()<=a.center().x())) continue;
            const int d=qAbs(r.center().x()-a.center().x());
            if(d<distance){distance=d;target=i;}
        }
        if(target>=0){
            auto r=tiles[target].logical;
            return {target,sideLanding(a,r,dest,dx)};
        }
    }
    return {};
}
} // namespace wd::desk
