// SPDX-License-Identifier: GPL-3.0-only
#include "drop_shelf.hpp"
#include "exchange.hpp"
#include <QApplication>
#include <QDragEnterEvent>
#include <QFileInfo>
#include <QMimeData>
#include <QPainter>
#include <QScreen>
#include <QWindow>

namespace wd::desk {
namespace {
constexpr int armHeight=DropFrame::height;
constexpr int armWidth=DropFrame::width;
QStringList filesForDrop(const QDropEvent& event) {
    QStringList paths;
    const auto* data=event.mimeData();
    if (!data || !data->hasUrls() || !event.possibleActions().testFlag(Qt::CopyAction)) return {};
    for (const auto& url:data->urls()) {
        if (!url.isLocalFile() || !url.host().isEmpty()) return {};
        const auto path=url.toLocalFile();
        const QFileInfo file(path);
        if (!file.isAbsolute() || file.isSymLink() || !file.isFile() ||
            !file.isReadable() || !Exchange::validName(file.fileName())) return {};
        paths.append(path);
    }
    return paths;
}
QPoint origin(QRect screen, int width) {
    int y=screen.top();
    if (auto* device=QGuiApplication::screenAt(screen.center()))
        y=qMax(y,device->availableGeometry().top());
    return {screen.center().x()-width/2,y};
}
}

DropShelf::DropShelf(Exchange& channel,QString destination)
    : QWidget(nullptr,Qt::Tool|Qt::FramelessWindowHint|Qt::WindowStaysOnTopHint|Qt::WindowDoesNotAcceptFocus),
      exchange(channel) {
    frame.destination=std::move(destination);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_TranslucentBackground);
    setAcceptDrops(true);
    dwell.setSingleShot(true);
    notice.setSingleShot(true);
    pending.setSingleShot(true);
    connect(&pending,&QTimer::timeout,this,[this]{
        frame.transition(DropPhase::Sending,{},font());
        animation.start();
        if (frame.animate) redraw.start(16);
        update();
    });
    lostRelease.setSingleShot(true);
    redraw.setTimerType(Qt::PreciseTimer);
    connect(&dwell,&QTimer::timeout,this,&DropShelf::reveal);
    connect(&redraw,&QTimer::timeout,this,&DropShelf::advance);
    connect(&notice,&QTimer::timeout,this,&DropShelf::closeTarget);
    connect(&lostRelease,&QTimer::timeout,this,&DropShelf::closeTarget);
}

void DropShelf::hideEvent(QHideEvent* event) {
    state=State::Off;
    dwell.stop(); redraw.stop(); lostRelease.stop(); notice.stop(); pending.stop();
    QWidget::hideEvent(event);
}

void DropShelf::dismiss() {
    hide();
    surface={};
}

void DropShelf::blockInput(bool blocked) {
    if (auto* handle=windowHandle())
        handle->setFlag(Qt::WindowTransparentForInput,blocked);
}

void DropShelf::updateDrag(bool dragging,QRect screen) {
    if (state==State::Notice || state==State::Closing) return;
    if (!exchange.available() || screen.isEmpty()) return dismiss();
    if (screen!=surface && state!=State::Off) dismiss();
    if (!dragging) {
        if (state==State::Armed) dismiss();
        else if (state!=State::Off && !lostRelease.isActive()) lostRelease.start(180);
        return;
    }
    lostRelease.stop();
    if (state==State::Waiting || state==State::Ready) return;
    const auto pos=QCursor::pos();
    if (qAbs(pos.x()-screen.center().x())>armWidth || pos.y()>screen.top()+240) {
        if (state==State::Armed) dismiss();
        return;
    }
    if (state==State::Armed) return;
    blockInput(false);
    surface=screen;
    state=State::Armed;
    frame.previous.clear();
    frame.phase=DropPhase::Invite;
    frame.opacity=1;
    setGeometry(QRect(origin(screen,armWidth), QSize(armWidth,armHeight)));
    show();
    update();
}

