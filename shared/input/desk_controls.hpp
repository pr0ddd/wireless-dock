// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QVariantMap>

namespace wd::desk {
struct Control {
    const char* name;
    int initial;
    int minimum = 0;
    int maximum = 1;

    bool accepts(int value) const {
        return value >= minimum && value <= maximum;
    }

    int read(const QVariant& value) const {
        bool ok = false;
        const int n = value.toInt(&ok);
        return ok && accepts(n) ? n : initial;
    }

    int operator()(const QVariantMap& options) const {
        return read(options.value(name));
    }
};

inline constexpr Control command{"cmd", 2, 0, 2};
inline constexpr Control option{"option", 1, 0, 2};
inline constexpr Control control{"ctrl", 0, 0, 2};
inline constexpr Control macClipboard{"macClipboard", 1};
inline constexpr Control bringWindow{"bringWindow", 1};
inline constexpr Control openHere{"openHere", 1};
inline constexpr Control languageKey{"languageKey", 3, 0, 3};
inline constexpr Control reverseScroll{"scroll", 0};
inline constexpr Control scrollSpeed{"scrollSpeed", 100, 25, 300};
inline constexpr Control scrollAcceleration{"scrollAcceleration", 20, 0, 100};
inline constexpr Control scrollSteps{"scrollSteps", 0};
inline constexpr Control precisionScroll{"precisionScroll", 1};
inline constexpr Control sideEdges{"sideEdges", 1};
inline constexpr Control controls[] = {
    command, option, control, macClipboard, bringWindow, openHere, languageKey,
    reverseScroll, scrollSpeed, scrollAcceleration, scrollSteps, precisionScroll, sideEdges,
    {"clipboard", 0}, {"files", 0}, {"switchKey", 0}
};
}
