// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound
import QtQuick
import ".."

Rectangle {
    property bool focused: false
    property bool hovered: false
    radius: 8
    color: Theme.field
    border.color: focused ? Theme.accent : hovered ? Theme.muted : Theme.line
    border.width: focused ? 2 : 1
    Behavior on border.color { ColorAnimation { duration: Theme.timing } }
}
