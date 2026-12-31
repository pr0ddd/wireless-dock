// SPDX-License-Identifier: GPL-3.0-only
// Read Moonlight's checked-in decoder fixtures directly, without SDL or networking.
#include "presenter.hpp"
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDebug>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QGuiApplication>
#include <QRegularExpression>
#include <QScreen>
#include <QThread>
#include <QTimer>
#include <array>
#include <cstring>

using namespace wd::render;

static QByteArray accessUnit(int number) {
    QFile file(QString::fromUtf8(WD_VECTORS_PATH));
    if (!file.open(QFile::ReadOnly)) return {};
    QByteArray text = file.readAll();
    const QByteArray name = number == 1 ? "k_H264TestFrame" : number == 2 ? "k_HEVCMainTestFrame" : "k_AV1Main8TestFrame";
    auto start = text.indexOf(name);
    if (start < 0) return {};
    auto end = text.indexOf("};", start);
    if (end < 0) return {};
    QByteArray out;
    QRegularExpression bytes(QStringLiteral("0x([A-Fa-f0-9]{2})"));
    const QString body = QString::fromLatin1(text.mid(start, end - start));
    auto match = bytes.globalMatch(body);
    while (match.hasNext()) out.append(char(match.next().captured(1).toInt(nullptr, 16)));
    // Remove the fixture's zero padding after the AV1 temporal unit.
    if (number == 3 && out.endsWith(QByteArray(8, char(0)))) out.chop(8);
    return out;
}

// A static desktop may not send another packet to wake a throttled IDR
// request. Exercise real Qt timers without a display server, network or GPU.
static int deferredIdr(QCoreApplication& app) {
    const auto unit = accessUnit(1);
    Video video;
    QString error;
    if (unit.isEmpty() || !video.start({1, 1280, 720, 120, true, true}, nullptr, error)) {
        qCritical() << "Cannot start H.264 fixture" << error;
        return 20;
    }
    int requests = 0;
    bool quiet = false;
    bool decoded = false;
    QElapsedTimer clock;
    auto finish = [&] {
        if (!decoded || !quiet) return;
        const auto s = video.stats();
        qInfo() << "IDR requests" << requests << "received" << s.received
                << "decoded" << s.decoded << "wait drops" << s.waitDrops;
        const bool ok = requests == 2 && s.idrRequests == 2 && s.received == 8 &&
                        s.waitDrops == 7 && s.dropped == 7 && s.decoded == 1 &&
                        !s.queueDrops && !s.recoveries && !s.replaced && !s.busy &&
                        !s.hardware && !s.rendered && s.sampleHash.size() == 64;
        app.exit(ok ? 0 : 21);
    };
    QObject::connect(&video, &Video::error, &app, [&](QString message) {
        qCritical() << message;
        app.exit(22);
    });
    QObject::connect(&video, &Video::decoded, &app, [&](qint64 pts) {
        if (pts != 7 || decoded) return app.exit(23);
        decoded = true;
        finish();
    });
    QObject::connect(&video, &Video::requestIdr, &app, [&] {
        if (++requests == 1) {
            clock.start();
            // The key bit is transport metadata. These units must be discarded
            // before decoding, and coalesce into exactly one trailing request.
            for (int i = 1; i <= 5; ++i) video.submit(unit, i, false);
            return;
        }
        // The host ignores requests inside 120 ms. The client's current
        // 135 ms cooldown leaves headroom. Allow a slow CI timer to fire late.
        qInfo() << "IDR request" << requests << "at" << clock.elapsed() << "ms";
        if (requests != 2 || clock.elapsed() < 120) return app.exit(24);

        // Arm another trailing request, then supply the real IDR immediately.
        // Drain only the posted scheduling callback, without waiting on timers
        // or relying on a race between a sleep and the decoder thread.
        video.submit(unit, 6, false);
        QCoreApplication::sendPostedEvents(&video, QEvent::MetaCall);
        video.submit(unit, 7, true);
        QTimer::singleShot(220, Qt::PreciseTimer, &video, [&] {
            quiet = true;
            finish();
        });
    });
    QTimer::singleShot(5000, &video, [&] {
        qCritical() << "Timed out waiting for deferred IDR or decode" << requests << decoded;
        app.exit(25);
    });
    video.submit(unit, 0, false);
    return app.exec();
}

