// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "wd_render.hpp"

struct AVBufferRef;
struct AVFrame;

namespace wd::render {
// D3D11 specifies source coordinates before rotation and destination after it.
inline QRect presentationRect(QSize source, QSize output, int clockwiseDegrees) {
    if (clockwiseDegrees == 90 || clockwiseDegrees == 270) source.transpose();
    const QSize fit = source.scaled(output, Qt::KeepAspectRatio);
    return QRect(QPoint((output.width() - fit.width()) / 2, (output.height() - fit.height()) / 2), fit);
}

enum class Present { Done, Busy, Occluded, Error };
struct Presenter {
    virtual ~Presenter() = default;
    virtual Present present(QWindow& window, AVFrame& frame, QString& error) = 0;
    virtual void detachWindow() {}
};

#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
bool checkDevice(AVBufferRef* device, int codec, QString& backend, QString& error);
#ifdef Q_OS_WIN
bool resetOutput(AVBufferRef* device, Presenter& presenter);
std::unique_ptr<Presenter> nativePresenter(int fps, int clockwiseDegrees);
#else
std::unique_ptr<Presenter> nativePresenter(int fps);
#endif
#endif
} // namespace wd::render
