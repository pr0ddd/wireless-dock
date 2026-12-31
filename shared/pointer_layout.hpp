// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QRect>
#include <QString>
#include <QVector>
#include <algorithm>
#include <cmath>
#include <limits>

namespace wd::desk {
struct Tile {
    QString role;
    QRect logical, actual;
    bool native=false, input=false;
};
// Desktop coordinates denote half-open cells, including left of and above
// the primary display. Rounding the last fraction loses the outer edge.
inline QPoint containingPoint(QPointF p) {
    return {int(std::floor(p.x())), int(std::floor(p.y()))};
}
inline QPoint edgeStep(QRect bounds, QPointF position, QPointF previous, QPointF movement = {}) {
    const auto p = containingPoint(position);
    if (!bounds.contains(p)) return {};
    auto d = position - previous;
    if (d.x() == 0) d.setX(movement.x());
    if (d.y() == 0) d.setY(movement.y());
    return {d.x() < 0 && p.x() == bounds.left() ? -1 : d.x() > 0 && p.x() == bounds.right() ? 1 : 0,
            d.y() < 0 && p.y() == bounds.top() ? -1 : d.y() > 0 && p.y() == bounds.bottom() ? 1 : 0};
}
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

inline bool canPark(const QRect& source,QPoint last,QPoint current){
    return source.contains(current) && current==last;
}
struct Crossing { int index=-1; QPoint point; int shortcut=0; QPoint direction{}; };
inline QPoint clampPoint(const QRect& r,QPoint p){
    if(r.isEmpty()) return p;
    return {std::clamp(p.x(),r.left(),r.right()),std::clamp(p.y(),r.top(),r.bottom())};
}
inline qint64 distanceSquared(QRect screen, QPoint point) {
    const auto v = clampPoint(screen,point) - point;
    return qint64(v.x())*v.x() + qint64(v.y())*v.y();
}
inline int nearestLocal(const QVector<Tile>& tiles, QPoint point) {
    int index = -1;
    qint64 best = std::numeric_limits<qint64>::max();
    for (int i=0; i<tiles.size(); ++i) {
        const auto& t = tiles[i];
        if (t.native || t.actual.isEmpty() || t.logical.isEmpty()) continue;
        const auto distance = distanceSquared(t.actual,point);
        if (distance < best) {
            best = distance;
            index = i;
        }
    }
    return index;
}
inline QPoint insetPoint(QRect screen, QPoint point, int margin) {
    if (screen.isEmpty()) return point;
    const auto inset = std::min({margin, (screen.width()-1)/2, (screen.height()-1)/2});
    return clampPoint(screen.adjusted(inset, inset, -inset, -inset), point);
}
inline QPoint entryPoint(QRect screen, QPoint point) {
    return insetPoint(screen, point, 12);
}
inline QPoint entryPoint(QRect screen, const Crossing& crossing) {
    auto point = entryPoint(screen, crossing.point);
    if (crossing.direction.x()) point.setY(crossing.point.y());
    if (crossing.direction.y()) point.setX(crossing.point.x());
    return clampPoint(screen, point);
}
inline QPoint streamBoundary(QRect screen, QPoint point) {
    return insetPoint(screen, point, 16);
}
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
    if(from<0 || from>=tiles.size() || tiles[from].logical.isEmpty()) return {};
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
            if(i==from || !tiles[i].logical.isValid() || !tiles[i].logical.contains(end+step)) continue;
            const auto target=tiles[i].logical;
            const int beyond=step.x() ? std::abs(dest.x()-end.x()) : std::abs(dest.y()-end.y());
            return {i,clampPoint(target,end+step*std::max(4,beyond)),0,step};
        }
    }
    if(jumps && dx && t.role=="macbook"){
        int target=-1;
        qint64 distance=std::numeric_limits<qint64>::max();
        for(int i=0;i<tiles.size();++i){
            const auto r=tiles[i].logical;
            if(r.isEmpty() || (dx<0 && r.right()>=a.center().x()) || (dx>0 && r.left()<=a.center().x())) continue;
            const auto d=distanceSquared(r,end);
            if(d<distance){distance=d;target=i;}
        }
        if(target>=0){
            auto r=tiles[target].logical;
            return {target,sideLanding(a,r,dest,dx),dx,{dx,0}};
        }
    }
    return {};
}

inline int displayAt(const QVector<Tile>& tiles, QPointF location) {
    const auto p = containingPoint(location);
    for (int i = 0; i < tiles.size(); ++i)
        if (tiles[i].actual.isValid() && tiles[i].actual.contains(p)) return i;
    return -1;
}

inline QPoint localPoint(const Tile& tile, QPoint logical) {
    return clampPoint(tile.actual, logical - tile.logical.topLeft() + tile.actual.topLeft());
}

inline QPoint logicalPoint(const Tile& tile, QPoint local) {
    return clampPoint(tile.logical, local - tile.actual.topLeft() + tile.logical.topLeft());
}

} // namespace wd::desk
