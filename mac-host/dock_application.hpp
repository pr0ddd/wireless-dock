// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#import <Foundation/Foundation.h>
#include "quick_brightness.hpp"
#include <QApplication>
#include <QFileOpenEvent>
#include <QPointer>
#include <QTimer>

namespace wd {
class DockApplication final : public QApplication {
public:
    using QApplication::QApplication;
    bool pendingBrightness = false;
    QPointer<QuickBrightness> brightness;
    bool event(QEvent* e) override {
        if (e->type() == QEvent::FileOpen &&
            brightnessLink(static_cast<QFileOpenEvent*>(e)->url(),
                           QString::fromNSString(NSBundle.mainBundle.bundleIdentifier))) {
            // Let Control Center finish dismissing before opening a transient popover.
            if (brightness) QTimer::singleShot(180,brightness.data(),&QuickBrightness::show);
            else pendingBrightness=true;
            return true;
        }
        return QApplication::event(e);
    }
};
} // namespace wd
