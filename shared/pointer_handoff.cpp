// SPDX-License-Identifier: GPL-3.0-only
#include "pointer_handoff.hpp"
#include <cmath>
#include <utility>

namespace wd::desk {
using Phase = PointerHandoff::Phase;

// WindowServer can join two Mac surfaces when a Windows display between them
// is released. A fast sample can cross that seam without touching the edge band.
static Crossing crossedSeam(const QVector<Tile>& tiles, int from, int here,
                            QPointF before, QPointF after, QPointF movement) {
    if (from<0 || here<0 || from==here || tiles[from].native || tiles[here].native) return {};
    const auto a = tiles[from].actual;
    const auto b = tiles[here].actual;
    const int x = a.right()+1==b.left() ? 1 : b.right()+1==a.left() ? -1 : 0;
    const int y = a.bottom()+1==b.top() ? 1 : b.bottom()+1==a.top() ? -1 : 0;
    const QPoint normal(x,y);
    if (normal.manhattanLength()!=1 || QPointF::dotProduct(movement,normal)<=0) return {};

    const auto delta = after-before;
    const auto t = x ? (std::max(a.left(),b.left())-before.x())/delta.x()
                     : (std::max(a.top(),b.top())-before.y())/delta.y();
    auto edge = containingPoint(before+delta*t);
    if (x) edge.setX(x>0 ? a.right() : a.left());
    else edge.setY(y>0 ? a.bottom() : a.top());
    if (!a.contains(edge) || !b.contains(edge+normal)) return {};

    const auto at = logicalPoint(tiles[from],edge);
    auto to = cross(tiles,from,at,normal,false);
    if (to.index>=0) to.point = clampPoint(tiles[to.index].logical,at+containingPoint(after)-edge);
    return to;
}

QString PointerHandoff::role(int i) const {
    return i >= 0 && i < tiles.size() ? tiles[i].role : QString();
}

bool PointerHandoff::matches(qint64 token, const QString& name) const {
    return sequence == token && target >= 0 && role(target) == name;
}

void PointerHandoff::remember(QPointF actual) {
    previous = displayAt(tiles, actual);
    last = actual;
}

void PointerHandoff::configure(QVector<Tile> displays, QPointF actual) {
    cancel();
    tiles = std::move(displays);
    allowed = false;
    pendingMovement.reset();
    remember(actual);
}

void PointerHandoff::allowControl(bool enable) {
    allowed = enable && std::any_of(tiles.cbegin(), tiles.cend(), [](const Tile& tile) {
        return tile.native && tile.input && tile.logical.isValid();
    });
    if (!allowed) cancel();
}

bool PointerHandoff::controllable(int index) const {
    if (!allowed || index < 0 || index >= tiles.size()) return false;
    const auto& t = tiles[index];
    return t.native && t.input && t.logical.width() > 1 && t.logical.height() > 1;
}

bool PointerHandoff::interceptBoundary(QPointF proposed, QPointF movement, int width) {
    if (!allowed || state != Phase::Local || width < 1 || movement.isNull()) return false;
    int src = displayAt(tiles, proposed);
    const auto skipped = crossedSeam(tiles,previous,src,last,proposed,movement);
    if (controllable(skipped.index)) {
        start(previous,tiles[previous].actual,containingPoint(last),skipped);
        return true;
    }
    if (src < 0 && previous >= 0 && !tiles[previous].native) {
        const auto area = tiles[previous].actual;
        const auto nearest = clampPoint(area, containingPoint(proposed));
        if (area.isValid() && distanceSquared(area,containingPoint(proposed))==1 &&
            (nearest-containingPoint(last)).manhattanLength()<=width) {
            src = previous;
            proposed = nearest;
        }
    }
    if (src < 0 || tiles[src].native || !tiles[src].logical.isValid()) return false;
    const auto& from = tiles[src];
    const auto frame = from.actual;
    const auto p = containingPoint(proposed);
    if (src==previous) {
        // A sub-point trackpad move can enter the last pixel with a zero
        // raw delta on that axis. Use only a one-cell approach from inside.
        const auto prior = containingPoint(last);
        const auto component = [](int at, int before, int lo, int hi, double raw) {
            if (raw!=0) return raw;
            if (at==lo && before==lo+1) return -1.;
            if (at==hi && before==hi-1) return 1.;
            return 0.;
        };
        movement = {component(p.x(),prior.x(),frame.left(),frame.right(),movement.x()),
                    component(p.y(),prior.y(),frame.top(),frame.bottom(),movement.y())};
    }
    const auto normal = [width](int lower, int upper, int at, double delta, double along) {
        if (delta == 0) return 0;
        const int distance = delta < 0 ? at - lower : upper - at;
        if (distance >= width || (distance > 0 && std::abs(delta) < std::abs(along))) return 0;
        return (delta < 0 ? -1 : 1) * (distance + 1);
    };
    const int x = normal(frame.left(), frame.right(), p.x(), movement.x(), movement.y());
    const int y = normal(frame.top(), frame.bottom(), p.y(), movement.y(), movement.x());
    if (!x && !y) return false;
    const auto at = logicalPoint(from, p);
    for (QPoint step : {QPoint(x,0), QPoint(0,y)}) {
        if (step.isNull()) continue;
        const auto to = cross(tiles, src, at, step, sideEdges);
        if (to.index < 0) continue;
        if (!controllable(to.index)) return false;
        start(src, frame, p, to);
        return true;
    }
    return false;
}

void PointerHandoff::localMotion(QPointF actual, QPointF movement, bool canCross) {
    if (state == Phase::Restoring) {
        pendingMovement = canCross ? std::optional<QPointF>(movement) : std::nullopt;
        return;
    }
    if (state != Phase::Local) return;
    const int from = previous;
    const QPointF prior = last;
    remember(actual);
    const int here = previous;
    if (here < 0 || !canCross) return;
    const auto p = containingPoint(actual);
    const auto& current = tiles[here];
    if (current.native) {
        const int src = from >= 0 && !tiles[from].native ? from : nearestLocal(tiles, p);
        if (src < 0) return;
        if (controllable(here))
            start(src, current.actual, p, {here, logicalPoint(current, p)});
        else port.jump(insetPoint(tiles[src].actual, p, 4));
        return;
    }
    if (!current.logical.isValid()) return;
    if (from != here) {
        // The observer runs after macOS has already moved the pointer to this surface.
        const auto skipped = crossedSeam(tiles,from,here,prior,actual,movement);
        if (controllable(skipped.index)) start(here,current.actual,p,skipped);
        return;
    }
    const auto step = edgeStep(current.actual, actual, prior, movement);
    if (step.isNull()) return;
    const auto to = cross(tiles, here, logicalPoint(current, p), step, sideEdges);
    if (to.index < 0) return;
    const auto& tile = tiles[to.index];
    if (controllable(to.index)) start(here, current.actual, p, to);
    else if (!tile.native && tile.actual.isValid()) {
        previous = -1;
        port.jump(localPoint(tile, to.point));
    }
}

void PointerHandoff::select(const QString& name, QPointF actual) {
    if (state != Phase::Local || !allowed) return;
    const int src = displayAt(tiles, actual);
    if (src < 0 || tiles[src].native) return;
    for (int i = 0; i < tiles.size(); ++i)
        if (tiles[i].role == name && controllable(i))
            return start(src, tiles[src].actual, containingPoint(actual), {i, tiles[i].logical.center()});
}

void PointerHandoff::start(int src, QRect frame, QPoint anchor, Crossing to) {
    ++sequence;
    origin = src;
    target = gateway = to.index;
    stream = originStream(tiles, origin);
    side = to.shortcut;
    point = entryPoint(tiles[target].logical, to);
    escape = insetPoint(tiles[origin].actual, anchor, 12);
    locked = false;
    excluded = stream < 0;
    residual = {};
    state = Phase::Preparing;
    port.capture(sequence, frame, stream);
}

void PointerHandoff::captured(qint64 token) {
    if (token != sequence || !awaitingCapture()) return;
    locked = true;
    if (excluded) connectPeer();
}

void PointerHandoff::streamHidden(qint64 token, bool success) {
    if (token != sequence || !waitingForStream()) return;
    if (!success) return cancel();
    excluded = true;
    if (locked) connectPeer();
}

void PointerHandoff::connectPeer() {
    state = Phase::Entering;
    const auto start = pending.isEmpty() ? point : pending.first().position;
    if (!pending.isEmpty() && pending.first().event.value("op") == "move") pending.removeFirst();
    deliver({{"op","enter"}}, start);
}

void PointerHandoff::changeTarget(Crossing to) {
    ++sequence;
    landingDirection = {};
    target = to.index;
    point = entryPoint(tiles[target].logical, to);
    connectPeer();
}

bool PointerHandoff::entered(qint64 token, const QString& name) {
    if (state != Phase::Entering || !matches(token, name)) return false;
    state = Phase::Remote;
    auto batch = std::exchange(pending, {});
    for (auto& item : batch) {
        if (state != Phase::Remote || sequence != token) return false;
        deliver(std::move(item.event), item.position);
    }
    return state == Phase::Remote && sequence == token;
}

void PointerHandoff::deliver(QJsonObject message, QPoint at) {
    const auto& tile = tiles[target];
    const auto& area = tile.logical;
    message["turn"] = sequence;
    message["role"] = tile.role;
    message["x"] = qRound(65535. * (at.x() - area.left()) / (area.width() - 1));
    message["y"] = qRound(65535. * (at.y() - area.top()) / (area.height() - 1));
    const auto token = sequence;
    if (!port.send(std::move(message)) && token == sequence) cancel();
}

void PointerHandoff::input(QJsonObject message) {
    if (state == Phase::Remote) return deliver(std::move(message), point);
    if (state != Phase::Preparing && state != Phase::Entering) return;
    if (!pending.isEmpty() && message.value("op") == "move" && pending.last().event.value("op") == "move") {
        pending.last().position = point;
        return;
    }
    if (pending.size() >= 256) return cancel();
    pending.append(Input{std::move(message), point});
}

void PointerHandoff::motion(QPointF delta, bool dragging) {
    if (state == Phase::Local || state == Phase::Restoring) return;
    residual += delta;
    // Keep ties on one side so a half-point remainder cannot oscillate on a stationary axis.
    const QPoint step(int(std::floor(residual.x()+.5)), int(std::floor(residual.y()+.5)));
    residual -= step;
    if (step.isNull()) return;
    if (state == Phase::Parking) return whileParking(step, dragging);
    const bool onlyMotion = pending.isEmpty() ||
        (pending.size() == 1 && pending.first().event.value("op") == "move");
    const auto area = tiles[target].logical;
    const auto dest = point + step;
    if (!dragging && onlyMotion) {
        const auto to = cross(tiles, target, point, step, sideEdges);
        if (to.index >= 0) {
            const auto& tile = tiles[to.index];
            if (!tile.native && tile.actual.isValid()) return returnTo(localPoint(tile, to.point), to.direction);
            if (state == Phase::Remote && controllable(to.index)) return changeTarget(to);
        } else if (sideEdges && side && target == gateway) {
            const int direction = dest.x() > area.right() ? 1 : dest.x() < area.left() ? -1 : 0;
            if (direction == -side)
                return returnTo(sideLanding(area, tiles[origin].actual, dest, direction), {direction,0});
        }
    }
    const auto bounded = clampPoint(area, dest);
    if (point == bounded) return;
    point = bounded;
    input({{"op","move"}});
}

void PointerHandoff::returnTo(QPoint landing, QPoint direction) {
    landingDirection = direction;
    if (state == Phase::Preparing) return release(landing);
    state = Phase::Parking;
    point = landing;
    pending.clear();
    const auto token = sequence;
    const bool sent = port.send({{"op","leave"},{"turn",token},{"copy",true}});
    if (token != sequence || state != Phase::Parking) return;
    if (sent) port.awaitParking(token);
    else release(point);
}

void PointerHandoff::whileParking(QPoint step, bool dragging) {
    const int here = displayAt(tiles, point);
    if (here < 0 || tiles[here].native) return;
    const auto& tile = tiles[here];
    if (!dragging) {
        const auto to = cross(tiles, here, logicalPoint(tile, point), step, sideEdges);
        if (controllable(to.index)) return changeTarget(to);
        if (to.index >= 0 && !tiles[to.index].native && tiles[to.index].actual.isValid()) {
            point = localPoint(tiles[to.index], to.point);
            landingDirection = to.direction;
            return;
        }
    }
    point = clampPoint(tile.actual, point + step);
}

void PointerHandoff::cancel(bool copy) {
    pendingMovement.reset();
    if (state == Phase::Local || state == Phase::Restoring) return;
    const auto token = sequence;
    const bool notify = state == Phase::Entering || state == Phase::Remote;
    const auto landing = state == Phase::Parking ? point : escape;
    if (notify) {
        state = Phase::Parking;
        port.send({{"op","leave"},{"turn",token},{"copy",copy}});
    }
    if (token == sequence && state != Phase::Restoring && state != Phase::Local)
        release(locked ? std::optional<QPoint>(landing) : std::nullopt);
}

void PointerHandoff::parked(qint64 token) {
    if (state == Phase::Parking && token == sequence) release(point);
}

void PointerHandoff::release(std::optional<QPoint> landing) {
    // Keep the true seam coordinate for a reversal until Windows has released the pointer.
    const auto direction = std::exchange(landingDirection, {});
    if (landing && !direction.isNull()) {
        const int here = displayAt(tiles, *landing);
        if (here >= 0 && !tiles[here].native)
            landing = entryPoint(tiles[here].actual, Crossing{here,*landing,0,direction});
    }
    state = Phase::Restoring;
    pending.clear();
    residual = {};
    if (landing) point = *landing;
    locked = excluded = false;
    origin = target = gateway = -1;
    side = 0;
    port.release(sequence, landing, std::exchange(stream, -1));
}

void PointerHandoff::restored(qint64 token, QPointF actual) {
    if (token != sequence || state != Phase::Restoring) return;
    state = Phase::Local;
    remember(actual);
    if (auto delta = std::exchange(pendingMovement, {})) localMotion(actual, *delta, true);
}

} // namespace wd::desk
