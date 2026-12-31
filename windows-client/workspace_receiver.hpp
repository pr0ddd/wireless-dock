// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "client.hpp"
#include "exchange.hpp"
#include "native_input.hpp"
#include "receiver_turn.hpp"
#include "windows_desktop.hpp"
#include "window_mover.hpp"
#include "native_scroll.hpp"
#include <wd_ui.hpp>
#include <QCursor>
#include <QElapsedTimer>
#include <QPointer>
#include <QSettings>
#include <QTimer>

namespace wd::desk {
class Receiver final : public QObject {
    using Ticket = ReceiverTurn::Ticket;
    using WireId = ReceiverTurn::WireId;
    using Phase = ReceiverTurn::Phase;

    struct Output {
        QString role;
        QPointer<QScreen> screen;
    };
    struct Return {
        Ticket ticket;
        bool reply;
        bool copy;
        qint64 started;
        QString summary;
        QString first;
    };

public:
    std::function<void(QString)> diagnostics;

    Receiver(Client& c, ui::Panel& p, WindowsDesktop& system)
        : client(c), panel(p), desktop(system),
          exchange([this](auto m){ return client.sendDesk(m); }), shelf(exchange, "Mac") {
        clock.start();
        windows.allowed = [this] { return turn.confirmed() && ready() && !input.dragging(); };
        windows.moved = [this](bool automatic) {
            if (diagnostics) diagnostics(automatic ? "Window followed launch" : "Window moved by shortcut");
        };
        connect(&client, &Client::online, this, [this] {
            presenting = false;
            turn.newSession();
            detach();
        });
        connect(&client, &Client::presentationChanged, this, [this](bool visible) {
            presenting = visible;
            if (!visible) invalidate();
        });
        connect(&client, &Client::deskReleased, this, [this]{ invalidate(); });
        connect(&client, &Client::deskMessage, this, &Receiver::receive);
        connect(&client, &Client::selectedOutputRemoved, this, [this] {
            if (client.supportsUpdates() && outputs.isEmpty()) requestSetup();
        });
        connect(&client, &Client::applied, this, [this]{ if (resetPending) requestSetup(); });
        connect(&panel, &ui::Panel::workspacePermissionChanged, this, [this]{
            interrupt();
            requestSetup();
        });
        auto motion = [this]{shelf.setMotion(panel.draft()["motion"].toBool());};
        motion();
        connect(&panel,&ui::Panel::draftChanged,this,motion);
        exchange.clipboardRevision = []{ return quint64(GetClipboardSequenceNumber()); };
        exchange.notify = [this](QString text) {
            auto r = currentScreen();
            if (r.isEmpty() && !outputs.isEmpty() && outputs.front().screen)
                r = outputs.front().screen->geometry();
            shelf.message(text, r);
        };
        connect(&drag, &QTimer::timeout, this, [this]{
            if (ready() && exchange.available())
                shelf.updateDrag(input.pressed(0) || (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0, currentScreen());
        });
    }
    ~Receiver() override { invalidate(); }

    void setDesktopAvailable(bool available) {
        if (available) return requestSetup();
        interrupt();
        if (presenting && client.running())
            client.sendDesk({{"op","available"},{"input",false},{"sharing",false},{"locked",true}});
    }

private:
    Client& client;
    ui::Panel& panel;
    WindowsDesktop& desktop;
    ReceiverTurn turn;
    NativeInput input;
    NativePointer pointer;
    WindowMover windows{client};
    NativeScroll scroll;
    Exchange exchange;
    DropShelf shelf;
    QList<Output> outputs;
    QTimer drag;
    QElapsedTimer clock;
    qint64 started = 0;
    bool presenting = false;
    bool resetPending = false;
    bool sharing = false;

    bool ready() { return presenting && client.running() && desktop.readyForInput(); }

    void requestSetup() {
        resetPending = ready();
        if (!resetPending || client.applying()) return;
        resetPending = false;
        client.sendDesk({{"op","reset"}});
    }

    void detach() {
        scroll.reset();
        windows.cancel();
        resetPending = sharing = false;
        drag.stop();
        input.release(desktop.readyForInput());
        pointer = {};
        outputs.clear();
        shelf.dismiss();
        exchange.reset();
    }

    void invalidate() {
        turn.disable();
        detach();
    }

    void interrupt() {
        const bool owned = turn.ownsPointer();
        const qint64 id = turn.ticket().id;
        invalidate();
        if (owned) client.sendDesk({{"op","leave"},{"turn",id}});
    }

    QList<Output> authorizedOutputs() const {
        QList<Output> list;
        const auto rows = panel.settings()["monitors"].toList();
        for (int i = 0; i < client.screenCount(); ++i) {
            auto* screen = client.outputScreen(i);
            if (!screen) continue;
            const auto role = client.screenRole(i);
            for (const auto& item : rows) {
                const auto row = item.toMap();
                if (row["role"] == role && row["enabled"].toBool() && row["source"] == "windows" &&
                    row["macInput"].toBool() && row["screen"].toString() == screen->name()) {
                    list.append(Output{role, screen});
                    break;
                }
            }
        }
        return list;
    }

    void setup(WireId id, const QJsonObject& m) {
        QSettings prefs;
        const auto peer = prefs.value("trusted").toByteArray();
        const bool allowed = !peer.isEmpty() && prefs.value("workspacePeer").toByteArray() == peer;
        auto next = allowed && ready() ? authorizedOutputs() : QList<Output>{};
        if (!turn.setup(id, int(next.size()))) return;
        const auto binding = turn.ticket();
        detach();
        if (!turn.current(binding)) return;
        outputs = std::move(next);
        sharing = !outputs.isEmpty() && prefs.value("sharingPeer").toByteArray() == peer;
        exchange.enable(sharing && m["clipboard"].toBool(), sharing && m["files"].toBool());
        if (exchange.available()) drag.start(40);
        const bool pan = !outputs.isEmpty() && scroll.available();
        client.sendDesk({{"op","available"},{"input",!outputs.isEmpty()},{"sharing",sharing},{"panVersion",pan?1:0},
                         {"windowMoveVersion",1},{"locked",!desktop.isAvailable()}});
    }

    QRect currentScreen() const {
        const auto p = QCursor::pos();
        for (const auto& output : outputs)
            if (output.screen && output.screen->geometry().contains(p)) return output.screen->geometry();
        return {};
    }

    int findOutput(const QJsonValue& role) const {
        for (int i = 0; i < outputs.size(); ++i)
            if (role == outputs[i].role) return i;
        return -1;
    }

    void enter(WireId id, const QJsonObject& m) {
        const int selected = input.dragging() ? -1 : findOutput(m["role"]);
        const auto action = turn.enter(id, selected, clock.elapsed());
        if (action == ReceiverTurn::Entry::Ignore) return;
        scroll.interrupt();
        windows.cancel();
        const auto t = turn.ticket();
        if (action == ReceiverTurn::Entry::Reject) {
            input.release(true);
            pointer = {};
            client.sendDesk({{"op","leave"},{"turn",qint64(t.id)}});
            return;
        }
        const bool first = action == ReceiverTurn::Entry::Start;
        if (first) started = clock.elapsed();
        if (!pointer.position(outputs[selected].screen, m, NativePointer::Action::Enter)) return abortTurn();
        if (first) exchange.baseline();
        confirm(t);
    }

    void confirm(Ticket t) {
        if (!turn.in(t, Phase::Entering) || !ready()) return;
        const auto& output = outputs[turn.output()];
        if (!output.screen) return abortTurn();
        if (pointer.visibleAtTarget()) {
            if (!turn.confirm(t, clock.elapsed())) return;
            client.sendDesk({{"op","entered"},{"role",output.role},{"turn",qint64(t.id)}});
            return checkTimeout(t);
        }
        const auto delay = turn.nextCheck(t, clock.elapsed());
        if (!delay) return abortTurn();
        QTimer::singleShot(delay, Qt::PreciseTimer, this, [this,t]{ confirm(t); });
    }

    void checkTimeout(Ticket t) {
        const auto ms = turn.watchdog(t, clock.elapsed());
        if (ms < 0) return;
        if (!ms) {
            if (ready()) abortTurn();
            return;
        }
        QTimer::singleShot(ms, Qt::PreciseTimer, this, [this,t]{ checkTimeout(t); });
    }

    void abortTurn() { leave(turn.ticket().id, false, true); }

    void leave(WireId id, bool copy, bool failed = false) {
        const auto now = clock.elapsed();
        const bool confirmed = turn.confirmed();
        if (!turn.leave(id, now)) return;
        scroll.interrupt();
        windows.cancel();
        const auto t = turn.ticket();
        input.release(true);
        const auto summary = QString("Windows control %1 ms moves=%2 native=%3 panUsedInSession=%4 wheelUsedInSession=%5")
                             .arg(now-started).arg(pointer.moves()).arg(confirmed)
                             .arg(scroll.usedTouchpad()).arg(scroll.usedWheel());
        const auto status = pointer.park(client, outputs[turn.output()].screen);
        pointer = {};
        if (failed) client.sendDesk({{"op","leave"},{"turn",qint64(t.id)}});
        finish({t, !failed && id.has_value(), copy && sharing, now, summary, {}}, status);
    }

    void finish(Return request, const NativePointer::Parking& result) {
        if (!turn.in(request.ticket, Phase::Returning)) return;
        if (result.pending) {
            const auto delay = turn.nextCheck(request.ticket, clock.elapsed());
            if (delay) {
                if (request.first.isEmpty()) request.first = result.reason;
                QTimer::singleShot(delay, Qt::PreciseTimer, this, [this,request,landing=*result.pending] {
                    if (!turn.in(request.ticket, Phase::Returning) || !ready()) return;
                    finish(request, NativePointer::verify(client, landing, NativePointer::Check::Retry));
                });
                return;
            }
        }
        if (!turn.finish(request.ticket)) return;
        if (request.reply)
            client.sendDesk({{"op","returned"},{"turn",qint64(request.ticket.id)},{"parked",result.parked}});
        if (request.copy && turn.current(request.ticket) && sharing && ready()) exchange.pushClipboard();
        if (!diagnostics) return;
        auto log = request.summary + QString(" parked=%1 park=%2 turn=%3")
                   .arg(result.parked).arg(result.reason).arg(qint64(request.ticket.id));
        if (!request.first.isEmpty())
            log += QString(" recheck=%1ms first=%2").arg(clock.elapsed()-request.started).arg(request.first);
        diagnostics(log);
    }

    void receive(const QJsonObject& m) {
        if (!presenting || !client.running()) return;
        const auto op = m["op"].toString();
        const WireId id = m.contains("turn") ? WireId{m["turn"].toInteger(-1)} : std::nullopt;
        if (op == "setup") return setup(id, m);
        if (outputs.isEmpty() || !ready()) return;
        if (op == "enter") return enter(id, m);
        if (op == "leave") return leave(id, m["copy"].toBool());
        if (op != "keep" && op != "move" && op != "key" && op != "wheel" && op != "button" &&
            op != "windowHere") {
            if (sharing && op == "clipboard") exchange.pushClipboard(true);
            else if (sharing) exchange.receive(m);
            return;
        }
        const int selected = findOutput(m["role"]);
        if (!turn.accept(id, selected, clock.elapsed())) return;
        const auto& output = outputs[selected];
        if (!output.screen) return abortTurn();
        const qint64 token = turn.ticket().id;
        if (op == "keep") {
            client.sendDesk({{"op","alive"},{"role",output.role},{"turn",token}});
        } else if (op == "move") {
            if (!pointer.position(output.screen, m, NativePointer::Action::Move)) abortTurn();
        } else if (op == "key") {
            if (m["down"].toBool()) windows.cancel();
            if (!m["down"].isBool() || !input.key(output.screen, m["vk"].toInt(), m["down"].toBool())) abortTurn();
        } else if (op == "windowHere") {
            if (id) windows.bring(output.screen);
        } else if (op == "wheel") {
            if (!scroll.deliver(m)) abortTurn();
        } else if (op == "button") {
            const int code = m["button"].toInt(-1);
            const bool down = m["down"].toBool();
            if (!m["down"].isBool() || code < 0 || code > 4) return abortTurn();
            if (input.pressed(code) == down) return;
            if (down && !pointer.position(output.screen, m, NativePointer::Action::Press)) return abortTurn();
            if (down) {
                scroll.interrupt();
                if (!code && id && m["openHere"].toBool() && !input.dragging()) windows.press(output.screen);
                else windows.cancel();
            }
            if (!input.button(code, down)) return abortTurn();
            if (!code && !down) windows.release();
            if (code == 1 && !down && m["click"].toInteger() > 0)
                client.sendDesk({{"op","clicked"},{"turn",token},{"click",m["click"].toInteger()}});
        }
    }
};
}
