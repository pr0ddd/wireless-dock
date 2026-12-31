// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtCore/Qt>

namespace wd {
inline Qt::WindowFlags displayFlags(bool fullscreen) {
#ifdef Q_OS_WIN
    if (fullscreen) return Qt::Tool | Qt::FramelessWindowHint;
#else
    Q_UNUSED(fullscreen);
#endif
    return Qt::Window | Qt::FramelessWindowHint;
}
}
