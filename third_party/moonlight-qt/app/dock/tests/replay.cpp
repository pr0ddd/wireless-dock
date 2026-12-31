// SPDX-License-Identifier: GPL-3.0-only
// Play three real HEVC elementary streams produced by wd-vt-bench base.
#include <wd_render.hpp>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QScreen>
#include <QSet>
#include <QTimer>
#include <algorithm>
#include <array>
#include <cstring>

extern "C" {
#include <libavcodec/avcodec.h>
}

using namespace wd::render;

struct Packet {
    QByteArray bytes;
    bool key;
};

struct Track {
    Video video;
    VideoConfig mode;
    std::vector<Packet> packets;
    size_t submitted = 0;
    int refresh = 0;
    std::vector<double> times;
    QSet<QByteArray> hashes;

    bool read(const QString& path) {
        QFile file(path);
        if (!file.open(QFile::ReadOnly) || file.size() < 1 || file.size() > 128 * 1024 * 1024) return false;
        QByteArray data = file.readAll();
        const int length = int(data.size());
        data.append(QByteArray(AV_INPUT_BUFFER_PADDING_SIZE, 0));
        auto parser = std::unique_ptr<AVCodecParserContext, decltype(&av_parser_close)>(
            av_parser_init(AV_CODEC_ID_HEVC), av_parser_close);
        auto freeContext = [](AVCodecContext* c) { avcodec_free_context(&c); };
        auto ctx = std::unique_ptr<AVCodecContext, decltype(freeContext)>(
            avcodec_alloc_context3(avcodec_find_decoder_by_name("hevc")), freeContext);
        if (!parser || !ctx) return false;
        int offset = 0;
        for (;;) {
            uint8_t* unit = nullptr;
            int n = 0;
            int r = av_parser_parse2(parser.get(), ctx.get(), &unit, &n,
                                     reinterpret_cast<uint8_t*>(data.data()) + offset, length - offset,
                                     AV_NOPTS_VALUE, AV_NOPTS_VALUE, offset);
            if (r < 0 || (!r && !n && offset < length)) return false;
            if (n > 0) packets.push_back({QByteArray(reinterpret_cast<char*>(unit), n), parser->key_frame == 1});
            if (offset >= length) break;
            offset += r;
        }
        return !packets.empty() && packets.front().key;
    }

    qint64 due() const { return qint64(submitted) * 1000000 / mode.fps; }
    void submit() {
        auto& packet = packets.at(submitted);
        video.submit(packet.bytes, due(), packet.key);
        ++submitted;
    }
    bool report(int n) {
        auto s = video.stats();
        std::sort(times.begin(), times.end());
        auto quantile = [&](int percentile) { return times.empty() ? -1. : times[(times.size() - 1) * percentile / 100]; };
        qInfo().nospace() << "track=" << n << " " << s.backend << " hardware=" << s.hardware
            << " submitted=" << submitted << " decoded=" << s.decoded << " rendered=" << s.rendered
            << " dropped=" << s.dropped << " idr_requests=" << refresh
            << " samples=" << times.size() << " decode_ms_p50=" << quantile(50) << " p95=" << quantile(95)
            << " unique_luma=" << hashes.size();
        return submitted == packets.size() && s.decoded == submitted && s.hardware != mode.software &&
               !refresh && (mode.headless ? hashes.size() > 1 : s.rendered > 0);
    }
};

