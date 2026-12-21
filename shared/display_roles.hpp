// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QString>
#include <cstdint>

namespace wd {
// The WD01 track index occupies one byte. Inventory, not this bound,
// determines how many entries the editor and session create.
inline constexpr int maxDisplayTracks = int(UINT8_MAX) + 1;

inline bool validDisplayRole(const QString& role) {
    if (role == "left" || role == "center" || role == "right") return true;
    if (!role.startsWith("display") || role.size() < 8 || role.size() > 10) return false;
    const auto suffix = role.mid(7);
    const int number = suffix.toInt();
    return number >= 1 && number <= maxDisplayTracks && QString::number(number) == suffix;
}
} // namespace wd
