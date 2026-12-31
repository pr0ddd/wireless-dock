// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "."

Flickable {
    id: view
    required property Item page
    property int padding: 18
    property real maximumWidth: width
    readonly property var panelWindow: ApplicationWindow.window
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    contentWidth: width
    contentHeight: page.height + padding * 2
    ScrollBar.vertical: ScrollBar {
        policy: view.contentHeight > view.height ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
        width: 7
        padding: 2
        contentItem: Rectangle {
            radius: 2
            color: Theme.muted
            opacity: parent.active ? 0.9 : 0.45
        }
    }
    onVisibleChanged: if (visible) contentY = 0

    Binding { target: view.page; property: "parent"; value: view.contentItem }
    Binding { target: view.page; property: "x"; value: (view.width - view.page.width) / 2 }
    Binding { target: view.page; property: "y"; value: view.padding }
    Binding { target: view.page; property: "width"; value: Math.max(0, Math.min(view.maximumWidth, view.width - view.padding * 2)) }
    Binding { target: view.page; property: "height"; value: view.page.implicitHeight }

    function reveal(item) {
        if (!item || !visible) return
        let child = item
        while (child && child !== page) child = child.parent
        if (!child) return
        const y = item.mapToItem(contentItem, 0, 0).y
        if (y < contentY)
            contentY = Math.max(0, y - padding)
        else if (y + item.height > contentY + height)
            contentY = Math.max(0, Math.min(contentHeight - height, y + item.height + padding - height))
    }
    Connections {
        target: view.panelWindow
        function onActiveFocusItemChanged() { view.reveal(view.panelWindow.activeFocusItem) }
    }
}
