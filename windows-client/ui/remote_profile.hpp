// SPDX-License-Identifier: GPL-3.0-only
#pragma once

// The remote editor accepts the same narrow media profile it sends. Do not
// serialize Panel::settings() directly. The latter includes local policy.
#include "../../shared/display_roles.hpp"
#include <QVariantMap>
#include <QSet>
#include <cmath>

namespace wd::ui::media {
using Fields = std::initializer_list<const char*>;

inline bool exact(const QVariantMap& map, Fields keys) {
    if (map.size() != qsizetype(keys.size())) return false;
    for (const char* key : keys) if (!map.contains(key)) return false;
    return true;
}
inline QVariantMap select(const QVariantMap& map, Fields keys) {
    QVariantMap out;
    for (const char* key : keys) out.insert(key, map.value(key));
    return out;
}
inline bool bounded(const QVariant& v, double lo, double hi, bool integral = true) {
    switch (v.typeId()) {
        case QMetaType::Int: case QMetaType::LongLong: case QMetaType::Double:
        case QMetaType::UInt: case QMetaType::ULongLong: break;
        default: return false;
    }
    const double n = v.toDouble();
    return std::isfinite(n) && n >= lo && n <= hi && (!integral || std::trunc(n) == n);
}
inline bool text(const QVariant& v, int maximum) {
    return v.typeId() == QMetaType::QString && v.toString().size() <= maximum &&
           !v.toString().contains(QChar::Null);
}
inline bool boolean(const QVariant& v) { return v.typeId() == QMetaType::Bool; }
inline constexpr Fields monitorKeys = {"role", "enabled", "x", "y", "width", "height",
                                      "fps", "bitrate", "rotation", "hidpi", "yuv444", "screen", "serial",
                                      "source", "suspend", "macInput"};
inline constexpr Fields macKeys = {"x", "y", "width", "height", "enabled"};
inline constexpr Fields configKeys = {"monitors", "macbook", "codec", "volume", "outputId", "audio"};

inline QVariantMap publicConfig(const QVariantMap& raw, const QVariantMap& laptop) {
    auto result = select(raw, configKeys);
    QVariantList rows;
    for (const auto& v : raw["monitors"].toList()) {
        auto row = select(v.toMap(), monitorKeys);
        if (!row["source"].isValid()) row["source"] = "mac";
        for (auto k : {"suspend", "macInput"}) if (!row[k].isValid()) row[k] = QString::fromLatin1(k)=="macInput";
        rows.append(row);
    }
    result["monitors"] = rows;
    result["macbook"] = select(laptop, macKeys);
    return result;
}

inline bool validConfig(const QVariantMap& m) {
    if (!exact(m, configKeys) || !boolean(m["audio"]) || !bounded(m["volume"], 0, 1, false) ||
        !bounded(m["codec"], 0, 3) || !text(m["outputId"], 4096) ||
        m["monitors"].typeId() != QMetaType::QVariantList || m["macbook"].typeId() != QMetaType::QVariantMap)
        return false;
    const auto mac = m["macbook"].toMap();
    if (!exact(mac, macKeys) || !boolean(mac["enabled"]) ||
        !bounded(mac["width"], 1, 16384) || !bounded(mac["height"], 1, 16384) ||
        !bounded(mac["x"], -65535, 65535) || !bounded(mac["y"], -65535, 65535)) return false;

    const auto rows = m["monitors"].toList();
    QSet<QString> roles;
    if (rows.isEmpty() || rows.size() > maxDisplayTracks) return false;
    for (const auto& entry : rows) {
        const auto row = entry.toMap();
        const auto role = row["role"].toString();
        if (!exact(row, monitorKeys) || !boolean(row["suspend"]) || !boolean(row["macInput"]) ||
            !text(row["source"], 7) || (row["source"] != "mac" && row["source"] != "windows") || !text(row["role"], 10) || !validDisplayRole(role) || roles.contains(role) ||
            !text(row["screen"], 512) || !text(row["serial"], 512) ||
            !boolean(row["enabled"]) || !boolean(row["hidpi"]) || !boolean(row["yuv444"]) ||
            !bounded(row["x"], -65535, 65535) || !bounded(row["y"], -65535, 65535) ||
            !bounded(row["width"], 640, 3840) || row["width"].toInt() % 2 ||
            !bounded(row["height"], 640, 3840) || row["height"].toInt() % 2 ||
            !bounded(row["fps"], 24, 240) || !bounded(row["bitrate"], 5000000, 200000000) ||
            !bounded(row["rotation"], 0, 270) || row["rotation"].toInt() % 90) return false;
        if (row["screen"].toString().isEmpty() && !row["serial"].toString().isEmpty()) return false;
        if (role == "center" && (!row["enabled"].toBool() || row["x"].toInt() || row["y"].toInt())) return false;
        roles.insert(role);
    }
    return roles.contains("center");
}
inline bool validSnapshot(const QVariantMap& packet) {
    if (!exact(packet, {"profile","config","screens","outputs","brightness"}) ||
        !text(packet["profile"], 40) || packet["profile"].toString().trimmed().isEmpty() ||
        packet["config"].typeId() != QMetaType::QVariantMap || !validConfig(packet["config"].toMap()) ||
        packet["screens"].typeId() != QMetaType::QVariantList || packet["screens"].toList().size() > maxDisplayTracks ||
        packet["outputs"].typeId() != QMetaType::QVariantList || packet["outputs"].toList().size() > 128 ||
        packet["brightness"].typeId() != QMetaType::QVariantMap) return false;
    const auto screens = packet["screens"].toList();
    const auto rows = packet["config"].toMap()["monitors"].toList();
    if (rows.size() != qMax(qsizetype(1), screens.size())) return false;
    for (const auto& entry : screens) {
        const auto s = entry.toMap();
        if (!exact(s, {"name","label","serial","primary","width","height","orientation","refresh","dpr"}) ||
            !text(s["name"], 512) || !text(s["serial"], 512) || !text(s["label"], 1024) ||
            !boolean(s["primary"]) || !bounded(s["width"], 1, 65536) || !bounded(s["height"], 1, 65536) ||
            !bounded(s["orientation"], 0, 90) || s["orientation"].toInt() % 90 ||
            !bounded(s["refresh"], 0, 2000, false) || !bounded(s["dpr"], 0.1, 32, false)) return false;
    }
    for (const auto& entry : packet["outputs"].toList()) {
        const auto a = entry.toMap();
        if (!exact(a, {"id","label"}) || !text(a["id"], 4096) || !text(a["label"], 1024)) return false;
    }
    QSet<QString> roles;
    for (const auto& entry : rows) roles.insert(entry.toMap()["role"].toString());
    const auto levels = packet["brightness"].toMap();
    for (auto it = levels.cbegin(); it != levels.cend(); ++it) {
        if (!roles.contains(it.key())) return false;
        if (!bounded(it.value(), 0, 100)) return false;
    }
    return true;
}
} // namespace wd::ui::media
