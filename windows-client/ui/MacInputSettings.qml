// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "."
import "controls" as Ui

GridLayout {
    id: input
    required property var editor
    columns: width < 870 ? 1 : 2
    columnSpacing: 24
    rowSpacing: 24

    component Preference: Ui.Check {
        id: option
        required property string key
        objectName: key
        checked: !!dock.controls[key]
        onClicked: dock.setControl(key, checked ? 1 : 0)
    }
    component Amount: Ui.SettingsRow {
        id: amountRow
        required property string key
        required property string label
        required property int low
        required property int high
        Ui.LabelText {
            Layout.preferredWidth: 96
            text: amountRow.label
        }
        Ui.Level {
            id: slider
            objectName: amountRow.key
            Layout.fillWidth: true
            from: amountRow.low
            to: amountRow.high
            value: dock.controls[amountRow.key] ?? amountRow.low
            onPressedChanged: if (!pressed) dock.setControl(amountRow.key, amount)
            onMoved: if (!pressed) dock.setControl(amountRow.key, Math.round(value))
            Accessible.name: amountRow.label
        }
        Ui.Caption {
            Layout.preferredWidth: 46
            horizontalAlignment: Text.AlignRight
            text: slider.amount + "%"
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        Layout.preferredWidth: 430
        Layout.alignment: Qt.AlignTop
        spacing: 18
        Ui.Group {
            title: "Keyboard"
            Preference {
                key: "macClipboard"
                text: "Use ⌘C, ⌘X and ⌘V in Windows"
            }
            Ui.Rule {}
            Ui.SettingsRow {
                Ui.LabelText { text: "Switch language" }
                Ui.Gap {}
                Ui.Pick {
                    objectName: "languageKey"
                    Layout.preferredWidth: 193
                    selection: dock.controls.languageKey ?? 0
                    model: ["Off", "Control + Space", "Globe / Fn", "Globe or Ctrl+Space"]
                    Accessible.name: "Switch Windows keyboard layout"
                    onActivated: (i) => { dock.setControl("languageKey", i); restoreSelection() }
                }
            }
            Ui.Note {
                visible: dock.controls.languageKey >= 2
                text: "If macOS captures the Globe key, choose Control + Space."
            }
            Ui.Rule {}
            Repeater {
                model: ["cmd","option","ctrl"]
                Ui.SettingsRow {
                    id: keyMap
                    required property int index
                    required property string modelData
                    Ui.LabelText { text: ["⌘  Command","⌥  Option","⌃  Control"][keyMap.index] }
                    Ui.Gap {}
                    Ui.Pick {
                        objectName: "modifier_" + keyMap.modelData
                        Layout.preferredWidth: 193
                        model: ["Ctrl","Alt","Windows"]
                        selection: dock.controls[keyMap.modelData] ?? 0
                        Accessible.name: "Modifier " + keyMap.modelData
                        onActivated: (i) => { dock.setControl(keyMap.modelData,i); restoreSelection() }
                    }
                }
            }
        }
        Ui.Group {
            title: "Shortcuts"
            Ui.SettingsRow {
                Ui.LabelText { text: "Return to Mac" }
                Ui.Gap {}
                Ui.Caption { text: "Control + Option + Esc" }
            }
            Ui.SettingsRow {
                Preference { key: "switchKey"; text: "Switch source" }
                Ui.Gap {}
                Ui.Caption { text: "Control + Option + W" }
            }
        }
        Ui.Group {
            title: "Window placement"
            Preference { key: "openHere"; text: "Open windows where I click" }
            Ui.Note { text: "Keep apps and selected profiles on the clicked display." }
            Ui.Rule {}
            Ui.SettingsRow {
                Preference { key: "bringWindow"; text: "Bring window here" }
                Ui.Gap {}
                Ui.Caption { text: "⌘ + Shift + Return" }
            }
            Ui.Note { text: "Use ⌥ Tab to select a window behind a Mac stream." }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        Layout.preferredWidth: 430
        Layout.alignment: Qt.AlignTop
        spacing: 18
        Ui.Group {
            title: "Pointer"
            Preference { key: "sideEdges"; text: "Use MacBook side edges" }
            Ui.Note { text: "Move sideways from the MacBook to a side display. Shared edges always follow the layout." }
        }
        Ui.Group {
            title: "Scrolling"
            Ui.SettingsRow {
                Ui.LabelText { text: "Mode" }
                Ui.Gap {}
                Ui.Pick {
                    id: scrollMode
                    objectName: "scrollMode"
                    Layout.preferredWidth: 193
                    model: ["Precision Touchpad", "Smooth wheel", "Wheel steps"]
                    selection: dock.controls.scrollSteps ? 2 : dock.controls.precisionScroll ? 0 : 1
                    Accessible.name: "Scroll mode"
                    onActivated: (i) => {
                        dock.setControl("precisionScroll", i === 0 ? 1 : 0)
                        dock.setControl("scrollSteps", i === 2 ? 1 : 0)
                        restoreSelection()
                    }
                }
            }
            Amount { key: "scrollSpeed"; label: "Sensitivity"; low: 25; high: 300 }
            Amount { key: "scrollAcceleration"; label: "Acceleration"; low: 0; high: 100 }
            Ui.Rule {}
            Preference { key: "scroll"; text: "Reverse direction" }
            Ui.Note { text: scrollMode.selection === 0 ?
                "Two-finger gestures on supported Windows PCs. Smooth wheel on older systems." :
                "Use wheel steps for apps that ignore small trackpad movements." }
        }
        Ui.Group {
            title: "Sharing"
            Preference { key: "clipboard"; text: "Sync clipboard when switching" }
            Ui.SettingsRow {
                visible: !!dock.controls.clipboard
                enabled: dock.connected && !input.editor.edited && !dock.busy && !dock.desktopLocked &&
                         input.editor.nativeRows.some(m => m.macInput)
                Ui.ButtonBase { Layout.fillWidth: true; text: "Mac → Windows"; onClicked: dock.transferClipboard(true) }
                Ui.ButtonBase { Layout.fillWidth: true; text: "Windows → Mac"; onClicked: dock.transferClipboard(false) }
            }
            Preference { key: "files"; text: "Drag files between computers" }
            Ui.Note { visible: !!dock.controls.files; text: "Files are saved in Downloads / Wireless Dock." }
        }
    }
}
