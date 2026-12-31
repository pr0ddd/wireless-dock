// SPDX-License-Identifier: GPL-3.0-only
#include <display_flags.hpp>
#include <QGuiApplication>
#include <QWindow>
#include <windows.h>
#include <cstdio>

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    if (app.platformName() != "windows") return 2;
    for (bool display : {false,true,true}) {
        QWindow surface;
        surface.setFlags(wd::displayFlags(display));
        surface.create();
        const auto hwnd = reinterpret_cast<HWND>(surface.winId());
        const auto styles = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        if (!IsWindow(hwnd) || IsWindowVisible(hwnd)) return 3;
        std::printf("%s tool=%d app=%d\n", display ? "stream" : "preview",
                    !!(styles & WS_EX_TOOLWINDOW), !!(styles & WS_EX_APPWINDOW));
        if (display != bool(styles & WS_EX_TOOLWINDOW) || (display && (styles & WS_EX_APPWINDOW))) return 4;
    }
}