void DropShelf::dragEnterEvent(QDragEnterEvent* event) {
    if (!exchange.available() || state!=State::Armed) return;
    const auto paths=filesForDrop(*event);
    if (paths.isEmpty()) return;
    frame.count=paths.size();
    state=State::Waiting;
    dwell.start(270);
    event->setDropAction(Qt::CopyAction);
    event->accept();
}

void DropShelf::dragMoveEvent(QDragMoveEvent* event) {
    if (!exchange.available() || (state!=State::Waiting && state!=State::Ready) ||
        !event->possibleActions().testFlag(Qt::CopyAction)) return event->ignore();
    event->setDropAction(Qt::CopyAction);
    event->accept();
}

void DropShelf::reveal() {
    if (!exchange.available() || state!=State::Waiting) return dismiss();
    state=State::Ready;
    animation.start();
    frame.elapsedMs=0;
    if (frame.animate) redraw.start(16);
    update();
}

void DropShelf::advance() {
    frame.elapsedMs=animation.elapsed();
    if (state==State::Closing) {
        frame.opacity=qMax(0.,1.-double(closing.elapsed())/DropFrame::disappearMs);
        if (frame.opacity==0.) return dismiss();
    } else if (frame.elapsedMs>=frame.duration()) redraw.stop();
    update();
}

void DropShelf::closeTarget() {
    dwell.stop();
    lostRelease.stop();
    pending.stop();
    if (state==State::Closing) return;
    if (!frame.animate || (state!=State::Ready && state!=State::Notice)) return dismiss();
    state=State::Closing;
    closing.start();
    redraw.start(16);
}

void DropShelf::dragLeaveEvent(QDragLeaveEvent* event) {
    if (state==State::Waiting) {
        dwell.stop();
        state=State::Armed;
    } else if (state==State::Ready) closeTarget();
    event->accept();
}

void DropShelf::dropEvent(QDropEvent* event) {
    if (state!=State::Ready || !exchange.available()) {
        event->ignore();
        return dismiss();
    }
    auto paths=filesForDrop(*event);
    if (paths.isEmpty()) {
        event->ignore();
        return dismiss();
    }
    event->setDropAction(Qt::CopyAction);
    event->accept();
    message({},surface);
    exchange.sendFiles(paths);
}

void DropShelf::message(QString text,QRect screen) {
    if (state==State::Notice && (pending.isActive() || frame.phase==DropPhase::Sending) &&
        !text.startsWith("Saved") && QGuiApplication::screenAt(surface.center()))
        screen=surface;
    if (screen.isEmpty()) return;
    const bool continuing=surface==screen && (state==State::Ready || state==State::Notice);
    if (!continuing) dismiss();
    state=State::Notice;
    surface=screen;
    dwell.stop();
    lostRelease.stop();
    pending.stop();
    setGeometry(QRect(origin(screen,DropFrame::width),QSize(DropFrame::width,DropFrame::height)));
    if (!windowHandle()) winId();
    blockInput(true);
    if (text.isEmpty() && continuing) {
        pending.start(DropFrame::pendingMs);
        notice.start(16000);
        return;
    }
    const auto phase=text.isEmpty() ? DropPhase::Sending :
        (text=="File sent" || text.startsWith("Saved")) ? DropPhase::Success : DropPhase::Error;
    if (continuing) frame.transition(phase,std::move(text),font());
    else {
        frame.previous.clear();
        frame.phase=phase;
        frame.message=std::move(text);
        frame.elapsedMs=0;
        frame.opacity=1;
    }
    animation.start();
    if (frame.animate) redraw.start(16);
    if (!isVisible()) show();
    notice.start(phase==DropPhase::Sending ? 16000 : phase==DropPhase::Success ? 950 : 1800);
    update();
}

void DropShelf::paintEvent(QPaintEvent*) {
    QPainter p(this);
    if (state==State::Off) return;
    if (state!=State::Notice && state!=State::Closing)
        p.fillRect(rect(),QColor(0,0,0,1));
    if (state==State::Armed || state==State::Waiting) return;
    frame.dark=palette().color(QPalette::Window).lightness()<128;
    paintDropFrame(p,frame);
}
}
