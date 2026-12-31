// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import ".."

Popup {
    anchors.centerIn: Overlay.overlay
    width: 456; padding: 22
    modal: true; focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    background: FieldBox { color: Theme.panel; radius: 16 }
    Overlay.modal: Rectangle { color: "#84060b18" }
}