static int transferWindow(QScreen* screen) {
    bool hidden = false;
    Video original, next;
    QString error;
    VideoConfig mode{1, 1280, 720, 60, false, true};
    if (!original.start(mode, screen, error)) return 30;
    auto* window = original.window();
    if (!window || !window->isVisible()) return 31;
    QObject::connect(window, &QWindow::visibleChanged, window, [&](bool on) { hidden |= !on; });
    mode.fps = 0;
    if (next.start(mode, screen, error, &original) || original.window() != window) return 32;
    mode.fps = 144;
    const auto unit = accessUnit(1);
    original.submit(unit, 100, true);
    if (!next.start(mode, screen, error, &original) || original.window() || next.window() != window) return 33;
    next.submit(unit, 200, true);
    QElapsedTimer clock;
    clock.start();
    while (!next.stats().rendered && clock.elapsed() < 3000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(1);
    }
    if (hidden || !window->isVisible() || next.stats().rendered != 1 || next.stats().received != 1) return 34;
    return 0;
}

static int rebindOutput(QScreen* screen) {
    QList<qint64> visible;
    QString error;
    Video video;
    const VideoConfig mode{1, 1280, 720, 60, false, true};
    const auto unit = accessUnit(1);
    if (!video.start(mode, screen, error)) return 40;
    QObject::connect(&video, &Video::decoded, &video, [&](qint64 pts) { visible.push_back(pts); });
    QObject::connect(&video, &Video::error, &video, [&](QString why) { error = why; });
    auto* window = video.window();
    const auto initialHandle = window->winId();
    auto wait = [&](auto ready, bool processEvents = true) {
        QElapsedTimer clock;
        clock.start();
        while (!ready() && clock.elapsed() < 3000) {
            if (processEvents) QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
            QThread::msleep(1);
        }
        return ready();
    };
    video.submit(unit, 100, true);
    if (!wait([&]{return video.stats().decoded == 1;}, false)) return 41;
    video.detachOutput();
    qGuiApp->screenRemoved(screen);
    if (window->isVisible() || video.rebindOutput(nullptr) || !video.rebindOutput(screen)) return 42;
    video.showStream(true);
    QCoreApplication::processEvents();
    if (!visible.isEmpty() || !error.isEmpty() || video.stats().rendered || window->winId() != initialHandle) return 43;
    video.submit(unit, 150, false);
    video.submit(unit, 200, true);
    if (!wait([&]{return video.stats().rendered == 1;}) || visible != QList<qint64>{200} ||
        video.stats().waitDrops != 1 || video.stats().received != 3) return 44;
    video.detachOutput();
    window->destroy();
    if (!video.rebindOutput(screen)) return 45;
    video.showStream(true);
    video.submit(unit, 300, true);
    if (!wait([&]{return video.stats().rendered == 2;}) || visible != QList<qint64>{200,300}) return 46;
    QCloseEvent close;
    QCoreApplication::sendEvent(window, &close);
    video.detachOutput();
    if (video.rebindOutput(screen) || !video.start(mode, screen, error)) return 47;
    QCoreApplication::processEvents();
    if (!error.isEmpty() || video.stats().received) return 48;
    return 0;
}

