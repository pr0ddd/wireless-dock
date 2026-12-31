// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "pointer_layout.hpp"
#include <QJsonObject>
#include <optional>

namespace wd::desk {

class PointerPort {
public:
    virtual ~PointerPort() = default;
    virtual void capture(qint64 turn, QRect source, int stream) = 0;
    virtual void release(qint64 turn, std::optional<QPoint> landing, int stream) = 0;
    virtual void jump(QPoint point) = 0;
    virtual bool send(QJsonObject message) = 0;
    virtual void awaitParking(qint64 turn) = 0;
};

class PointerHandoff final {
public:
    enum class Phase { Local, Preparing, Entering, Remote, Parking, Restoring };
    explicit PointerHandoff(PointerPort& port) : port(port) {}
    PointerHandoff(const PointerHandoff&) = delete;
    PointerHandoff& operator=(const PointerHandoff&) = delete;

    void configure(QVector<Tile> displays, QPointF actual);
    void allowControl(bool allowed);
    void setSideEdges(bool allowed) { sideEdges = allowed; }
    void localMotion(QPointF actual, QPointF movement, bool canCross);
    bool interceptBoundary(QPointF proposed, QPointF movement, int width);
    void select(const QString& role, QPointF actual);
    void captured(qint64 turn);
    void streamHidden(qint64 turn, bool success);
    bool entered(qint64 turn, const QString& role);
    void motion(QPointF delta, bool dragging);
    void input(QJsonObject message);
    void parked(qint64 turn);
    void restored(qint64 turn, QPointF actual);
    void cancel(bool copy = false);

    Phase phase() const { return state; }
    qint64 turn() const { return sequence; }
    bool enabled() const { return allowed; }
    bool waitingForStream() const { return state == Phase::Preparing && !excluded; }
    bool awaitingCapture() const { return state == Phase::Preparing && !locked; }
    int source() const { return origin; }
    int destination() const { return target; }
    QPoint position() const { return point; }
    const QVector<Tile>& layout() const { return tiles; }
    QString role(int index) const;
    bool matches(qint64 token, const QString& name) const;

private:
    struct Input {
        QJsonObject event;
        QPoint position;
    };
    void start(int source, QRect frame, QPoint anchor, Crossing to);
    void connectPeer();
    void changeTarget(Crossing to);
    void returnTo(QPoint landing, QPoint direction);
    void release(std::optional<QPoint> landing);
    void deliver(QJsonObject message, QPoint at);
    void remember(QPointF actual);
    bool controllable(int index) const;
    void whileParking(QPoint step, bool dragging);

    PointerPort& port;
    QVector<Tile> tiles;
    Phase state = Phase::Local;
    qint64 sequence = 0;
    int origin = -1, target = -1, stream = -1;
    int gateway = -1, side = 0;
    bool allowed = false, sideEdges = true, locked = false, excluded = false;
    QPoint point, escape, landingDirection;
    QPointF residual;
    QPointF last;
    int previous = -1;
    std::optional<QPointF> pendingMovement;
    QVector<Input> pending;
};

} // namespace wd::desk
