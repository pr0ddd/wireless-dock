// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "."
import "controls" as Ui

Ui.Sheet {
    id: sheet
    required property var editor
    property string openedFor: ""
    readonly property bool canCopy: editor.streaming && editor.streams.length > 1

    onAboutToShow: openedFor = editor.topology
    Connections {
        target: sheet.editor
        function onTopologyChanged() {
            if (sheet.openedFor !== sheet.editor.topology) sheet.close()
        }
    }

    contentItem: ColumnLayout {
        spacing: 16
        Ui.Title { text: "All Mac streams" }
        Ui.Note {
            maximumLineCount: 2
            elide: Text.ElideRight
            text: sheet.editor.monitors.map((m,i) =>
                m.enabled && m.source !== "windows" ? sheet.editor.roles[i] : "").filter(Boolean).join("  ·  ")
        }
        StreamFields {
            editor: sheet.editor
            target: -1
            enabled: editor.canCommand
            onCustomRate: (target, frames, amount) => editor.openRate(target, frames, amount)
        }
        Ui.Rule {}
        Ui.SettingsRow {
            Ui.Pick {
                id: presets
                objectName: "presets"
                Layout.fillWidth: true
                popupWidth: Math.max(width, 282)
                selection: -1
                displayText: "Stream presets"
                Accessible.name: displayText
                readonly property var pairs: [[60,30], [90,45], [120,60], [120,75], [144,90]]
                readonly property bool asymmetric: sheet.editor.canonical && sheet.editor.streams.length === 3
                model: pairs.map(p => p[0] + " FPS   ·   " + p[1] + " Mbps").concat(asymmetric ?
                       ["45 / 60 / 45 FPS", "60 / 120 / 60 FPS", "144 / 240 / 144 FPS  ·  HEVC",
                        "30 / 60 / 30 Mbps", "45 / 90 / 45 Mbps", "60 / 120 / 60 Mbps", "75 / 150 / 75 Mbps"] : [])
                enabled: sheet.editor.canCommand
                onActivated: (i) => {
                    const j = i - pairs.length
                    if (j < 0) dock.setRates(-1, pairs[i][0], pairs[i][1])
                    else if (asymmetric && j < 3) dock.preset([0,1,4][j])
                    else if (asymmetric) dock.selectBitrate(j - 3)
                    restoreSelection()
                }
            }
            Ui.ButtonBase {
                objectName: "matchSelected"
                visible: sheet.canCopy
                enabled: sheet.editor.canCommand
                Layout.maximumWidth: 200
                text: "Match " + sheet.editor.roles[sheet.editor.activeMonitor]
                ToolTip.visible: hovered || visualFocus
                ToolTip.text: "Copy the four stream settings from the selected display."
                onClicked: dock.copyStreamSettings(sheet.editor.selectedRole)
            }
        }
        Ui.SettingsRow {
            Ui.Note { text: "Changes stay in your draft until you click Apply." }
            Ui.ButtonBase {
                objectName: "doneStreams"
                text: "Done"
                prominent: true
                onClicked: sheet.close()
            }
        }
    }
}
