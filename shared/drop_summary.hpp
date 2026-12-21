// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QJsonObject>
#include <QStringList>
#include <utility>

namespace wd::diagnostics {
inline QString count(qint64 total, qint64 prior) {
    // A counter reset starts a new interval and must never wrap unsigned.
    return QStringLiteral("%1 (+%2)").arg(total).arg(total >= prior ? total-prior : total);
}

inline QJsonObject interval(const QJsonObject& current, const QJsonObject& prior) {
    QJsonObject result;
    for (auto it=current.begin(); it!=current.end(); ++it) {
        const qint64 value=it.value().toInteger(-1);
        const qint64 previous=qMax(qint64(0),prior[it.key()].toInteger());
        if (value >= 0) result[it.key()] = value >= previous ? value-previous : value;
    }
    return result;
}

// Keep zero causes out of the panel. Keep them in the structured report.
inline QString breakdown(const QJsonObject& current, const QJsonObject& previous) {
    QStringList fields;
    constexpr std::pair<const char*, const char*> labels[] = {{"preEncode","pre-encode"}, {"encoder","VideoToolbox"},
             {"handoff","handoff"}, {"sendQueue","send queue"}, {"keyWait","keyframe wait"},
             {"queue","decode queue"}, {"wait","keyframe wait"}, {"replace","replaced"}, {"recover","recovery"}};
    for (const auto& pair : labels) {
        const auto value=current[pair.first].toInteger();
        if (value > 0) fields.append(QString::fromLatin1(pair.second)+" "+count(value,previous[pair.first].toInteger()));
    }
    return fields.join("  ·  ");
}
} // namespace wd::diagnostics
