// SPDX-License-Identifier: GPL-3.0-only
#include "wd_render.hpp"

#include <QAudioDevice>
#include <QAudioSink>
#include <QIODevice>
#include <QMediaDevices>
#include <QTimer>
#include <algorithm>

namespace wd::render {
namespace {
constexpr int frameBytes = 4;
constexpr int framesPerMs = 48;
constexpr int maxPending = 30 * framesPerMs * frameBytes;
}

struct Audio::State {
    std::unique_ptr<QAudioSink> sink;
    QIODevice* out = nullptr; // owned by sink
    QByteArray pending;
    QTimer retry;
    quint64 dropped = 0;
    float volume = 1;
    bool muted = false;

    void pump() {
        if (!out || pending.isEmpty()) return;
        const auto n = std::min(pending.size(), qsizetype(sink->bytesFree()));
        if (n >= frameBytes) {
            qint64 wrote = out->write(pending.constData(), n - n % frameBytes);
            if (wrote < 0) {
                dropped += pending.size() / frameBytes;
                pending.clear();
                return;
            }
            pending.remove(0, wrote);
        }
        if (!pending.isEmpty() && !retry.isActive()) retry.start();
    }
};

Audio::Audio(QObject* parent) : QObject(parent), d(std::make_unique<State>()) {
    d->retry.setTimerType(Qt::PreciseTimer);
    d->retry.setInterval(2);
    d->retry.setSingleShot(true);
    connect(&d->retry, &QTimer::timeout, this, [this] { d->pump(); });
}

Audio::~Audio() { stop(); }

bool Audio::start(QString& error, QByteArray outputId) {
    stop();
    error.clear();
    QAudioDevice device;
    if (outputId.isEmpty()) device = QMediaDevices::defaultAudioOutput();
    else {
        for (const auto& candidate : QMediaDevices::audioOutputs()) {
            if (candidate.id() == outputId) {
                device = candidate;
                break;
            }
        }
    }
    QAudioFormat format;
    format.setSampleRate(48000);
    format.setChannelCount(2);
    format.setSampleFormat(QAudioFormat::Int16);
    if (device.isNull() || !device.isFormatSupported(format)) {
        error = QStringLiteral("Output device unavailable or unsupported stereo s16 / 48000 Hz");
        return false;
    }
    d->sink = std::make_unique<QAudioSink>(device, format);
    d->sink->setVolume(d->muted ? 0 : d->volume);
    d->sink->setBufferSize(16 * framesPerMs * frameBytes);
    d->out = d->sink->start();
    if (!d->out) {
        error = QStringLiteral("Could not start audio sink (%1)").arg(int(d->sink->error()));
        stop();
        return false;
    }
    d->dropped = 0;
    connect(d->sink.get(), &QAudioSink::stateChanged, d->sink.get(), [this](QAudio::State state) {
        if (state == QAudio::StoppedState && d->sink->error() != QAudio::NoError) {
            d->out = nullptr;
            d->retry.stop();
            Q_EMIT this->error(QStringLiteral("Audio sink stopped (%1)").arg(int(d->sink->error())));
        }
    }, Qt::QueuedConnection);
    return true;
}

void Audio::stop() {
    d->retry.stop();
    d->out = nullptr;
    if (d->sink) d->sink->reset();
    d->sink.reset();
    d->pending.clear();
}

void Audio::submit(QByteArray pcm) {
    if (!d->out || pcm.size() % frameBytes != 0 || pcm.isEmpty()) return;
    if (pcm.size() > maxPending) {
        d->dropped += (pcm.size() - maxPending) / frameBytes;
        pcm = pcm.last(maxPending);
    }
    d->pending.append(pcm);
    if (const auto extra = d->pending.size() - maxPending; extra > 0) {
        // Keep the sample boundary even after a short write by the audio backend.
        const auto wholeFrames = (extra + frameBytes - 1) / frameBytes;
        d->pending.remove(0, wholeFrames * frameBytes);
        d->dropped += wholeFrames;
    }
    d->pump();
}

void Audio::setVolume(float linear) {
    d->volume = std::clamp(linear, 0.f, 1.f);
    if (d->sink && !d->muted) d->sink->setVolume(d->volume);
}
void Audio::setMuted(bool muted) {
    d->muted = muted;
    if (d->sink) d->sink->setVolume(muted ? 0 : d->volume);
}
quint64 Audio::droppedFrames() const { return d->dropped; }
} // namespace wd::render
