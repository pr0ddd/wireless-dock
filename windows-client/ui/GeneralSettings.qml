// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "."
import "controls" as Ui

GridLayout {
    id: general
    required property var editor
    readonly property var cfg: editor.cfg
    readonly property bool volumePending: vol.pressed
    readonly property var outputChoices: {
        let labels = ["System default"]
        for (const out of dock.outputs) labels.push(out.label)
        if (cfg.outputId && !dock.outputs.some(item => item.id === cfg.outputId))
            labels.push("Unavailable")
        return labels
    }
    signal forgetMac()
    signal removeWorkspace(string name)
    columns: width < 870 ? 1 : 2
    columnSpacing: 24
    rowSpacing: 24

    ColumnLayout {
        Layout.fillWidth: true
        Layout.preferredWidth: 430
        Layout.alignment: Qt.AlignTop
        spacing: 24
        Ui.Group {
            title: "Connection"
            visible: !dock.remote
            enabled: general.editor.canCommand
            Ui.SettingsRow {
                Ui.Field {
                    objectName: "host"
                    Layout.fillWidth: true
                    text: general.cfg.host
                    placeholderText: "Mac hostname or IP"
                    maximumLength: 255
                    Accessible.name: placeholderText
                    onTextEdited: general.editor.inputPending = text !== general.cfg.host
                    onEditingFinished: {
                        if (text !== general.cfg.host) dock.change("host", text)
                        general.editor.inputPending = false
                    }
                }
                Ui.Caption { text: "Port" }
                Ui.NumberField {
                    Layout.preferredWidth: 85
                    current: general.cfg.port; low: 1; high: 65535
                    onEdited: (next) => dock.change("port", next)
                    Accessible.name: "Port"
                }
            }
            Ui.Note { text: "Leave the address empty to discover your Mac automatically." }
            Ui.Check {
                text: "Ask when Mac appears"
                checked: general.cfg.autoConnect
                onClicked: dock.change("autoConnect", checked)
            }
            Ui.SettingsRow {
                Ui.LabelText { text: "Reconnect for" }
                Ui.Gap {}
                Ui.NumberField {
                    Layout.preferredWidth: 75
                    current: general.cfg.grace; low: 0; high: 120
                    onEdited: (next) => dock.change("grace", next)
                    Accessible.name: "Reconnect grace in seconds"
                }
                Ui.Caption { text: "seconds" }
            }
            Ui.Rule {}
            Ui.SettingsRow {
                Ui.Note { text: "Pairing again requires a new PIN." }
                Ui.ButtonBase {
                    objectName: "forget"
                    text: "Forget Mac"
                    enabled: !general.editor.locked
                    alert: true
                    onClicked: general.forgetMac()
                }
            }
        }

        Ui.Group {
            title: "Video"
            enabled: general.editor.canCommand
            Ui.SettingsRow {
                Ui.LabelText { text: "Codec" }
                Ui.Gap {}
                Ui.Pick {
                    objectName: "codec"
                    Layout.preferredWidth: 169
                    model: ["Automatic", "H.264", "HEVC", "AV1"]
                    selection: general.cfg.codec
                    onActivated: (i) => { dock.change("codec", i); restoreSelection() }
                    Accessible.name: "Codec"
                }
            }
            Ui.Note {
                text: general.cfg.codec === 3 ? "AV1 requires hardware encoding on the Mac." :
                      "One codec is used for all Mac streams. For 4:4:4 color, choose Automatic or HEVC."
            }
            Ui.Rule { visible: !dock.remote }
            Ui.Check {
                visible: !dock.remote
                text: "View only"
                checked: general.cfg.viewOnly
                onClicked: dock.change("viewOnly", checked)
            }
            Ui.Check {
                visible: !dock.remote
                text: "Relative mouse"
                checked: general.cfg.relative
                enabled: !general.cfg.viewOnly
                onClicked: dock.change("relative", checked)
            }
            Ui.Check {
                visible: !dock.remote
                text: "Local cursor"
                checked: general.cfg.localCursor
                enabled: !general.cfg.viewOnly && !general.cfg.relative
                onClicked: dock.change("localCursor", checked)
            }
            Ui.Note {
                visible: !dock.remote && general.cfg.localCursor
                text: "The local cursor uses a standard arrow."
            }
        }
        Ui.Group {
            title: "Saved workspaces"
            visible: dock.workspaces.length > 0
            Repeater {
                model: dock.workspaces
                Ui.SettingsRow {
                    id: savedDesk
                    required property string modelData
                    Ui.LabelText { Layout.fillWidth: true; text: savedDesk.modelData }
                    Ui.Caption {
                        readonly property int n: dock.workspaceShortcut(savedDesk.modelData)
                        text: n ? "Control + Option + " + n : ""
                    }
                    Ui.IconAction {
                        glyph: "delete"
                        label: "Delete workspace"
                        onClicked: general.removeWorkspace(savedDesk.modelData)
                    }
                }
            }
        }
    }
    ColumnLayout {
        Layout.fillWidth: true
        Layout.preferredWidth: 430
        Layout.alignment: Qt.AlignTop
        spacing: 24
        Ui.Group {
            title: "Audio"
            enabled: general.editor.canCommand
            Ui.Check {
                text: "Play Mac audio on Windows"
                checked: general.cfg.audio
                onClicked: dock.change("audio", checked)
            }
            Ui.Rule {}
            Ui.Caption { text: "Output device" }
            Ui.Pick {
                Layout.fillWidth: true
                enabled: general.cfg.audio
                objectName: "audioOutput"
                model: general.outputChoices
                selection: !general.cfg.outputId ? 0 : dock.outputs.some(item => item.id === general.cfg.outputId)
                    ? dock.outputs.findIndex(item => item.id === general.cfg.outputId)+1 : general.outputChoices.length-1
                onActivated: (i) => {
                    if (i <= dock.outputs.length) dock.change("outputId", i ? dock.outputs[i-1].id : "")
                    restoreSelection()
                }
                Accessible.name: "Audio output"
                ToolTip.visible: hovered && contentItem.truncated
                ToolTip.text: displayText
            }
            Ui.SettingsRow {
                Ui.LabelText { text: "Volume" }
                Ui.Level {
                    id: vol
                    objectName: "volume"
                    Layout.fillWidth: true
                    enabled: general.cfg.audio
                    value: general.cfg.volume * 100
                    onMoved: if (!pressed) dock.change("volume", value / 100)
                    onPressedChanged: if (!pressed) dock.change("volume", amount / 100)
                    Accessible.name: "Volume"
                }
                Ui.Caption { Layout.preferredWidth: 45; horizontalAlignment: Text.AlignRight; text: vol.amount + "%" }
            }
        }
        Ui.Group {
            title: "Appearance"
            Ui.SettingsRow {
                Ui.Check { text: "Dark theme"; checked: general.cfg.dark; onClicked: dock.change("dark", checked) }
                Ui.Gap {}
                Ui.Check { text: "Animations"; checked: general.cfg.motion; onClicked: dock.change("motion", checked) }
            }
        }
    }
}
