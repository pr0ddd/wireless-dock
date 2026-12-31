// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import ".."

Button {
    id: b
    property bool prominent: false
    property bool subtle: false
    property bool alert: false
    focusPolicy: Qt.StrongFocus
    hoverEnabled: true
    leftPadding: 14
    rightPadding: 14
    implicitHeight: 34
    opacity: enabled ? 1 : 0.53
    contentItem: LabelText {
        text: b.text
        color: b.alert ? Theme.danger : b.prominent ? Theme.actionText : b.subtle ? Theme.accent : Theme.fg
        font.weight: Font.Medium
        horizontalAlignment: Text.AlignHCenter
    }
    background: Rectangle {
        radius: 8
        color: {
            const c = b.prominent ? Theme.action : b.subtle ? "transparent" : Theme.raised
            if (b.down) return Qt.darker(b.prominent ? c : Theme.raised, 1.15)
            if (b.hovered) return Qt.lighter(b.prominent ? c : Theme.raised, Theme.dark ? 1.12 : 1.05)
            return c
        }
        border.width: b.visualFocus ? 2 : 0
        border.color: Theme.fg
        Behavior on color { ColorAnimation { duration: Theme.timing } }
    }
    HoverHandler { cursorShape: Qt.PointingHandCursor }
}
