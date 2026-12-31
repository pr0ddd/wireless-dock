// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <windows.h>
#include <dwmapi.h>
#include <shellscalingapi.h>
#include <algorithm>

namespace wd::desk {

struct AppWindow {
    HWND handle = nullptr;
    DWORD process = 0;
    DWORD thread = 0;

    static AppWindow from(HWND hwnd) {
        if (!hwnd || !IsWindowVisible(hwnd) || IsIconic(hwnd) || GetAncestor(hwnd,GA_ROOT)!=hwnd ||
            hwnd==GetShellWindow() || hwnd==GetDesktopWindow() || GetWindow(hwnd,GW_OWNER)) return {};
        const auto ex = GetWindowLongPtrW(hwnd,GWL_EXSTYLE);
        const auto style = GetWindowLongPtrW(hwnd,GWL_STYLE);
        if ((ex & (WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE)) || (style & (WS_CHILD|WS_DISABLED)) ||
            (!(style & WS_THICKFRAME) && (style & WS_CAPTION)!=WS_CAPTION)) return {};
        DWORD pid = 0, hidden = 0;
        const auto tid = GetWindowThreadProcessId(hwnd,&pid);
        if (!tid || !pid || pid==GetCurrentProcessId() || IsHungAppWindow(hwnd) ||
            FAILED(DwmGetWindowAttribute(hwnd,DWMWA_CLOAKED,&hidden,sizeof(hidden))) || hidden) return {};
        return {hwnd,pid,tid};
    }

    bool valid() const {
        const auto current = from(handle);
        return handle && current.process==process && current.thread==thread;
    }

    HMONITOR display() const { return MonitorFromWindow(handle,MONITOR_DEFAULTTONULL); }
    static UINT dpi(HMONITOR monitor) {
        UINT x=0,y=0;
        return SUCCEEDED(GetDpiForMonitor(monitor,MDT_EFFECTIVE_DPI,&x,&y)) && x ? x : 96;
    }

    bool moveTo(HMONITOR destination) const {
        if (!destination || !valid()) return false;
        const auto source = display();
        if (!source || source==destination) return false;
        MONITORINFO screen{sizeof(MONITORINFO)};
        WINDOWPLACEMENT placement{sizeof(WINDOWPLACEMENT)};
        if (!GetMonitorInfoW(destination,&screen) || !GetWindowPlacement(handle,&placement)) return false;
        const auto& work = screen.rcWork;
        const auto width = work.right-work.left, height = work.bottom-work.top;
        if (width <= 0 || height <= 0) return false;
        const auto fromDpi = dpi(source), toDpi = dpi(destination);
        const auto& normal = placement.rcNormalPosition;
        const LONG w = (std::min)(width,LONG(MulDiv(normal.right-normal.left,toDpi,fromDpi)));
        const LONG h = (std::min)(height,LONG(MulDiv(normal.bottom-normal.top,toDpi,fromDpi)));
        if (w <= 0 || h <= 0) return false;
        // WINDOWPLACEMENT uses workspace coordinates for ordinary top-level windows.
        const LONG x = screen.rcMonitor.left+(width-w)/2;
        const LONG y = screen.rcMonitor.top+(height-h)/2;
        const bool maximize = IsZoomed(handle);
        placement.rcNormalPosition = {x,y,x+w,y+h};
        placement.ptMaxPosition = {-1,-1};
        placement.flags = WPF_ASYNCWINDOWPLACEMENT;
        placement.showCmd = SW_SHOWNOACTIVATE;
        if (!valid() || display()!=source || !SetWindowPlacement(handle,&placement)) return false;
        if (!maximize) return true;
        placement.showCmd = SW_SHOWMAXIMIZED;
        return SetWindowPlacement(handle,&placement);
    }
};

} // namespace wd::desk
