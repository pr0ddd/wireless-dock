// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import ".."

Slider {
    id: bar
    implicitHeight: 34
    leftPadding: 0
    rightPadding: 0
    from: 0
    to: 100
    stepSize: 1
    live: false
    wheelEnabled: false
    opacity: enabled ? 1 : 0.54
    readonly property int amount: Math.round(from + position * (to - from))
    background: Rectangle {
        x: bar.leftPadding
        y: bar.height / 2 - 2
        width: bar.availableWidth
        height: 4
        radius: 2
        color: Theme.dark ? "#4c5563" : "#c7cfda"
        Rectangle { width: bar.visualPosition * parent.width; height: 4; radius: 2; color: Theme.action }
    }
    handle: Rectangle {
        width: 17
        height: 17
        radius: 9
        x: bar.leftPadding + bar.visualPosition * (bar.availableWidth - width)
        y: bar.height / 2 - height / 2
        color: Theme.action
        border.color: Theme.fg
        border.width: bar.visualFocus ? 2 : 0
    }
}
