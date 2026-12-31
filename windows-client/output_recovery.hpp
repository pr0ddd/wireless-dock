// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QSet>
#include <QVariantMap>

namespace wd {
// An unchanged profile may contain a new QScreen for a previously lost device.
// Retry once on its return, never on a volume, brightness or status notification.
class OutputRecovery {
    QSet<QString> missing;

public:
    void removed(const QString& role) { missing.insert(role); }
    void clear() { missing.clear(); }

    bool returned(const QVariantMap& profile) {
        if (missing.isEmpty()) return false;

        bool rebind = false;
        for (const auto& entry : profile["monitors"].toList()) {
            const auto row = entry.toMap();
            const auto role = row["role"].toString();
            if (!row["enabled"].toBool()) continue;
            if (!row["present"].toBool()) return false;
            if (missing.contains(role)) rebind = true;
        }
        missing.clear();
        return rebind;
    }
};
}
