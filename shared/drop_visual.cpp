// SPDX-License-Identifier: GPL-3.0-only
#include "drop_visual.hpp"
#include <QPainterPath>
#include <algorithm>

namespace wd::desk {
namespace {
QString label(const DropFrame& frame) {
    switch (frame.phase) {
        case DropPhase::Invite:
            return frame.count > 1 ? QString("%1 files to %2").arg(frame.count).arg(frame.destination)
                                   : "To " + frame.destination;
        case DropPhase::Sending: return "Sending…";
        case DropPhase::Success: return frame.message.startsWith("Saved") ? "File received" : "Sent";
        case DropPhase::Error: return frame.message;
    }
    return {};
}

double ease(double t) {
    t = std::clamp(t,0.,1.);
    const double u = t*(2-t);
    return u*u*(3-2*u);
}

QFont labelFont(QFont font) {
    font.setPixelSize(13);
    font.setWeight(QFont::Medium);
    return font;
}

struct Layout {
    QString text;
    double progress, width;
    Layout(const DropFrame& frame, const QFont& font) {
        const QFontMetricsF metrics(labelFont(font));
        text = metrics.elidedText(label(frame), Qt::ElideRight, DropFrame::width-65);
        const double target = std::max(80., 54+metrics.horizontalAdvance(text));
        progress = frame.previous.isEmpty() || !frame.animate ? 1. : ease(frame.elapsedMs/DropFrame::changeMs);
        width = frame.initialWidth+(target-frame.initialWidth)*progress;
    }
};

void symbol(QPainter& p, DropPhase phase, QColor color) {
    QPainterPath page;
    page.moveTo(1,-8.5);
    page.lineTo(6.5,-3);
    page.lineTo(6.5,6.6);
    page.quadTo(6.5,8.5,4.6,8.5);
    page.lineTo(-4.6,8.5);
    page.quadTo(-6.5,8.5,-6.5,6.6);
    page.lineTo(-6.5,-6.6);
    page.quadTo(-6.5,-8.5,-4.6,-8.5);
    page.closeSubpath();
    page.moveTo(1,-8.5);
    page.lineTo(1,-4.4);
    page.quadTo(1,-3,2.4,-3);
    page.lineTo(6.5,-3);
    p.strokePath(page,QPen(color,1.3,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));

    QPainterPath mark;
    if (phase == DropPhase::Success) {
        mark.moveTo(-3.2,2); mark.lineTo(-.8,4.3); mark.lineTo(3.35,.1);
    } else if (phase == DropPhase::Error) {
        mark.moveTo(0,-.6); mark.lineTo(0,2.2);
        mark.moveTo(0,4.8); mark.lineTo(0,4.9);
    } else {
        mark.moveTo(-3.4,2.1); mark.lineTo(3.15,2.1);
        mark.moveTo(.6,-.5); mark.lineTo(3.2,2.1); mark.lineTo(.6,4.7);
    }
    p.strokePath(mark,QPen(color,1.48,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
}
}

void DropFrame::transition(DropPhase next, QString detail, const QFont& typeface) {
    const Layout before(*this,typeface);
    if (before.progress>=.5) {
        previous=before.text;
        previousPhase=phase;
    }
    initialWidth=before.width;
    phase=next;
    message=std::move(detail);
    elapsedMs=0;
    opacity=1;
}

void paintDropFrame(QPainter& p, const DropFrame& frame) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const Layout view(frame,p.font());
    const auto font=labelFont(p.font());
    p.setFont(font);
    const QFontMetricsF metrics(font);
    const QColor ink=frame.dark ? QColor(249,249,250) : QColor(29,31,34);
    const QColor paper=frame.dark ? QColor(41,42,45,245) : QColor(253,253,254,246);
    const auto intro=!frame.animate || !frame.previous.isEmpty() ? 1. : ease(frame.elapsedMs/DropFrame::appearMs);
    const auto opacity=p.opacity()*intro*std::clamp(frame.opacity,0.,1.);
    p.setOpacity(opacity);
    p.translate(DropFrame::width/2.,DropFrame::height/2.-5*(1-opacity));
    const QRectF body(-view.width/2,-15,view.width,30);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0,0,0,22));
    p.drawRoundedRect(body.translated(0,1.5).adjusted(-1,-1,1,1),16,16);
    p.setBrush(paper);
    p.setPen(QPen(frame.dark ? QColor(255,255,255,44) : QColor(0,0,0,26),.8));
    p.drawRoundedRect(body,15,15);
    p.setClipRect(body.adjusted(6,1,-6,-1),Qt::IntersectClip);
    p.translate(-view.width/2+22,0);
    const auto progress=view.progress;
    const auto phase=progress<.45 ? frame.previousPhase : frame.phase;
    const auto accent=frame.dark ? QColor(104,218,156) : QColor(24,128,74);
    symbol(p,phase,phase==DropPhase::Success ? accent : ink);
    const double base=(metrics.ascent()-metrics.descent())/2.;
    p.setPen(ink);
    if (progress<.46) {
        const double fade=progress/.46;
        p.setOpacity(opacity*(1-fade));
        p.drawText(QPointF(17,base-3*fade),frame.previous);
    }
    if (progress>.36) {
        const double fade=(progress-.36)/.64;
        p.setOpacity(opacity*fade);
        p.drawText(QPointF(17,base+3*(1-fade)),view.text);
    }
    p.restore();
}
}
