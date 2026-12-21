// SPDX-License-Identifier: GPL-3.0-only
#include <wd/monitor_brightness.hpp>
#include "ddc.hpp"
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QPromise>
#include <QScreen>
#include <QThreadPool>
#include <QTimer>
#include <deque>
#ifdef Q_OS_WIN
#include <windows.h>
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
#include <QtGui/qscreen_platform.h>
#endif
#endif

namespace wd {
namespace {
using namespace ddc;
Binding screenBinding(QScreen* screen) {
#ifdef Q_OS_WIN
    if (!screen) return {};
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    auto* native = screen->nativeInterface<QNativeInterface::QWindowsScreen>();
    HMONITOR h = native ? native->handle() : nullptr;
#else
    // Older Qt scales logical sizes on Windows but keeps physical origins.
    const auto origin = screen->geometry().topLeft();
    HMONITOR h = MonitorFromPoint(POINT{origin.x(), origin.y()}, MONITOR_DEFAULTTONULL);
#endif
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!h || !GetMonitorInfoW(h, &info)) return {};
#if QT_VERSION < QT_VERSION_CHECK(6, 7, 0)
    if (origin != QPoint(info.rcMonitor.left, info.rcMonitor.top)) return {};
#endif
    return {QString::fromWCharArray(info.szDevice).toUpper(), reinterpret_cast<quintptr>(h), {}};
#else
    Q_UNUSED(screen)
    return {};
#endif
}

Binding resolve(const QString& name, const QList<QScreen*>& screens) {
    if (name.isEmpty()) return {};
    Binding result;
    for (auto* screen : screens) {
        const auto candidate = screenBinding(screen);
        if (candidate.gdi.isEmpty()) continue;
        if (candidate.gdi != name.toUpper() && screen->name() != name) continue;
        if (result.monitor) return {}; // duplicated friendly name, no guessing
        result = candidate;
    }
    return result;
}
} // namespace

struct MonitorBrightness::State {
    MonitorBrightness* owner;
    Token active = std::make_shared<std::atomic_bool>(true);
    QList<Binding> bindings;
    QList<int> failures;
    std::deque<Command> queue;
    bool running = false;

    explicit State(MonitorBrightness* object) : owner(object) {}
    ~State() { active->store(false); }

    void reset() {
        active->store(false);
        active = std::make_shared<std::atomic_bool>(true);
        bindings.clear();
        failures.clear();
        queue.clear();
    }

    void reject(int track, QString reason) {
        QMetaObject::invokeMethod(owner, [object = owner, generation = active, track, reason] {
            if (generation->load()) Q_EMIT object->failed(track, reason);
        }, Qt::QueuedConnection);
    }

    void pump() {
        if (running || queue.empty()) return;
        const auto command = queue.front();
        queue.pop_front();
        const auto binding = bindings.at(command.track);
        const auto generation = active;
        running = true;
        // The worker has no QObject pointers. Destroying the owner detaches
        // notifications immediately and never waits on the physical monitor.
        auto* watcher = new QFutureWatcher<Result>(owner);
        QObject::connect(watcher, &QFutureWatcher<Result>::finished, owner,
                         [this, watcher, command, generation] {
            watcher->deleteLater();
            running = false;
            if (!generation->load()) return pump();
            const auto response = watcher->result();
            const int track=command.track;
            if (response.verified && response.error.isEmpty()) {
                bindings[command.track] = response.binding;
                failures[track]=0;
                Q_EMIT owner->changed(track, response.level.percent());
            } else {
                // Discard unconfirmed deltas and refresh only the same output.
                // Never replay a command that the monitor might have applied.
                queue.erase(std::remove_if(queue.begin(),queue.end(),[track](const Command& item){
                    return item.track==track;
                }),queue.end());
                bindings[track].lastRead={};
                const int errors=++failures[track];
                if(errors<=4){
                    QTimer::singleShot(400 << (errors-1),owner,[this,generation,track]{
                        if(!generation->load() || !failures.at(track)) return;
                        queue.push_back({track,Action::Read});
                        pump();
                    });
                }
                if(errors>=2 || bindings[track].target.isEmpty())
                    Q_EMIT owner->failed(track, response.error);
            }
            pump();
        });
        auto promise = std::make_shared<QPromise<Result>>();
        promise->start();
        watcher->setFuture(promise->future());
        QThreadPool::globalInstance()->start([promise, generation, command, binding] {
            promise->addResult(execute(binding, command, generation));
            promise->finish();
        });
    }

    void submit(Command command) {
        if (command.track < 0 || command.track >= bindings.size() || !bindings.at(command.track).monitor) {
            reject(command.track, QStringLiteral("Track is not bound to a physical display"));
            return;
        }
        // Keep only the newest slider position per monitor. Collapse repeated
        // key presses while preserving their direction and bounded total.
        for (auto it = queue.rbegin(); it != queue.rend(); ++it) {
            if (it->track != command.track || it->action == Action::Read) continue;
            if (command.action == Action::Absolute) *it = command;
            else if (it->action == Action::Adjust) {
                it->amount = std::clamp(it->amount + command.amount, -100, 100);
            } else {
                it->amount = std::clamp(it->amount + 6 * command.amount, 0, 100);
            }
            return;
        }
        queue.push_back(command);
        pump();
    }
};

MonitorBrightness::MonitorBrightness(QObject* parent) : QObject(parent), d(std::make_unique<State>(this)) {
    if (auto* app = qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
        auto invalidate = [this](QScreen*) {
            if (d->bindings.isEmpty()) return;
            const auto old = d->bindings;
            d->reset();
            for (int i = 0; i < old.size(); ++i)
                if (old.at(i).monitor)
                    d->reject(i, QStringLiteral("Display topology changed. Rebind the session screens."));
        };
        connect(app, &QGuiApplication::screenRemoved, this, invalidate);
        connect(app, &QGuiApplication::screenAdded, this, invalidate);
    }
}
MonitorBrightness::~MonitorBrightness() = default;
QString MonitorBrightness::deviceName(QScreen* screen) { return screenBinding(screen).gdi; }

void MonitorBrightness::setScreens(QStringList deviceNames) {
    d->reset();
    if (deviceNames.isEmpty()) return;
    QList<QScreen*> screens;
    if (qobject_cast<QGuiApplication*>(QCoreApplication::instance())) screens = QGuiApplication::screens();
    const auto selection = [&] {
        QList<Binding> list;
        for (const auto& name : deviceNames) list.append(resolve(name, screens));
        return list;
    }();
    d->bindings = selection;
    d->failures.fill(0,selection.size());
    for (int i = 0; i < selection.size(); ++i) {
        if (deviceNames.at(i).isEmpty()) continue;
        const auto& item = selection.at(i);
        const auto duplicates = std::count_if(selection.begin(), selection.end(),
            [&item](const auto& b) { return item.gdi == b.gdi; });
        if (!item.monitor || duplicates != 1) {
            d->bindings[i] = {};
            d->reject(i, QStringLiteral("Missing or duplicate display. Select a unique GDI device."));
        } else {
            d->queue.push_back({i, Action::Read});
        }
    }
    d->pump();
}

void MonitorBrightness::adjust(int track, int step) {
    if (step) d->submit({track, Action::Adjust, std::clamp(step, -100, 100)});
}
void MonitorBrightness::setPercent(int track, int percent) {
    if (percent < 0 || percent > 100) {
        d->reject(track, QStringLiteral("Brightness percentage must be in the range 0..100"));
        return;
    }
    d->submit({track, Action::Absolute, percent});
}
} // namespace wd
