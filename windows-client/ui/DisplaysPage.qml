// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "."
import "controls" as Ui

ColumnLayout {
    id: page
    required property var editor
    required property var sheets
    readonly property bool moving: board.moving >= 0
    readonly property bool compact: width < 870
    spacing: 16
    enabled: editor.canCommand

    Ui.SettingsRow {
        id: toolbar
        spacing: 9
        Ui.LabelText {
            text: dock.remote ? "Workspace" : "Profile"
            font.weight: Font.Medium
        }
        Ui.Pick {
            visible: !dock.remote
            objectName: "profiles"
            Layout.preferredWidth: page.compact ? 126 : 190
            model: dock.profiles
            selection: dock.profiles.indexOf(dock.profile)
            onActivated: (i) => { dock.selectProfile(dock.profiles[i]); restoreSelection() }
            Accessible.name: "Profile"
        }
        Ui.IconAction {
            visible: !dock.remote
            glyph: "duplicate"
            label: "Duplicate profile"
            onClicked: page.sheets.duplicate()
        }
        Ui.IconAction {
            visible: !dock.remote && dock.profiles.length > 1
            glyph: "delete"
            label: "Delete profile"
            onClicked: page.sheets.confirmRemoval(false)
        }
        Ui.Pick {
            visible: dock.remote
            objectName: "workspacePicker"
            Layout.preferredWidth: page.compact ? 140 : 190
            selection: dock.workspaces.indexOf(dock.workspace)
            model: dock.workspaces
            enabled: dock.workspaces.length > 0
            displayText: dock.workspace || "Custom"
            Accessible.name: "Workspace"
            onActivated: (i) => { dock.loadWorkspace(dock.workspaces[i]); restoreSelection() }
        }
        Ui.ButtonBase {
            visible: dock.remote
            objectName: "saveWorkspace"
            text: "Save…"
            onClicked: page.sheets.saveWorkspace()
        }
        Ui.Gap {}
        Ui.Pick {
            visible: dock.remote
            objectName: "sourcePresets"
            Layout.preferredWidth: 152
            popupWidth: 216
            selection: -1
            displayText: "Source presets"
            model: ["All macOS", "Hybrid", "Gaming", "All Windows"]
            Accessible.name: displayText
            onActivated: (i) => { dock.setSourcePreset(i); restoreSelection() }
        }
        Ui.ButtonBase {
            objectName: "allStreams"
            text: page.editor.streams.length === 1 ? "Presets…" : "All streams…"
            enabled: page.editor.streams.length > 0
            onClicked: allStreams.open()
        }
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.fillHeight: true
        spacing: page.compact ? 14 : 20

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: Theme.dark ? "#10151c" : "#e6edf4"
            border.color: Theme.line
            radius: 15
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: page.compact ? 12 : 18
                spacing: 6
                Ui.SettingsRow {
                    spacing: 8
                    Ui.Title { text: "Arrangement" }
                    Ui.Gap {}
                    Ui.ButtonBase {
                        objectName: "autoMap"
                        visible: page.editor.monitors.some(m => !m.autoScreen)
                        text: "Auto map"
                        subtle: true
                        leftPadding: 2; rightPadding: 2
                        onClicked: dock.resetMapping()
                    }
                    Ui.ButtonBase {
                        text: "Reset layout"
                        subtle: true
                        leftPadding: 2; rightPadding: 2
                        onClicked: dock.resetLayout()
                    }
                }
                ScreenMap {
                    id: board
                    objectName: "board"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    controller: dock
                    tiles: page.editor.tiles
                    labels: page.editor.roles
                    dark: Theme.dark
                    timing: Theme.timing
                    accent: Theme.accent
                    active: page.editor.activeMonitor
                    onSelected: (index) => page.editor.selectTile(index)
                }
                Ui.SettingsRow {
                    spacing: 6
                    Ui.Caption {
                        Layout.fillWidth: true
                        text: board.conflict ? "Displays overlap" : page.compact ? "Drag to arrange" :
                              "Select a display to edit it. Drag to arrange."
                        color: board.conflict ? Theme.danger : Theme.muted
                    }
                    Ui.Caption {
                        objectName: "totalBitrate"
                        visible: page.editor.streams.length > 0
                        text: page.editor.totalMbps + " Mbps total"
                    }
                }
            }
        }

        Rectangle {
            Layout.preferredWidth: page.compact ? 306 : 356
            Layout.fillHeight: true
            color: Theme.panel
            border.color: Theme.line
            radius: 15
            ScrollPane {
                id: inspector
                objectName: "inspectorScroll"
                anchors.fill: parent
                anchors.margins: 2
                padding: page.compact ? 14 : 20
                page: DisplayInspector { editor: page.editor }
                Connections {
                    target: page.editor
                    function onSelectedRoleChanged() { inspector.contentY = 0 }
                }
            }
        }
    }
    StreamSheet { id: allStreams; editor: page.editor }
}
