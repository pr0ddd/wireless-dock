// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "."
import "controls" as Ui

ColumnLayout {
    id: inspector
    required property var editor
    readonly property var monitor: editor.monitor
    readonly property int index: editor.activeMonitor
    readonly property bool laptop: editor.laptop
    readonly property bool windows: editor.windows
    readonly property var output: !laptop ? dock.displays[editor.outputIndex] : null
    readonly property string problem: laptop ? "" : (dock.issues[monitor.role] || "")
    spacing: editor.height < 705 ? 8 : 13

    component Dimension: Ui.NumberField {
        id: dimension
        required property string field
        readonly property bool position: field === "x" || field === "y"
        objectName: field
        Layout.fillWidth: true
        Layout.preferredWidth: 100
        current: inspector.monitor[field]
        editOwner: inspector.editor.topology + "|" + inspector.editor.selectedRole
        low: position ? -65535 : 640
        high: position ? 65535 : 3840
        step: position ? 1 : 2
        enabled: position ? inspector.index !== inspector.editor.centerIndex && inspector.monitor.enabled : !inspector.laptop
        Accessible.name: field
        onEdited: (next) => dock.edit(inspector.index, field, next)
    }

    Ui.SettingsRow {
        Ui.Pick {
            id: selector
            objectName: "displaySelector"
            Layout.fillWidth: true
            popupWidth: Math.max(260, width)
            model: inspector.editor.roles
            selection: inspector.index
            onActivated: (i) => { inspector.editor.selectTile(i); restoreSelection() }
            Accessible.name: "Edit display"
            contentItem: Ui.Title { text: selector.displayText }
            background: Rectangle { radius: 8; color: selector.down || selector.hovered ? Theme.field : "transparent"
                border.width: selector.visualFocus ? 2 : 0; border.color: Theme.accent }
            leftPadding: 2
            ToolTip.visible: hovered && contentItem.truncated
            ToolTip.text: displayText
        }
        Ui.Check {
            objectName: "enabled"
            visible: !inspector.laptop && inspector.index !== inspector.editor.centerIndex
            text: checked ? "On" : "Off"
            Accessible.name: "Enable display"
            checked: !!inspector.monitor.enabled
            onClicked: dock.edit(inspector.index, "enabled", checked)
        }
        Ui.Caption {
            visible: inspector.laptop
            text: inspector.monitor.enabled ? "Built-in" : "Closed"
        }
    }
    Ui.Caption {
        objectName: "assignedOutput"
        Layout.fillWidth: true
        Layout.topMargin: inspector.editor.height < 705 ? -6 : -11
        text: inspector.laptop ? inspector.monitor.width + " × " + inspector.monitor.height :
              inspector.output ? inspector.output.width + " × " + inspector.output.height +
                  (inspector.output.refresh > 0 ? "  ·  " + Math.round(inspector.output.refresh) + " Hz" : "") +
                  "  ·  " + Math.round(inspector.output.dpr * 100) + "%" : "Display offline"
        ToolTip.visible: hover.hovered && !!inspector.output
        ToolTip.text: inspector.output?.label || text
        HoverHandler { id: hover }
    }
    Ui.Note {
        visible: !!inspector.problem
        color: Theme.danger
        text: inspector.problem
    }
    Ui.Rule {}
    Ui.SettingsRow {
        visible: !inspector.laptop && inspector.monitor.enabled
        Ui.LabelText { text: "Source" }
        Ui.Gap {}
        Ui.Pick {
            objectName: "sourcePicker"
            Layout.preferredWidth: 150
            selection: inspector.windows ? 1 : 0
            model: ["macOS", "Windows"]
            Accessible.name: "Display source"
            onActivated: (i) => { dock.edit(inspector.index, "source", i ? "windows" : "mac"); restoreSelection() }
        }
    }
    Ui.SettingsRow {
        id: brightnessRow
        readonly property string role: inspector.monitor?.role ?? ""
        readonly property int confirmed: dock.brightness[role] ?? -1
        readonly property int shown: dock.brightnessPreview[role] ?? confirmed
        visible: dock.connected && !dock.busy && !inspector.laptop && confirmed >= 0
        spacing: 10
        Ui.LabelText { text: "Brightness" }
        Ui.Level {
            id: brightness
            objectName: "brightnessSlider"
            Layout.fillWidth: true
            Layout.minimumWidth: 75
            property string gestureRole: ""
            Binding on value {
                when: !brightness.pressed
                value: Math.max(0, brightnessRow.shown)
                restoreMode: Binding.RestoreNone
            }
            Accessible.name: "Brightness"
            Accessible.description: "Changes monitor brightness immediately via DDC/CI."
            ToolTip.visible: hovered && !pressed
            ToolTip.delay: 450
            ToolTip.text: Accessible.description
            onVisibleChanged: if (!visible) gestureRole = ""
            onMoved: {
                if (pressed && visible && gestureRole !== "" && gestureRole === brightnessRow.role)
                    dock.adjustBrightness(gestureRole, amount, false)
            }
            onPressedChanged: {
                if (pressed) {
                    gestureRole = brightnessRow.role
                    return
                }
                if (visible && gestureRole !== "" && gestureRole === brightnessRow.role)
                    dock.adjustBrightness(gestureRole, amount, true)
                gestureRole = ""
            }
        }
        Ui.LabelText {
            objectName: "brightnessPercent"
            Layout.preferredWidth: 44
            horizontalAlignment: Text.AlignRight
            text: (brightness.pressed ? brightness.amount : Math.max(0, brightnessRow.shown)) + "%"
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        visible: inspector.windows && inspector.monitor.enabled
        spacing: 10
        Ui.Note {
            objectName: "nativeDisplayInfo"
            text: "Change refresh rate in Windows Display settings. FPS and bitrate apply to Mac streams."
        }
        Ui.SettingsRow {
            Ui.LabelText { text: "Mac desktop" }
            Ui.Gap {}
            Ui.Pick {
                objectName: "macDesktop"
                Layout.preferredWidth: 150
                model: ["Release","Suspend"]
                selection: inspector.monitor.suspend ? 1 : 0
                Accessible.name: "Virtual Mac desktop"
                onActivated: (i) => { dock.edit(inspector.index,"suspend",i===1); restoreSelection() }
            }
        }
        Ui.Note {
            text: inspector.monitor.suspend ? "Keep the Mac desktop while Windows is visible." :
                                               "Remove the Mac desktop while Windows is visible."
        }
        Ui.Check {
            objectName: "macControl"
            text: "Control from Mac"
            checked: !!inspector.monitor.macInput
            onClicked: dock.edit(inspector.index,"macInput",checked)
        }
        Ui.ButtonBase {
            visible: dock.remote && !!inspector.monitor.macInput
            enabled: dock.connected && !inspector.editor.edited && !dock.busy && !dock.desktopLocked
            text: "Focus Windows"
            Layout.fillWidth: true
            onClicked: dock.controlWindows(inspector.monitor.role)
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 6
        visible: inspector.monitor.enabled && !inspector.laptop && (!inspector.windows || inspector.monitor.suspend)
        Ui.Caption { text: "Mac resolution" }
        Ui.SettingsRow {
            spacing: 9
            Dimension { field: "width" }
            Ui.Caption { text: "×" }
            Dimension { field: "height" }
        }
    }
    Ui.SettingsRow {
        visible: inspector.editor.streaming
        Ui.LabelText { text: "Rotation" }
        Ui.Gap {}
        Ui.Pick {
            objectName: "rotation"
            Layout.preferredWidth: 150
            model: ["0°", "90°", "180°", "270°"]
            selection: (inspector.monitor.rotation || 0) / 90
            onActivated: (i) => { dock.edit(inspector.index, "rotation", i * 90); restoreSelection() }
            Accessible.name: "Clockwise rotation"
        }
    }
    Ui.ButtonBase {
        visible: inspector.laptop && inspector.monitor.enabled
        Layout.fillWidth: true
        text: "Center below main display"
        onClicked: dock.moveMonitor(inspector.editor.macIndex,
                    Math.trunc((inspector.editor.centerDisplay.width - inspector.monitor.width)/2),
                    inspector.editor.centerDisplay.height, 0)
    }
    Ui.Note {
        visible: inspector.laptop
        text: "Change the built-in display’s resolution in macOS System Settings."
    }
    Ui.Note {
        visible: !inspector.laptop && !inspector.monitor.enabled
        text: "Turn on this display to edit its source and stream settings."
    }

    Ui.Rule { visible: inspector.editor.streaming }
    StreamFields {
        editor: inspector.editor
        target: inspector.index
        visible: inspector.editor.streaming
        onCustomRate: (target, frames, amount) => editor.openRate(target, frames, amount)
    }
    Ui.Rule {}
    Ui.ButtonBase {
        id: advanced
        objectName: "advanced"
        checkable: true
        subtle: true
        leftPadding: 0
        text: checked ? "▾  Advanced" : "▸  Advanced"
    }
    ColumnLayout {
        visible: advanced.checked
        Layout.fillWidth: true
        spacing: 6
        Ui.Caption { visible: !inspector.laptop; text: "Physical display" }
        Ui.Pick {
            objectName: "physical"
            popupWidth: 428
            visible: !inspector.laptop
            Layout.fillWidth: true
            ToolTip.visible: hovered && contentItem.truncated
            ToolTip.text: displayText
            model: inspector.editor.screenChoices
            selection: inspector.monitor.autoScreen ? 0 : !inspector.monitor.present ? inspector.editor.screenChoices.length-1 :
                       inspector.editor.outputIndex+1
            onActivated: (i) => {
                if (i <= dock.displays.length) dock.edit(inspector.index, "screen", i ? dock.displays[i-1].name : "")
                restoreSelection()
            }
            Accessible.name: "Physical display"
        }
        Ui.Caption { text: "Position" }
        Ui.SettingsRow {
            spacing: 8
            Ui.Caption { text: "X" }
            Dimension { field: "x" }
            Ui.Caption { text: "Y" }
            Dimension { field: "y" }
        }
    }
}
