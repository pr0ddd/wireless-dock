// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "."
import "controls" as Ui

GridLayout {
    id: stream
    required property var editor
    required property int target
    readonly property bool bulk: target === -1
    readonly property var rows: bulk ? editor.streams :
        editor.monitors[target]?.enabled && editor.monitors[target].source !== "windows"
            ? [editor.monitors[target]] : []
    readonly property string name: bulk ? "All Mac displays" : (editor.roles[target] || "")
    signal customRate(int target, bool frames, real amount)
    Layout.fillWidth: true
    columns: 2
    columnSpacing: 12
    rowSpacing: 6

    function common(key) {
        if (!rows.length) return undefined
        const first = rows[0][key]
        return rows.every(m => m[key] === first) ? first : undefined
    }

    component Rate: Ui.Pick {
        id: rate
        required property bool frames
        readonly property string unit: frames ? "FPS" : "Mbps"
        readonly property string key: frames ? "fps" : "bitrate"
        readonly property var choices: frames ? [30, 45, 60, 90, 120, 144, 165, 240]
                                             : [15, 20, 30, 45, 50, 60, 75, 90, 100, 120, 150, 200]
        readonly property real amount: (stream.common(key) ?? 0) / (frames ? 1 : 1000000)
        objectName: (stream.bulk ? "all_" : "") + key
        enabled: stream.rows.length > 0
        Layout.fillWidth: true
        Layout.preferredWidth: 150
        Layout.minimumWidth: 106
        model: choices.map(n => n + " " + unit).concat(["Custom…"])
        selection: choices.indexOf(amount)
        displayText: amount ? amount + " " + unit : "Mixed"
        Accessible.name: stream.name + (frames ? " frame rate" : " bitrate")
        onActivated: (i) => {
            if (i === choices.length) stream.customRate(stream.target, frames, amount)
            else dock.setRates(stream.target, frames ? choices[i] : 0, frames ? 0 : choices[i])
            restoreSelection()
        }
    }

    component Format: Ui.Pick {
        id: format
        required property bool chroma
        readonly property string key: chroma ? "yuv444" : "hidpi"
        readonly property var commonValue: stream.common(key)
        objectName: (stream.bulk ? "all_" : "") + key
        enabled: stream.rows.length > 0
        Layout.fillWidth: true
        Layout.preferredWidth: 150
        Layout.minimumWidth: 106
        model: chroma ? ["4:2:0", "4:4:4"] : ["1×", "HiDPI 2×"]
        selection: commonValue === undefined ? -1 : Number(commonValue)
        displayText: selection < 0 ? "Mixed" : model[selection]
        Accessible.name: stream.name + (chroma ? " chroma" : " scaling")
        onActivated: (i) => {
            dock.setFormat(stream.target, key, i === 1)
            restoreSelection()
        }
    }

    Ui.Caption { text: "Frame rate" }
    Ui.Caption { text: stream.bulk ? "Bitrate per display" : "Bitrate" }
    Rate { frames: true }
    Rate { frames: false }
    Ui.Caption { Layout.topMargin: 6; text: "Color sampling" }
    Ui.Caption { Layout.topMargin: 6; text: "Scaling" }
    Format { chroma: true }
    Format { chroma: false }
}
