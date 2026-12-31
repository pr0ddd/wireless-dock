// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import ".."

ComboBox {
    id: c
    required property int selection
    property real popupWidth: width
    currentIndex: selection
    // A popup opened for an old list must never edit its replacement.
    Connections {
        target: c.ApplicationWindow.window
        ignoreUnknownSignals: true
        function onTopologyChanged() {
            if (c.popup.visible) c.popup.close()
        }
    }
    // QQuickComboBox resets the index to zero when its data model changes.
    // Language changes and hot-plug events can update the labels alone.
    onModelChanged: Qt.callLater(restoreSelection)
    function restoreSelection() { currentIndex = Qt.binding(() => selection) }
    implicitHeight: 34
    leftPadding: 12
    rightPadding: 30
    hoverEnabled: true
    opacity: enabled ? 1 : 0.58
    contentItem: LabelText { text: c.displayText }
    background: FieldBox { focused: c.visualFocus || c.down; hovered: c.hovered }
    indicator: Item {
        x: c.width - width - 12
        y: c.height / 2 - 4
        width: 10; height: 8
        Repeater {
            model: 2
            Rectangle {
                required property int index
                y: 3; width: 7; height: 1.7; radius: 1
                x: index * 4 - 0.5
                rotation: index === 0 ? 45 : -45
                color: Theme.muted
            }
        }
    }
    delegate: ItemDelegate {
        id: item
        required property int index
        width: c.popupWidth - 10
        height: 38
        highlighted: c.highlightedIndex === index
        contentItem: LabelText { text: c.textAt(item.index); color: item.index === c.currentIndex ? Theme.accent : Theme.fg }
        background: Rectangle { color: item.highlighted ? Theme.raised : Theme.panel; radius: 5 }
    }
    popup: Popup {
        y: c.height + 4
        width: c.popupWidth
        x: Math.min(0, c.width - width)
        implicitHeight: Math.min(246, contentItem.implicitHeight + 10)
        padding: 5
        topMargin: 8; bottomMargin: 8
        contentItem: ListView {
            clip: true
            implicitHeight: contentHeight
            model: c.popup.visible ? c.delegateModel : null
            currentIndex: c.highlightedIndex
            ScrollIndicator.vertical: ScrollIndicator {}
        }
        background: FieldBox {}
    }
    HoverHandler { cursorShape: Qt.PointingHandCursor }
}
