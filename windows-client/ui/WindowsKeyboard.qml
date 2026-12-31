// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Window

import "."
import "controls" as Ui

ColumnLayout {
    id: win
    readonly property var cfg: dock.config
    spacing: 22
    Ui.Group {
        title: "Global shortcuts"
        Ui.Caption {
            Layout.fillWidth: true; wrapMode: Text.Wrap
            text: "Select a shortcut and type a new one. Use Ctrl, Alt or Shift with a letter, digit or F1–F24."
        }
        Repeater {
            model: ["Switch control", "Connect or disconnect", "Toggle statistics", "Open settings"]
            Ui.SettingsRow {
                id: shortcutRow
                required property int index
                required property string modelData
                Ui.LabelText { text: shortcutRow.modelData }
                Ui.Gap {}
                Ui.ButtonBase {
                    id: record
                    property bool listening: false
                    property bool invalid: false
                    Layout.preferredWidth: 240
                    text: listening ? (invalid ? "Try another shortcut…" :
                          "Press shortcut…") : win.cfg.hotkeys[shortcutRow.index]
                    prominent: listening
                    onClicked: { forceActiveFocus(); invalid = false; listening = !listening }
                    onActiveFocusChanged: if (!activeFocus) listening = false
                    Keys.onPressed: (event) => {
                        if (!listening) return
                        event.accepted = true
                        if (event.key === Qt.Key_Escape) { listening = false; return }
                        if ([Qt.Key_Control, Qt.Key_Shift, Qt.Key_Alt, Qt.Key_Meta].indexOf(event.key) >= 0) return
                        invalid = !dock.setShortcut(shortcutRow.index, event.key, event.modifiers)
                        if (!invalid) listening = false
                    }
                }
            }
        }
    }
    Ui.Group {
        title: "Windows modifiers on Mac"
        GridLayout {
            Layout.fillWidth: true
            columns: 3; columnSpacing: 18; rowSpacing: 8
            Repeater {
                model: [91,162,164,92,163,165]
                ColumnLayout {
                    id: mapping
                    required property int modelData
                    required property int index
                    Layout.fillWidth: true; Layout.preferredWidth: 180; spacing: 4
                    readonly property var choices: [91,162,164,160,92,163,165,161]
                    readonly property int targetKey: win.cfg.remap[String(modelData)] || modelData
                    Ui.Caption {
                        text: ["Win","Ctrl","Alt"][mapping.index%3] + (mapping.index < 3 ?
                            " (left)" : " (right)")
                    }
                    Ui.Pick {
                        Layout.fillWidth: true
                        model: ["Command L","Control L","Option L","Shift L","Command R","Control R","Option R","Shift R"]
                        selection: mapping.choices.indexOf(mapping.targetKey)
                        onActivated: (i) => dock.remap(mapping.modelData, mapping.choices[i])
                        Accessible.name: ["Win L", "Ctrl L", "Alt L", "Win R", "Ctrl R", "Alt R"][mapping.index]
                    }
                }
            }
        }
        Ui.SettingsRow {
            Ui.Check {
                text: "Caps Lock → Command"
                checked: win.cfg.remap["20"] === 91
                onClicked: dock.remap(20, checked ? 91 : 20)
            }
            Ui.Caption {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: "Windows can reserve shortcuts that use the Win key."
            }
        }
    }
}
