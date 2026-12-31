// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QObject>
#include <QStringList>
#include <memory>

class QScreen;

namespace wd {
// All public calls run on the GUI thread. DDC/CI work never does.
class MonitorBrightness final : public QObject {
    Q_OBJECT
public:
    explicit MonitorBrightness(QObject* parent = nullptr);
    ~MonitorBrightness() override;

    // Stable for the current desktop topology only. Returns empty on failure.
    static QString deviceName(QScreen* screen);

    // Names in track order. Empty elements are unselected. Call with {} on undock.
    void setScreens(QStringList deviceNames);
    void adjust(int track, int step);
    void setPercent(int track, int percent);

Q_SIGNALS:
    void changed(int track, int percent);
    void signalMode(int track, QString mode);
    void failed(int track, QString why);

private:
    struct State;
    std::unique_ptr<State> d;
};
} // namespace wd
