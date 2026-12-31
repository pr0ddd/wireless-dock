// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "../../shared/display_roles.hpp"
#include <QRect>
#include <QSet>
#include <QVariantMap>
#include <algorithm>

namespace wd::ui::monitor {
constexpr int Limit = 65535;
constexpr int Mbps = 1000000;

inline int roleIndex(const QVariantList& rows, const QString& role) {
    for (int i = 0; i < rows.size(); ++i)
        if (rows.at(i).toMap()["role"] == role) return i;
    return -1;
}

inline QRect bounds(const QVariantMap& m) {
    return {m["x"].toInt(), m["y"].toInt(), m["width"].toInt(), m["height"].toInt()};
}

inline void setOrigin(QVariantMap& tile, QPoint p) {
    tile["x"] = qBound(-Limit, p.x(), Limit);
    tile["y"] = qBound(-Limit, p.y(), Limit);
}

inline QVariantMap defaultRow(const QString& role, int count, const QVariantMap& screen = {}) {
    const bool main = role == "center";
    const bool portrait = screen["orientation"].toInt() == 90;
    return {{"role", role}, {"x", 0}, {"y", 0}, {"width", portrait ? 1080 : 1920},
            {"height", portrait ? 1920 : 1080}, {"rotation", portrait ? 90 : 0},
            {"fps", count == 3 ? 90 : main ? 120 : 60},
            {"bitrate", (count == 3 ? 45 : main ? 60 : 30) * Mbps},
            {"enabled", true}, {"screen", QString()}, {"serial", QString()},
            {"source", "mac"}, {"suspend", false}, {"macInput", true},
            {"yuv444", false}, {"hidpi", false}};
}

inline bool validRows(const QVariantList& rows) {
    if (rows.isEmpty() || rows.size() > maxDisplayTracks) return false;
    QSet<QString> roles;
    for (const auto& entry : rows) {
        const auto m = entry.toMap();
        const auto role = m["role"].toString();
        if (!validDisplayRole(role) || roles.contains(role)) return false;
        roles.insert(role);
        if (role == "center" && (!m["enabled"].toBool() || m["x"].toInt() || m["y"].toInt())) return false;
        for (auto k : {"x", "y"}) if (m[k].toInt() < -Limit || m[k].toInt() > Limit) return false;
        for (auto k : {"width", "height"}) if (m[k].toInt() < 640 || m[k].toInt() > 3840) return false;
    }
    return roles.contains("center");
}

// Qt may report a blank serial or the same serial for several panels.
// Bind by serial only when unique. Otherwise require an exact unique name.
inline int findScreen(const QVariantList& screens, const QString& name, const QString& serial) {
    int named = -1, numbered = -1;
    int names = 0, serials = 0;
    for (int i = 0; i < screens.size(); ++i) {
        const auto s = screens.at(i).toMap();
        if (s["name"] == name) { ++names; named = i; }
        if (!serial.isEmpty() && s["serial"] == serial) { ++serials; numbered = i; }
    }
    if (serials == 1) return numbered;
    if (names != 1) return -1;
    if (!serial.isEmpty() && screens.at(named).toMap()["serial"] != serial) return -1;
    return named;
}

inline QString uniqueSerial(const QVariantList& screens, int index) {
    const QString serial = screens.at(index).toMap()["serial"].toString();
    if (serial.trimmed().remove('0').isEmpty()) return {};
    for (int j = 0; j < screens.size(); ++j)
        if (j != index && screens.at(j).toMap()["serial"] == serial) return {};
    return serial;
}

// Slots are always in physical screen order. A manual binding overrides
// just its own slot. A collision remains visible until explicitly resolved.
inline QVariantList resolve(QVariantList rows, const QVariantList& screens, const QSet<int>& missing = {}) {
    for (int i = 0; i < rows.size(); ++i) {
        auto m = rows.at(i).toMap();
        const auto name = m["screen"].toString();
        const int matched = name.isEmpty() ? i : findScreen(screens, name, m["serial"].toString());
        const bool mapped = matched >= 0 && matched < screens.size();
        m["autoScreen"] = name.isEmpty();
        if (!m.contains("source")) m["source"] = "mac";
        for (auto key : {"suspend", "macInput"}) if (!m.contains(key)) m[key] = QString::fromLatin1(key)=="macInput";
        m["present"] = mapped && !missing.contains(matched);
        if (mapped) m["screen"] = screens.at(matched).toMap()["name"];
        m.remove("serial");
        rows[i] = m;
    }
    return rows;
}

inline bool adjacent(const QRect& a, const QRect& b) {
    if (!a.isValid() || !b.isValid()) return false;
    return (a.adjusted(-1, 0, 1, 0).intersects(b) || a.adjusted(0, -1, 0, 1).intersects(b))
           && !a.intersects(b);
}

// Shared edges form a graph. A corner alone leaves the pointer trapped.
inline QList<int> attachmentTree(const QList<QRect>& tiles, int center) {
    QList<int> parents(tiles.size(), -1);
    QList<int> queue{center};
    parents[center] = center;
    for (int n = 0; n < queue.size(); ++n) {
        const int from = queue.at(n);
        for (int i = 0; i < tiles.size(); ++i) {
            if (parents.at(i) >= 0 || !adjacent(tiles.at(from), tiles.at(i))) continue;
            parents[i] = from;
            queue.append(i);
        }
    }
    return parents;
}

inline bool connectedTiles(const QList<QRect>& tiles) {
    return !tiles.isEmpty() && !attachmentTree(tiles, 0).contains(-1);
}

inline bool fits(const QVariantList& rows, const QVariantMap& laptop) {
    QList<QRect> occupied;
    if (laptop["enabled"].toBool()) occupied.append(bounds(laptop));
    for (const auto& value : rows) {
        auto m = value.toMap();
        if (!m["enabled"].toBool()) continue;
        const QRect rect = bounds(m);
        for (const auto& other : occupied) if (other.intersects(rect)) return false;
        occupied.append(rect);
    }
    return connectedTiles(occupied);
}

// Horizontal rows touch the center. For very wide inventories continue
// above the previous row instead of clamping several displays to one point.
inline void reflow(QVariantList& rows, QVariantMap& laptop) {
    const int center = roleIndex(rows, "center");
    if (center < 0) return;
    auto main = rows.at(center).toMap();
    setOrigin(main, {});
    rows[center] = main;
    const auto middle = bounds(main);
    int left = 0, right = middle.width();
    QList<int> overflow;
    QList<QRect> placed{middle};
    for (int direction : {-1, 1}) {
        for (int i = center + direction; i >= 0 && i < rows.size(); i += direction) {
            auto m = rows.at(i).toMap();
            const auto r = bounds(m);
            const int x = direction < 0 ? left - r.width() : right;
            if (x < -Limit || x > Limit) { overflow.append(i); continue; }
            int y = qMin(0, (middle.height() - r.height()) / 2);
            if (m["role"] == "right" && middle.height() == 1080 && r.height() == 1920) y = -416;
            setOrigin(m, {x, y});
            rows[i] = m;
            if (!m["enabled"].toBool()) continue;
            placed.append(bounds(m));
            if (direction < 0) left = x;
            else right += r.width();
        }
    }
    int x = 0;
    for (int i : overflow) {
        auto m = rows.at(i).toMap();
        const auto r = bounds(m);
        if (x > Limit) x = 0;
        int bottom = 0;
        for (const auto& other : placed) {
            if (other.x() < x + r.width() && other.right() >= x)
                bottom = qMin(bottom, other.top());
        }
        setOrigin(m, {x, bottom - r.height()});
        rows[i] = m;
        if (m["enabled"].toBool()) {
            placed.append(bounds(m));
            x += r.width();
        }
    }
    const int laptopX = (middle.width() - bounds(laptop).width()) / 2;
    int laptopY = middle.height();
    for (const auto& r : placed) {
        if (r.x() < laptopX + bounds(laptop).width() && r.right() >= laptopX)
            laptopY = qMax(laptopY, r.bottom() + 1);
    }
    setOrigin(laptop, {laptopX, laptopY});
}

// Maintain the original attachment graph through a resize or rotation. A
// monitor beyond an immediate neighbour must move with that neighbour.
inline void resizeAttached(QVariantList& rows, QVariantMap& laptop, int index, const QVariantMap& changed) {
    const int center = roleIndex(rows, "center");
    QVariantList tiles = rows;
    tiles.append(laptop);
    QList<QRect> old;
    for (const auto& tile : tiles) old.append(tile.toMap()["enabled"].toBool() ? bounds(tile.toMap()) : QRect());
    tiles[index] = changed;
    auto parents = attachmentTree(old, center);
    QList<int> queue{center};
    for (int n = 0; n < queue.size(); ++n) {
        const int parent = queue.at(n);
        const auto before = old.at(parent), after = bounds(tiles.at(parent).toMap());
        for (int i = 0; i < tiles.size(); ++i) {
            if (i == center || parents.at(i) != parent) continue;
            queue.append(i);
            auto tile = tiles.at(i).toMap();
            const auto r = old.at(i);
            const auto size = bounds(tile).size();
            QPoint p = r.topLeft() + after.topLeft() - before.topLeft();
            if (r.right() + 1 == before.x()) p.setX(after.x() - size.width());
            else if (r.x() == before.right() + 1) p.setX(after.right() + 1);
            else if (r.x() == before.x() + (before.width() - r.width()) / 2)
                p.setX(after.x() + (after.width() - size.width()) / 2);
            if (r.bottom() + 1 == before.y()) p.setY(after.y() - size.height());
            else if (r.y() == before.bottom() + 1) p.setY(after.bottom() + 1);
            else if (r.y() == before.y() + (before.height() - r.height()) / 2)
                p.setY(after.y() + (after.height() - size.height()) / 2);
            setOrigin(tile, p);
            tiles[i] = tile;
        }
    }
    laptop = tiles.takeLast().toMap();
    rows = tiles;
}

// Remember the identity of automatic slots locally without leaking it into the
// media profile. Display names can change when a docking station reconnects.
inline QVariantList inventory(const QVariantList& screens) {
    QVariantList result;
    for (int i = 0; i < screens.size(); ++i) {
        const auto s = screens.at(i).toMap();
        result.append(QVariantMap{{"name", s["name"]}, {"serial", uniqueSerial(screens, i)}});
    }
    return result;
}

inline bool sameDesk(const QVariantList& old, const QVariantList& current) {
    if (old.size() != current.size()) return false;
    for (int i = 0; i < old.size(); ++i) {
        const auto a = old.at(i).toMap(), b = current.at(i).toMap();
        const auto id = a["serial"].toString();
        if (!id.isEmpty() ? id != b["serial"] : a["name"] != b["name"]) return false;
    }
    return true;
}

// Keep logical slots in session order while Windows reports a subset of the
// desk. The missing slots still identify their original outputs on the wire.
// A new or ambiguous device must go through the normal desk adaptation.
struct SessionInventory {
    QVariantList screens;
    QSet<int> missing;
};

inline SessionInventory sessionInventory(const QVariantList& previous, const QVariantList& physical, bool connected) {
    if (!connected || previous.isEmpty() || physical.size() > previous.size() || physical == previous)
        return {physical, {}};
    SessionInventory result{previous, {}};
    for (int i = 0; i < previous.size(); ++i) result.missing.insert(i);
    for (int i = 0; i < physical.size(); ++i) {
        const auto device = physical.at(i).toMap();
        const auto name = device["name"].toString();
        const int index = findScreen(previous, name, uniqueSerial(physical, i));
        if (index < 0 || !result.missing.remove(index)) return {physical, {}};
        const auto prior = previous.at(index).toMap();
        if (device["serial"].toString() != prior["serial"].toString()) return {physical, {}};
        result.screens[index] = device;
    }
    QSet<QString> assigned;
    for (const auto& screen : result.screens) {
        const auto name = screen.toMap()["name"].toString();
        if (assigned.contains(name)) return {physical, {}};
        assigned.insert(name);
    }
    return result;
}

inline QStringList rolesFor(const QVariantList& screens, const QVariantList& preferences) {
    const int count = int(screens.size());
    if (count < 2) return {"center"};
    int center = count / 2;
    if (count != 3)
        for (int i = 0; i < count; ++i)
            if (screens.at(i).toMap()["primary"].toBool()) center = i;

    QStringList roles(count, QString());
    const int previousCenter = roleIndex(preferences, "center");
    if (count != 3 && previousCenter >= 0) center = previousCenter;
    else if (count > 3 && (!center || center == count - 1)) center = count / 2;
    roles[center] = "center";
    if (count == 2) {
        roles[1 - center] = center == 0 ? "right" : "left";
        return roles;
    }
    for (int direction : {-1, 1}) {
        const QString role = direction == -1 ? "left" : "right";
        const int previous = roleIndex(preferences, role);
        int slot = count > 3 && previous >= 0 && roles[previous].isEmpty() ? previous : center + direction;
        if (slot < 0 || slot >= count || !roles[slot].isEmpty()) slot = int(roles.indexOf(QString()));
        roles[slot] = role;
    }
    for (int i = 0; i < count; ++i) {
        const auto old = preferences.at(i).toMap()["role"].toString();
        if (roles.at(i).isEmpty() && old.startsWith("display") && !roles.contains(old)) roles[i] = old;
    }
    int extra = 4;
    for (auto& role : roles) if (role.isEmpty()) {
        while (roles.contains(QString("display%1").arg(extra))) ++extra;
        role = QString("display%1").arg(extra++);
    }
    return roles;
}

inline void rematchManual(QVariantMap& row, const QVariantList& screens) {
    if (row["screen"].toString().isEmpty()) return;
    const int found = findScreen(screens, row["screen"].toString(), row["serial"].toString());
    if (found < 0) return;
    row["screen"] = screens.at(found).toMap()["name"];
    row["serial"] = uniqueSerial(screens, found);
}

inline void adapt(QVariantMap& profile, const QVariantList& screens) {
    const auto current = inventory(screens);
    const auto previous = profile.value("inventory").toList();
    const auto priorRows = profile["monitors"].toList();
    auto history = profile["desks"].toList();
    const bool legacy = !priorRows.isEmpty() && !profile.contains("inventory");
    if (!previous.isEmpty() || legacy) {
        history.prepend(QVariantMap{{"inventory", previous}, {"monitors", priorRows}, {"macbook", profile["macbook"]}});
    }
    profile["inventory"] = current;

    // Restore exact layouts before considering a reflow. Manual assignments
    // are meaningful even when the OS changes every connector name.
    QVariantList rows;
    auto laptop = profile["macbook"].toMap();
    for (int j = 0; j < history.size() && !current.isEmpty(); ++j) {
        const auto desk = history.at(j).toMap();
        const auto stored = desk["monitors"].toList();
        if (!validRows(stored) || stored.size() != current.size()) continue;
        if (!sameDesk(desk["inventory"].toList(), current) && !desk["inventory"].toList().isEmpty()) continue;
        rows = stored;
        laptop = desk["macbook"].toMap();
        for (auto& entry : rows) {
            auto row = entry.toMap();
            rematchManual(row, screens);
            entry = row;
        }
        history.removeAt(j);
        break;
    }
    if (rows.isEmpty()) {
        // On a changed desk, carry video preferences with the physical panel,
        // never with the old position. The most recent matching desk wins.
        QVariantList preferred(current.size());
        for (const auto& saved : history) {
            const auto desk = saved.toMap();
            const auto savedSlots = desk["inventory"].toList();
            const auto oldRows = desk["monitors"].toList();
            if ((!savedSlots.isEmpty() && savedSlots.size() != oldRows.size()) || !validRows(oldRows)) continue;
            for (int j = 0; j < oldRows.size(); ++j) {
                auto row = oldRows.at(j).toMap();
                const auto slot = savedSlots.value(j).toMap();
                const bool manual = !row["screen"].toString().isEmpty();
                if (savedSlots.isEmpty() && !manual) continue;
                const int match = findScreen(screens, manual ? row["screen"].toString() : slot["name"].toString(),
                                             (manual ? row : slot)["serial"].toString());
                if (match < 0 || preferred.at(match).isValid()) continue;
                rematchManual(row, screens);
                preferred[match] = row;
            }
        }
        const auto roles = rolesFor(screens, preferred);
        for (int i = 0; i < roles.size(); ++i) {
            const auto role = roles.at(i);
            auto m = preferred.value(i).toMap();
            if (m.isEmpty() && !screens.isEmpty()) {
                for (const auto& saved : history) {
                    const auto desk = saved.toMap();
                    if (!desk["inventory"].toList().isEmpty()) continue;
                    const auto old = desk["monitors"].toList();
                    const auto candidate = old.value(roleIndex(old, role)).toMap();
                    if (candidate["screen"].toString().isEmpty()) m = candidate;
                    break;
                }
            }
            if (m.isEmpty()) m = defaultRow(role, int(screens.size()), screens.value(i).toMap());
            m["role"] = role;
            if (role == "center") m["enabled"] = true;
            rows.append(m);
        }
        reflow(rows, laptop);
    }
    profile["monitors"] = rows;
    profile["macbook"] = laptop;
    profile["desks"] = history;
}
} // namespace wd::ui::monitor
