// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <QByteArray>
#include <QHash>
#include <QKeySequence>
#include <QRect>
#include <QStringList>
#include <functional>
#include <memory>
#include <vector>

class QWindow;

namespace wd::input {

struct Screen {
    QWindow *window; // caller-owned borderless video window
    QRect host;      // CGDisplayBounds in points, top-left origin
    QSize video;     // encoded pixels before presentation rotation, displayed aspect-fit
    int clockwiseDegrees = 0; // 0, 90, 180 or 270, matching the renderer
};

enum class Action { ToggleControl, ToggleConnection, ToggleStats, Settings };

// Construct after QGuiApplication, use and destroy on its thread.
// Each "send" buffer is one ordered, reliable, authenticated control message.
class Client final {
public:
    Client(std::function<void(const QByteArray &)> send, std::function<void(Action)> action);
    ~Client();
    void setScreens(const std::vector<Screen> &);
    void setActive(bool); // default off. Call false before destroying windows or closing the connection.
    void setRelative(bool);
    void setLocalCursor(bool); // absolute mode only, disable the captured macOS cursor first
    bool setHotkey(Action, QKeySequence);
    bool setHotkeys(const QStringList &portableText); // in Action order, permits reassigning existing keys
    QStringList hotkeyErrors() const;
    void setRemap(QHash<int, int> windowsVk); // one-step Win32 VK to VK
    void onFocusLost(std::function<void()>); // if installed, deactivates until explicit setActive(true)
private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

#ifdef Q_OS_MACOS
// One per authorized control session. All calls on the same thread.
class Host final {
public:
    Host();
    ~Host();
    void setScreens(const std::vector<QRect> &); // CGDisplayBounds of streamed displays only
    bool handle(const QByteArray &);
    void releaseAll(); // also call on timeout, disconnect or switch to view-only
    static bool permitted(); // preflight, never prompts
private:
    struct Impl;
    std::unique_ptr<Impl> d;
};
#endif

} // namespace wd::input
