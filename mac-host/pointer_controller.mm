// SPDX-License-Identifier: GPL-3.0-only
#include "pointer_controller.hpp"
#include "exchange.hpp"
#include "host.hpp"
#include "input/desk_controls.hpp"
#include "wd_ui.hpp"
#include <QCursor>
#include <utility>
#import <AppKit/AppKit.h>

namespace wd {
using Phase = desk::PointerHandoff::Phase;

PointerController::PointerController(Host& server, ui::Panel& ui, desk::Exchange& channel,
                                     desk::DropShelf& drops, std::function<void(QString)> log)
    : host(server), panel(ui), exchange(channel), shelf(drops), trace(std::move(log)) {
    setControls(panel.controls());
    boundary.filter = [this](QPointF proposed, QPointF delta) {
        if (openingMotion) {
            *openingMotion += delta;
            return true;
        }
        if (NSEvent.pressedMouseButtons) return false;
        if (!handoff.interceptBoundary(proposed, delta, 4)) return false;
        intercepted = true;
        return true;
    };
    boundary.cancel = [this] {
        if (openingMotion) handoff.cancel();
    };
    focus.ready = [this] {
        QMetaObject::invokeMethod(this, [this, turn=handoff.turn()] { acquire(turn); }, Qt::QueuedConnection);
    };
    focus.leave = [this] { handoff.cancel(); };
    focus.released = [this] {
        QMetaObject::invokeMethod(this, [this, turn=handoff.turn()] {
            handoff.restored(turn, desktopPointer());
        }, Qt::QueuedConnection);
    };
    focus.motion = [this](QPointF delta, bool dragging) { handoff.motion(delta, dragging); };
    focus.input = [this](QJsonObject message) {
        if (windowMoveSupported && message["op"]=="button" && message["button"].toInt()==0 &&
            message["down"].toBool() && desk::openHere(focus.options)) message["openHere"] = true;
        if (message["op"]=="button" && message["button"].toInt()==1 && !message["down"].toBool())
            message["click"] = clicks.begin(handoff.turn(), nowUs());
        handoff.input(std::move(message));
    };
    connect(&keep, &QTimer::timeout, this, &PointerController::heartbeat);
    connect(&host, &Host::streamCursorHidden, this, [this](qint64 turn, bool applied) {
        if (turn != handoff.turn() || !handoff.waitingForStream()) return;
        if (!applied) panel.setStatus("Could not hide the stream cursor");
        handoff.streamHidden(turn, applied);
    });
    connect(&panel, &ui::Panel::windowsRequested, this, &PointerController::select);
}

PointerController::~PointerController() {
    captureChanged = {};
    boundary.stop();
    handoff.cancel();
    observer.stop();
}

void PointerController::configure(QVector<desk::Tile> layout) {
    boundary.stop();
    handoff.configure(std::move(layout), desktopPointer());
    observer.stop();
    if (handoff.layout().isEmpty()) return;
    host.sendDesk({{"op","setup"}, {"turn",handoff.turn()},
                   {"clipboard",focus.options.value("clipboard").toBool()}, {"files",focus.options.value("files").toBool()}});
    observe();
}

void PointerController::allowControl(bool enable, bool canBringWindow, bool canPan) {
    windowMoveSupported = enable && canBringWindow;
    panSupported = enable && canPan;
    setControls(panel.controls());
    handoff.allowControl(enable);
    if (!handoff.enabled()) boundary.stop();
    else if (!boundary.active()) boundary.start();
}

void PointerController::setControls(QVariantMap options) {
    handoff.setSideEdges(desk::sideEdges(options));
    options[desk::bringWindow.name] = windowMoveSupported && desk::bringWindow(options);
    options["panEnabled"] = panSupported && desk::precisionScroll(options);
    focus.options = std::move(options);
}

void PointerController::select(const QString& role) {
    handoff.select(role, desktopPointer());
}

void PointerController::observe() {
    if (handoff.layout().isEmpty()) return;
    observer.start([this](input::PointerObserver::Sample sample) {
        const auto actual = desktopPointer();
        const auto& tiles = handoff.layout();
        const int index = desk::displayAt(tiles, actual);
        const bool drag = CGEventSourceButtonState(kCGEventSourceStateCombinedSessionState, kCGMouseButtonLeft);
        shelf.updateDrag(drag, index>=0 && !tiles[index].native ? tiles[index].actual : QRect());
        handoff.localMotion(actual, sample.delta, sample.movement && !drag && !NSEvent.pressedMouseButtons);
    });
}

void PointerController::capture(qint64 turn, QRect source, int stream) {
    started.start();
    lastReply.start();
    // Complete the event filter before entering AppKit or opening a second tap.
    openingMotion.emplace();
    QMetaObject::invokeMethod(this, [this,turn,source,stream] {
        if (!openingMotion || turn!=handoff.turn()) return;
        if (NSEvent.pressedMouseButtons) return handoff.cancel();
        const auto delta = *std::exchange(openingMotion, {});
        openPanel(turn, source, stream);
        if (turn==handoff.turn() && !delta.isNull()) handoff.motion(delta, false);
    }, Qt::QueuedConnection);
}

void PointerController::openPanel(qint64 turn, QRect source, int stream) {
    observer.stop();
    shelf.dismiss();
    transferClipboard = true;
    focus.show(source, panel.settingsWindow());
    if (stream < 0 && !focus.exclusive()) {
        panel.setStatus("Cannot capture the pointer. Check Accessibility for Wireless Dock Host.");
        return handoff.cancel();
    }
    if (captureChanged) captureChanged(true);
    keep.start(400);
    if (stream >= 0) host.setStreamCursor(stream, false, turn);
    acquire(turn);
}

void PointerController::acquire(qint64 turn) {
    if (turn == handoff.turn() && handoff.awaitingCapture() && focus.acquire()) handoff.captured(turn);
}

void PointerController::release(qint64 turn, std::optional<QPoint> landing, int stream) {
    intercepted = false;
    if (std::exchange(openingMotion,{})) return handoff.restored(turn,desktopPointer());
    keep.stop();
    if (captureChanged) captureChanged(false);
    focus.hide(landing);
    const auto& tiles = handoff.layout();
    const auto actual = desktopPointer();
    const auto expected = landing ? handoff.role(desk::displayAt(tiles,*landing)) : QStringLiteral("unchanged");
    report(QString("Pointer returned turn=%1 target=%2 actual=%3 localDrift=%4")
           .arg(turn).arg(expected, handoff.role(desk::displayAt(tiles,actual))).arg(focus.drift(),0,'f',2));
    if (stream >= 0) host.setStreamCursor(stream, true, turn);
    observe();
}

void PointerController::jump(QPoint point) { QCursor::setPos(point); }

bool PointerController::send(QJsonObject message) {
    if (message.contains("click")) clicks.dispatched(message["click"].toInteger(), nowUs());
    const bool entry = message.value("op") == "enter";
    const auto turn = handoff.turn();
    if (!host.sendDesk(message)) return false;
    if (entry && turn == handoff.turn() && handoff.phase() == Phase::Entering) {
        if (!transferClipboard) started.restart();
        lastReply.restart();
        if (std::exchange(transferClipboard, false)) exchange.pushClipboard();
    }
    return true;
}

void PointerController::awaitParking(qint64 turn) {
    QTimer::singleShot(60, Qt::PreciseTimer, this, [this,turn] { handoff.parked(turn); });
}

void PointerController::heartbeat() {
    if (handoff.awaitingCapture()) acquire(handoff.turn());
    const auto phase = handoff.phase();
    if (phase==Phase::Local || phase==Phase::Restoring || phase==Phase::Parking) return;
    if (!focus.foreground()) {
        report(QString("Focus unavailable from=%1 key=%2 active=%3 visible=%4 turn=%5")
            .arg(handoff.role(handoff.source())).arg(focus.key()).arg(NSApp.isActive)
            .arg(focus.visible()).arg(handoff.turn()));
        if (phase==Phase::Preparing) panel.setStatus("Could not obtain foreground focus on the Mac");
        return handoff.cancel();
    }
    if (lastReply.elapsed() > 2000) {
        if (phase==Phase::Entering) panel.setStatus("Windows did not confirm pointer control");
        if (phase==Phase::Preparing) panel.setStatus(handoff.waitingForStream()
            ? "Waiting for stream cursor timed out" : "Windows control could not capture the pointer");
        return handoff.cancel();
    }
    if (phase==Phase::Remote) handoff.input({{"op","keep"}});
}

bool PointerController::receive(const QJsonObject& m) {
    const auto op = m["op"].toString();
    const auto token = m["turn"].toInteger();
    if (op=="entered" || op=="alive") {
        const auto role = m["role"].toString();
        if (op=="entered") {
            if (handoff.entered(token, role)) accepted();
        } else if (handoff.phase()==Phase::Remote && handoff.matches(token,role)) lastReply.restart();
    } else if (op=="returned") {
        if (token==handoff.turn() && handoff.phase()==Phase::Parking && m.contains("parked") && !m["parked"].toBool())
            report(QString("Windows released without parking turn=%1").arg(token));
        handoff.parked(token);
    } else if (op=="leave") {
        if (!m.contains("turn") || token==handoff.turn()) handoff.cancel();
    } else if (op=="clicked") {
        const auto result = clicks.confirm(m["click"].toInteger(), token, nowUs());
        if (result && (!measuredClick || result->queuedUs + result->roundTripUs >= 50000)) {
            measuredClick = true;
            report(QString("Secondary click queue=%1 us roundtrip=%2 us").arg(result->queuedUs).arg(result->roundTripUs));
        }
    } else return false;
    return true;
}

void PointerController::accepted() {
    lastReply.restart();
    const auto current = desk::displayAt(handoff.layout(), desktopPointer());
    report(QString("Windows focus acknowledged · key=%1 hideRequested=%2 relative=%3 exclusive=%4 onOrigin=%5 from=%6 frontmost=%7 to=%8 turn=%9 entryMs=%10 boundary=%11")
         .arg(focus.key()).arg(focus.hidden()).arg(focus.relative()).arg(focus.exclusive())
         .arg(current>=0 && current==handoff.source()).arg(handoff.role(handoff.source()))
         .arg(focus.foreground()).arg(activeRole()).arg(handoff.turn()).arg(started.elapsed()).arg(intercepted));
}

void PointerController::report(QString text) {
    QMetaObject::invokeMethod(this, [this,text=std::move(text)] { trace(text); }, Qt::QueuedConnection);
}
} // namespace wd
