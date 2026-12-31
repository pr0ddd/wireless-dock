// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QTimer>
#include <QWindow>

namespace wd {
class WindowsDesktop final : public QWindow {
    Q_OBJECT
public:
    WindowsDesktop();
    ~WindowsDesktop() override;
    void start();
    bool isAvailable() const { return available; }
    bool readyForInput();
    void wakeDisplays();
    void requestPower(bool active);
signals:
    void availabilityChanged(bool available);
    void diagnostic(QString message);
protected:
    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override;
private:
    void refresh();
    void update(bool ready);
    QTimer retry;
    int delay = 100;
    WId listener = 0;
    bool subscribed = false;
    bool blocked = false;
    bool suspended = false;
    bool available = true;
    bool displaysOff = false;
    void* displayNotification = nullptr;
    void* power = nullptr;
    quint32 previousExecutionState = 0;
};
}
