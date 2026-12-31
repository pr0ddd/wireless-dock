// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Window

import "."
import "controls" as Ui

ApplicationWindow {
    id: win
    objectName: "dockPanel"
    title: "Wireless Dock"
    minimumWidth: 740
    minimumHeight: 510
    width: Math.min(dock.remote ? 1180 : 1100, Screen.desktopAvailableWidth - 40)
    height: Math.min(850, Screen.desktopAvailableHeight - 72)
    visible: false
    color: Theme.base
    font.family: Theme.family
    font.pixelSize: 14
    property int page: 0
    property string selectedRole: "center"
    property bool inputPending: false
    readonly property bool editingPending: inputPending || sheets.ratePending || displaysPage.moving || generalPage.volumePending
    readonly property bool edited: dock.dirty || inputPending
    readonly property bool online: dock.remoteAvailable && dock.remoteLoaded
    readonly property bool canCommand: online && (!dock.remote || !dock.busy)
    readonly property var cfg: dock.config
    readonly property var monitors: cfg.monitors
    readonly property int macIndex: monitors.length
    readonly property int centerIndex: Math.max(0, monitors.findIndex(m => m.role === "center"))
    readonly property var centerDisplay: monitors[centerIndex]
    readonly property var streams: monitors.filter(m => m.enabled && m.source !== "windows")
    readonly property bool streaming: !laptop && !windows && !!monitor?.enabled
    readonly property bool canonical: monitors.map(m => m.role).join(",") === "left,center,right"
    readonly property string topology: JSON.stringify(monitors.map(m => [m.role, m.screen, m.present, m.enabled, m.source]))
    readonly property int activeMonitor: {
        if (selectedRole === "macbook") return macIndex
        const index = monitors.findIndex(m => m.role === selectedRole)
        return index < 0 ? centerIndex : index
    }
    readonly property bool laptop: activeMonitor === macIndex
    readonly property bool windows: !laptop && monitor?.source === "windows"
    readonly property var nativeRows: monitors.filter(m => m.enabled && m.source === "windows")
    readonly property var monitor: laptop ? cfg.macbook : (monitors[activeMonitor] || centerDisplay)
    readonly property int outputIndex: laptop ? -1 : dock.displays.findIndex(s => s.name === monitor.screen)
    readonly property var tiles: monitors.concat([cfg.macbook])
    onTopologyChanged: {
        if (selectedRole !== "macbook" && !monitors.some(m => m.role === selectedRole))
            selectedRole = "center"
        if (inputPending && page === 0) {
            // A focus loss normally commits the field. Cancel a pending edit
            // when its inventory changes instead of writing to a new slot.
            if (activeFocusItem && activeFocusItem.capturedOwner !== undefined)
                activeFocusItem.capturedOwner = ""
            inputPending = false
            scene.forceActiveFocus()
        }
    }
    function selectTile(index) {
        if (index < 0 || index > macIndex) return
        if (inputPending) scene.forceActiveFocus()
        selectedRole = index === macIndex ? "macbook" : monitors[index].role
    }
    function displayName(m, index) {
        if (canonical) return ["Left", "Center", "Right"][index]
        const label = (m.screen || "").trim()
        const windows = label.match(/(?:^|\\)DISPLAY(\d+)$/i)
        if (windows) return "Display " + windows[1]
        if (!label || monitors.some((other,i) => i !== index && other.screen === m.screen))
            return "Display " + (index + 1)
        return label
    }
    readonly property bool locked: dock.busy || dock.connected
    readonly property var roles: monitors.map((m,i) => displayName(m,i)).concat(["MacBook"])
    readonly property int totalMbps: monitors.reduce((sum,m) => sum + (m.enabled && m.source !== "windows" ? m.bitrate / 1000000 : 0), 0)
    readonly property var screenChoices: {
        let options = ["Auto"]
        for (let i = 0; i < dock.displays.length; ++i)
            options.push((canonical && dock.displays.length === monitors.length ? roles[i] + "  ·  " : "") + dock.displays[i].label)
        for (const display of dock.displays)
            if (display.name === monitor.screen && monitor.autoScreen) options[0] += "   ·   " + display.label
        if (!monitor.present) options[0] += "   ·   No screen"
        if (!monitor.autoScreen && !monitor.present) options.push(monitor.screen + "   ·   Offline")
        return options
    }
    onClosing: (event) => {
        if (dock.remote || dock.hasTray || dock.connected) {
            event.accepted = false
            hide()
        } else Qt.quit()
    }
    readonly property bool draftActions: edited || (page !== 3 && (!dock.remote || page !== 2))
    readonly property string footerMessage: {
        const automatic = page === 2 && dock.remote ? "Mac input settings are saved automatically." : ""
        if (dock.canQueueConnection && dock.busy) return "Sign in to Windows. This request expires after five minutes."
        if (!online) return edited ? "Offline · Draft saved in this window" : automatic || "Waiting for PC"
        if (dock.remote && dock.desktopLocked)
            return dock.busy ? "Waiting for Windows to unlock…" : "Windows locked"
        if (dock.remote && dock.busy) return "Waiting for PC…"
        if (dock.draftValidation) return dock.draftValidation
        if (!edited) return automatic
        const names = dock.editedRoles.map(role => role === "macbook" ? "MacBook" :
            roles[monitors.findIndex(m => m.role === role)]).filter(Boolean)
        if (!names.length) return "Unsaved changes"
        const scope = names.length > 3 ? names.length + " displays" : names.join(", ")
        return (dock.bitrateOnly ? "Bitrate change" : names.length === 1 ? "Edited display" : "Edited displays") + "  ·  " + scope
    }

    function openRate(target, frames, amount) { sheets.openRate(target, frames, amount) }
    onPageChanged: scene.forceActiveFocus()

    EditorSheets { id: sheets; win: win }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Ui.SettingsRow {
            Layout.leftMargin: 22
            Layout.rightMargin: 22
            Layout.preferredHeight: win.height < 680 ? 62 : 76
            spacing: 11
            Rectangle {
                visible: win.width >= 880
                width: 40; height: 40; radius: 10; color: "#152f3b"
                Row {
                    anchors.centerIn: parent; spacing: 3
                    Rectangle { y: 4; width: 6; height: 16; radius: 1.5; color: "#76dfff" }
                    Rectangle { y: 4; width: 13; height: 16; radius: 1.5; color: "#76dfff" }
                    Rectangle { width: 6; height: 24; radius: 1.5; color: "#76dfff" }
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.preferredWidth: 180
                Layout.minimumWidth: 112
                spacing: 3
                Ui.Title { text: win.title; font.pixelSize: win.width < 880 ? 15 : 18 }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Rectangle {
                        width: 7; height: 7; radius: 4
                        color: retryButton.visible ? Theme.danger : dock.desktopLocked ? Theme.muted :
                               dock.connected ? Theme.live : dock.busy ? Theme.accent : Theme.muted
                    }
                    Ui.Caption {
                        objectName: "sessionStatus"
                        Layout.fillWidth: true
                        text: dock.status || (!win.online ? "Waiting for PC…" : dock.connected ? "Connected" :
                              dock.busy ? "Connecting…" : "Disconnected")
                        ToolTip.visible: statusHover.hovered && truncated
                        ToolTip.text: text
                        HoverHandler { id: statusHover }
                    }
                }
            }
            Rectangle {
                implicitWidth: tabs.implicitWidth + 8
                implicitHeight: 40
                color: Theme.panel
                radius: 11
                Row {
                    id: tabs
                    anchors.centerIn: parent
                    spacing: 2
                    Repeater {
                        model: ["Displays", "General", dock.remote ? "Mac input" : "Keyboard", "Statistics"]
                        Ui.ButtonBase {
                            id: tab
                            required property string modelData
                            required property int index
                            readonly property bool selected: win.page === index
                            objectName: "tab" + index
                            text: modelData
                            implicitHeight: 32
                            implicitWidth: win.width < 885 ? 80 : 99
                            leftPadding: win.width < 885 ? 3 : 8
                            rightPadding: leftPadding
                            Accessible.checkable: true
                            Accessible.checked: selected
                            onClicked: win.page = index
                            contentItem: Ui.LabelText {
                                text: tab.text
                                color: tab.selected || tab.hovered ? Theme.fg : Theme.muted
                                font.weight: tab.selected ? Font.DemiBold : Font.Medium
                                horizontalAlignment: Text.AlignHCenter
                            }
                            background: Rectangle {
                                color: tab.selected ? Theme.raised : tab.hovered ? Theme.field : "transparent"
                                radius: 8
                                border.color: Theme.accent
                                border.width: tab.visualFocus ? 2 : 0
                                Behavior on color { ColorAnimation { duration: Theme.timing } }
                            }
                        }
                    }
                }
            }
            Item { Layout.fillWidth: true; Layout.preferredWidth: win.width < 885 ? 12 : 100 }
            Ui.ButtonBase {
                id: retryButton
                objectName: "retryOutputs"
                visible: dock.connected && Object.keys(dock.issues).length > 0
                enabled: !win.edited && !dock.busy && win.canCommand
                text: "Retry"
                onClicked: dock.retryOutputs()
            }
            Ui.ButtonBase {
                objectName: "connectButton"
                readonly property bool cancelQueued: dock.remote && dock.desktopLocked && dock.busy && !dock.connected
                prominent: !win.locked && !win.edited
                readonly property bool canStart: !win.edited && (!dock.validation || (dock.remote && dock.desktopLocked))
                enabled: dock.canQueueConnection ? dock.busy || !win.edited :
                         cancelQueued ? win.online : win.canCommand && (win.locked || canStart)
                Layout.preferredWidth: win.width < 885 ? 108 : 128
                Layout.preferredHeight: 38
                text: dock.connected ? "Disconnect" : dock.busy ? "Cancel" : "Connect"
                onClicked: { forceActiveFocus(); if (win.locked || !win.edited) dock.toggle() }
            }
        }
        Ui.Rule {}
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 64
            color: Theme.raised
            visible: !dock.remote && dock.pin.length > 0
            RowLayout {
                anchors.fill: parent; anchors.leftMargin: 22; anchors.rightMargin: 22
                Ui.LabelText { Layout.fillWidth: true; text: "Enter this PIN in Wireless Dock on your Mac" }
                Ui.LabelText { text: dock.pin; font.pixelSize: 28; font.letterSpacing: 6; font.weight: Font.DemiBold; color: Theme.accent }
            }
        }

        Item {
            id: scene
            Layout.fillWidth: true
            Layout.fillHeight: true
            Ui.LabelText {
                visible: !dock.remoteLoaded && (win.page !== 2 || !dock.remote)
                anchors.centerIn: parent
                color: Theme.muted
                text: "Waiting for displays…"
            }
            DisplaysPage {
                id: displaysPage
                editor: win
                sheets: sheets
                visible: win.page === 0 && dock.remoteLoaded
                anchors.fill: parent
                anchors.margins: win.height < 680 ? 14 : 20
            }
            ScrollPane {
                anchors.fill: parent
                visible: win.page === 1 && dock.remoteLoaded
                padding: 24
                maximumWidth: 980
                page: GeneralSettings {
                    id: generalPage
                    editor: win
                    onForgetMac: sheets.confirmRemoval(true)
                    onRemoveWorkspace: (name) => sheets.removeSaved(name)
                }
            }
            ScrollPane {
                anchors.fill: parent
                visible: win.page === 2 && dock.remote
                padding: 24
                maximumWidth: 980
                page: MacInputSettings {
                    editor: win
                }
            }
            ScrollPane {
                anchors.fill: parent
                visible: win.page === 2 && !dock.remote
                padding: 24
                maximumWidth: 740
                page: WindowsKeyboard {}
            }
            ScrollView {
                visible: win.page === 3 && dock.remoteLoaded
                anchors.fill: parent
                anchors.margins: 20
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                TextArea {
                    objectName: "stats"
                    text: dock.stats || "No stream data yet."
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextEdit.Wrap
                    textFormat: TextEdit.PlainText
                    padding: 18
                    font.family: Qt.platform.os === "windows" ? "Consolas" : "Menlo"
                    font.pixelSize: 14
                    color: Theme.fg; selectedTextColor: Theme.actionText; selectionColor: Theme.action
                    background: Ui.FieldBox { color: Theme.panel }
                }
            }
        }
        Ui.Rule { visible: footer.visible }
        Ui.SettingsRow {
            id: footer
            visible: win.draftActions || !!win.footerMessage
            Layout.leftMargin: 22
            Layout.rightMargin: 22
            Layout.preferredHeight: win.height < 680 ? 54 : 64
            Ui.LabelText {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                maximumLineCount: 2
                color: win.online && dock.draftValidation && !dock.desktopLocked ? Theme.danger : win.edited ? Theme.fg : Theme.muted
                objectName: "draftSummary"
                text: win.footerMessage
            }
            Ui.ButtonBase {
                objectName: "discardButton"
                visible: win.draftActions
                Layout.preferredWidth: 100
                text: "Discard"
                enabled: win.edited && (!dock.remote || !dock.busy)
                onClicked: { forceActiveFocus(); dock.discard() }
            }
            Ui.ButtonBase {
                objectName: "applyButton"
                visible: win.draftActions
                Layout.preferredWidth: 112
                text: "Apply"
                prominent: true
                enabled: win.canCommand && win.edited && !dock.busy && (win.inputPending || !dock.draftValidation)
                onClicked: { forceActiveFocus(); dock.apply() }
            }
        }
    }
}
