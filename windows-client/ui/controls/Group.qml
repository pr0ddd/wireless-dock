// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import ".."

ColumnLayout {
    id: group
    required property string title
    default property alias items: body.data
    Layout.fillWidth: true
    Layout.alignment: Qt.AlignTop
    spacing: 10
    Title { text: group.title; Layout.leftMargin: 2 }
    Rectangle {
        Layout.fillWidth: true
        implicitHeight: body.implicitHeight + 24
        implicitWidth: body.implicitWidth + 36
        radius: 13
        color: Theme.panel
        border.color: Theme.line
        ColumnLayout {
            id: body
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 18
            anchors.topMargin: 12
            spacing: 10
        }
    }
}
