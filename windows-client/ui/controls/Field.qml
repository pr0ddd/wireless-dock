// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import ".."

TextField {
    id: f
    implicitHeight: 34
    leftPadding: 12
    rightPadding: 10
    color: Theme.fg
    placeholderTextColor: Theme.muted
    selectedTextColor: Theme.actionText
    selectionColor: Theme.action
    hoverEnabled: true
    selectByMouse: true
    opacity: enabled ? 1 : 0.58
    background: FieldBox { focused: f.activeFocus; hovered: f.hovered }
}
