// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import ".."

CheckBox {
    id: chk
    spacing: 10
    implicitHeight: 34
    padding: 0
    hoverEnabled: true
    opacity: enabled ? 1 : 0.54
    contentItem: LabelText { text: chk.text; leftPadding: chk.text ? 47 : 0 }
    indicator: Rectangle {
        x: 0; y: (chk.height - height) / 2
        width: 39; height: 23; radius: height / 2
        color: chk.checked ? Theme.action : Theme.raised
        border.width: chk.visualFocus ? 2 : 1
        border.color: chk.visualFocus ? Theme.fg : chk.checked ? Theme.action : chk.hovered ? Theme.fg : Theme.muted
        Behavior on color { ColorAnimation { duration: Theme.timing } }
        Rectangle {
            x: chk.checked ? 19 : 4; y: 3.5
            width: 16; height: 16; radius: 8
            color: chk.checked ? Theme.actionText : Theme.muted
            Behavior on x { NumberAnimation { duration: Theme.timing; easing.type: Easing.OutCubic } }
        }
    }
    HoverHandler { cursorShape: Qt.PointingHandCursor }
}