int main(int argc, char** argv) {
    bool visible = false;
    for (int i = 1; i < argc; ++i) visible |= std::strcmp(argv[i], "--show") == 0;
    std::unique_ptr<QCoreApplication> app;
    if (visible) app = std::make_unique<QGuiApplication>(argc, argv);
    else app = std::make_unique<QCoreApplication>(argc, argv);
    const auto args = app->arguments();
    if (args.contains(QStringLiteral("--deferred-idr"))) return deferredIdr(*app);
    const bool software = args.contains(QStringLiteral("--software"));
    const int codec = args.contains(QStringLiteral("--hevc")) ? 2 : 0;
    std::array<Video, 3> videos;
    std::array<VideoConfig, 3> configs;
    std::array<QByteArray, 3> units;
    std::array<qint64, 3> pts{};
    std::array<int, 3> requests{};
    QList<QScreen*> screens;
    if (visible) screens = QGuiApplication::screens();
    const int count = visible ? std::min(int(screens.size()), 3) : 3;
    if (count < 1) return 1;
    if (visible && software && QGuiApplication::platformName() == QStringLiteral("offscreen")) {
        if (const int failure = transferWindow(screens.front())) return failure;
        if (const int failure = rebindOutput(screens.front())) return failure;
    }
    QString error;
    if (presentationRect({1080, 1920}, {1920, 1080}, 90) != QRect(0, 0, 1920, 1080) ||
        presentationRect({1080, 1920}, {1920, 1080}, 270) != QRect(0, 0, 1920, 1080) ||
        presentationRect({1080, 1920}, {1280, 800}, 90) != QRect(0, 40, 1280, 720) ||
        presentationRect({1080, 1920}, {1080, 1920}, 0) != QRect(0, 0, 1080, 1920)) return 13;
    if (videos[0].start({2, 1080, 1920, 60, true, true, {}, 45}, nullptr, error) || error.isEmpty()) return 14;
    if (videos[0].start({4, 1280, 720, 60, true, software}, nullptr, error) || error.isEmpty()) return 2;
    if (videos[0].start({1, 1280, 720, 60, false, software}, nullptr, error) || error.isEmpty()) return 3;
    for (int i = 0; i < count; ++i) {
        auto& video = videos[i];
        configs[i] = {codec ? codec : i + 1, 1280, 720, i == 1 ? 120 : 60, !visible, software};
        units[i] = accessUnit(configs[i].codec);
        if (units[i].isEmpty()) return 4;
        QObject::connect(&video, &Video::error, app.get(), [i](QString detail) {
            qCritical() << "track" << i << detail;
            QCoreApplication::exit(5);
        });
        QObject::connect(&video, &Video::requestIdr, app.get(), [&, i] {
            requests[i]++;
            videos[i].submit(units[i], 1000 + i, true);
        });
        QObject::connect(&video, &Video::decoded, app.get(), [&, i](qint64 time) {
            if (time % 1000 != i || time <= pts[i]) {
                qCritical() << "PTS routed to wrong track" << i << time;
                QCoreApplication::exit(6);
                return;
            }
            pts[i] = time;

        });
        QScreen* screen = visible ? screens[i] : nullptr;
        if (!video.start(configs[i], screen, error)) {
            qCritical() << "start" << i << error;
            return 7;
        }
        if (bool(video.window()) != visible) return 8;
        // A P frame before an IDR must be discarded and trigger a refresh.
        video.submit(units[i], 0, false);
    }
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, app.get(), [&] {
        for (int i = 0; i < count; ++i) {
            auto stats = videos[i].stats();
            if (pts[i] != 1000 + i || (visible && !stats.rendered)) return;
        }
        for (int i = 0; i < count; ++i) {
            auto stats = videos[i].stats();
            qInfo() << "track" << i << stats.backend << "decoded" << stats.decoded
                    << "rendered" << stats.rendered << "dropped" << stats.dropped
                    << "hardware" << stats.hardware << "luma" << stats.sampleHash;
            if (stats.received != 2 || stats.decoded != 1 || stats.dropped != 1 ||
                (!visible && (stats.sampleHash.size() != 64 || stats.rendered != 0)) ||
                stats.hardware == software || requests[i] != 1 || stats.decodeMs < 0) {
                QCoreApplication::exit(9);
                return;
            }
        }
        // Verify stale, queued callbacks cannot leak into a restarted track.
        videos[0].submit(units[0], 42, false);
        videos[0].stop();
        videos[0].stop();
        if (!videos[0].start(configs[0], visible ? screens[0] : nullptr, error)) {
            qCritical() << "restart" << error;
            QCoreApplication::exit(10);
            return;
        }
        if (videos[0].stats().received) {
            QCoreApplication::exit(11);
            return;
        }
        poll.stop();
        QTimer::singleShot(50, app.get(), [&] {
            for (auto& video : videos) video.stop();
            QCoreApplication::quit();
        });
    });
    poll.start(10);
    QTimer::singleShot(5000, app.get(), [&] {
        for (int i = 0; i < count; ++i)
            qCritical() << "Timeout" << i << pts[i] << videos[i].stats().backend << requests[i];
        QCoreApplication::exit(12);
    });
    return app->exec();
}
