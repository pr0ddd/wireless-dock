// SPDX-License-Identifier: GPL-3.0-only
pragma Singleton
import QtQuick

QtObject {
    readonly property string family: Qt.platform.os === "windows" ? "Segoe UI Variable" : Qt.application.font.family
    readonly property bool dark: dock.config.dark
    readonly property int timing: dock.config.motion ? 130 : 0
    readonly property color base: dark ? "#16191e" : "#f4f5f7"
    readonly property color panel: dark ? "#20242b" : "#ffffff"
    readonly property color field: dark ? "#2a2f38" : "#f2f4f7"
    readonly property color raised: dark ? "#343b46" : "#e5e9ef"
    readonly property color line: dark ? "#363c46" : "#dce1e8"
    readonly property color fg: dark ? "#f5f6f9" : "#191f29"
    readonly property color muted: dark ? "#aab4c2" : "#586477"
    readonly property color accent: dark ? "#8fcbff" : "#005fb9"
    readonly property color action: dark ? "#8acaff" : "#0066cb"
    readonly property color actionText: dark ? "#072440" : "#ffffff"
    readonly property color danger: dark ? "#ffa69c" : "#b32728"
    readonly property color live: dark ? "#65d9ad" : "#00774f"
}
