// SPDX-License-Identifier: GPL-3.0-only
#include "windows_desktop.hpp"
#include <windows.h>
#include <wtsapi32.h>
#include <algorithm>
#include <cstring>

namespace wd {
namespace {
bool interactiveDesktop() {
    DWORD session = 0;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session) ||
        session != WTSGetActiveConsoleSessionId()) return false;
    HDESK desktop = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!desktop) return false;
    wchar_t name[128]{};
    DWORD size = 0;
    const bool ready = GetUserObjectInformationW(desktop, UOI_NAME, name, sizeof(name), &size)
                       && !_wcsicmp(name, L"Default");
    CloseDesktop(desktop);
    return ready;
}

bool sessionLocked() {
    LPWSTR raw = nullptr;
    DWORD bytes = 0;
    if (!WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION,
                                     WTSSessionInfoEx, &raw, &bytes)) return false;
    const auto info = reinterpret_cast<const WTSINFOEXW*>(raw);
    const bool locked = info && bytes >= sizeof(WTSINFOEXW) && info->Level == 1
                        && info->Data.WTSInfoExLevel1.SessionFlags == WTS_SESSIONSTATE_LOCK;
    WTSFreeMemory(raw);
    return locked;
}
}

WindowsDesktop::WindowsDesktop() {
    setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
    retry.setSingleShot(true);
    connect(&retry, &QTimer::timeout, this, &WindowsDesktop::refresh);
}

WindowsDesktop::~WindowsDesktop() {
    if (displayNotification) UnregisterPowerSettingNotification(displayNotification);
    if (subscribed) WTSUnRegisterSessionNotification(reinterpret_cast<HWND>(listener));
    requestPower(false);
}

void WindowsDesktop::start() {
    listener = winId();
    displayNotification = RegisterPowerSettingNotification(reinterpret_cast<HWND>(listener),
                                                             &GUID_CONSOLE_DISPLAY_STATE, DEVICE_NOTIFY_WINDOW_HANDLE);
    refresh();
}

bool WindowsDesktop::readyForInput() {
    if (available && !interactiveDesktop()) update(false);
    return available;
}

void WindowsDesktop::refresh() {
    if (!subscribed) {
        subscribed = WTSRegisterSessionNotification(reinterpret_cast<HWND>(listener),
                                                     NOTIFY_FOR_THIS_SESSION);
        if (!subscribed && delay == 100) {
            const auto code = GetLastError();
            emit diagnostic(QString("Waiting for Windows session notifications (%1)").arg(code));
        }
        blocked = sessionLocked();
    }
    update(!blocked && !suspended && interactiveDesktop());
}

void WindowsDesktop::update(bool ready) {
    // A session unlock can arrive before the default input desktop is accessible.
    if (!subscribed || (!ready && !blocked && !suspended)) {
        if (!retry.isActive()) retry.start(delay);
        delay = std::min(delay * 2, 2000);
    } else {
        retry.stop();
        delay = 100;
    }
    if (available == ready) return;
    available = ready;
    emit availabilityChanged(ready);
}

bool WindowsDesktop::nativeEvent(const QByteArray& type, void* message, qintptr* result) {
    const auto msg = static_cast<MSG*>(message);
    if (listener && msg->message == WM_WTSSESSION_CHANGE) {
        switch (msg->wParam) {
        case WTS_CONSOLE_DISCONNECT:
        case WTS_SESSION_LOGOFF:
        case WTS_SESSION_LOCK:
            blocked = true;
            break;
        case WTS_CONSOLE_CONNECT:
        case WTS_SESSION_LOGON:
            blocked = sessionLocked();
            break;
        case WTS_SESSION_UNLOCK:
            blocked = false;
            break;
        }
        refresh();
    } else if (listener && msg->message == WM_POWERBROADCAST) {
        switch (msg->wParam) {
        case PBT_POWERSETTINGCHANGE: {
            auto* change = reinterpret_cast<const POWERBROADCAST_SETTING*>(msg->lParam);
            if (change && change->PowerSetting == GUID_CONSOLE_DISPLAY_STATE && change->DataLength == sizeof(DWORD)) {
                DWORD level = 0;
                std::memcpy(&level, change->Data, sizeof(level));
                displaysOff = level == 0;
                const auto state = level == 0 ? "off" : level == 1 ? "on" : level == 2 ? "dim" : "unknown";
                emit diagnostic(QString("Console display %1, presentation request=%2")
                                .arg(state).arg(bool(power || previousExecutionState)));
            }
            break;
        }
        case PBT_APMSUSPEND:
            suspended = true;
            refresh();
            break;
        case PBT_APMRESUMEAUTOMATIC:
        case PBT_APMRESUMESUSPEND:
        case PBT_APMRESUMECRITICAL: {
            // User-initiated sleep can invalidate a request even if suspend was missed.
            const bool renew = available && (power || previousExecutionState);
            if (renew) requestPower(false);
            suspended = false;
            blocked = sessionLocked();
            refresh();
            if (renew && available) requestPower(true);
            break;
        }
        }
    }
    return QWindow::nativeEvent(type, message, result);
}

void WindowsDesktop::wakeDisplays() {
    if (!displaysOff || !available) return;
    const bool requested = SetThreadExecutionState(ES_DISPLAY_REQUIRED) != 0;
    emit diagnostic(requested ? "Requested display wake before connection" : "Display wake request failed");
}

void WindowsDesktop::requestPower(bool active) {
    if (!active) {
        if (power) {
            PowerClearRequest(power, PowerRequestDisplayRequired);
            PowerClearRequest(power, PowerRequestSystemRequired);
            CloseHandle(power);
            power = nullptr;
        }
        if (previousExecutionState) {
            SetThreadExecutionState(ES_CONTINUOUS | previousExecutionState);
            previousExecutionState = 0;
        }
        return;
    }
    if (power || previousExecutionState) return;
    // A continuous request holds the display. Start with one activity pulse
    // for a desktop that was already idle when the remote session started.
    SetThreadExecutionState(ES_DISPLAY_REQUIRED);
    wchar_t reason[] = L"Wireless Dock is presenting displays";
    REASON_CONTEXT context{};
    context.Version = POWER_REQUEST_CONTEXT_VERSION;
    context.Flags = POWER_REQUEST_CONTEXT_SIMPLE_STRING;
    context.Reason.SimpleReasonString = reason;
    const auto handle = PowerCreateRequest(&context);
    if (handle != INVALID_HANDLE_VALUE) {
        if (PowerSetRequest(handle, PowerRequestDisplayRequired)) {
            if (PowerSetRequest(handle, PowerRequestSystemRequired)) {
                power = handle;
                return;
            }
            PowerClearRequest(handle, PowerRequestDisplayRequired);
        }
        CloseHandle(handle);
    }
    previousExecutionState = SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED);
    emit diagnostic(previousExecutionState ? "Using fallback display power request" : "Display power request failed");
}
}
