// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "focus_panel.hpp"
#include "pointer_capture.hpp"
#include "pointer_handoff.hpp"
#include "input/click_latency.hpp"
#include <wd/pointer_observer.hpp>
#include <QElapsedTimer>
#include <QTimer>

namespace wd {
class Host;
namespace ui { class Panel; }
namespace desk { class DropShelf; class Exchange; }

class PointerController final : public QObject, private desk::PointerPort {
public:
    PointerController(Host& host, ui::Panel& panel, desk::Exchange& exchange, desk::DropShelf& shelf,
                      std::function<void(QString)> trace);
    ~PointerController() override;
    void configure(QVector<desk::Tile> layout);
    void setControls(QVariantMap options);
    void allowControl(bool enable, bool canBringWindow, bool canPan);
    bool enabled() const { return handoff.enabled(); }
    const QVector<desk::Tile>& layout() const { return handoff.layout(); }
    QString activeRole() const { return handoff.role(handoff.destination()); }
    void select(const QString& role);
    void cancel() { handoff.cancel(true); }
    bool receive(const QJsonObject& message);
    std::function<void(bool)> captureChanged;
private:
    void capture(qint64 turn, QRect source, int stream) override;
    void release(qint64 turn, std::optional<QPoint> landing, int stream) override;
    void jump(QPoint point) override;
    bool send(QJsonObject message) override;
    void awaitParking(qint64 turn) override;
    void observe();
    void openPanel(qint64 turn, QRect source, int stream);
    void acquire(qint64 turn);
    void heartbeat();
    void accepted();
    void report(QString text);

    Host& host;
    ui::Panel& panel;
    desk::Exchange& exchange;
    desk::DropShelf& shelf;
    std::function<void(QString)> trace;
    desk::PointerHandoff handoff{*this};
    FocusPanel focus;
    input::PointerObserver observer;
    PointerCapture boundary;
    std::optional<QPointF> openingMotion;
    QTimer keep;
    QElapsedTimer started, lastReply;
    desk::ClickLatency clicks;
    bool measuredClick = false;
    bool transferClipboard = false;
    bool intercepted = false;
    bool windowMoveSupported = false;
    bool panSupported = false;
};
} // namespace wd
