// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic

Field {
    id: num
    readonly property var editor: ApplicationWindow.window
    required property int current
    required property int low
    required property int high
    property int step: 1
    property string editOwner: ""
    property string capturedOwner: ""
    signal edited(int next)
    horizontalAlignment: Text.AlignHCenter
    text: String(current)
    validator: IntValidator { bottom: num.low; top: num.high; locale: "C" }
    function finish() {
        if (!editor) return
        const parsed = Number(text)
        if (editor.inputPending && capturedOwner === editOwner && acceptableInput &&
                Number.isInteger(parsed) && parsed !== current)
            edited(parsed)
        text = Qt.binding(() => String(current))
        editor.inputPending = false
    }
    onEditingFinished: finish()
    Keys.onUpPressed: edited(Math.min(high, current + step))
    Keys.onDownPressed: edited(Math.max(low, current - step))
    onTextEdited: {
        capturedOwner = editOwner
        num.editor.inputPending = text !== String(current)
    }
    onActiveFocusChanged: {
        if (activeFocus) {
            capturedOwner = editOwner
            selectAll()
        } else finish()
    }
}
