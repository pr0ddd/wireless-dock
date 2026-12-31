// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QWindow>
#include <memory>

namespace wd::render {

struct VideoConfig {
    int codec = 2;  // 1 H.264, 2 HEVC (Annex B), 3 AV1 (low overhead OBU).
    int width = 1920;
    int height = 1080;
    int fps = 60;
    bool headless = false;
    bool software = false;  // Explicit test path only. No fallback.
    QRect previewGeometry{}; // Optional windowed test rectangle in Qt logical units.
    int clockwiseDegrees = 0; // Presentation only, preserves negotiated decode dimensions.
    bool require444 = false;
};

struct Stats {
    quint64 received = 0, decoded = 0, rendered = 0, dropped = 0;
    quint64 bytes = 0;
    double decodeMs = -1, renderMs = -1;  // Last CPU wall time, excludes scanout.
    bool hardware = false;  // Confirmed by a decoded hardware surface.
    QString backend;
    QString pixelFormat;
    bool fullChroma = false;
    QByteArray sampleHash;  // Hex SHA256 of sampled luma, headless only.
    // Cumulative. dropped = queueDrops + waitDrops + replaced + recoveries.
    quint64 queueDrops = 0, waitDrops = 0, replaced = 0;
    quint64 busy = 0, recoveries = 0, idrRequests = 0;
    quint64 beforeGui = 0, beforePresent = 0;
};

// Windowed high-water marks. A stall can be invisible in the last or
// average frame time. Sampling these never resets cumulative counters.
struct Peaks {
    double decodeMs = 0, renderMs = 0, guiMs = 0, queueMs = 0;
    unsigned queued = 0;
};

// Use on the GUI thread. Headless mode also works with QCoreApplication.
class Video final : public QObject {
    Q_OBJECT
public:
    explicit Video(QObject* parent = nullptr);
    ~Video() override;
    bool start(VideoConfig config, QScreen* screen, QString& error, Video* previous = nullptr);
    void stop();
    void detachOutput();
    bool rebindOutput(QScreen* screen);
    void submit(QByteArray data, qint64 ptsUs, bool key);
    QWindow* window() const;
    void showStream(bool viewOnly);
    Stats stats() const;
    Stats takeStats(Peaks& peaks);
Q_SIGNALS:
    void decoded(qint64 ptsUs);
    void error(QString detail);
    void requestIdr();
private:
    struct State;
    std::shared_ptr<State> d;
};

class Audio final : public QObject {
    Q_OBJECT
public:
    explicit Audio(QObject* parent = nullptr);
    ~Audio() override;
    bool start(QString& error, QByteArray outputId = {});
    void stop();
    void submit(QByteArray pcm);  // interleaved stereo PCM, 48 kHz, s16le
    void setVolume(float linear);
    void setMuted(bool muted);
    quint64 droppedFrames() const;
Q_SIGNALS:
    void error(QString detail);
private:
    struct State;
    std::unique_ptr<State> d;
};
} // namespace wd::render
