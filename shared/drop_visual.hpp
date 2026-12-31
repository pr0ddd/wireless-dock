// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QPainter>
#include <QString>

namespace wd::desk {
enum class DropPhase { Invite, Sending, Success, Error };
struct DropFrame {
    static constexpr int width = 218, height = 52;
    static constexpr int appearMs = 155, changeMs = 250, disappearMs = 115, pendingMs = 160;
    DropPhase phase = DropPhase::Invite;
    QString destination;
    QString message;
    int count = 1;
    QString previous;
    DropPhase previousPhase = DropPhase::Invite;
    double initialWidth = 0;
    double elapsedMs = 0;
    double opacity = 1;
    bool animate = true;
    bool dark = false;
    int duration() const { return previous.isEmpty() ? appearMs : changeMs; }
    void transition(DropPhase next, QString detail, const QFont& typeface);
};
void paintDropFrame(QPainter& painter, const DropFrame& frame);
}
