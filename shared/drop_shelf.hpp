// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "drop_visual.hpp"
#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>

namespace wd::desk {
class Exchange;
class DropShelf final : public QWidget {
public:
    DropShelf(Exchange& channel,QString destination);
    void updateDrag(bool dragging,QRect screen);
    void message(QString text,QRect screen);
    void dismiss();
    void setMotion(bool enabled) { frame.animate=enabled; }
    bool acceptingFiles() const { return state==State::Ready; }
protected:
    void dragEnterEvent(QDragEnterEvent*) override;
    void dragMoveEvent(QDragMoveEvent*) override;
    void dragLeaveEvent(QDragLeaveEvent*) override;
    void dropEvent(QDropEvent*) override;
    void paintEvent(QPaintEvent*) override;
    void hideEvent(QHideEvent*) override;
private:
    enum class State { Off, Armed, Waiting, Ready, Closing, Notice };
    void reveal();
    void closeTarget();
    void blockInput(bool blocked);
    void advance();
    Exchange& exchange;
    State state=State::Off;
    DropFrame frame;
    QRect surface;
    QTimer dwell, redraw, lostRelease, notice, pending;
    QElapsedTimer animation, closing;
};
}
