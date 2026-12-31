// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Window

import "."
import "controls" as Ui

Item {
    required property var win
    readonly property bool ratePending: customRate.opened
    function openRate(target, frames, amount) { customRate.begin(target,frames,amount) }
    function duplicate() {
        newName.clear()
        createProfile.error = false
        createProfile.open()
        newName.forceActiveFocus()
    }
    function confirmRemoval(forget) {
        confirm.forget = forget
        confirm.open()
    }
    function removeSaved(name) {
        removeWorkspace.name = name
        removeWorkspace.open()
    }
    function saveWorkspace() {
        workspaceName.text = dock.workspace
        workspaceKey.currentIndex = dock.workspaceShortcut(dock.workspace)
        workspaceSheet.error = false
        workspaceSheet.open()
        workspaceName.forceActiveFocus()
    }

    Ui.Sheet {
        id: customRate
        width: 340
        property string role: ""
        property string owner: ""
        property string displayLabel: ""
        readonly property int target: role === "" ? -1 : win.monitors.findIndex(m => m.role === role)
        readonly property bool stale: role === "" ? owner !== win.topology :
            target < 0 || !win.monitors[target]?.enabled || win.monitors[target].source === "windows" || owner !== win.monitors[target].screen
        property bool frames: false
        readonly property int low: frames ? 24 : 5
        readonly property int high: frames ? 240 : 200
        function begin(index, isFps, current) {
            if (index >= win.monitors.length) return
            role = index < 0 ? "" : win.monitors[index].role
            owner = index < 0 ? win.topology : win.monitors[index].screen
            displayLabel = index < 0 ? "All displays" : win.roles[index]
            frames = isFps
            valueField.text = current ? String(current) : ""
            open()
            valueField.forceActiveFocus()
            valueField.selectAll()
        }
        function commit() {
            if (!saveRate.enabled) return
            const value = Number(valueField.text)
            dock.setRates(target, frames ? value : 0, frames ? 0 : value)
            close()
        }
        contentItem: ColumnLayout {
            spacing: 16
            Ui.Title {
                Layout.fillWidth: true
                text: customRate.displayLabel + (customRate.frames ? " · Frame rate" : " · Bitrate")
            }
            Ui.Caption {
                Layout.fillWidth: true
                text: "Displays changed. Select the display again to edit this value."
                visible: customRate.stale
                color: Theme.danger
                wrapMode: Text.Wrap
            }
            Ui.SettingsRow {
                Ui.Field {
                    id: valueField
                    objectName: "customRateValue"
                    Layout.fillWidth: true
                    Accessible.name: customRate.frames ? "Frame rate" : "Bitrate"
                    placeholderText: customRate.low + "–" + customRate.high
                    validator: IntValidator { bottom: customRate.low; top: customRate.high; locale: "C" }
                    onAccepted: customRate.commit()
                }
                Ui.LabelText { text: customRate.frames ? "FPS" : "Mbps" }
            }
            Ui.SettingsRow {
                Ui.Gap {}
                Ui.ButtonBase { text: "Cancel"; onClicked: customRate.close() }
                Ui.ButtonBase {
                    id: saveRate
                    text: "Set"
                    enabled: win.canCommand && !customRate.stale && valueField.acceptableInput && Number.isInteger(Number(valueField.text))
                    prominent: true
                    onClicked: customRate.commit()
                }
            }
        }
    }
    Ui.Sheet {
        id: removeWorkspace
        property string name: ""
        contentItem: ColumnLayout {
            Ui.Title { text: "Delete workspace?" }
            Ui.LabelText { text: removeWorkspace.name; textFormat: Text.PlainText; Layout.fillWidth: true }
            Ui.SettingsRow {
                Ui.Gap {}
                Ui.ButtonBase { text: "Cancel"; onClicked: removeWorkspace.close() }
                Ui.ButtonBase { text: "Delete"; onClicked: { dock.removeWorkspace(removeWorkspace.name); removeWorkspace.close() } }
            }
        }
    }
    Ui.Sheet {
        id: workspaceSheet
        property bool error: false
        contentItem: ColumnLayout {
            spacing: 14
            Ui.Title { text: "Save workspace" }
            Ui.Field {
                id: workspaceName
                Layout.fillWidth: true
                maximumLength: 40
                placeholderText: "Workspace name"
                Accessible.name: placeholderText
            }
            Ui.SettingsRow {
                Ui.Caption { text: "Shortcut" }
                Ui.Gap {}
                Ui.Pick {
                    id: workspaceKey
                    selection: 0
                    Layout.preferredWidth: 218
                    Accessible.name: "Workspace shortcut"
                    model: ["None"].concat([1,2,3,4,5,6,7,8,9].map(n => "Control + Option + " + n))
                }
            }
            Ui.Caption { visible: workspaceSheet.error; text: "Check the name, shortcut and layout."; color: Theme.danger }
            Ui.SettingsRow {
                Ui.Gap {}
                Ui.ButtonBase { text: "Cancel"; onClicked: workspaceSheet.close() }
                Ui.ButtonBase {
                    text: dock.workspaces.includes(workspaceName.text.trim()) ? "Replace" : "Save"
                    enabled: workspaceName.text.trim().length > 0
                    prominent: true
                    onClicked: {
                        if (dock.saveWorkspace(workspaceName.text,workspaceKey.currentIndex)) workspaceSheet.close()
                        else workspaceSheet.error = true
                    }
                }
            }
        }
    }
    Ui.Sheet {
        id: createProfile
        property bool error: false
        contentItem: ColumnLayout {
            spacing: 14
            Ui.Title { text: "Duplicate profile" }
            Ui.Field {
                id: newName
                Layout.fillWidth: true; maximumLength: 40
                placeholderText: "Profile name"
                Accessible.name: placeholderText
                onAccepted: if (save.enabled) save.clicked()
            }
            Ui.Caption { visible: createProfile.error; text: "Name taken or limit of 32 profiles reached."; color: Theme.danger }
            Ui.SettingsRow {
                Ui.Gap {}
                Ui.ButtonBase { text: "Cancel"; onClicked: createProfile.close() }
                Ui.ButtonBase {
                    id: save
                    text: "Save"
                    enabled: newName.text.trim().length > 0
                    prominent: true
                    onClicked: {
                        if (dock.saveAs(newName.text)) createProfile.close()
                        else createProfile.error = true
                    }
                }
            }
        }
    }
    Ui.Sheet {
        id: confirm
        property bool forget: false
        contentItem: ColumnLayout {
            spacing: 16
            Ui.Title {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: confirm.forget ? "Forget the paired Mac?" :
                    ("Delete “" + dock.profile + "”?")
            }
            Ui.SettingsRow {
                Ui.Gap {}
                Ui.ButtonBase { text: "Cancel"; onClicked: confirm.close() }
                Ui.ButtonBase {
                    alert: true
                    text: confirm.forget ? "Forget" : "Delete"
                    onClicked: { if (confirm.forget) dock.forgetRequested(); else dock.deleteProfile(); confirm.close() }
                }
            }
        }
    }
}