int main(int argc, char** argv) {
    if (argc < 2) {
        qInfo("wd_render_replay PREFIX [--software] [--preview | --show] [--silent-audio]");
        return 2;
    }
    bool preview = false, full = false;
    for (int i = 2; i < argc; ++i) {
        preview |= std::strcmp(argv[i], "--preview") == 0;
        full |= std::strcmp(argv[i], "--show") == 0;
    }
    const bool visible = preview || full;
    std::unique_ptr<QCoreApplication> app;
    if (visible) app = std::make_unique<QGuiApplication>(argc, argv);
    else app = std::make_unique<QCoreApplication>(argc, argv);
    const auto args = app->arguments();
    const bool audioCheck = args.contains(QStringLiteral("--silent-audio"));
    const bool software = args.contains(QStringLiteral("--software"));
    QList<QScreen*> screens;
    if (visible) screens = QGuiApplication::screens();
    if ((preview && screens.isEmpty()) || (full && screens.size() < 3)) {
        qCritical("Need one screen for --preview or three screens for --show");
        return 2;
    }
    std::array<Track, 3> tracks;
    QString error;
    for (int i = 0; i < 3; ++i) {
        auto& t = tracks[i];
        t.mode = {2, i == 2 ? 1080 : 1920, i == 2 ? 1920 : 1080, i == 1 ? 120 : 60, !visible, software};
        QString path = args.at(1) + QStringLiteral("-%1.es").arg(i);
        if (!t.read(path)) {
            qCritical() << "Cannot parse HEVC track" << path;
            return 3;
        }
        QObject::connect(&t.video, &Video::error, app.get(), [i](QString error) {
            qCritical() << "track" << i << error;
            QCoreApplication::exit(4);
        });
        QObject::connect(&t.video, &Video::requestIdr, app.get(), [&t] { ++t.refresh; });
        QObject::connect(&t.video, &Video::decoded, app.get(), [&t](qint64) {
            auto stats = t.video.stats();
            t.times.push_back(stats.decodeMs);
            if (!stats.sampleHash.isEmpty()) t.hashes.insert(stats.sampleHash);
        });
        if (preview) {
            auto rect = screens.front()->availableGeometry();
            const int width = std::min(rect.width() / 3, 320);
            t.mode.previewGeometry = QRect(rect.x() + i * width, rect.y(), width, width * 9 / 16);
        }
        if (!t.video.start(t.mode, visible ? screens[full ? i : 0] : nullptr, error)) {
            qCritical() << "start" << i << error;
            return 5;
        }
    }
    Audio audio;
    if (audioCheck) {
        audio.setMuted(true);
        if (!audio.start(error)) {
            qCritical() << error;
            return 6;
        }
        QObject::connect(&audio, &Audio::error, app.get(), [](QString why) {
            qCritical() << why;
            QCoreApplication::exit(7);
        });
    }
    const QByteArray silence(480 * 4, char(0));
    qint64 nextAudio = 0;
    QElapsedTimer clock;
    QTimer tick;
    tick.setTimerType(Qt::PreciseTimer);
    qint64 done = -1;
    QObject::connect(&tick, &QTimer::timeout, app.get(), [&] {
        // First frame opens the hardware decoder. Do not mix startup with pacing.
        if (!clock.isValid()) {
            for (auto& track : tracks)
                if (track.times.empty() || (visible && !track.video.stats().rendered)) return;
            clock.start();
        }
        const auto us = clock.nsecsElapsed() / 1000;
        bool sentAll = true;
        for (auto& track : tracks) {
            if (track.submitted < track.packets.size() && us >= track.due()) track.submit();
            sentAll &= track.submitted == track.packets.size();
        }
        if (audioCheck && us >= nextAudio) {
            audio.submit(silence);
            nextAudio += 10000;
        }
        if (sentAll && done < 0) done = us;
        if (done >= 0 && us > done + 200000) {
            tick.stop();
            bool ok = true;
            for (int i = 0; i < 3; ++i) {
                ok &= tracks[i].report(i);
                tracks[i].video.stop();
            }
            if (audioCheck) {
                qInfo() << "Silent 48 kHz stereo output, dropped frames" << audio.droppedFrames();
                audio.stop();
            }
            QCoreApplication::exit(ok ? 0 : 8);
        }
    });
    for (auto& t : tracks) t.submit();
    tick.start(1);
    QTimer::singleShot(45000, app.get(), [&] {
        qCritical("Timed out");
        for (int i = 0; i < 3; ++i) tracks[i].report(i);
        QCoreApplication::exit(9);
    });
    return app->exec();
}
