// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Window

ApplicationWindow {
    id: win
    objectName: "dockPanel"
    title: "Wireless Dock"
    minimumWidth: 740
    minimumHeight: 510
    width: Math.min(dock.remote ? 1180 : 1100, Screen.desktopAvailableWidth - 40)
    height: Math.min(850, Screen.desktopAvailableHeight - 72)
    visible: false
    color: base
    font.family: Qt.platform.os === "windows" ? "Segoe UI Variable" : Qt.application.font.family
    font.pixelSize: 14
    property int page: 0
    // The compact editor and the map share a persistent identity. Physical
    // order can change as a display appears to the left of the current one.
    property string selectedRole: "center"
    property bool inputPending: false
    readonly property bool editingPending: inputPending || customRate.opened || board.moving >= 0 || vol.pressed
    readonly property bool edited: dock.dirty || inputPending
    readonly property bool online: dock.remoteAvailable && dock.remoteLoaded
    readonly property bool canCommand: online && (!dock.remote || !dock.busy)
    readonly property var cfg: dock.config
    readonly property var monitors: cfg.monitors
    readonly property int macIndex: monitors.length
    readonly property int centerIndex: Math.max(0, monitors.findIndex(m => m.role === "center"))
    readonly property var centerDisplay: monitors[centerIndex]
    readonly property bool streamGrid: canonical && nativeRows.length === 0
    readonly property bool canonical: monitors.map(m => m.role).join(",") === "left,center,right"
    readonly property string topology: JSON.stringify(monitors.map(m => [m.role, m.screen, m.present]))
    readonly property int activeMonitor: {
        if (selectedRole === "macbook") return macIndex
        const index = monitors.findIndex(m => m.role === selectedRole)
        return index < 0 ? centerIndex : index
    }
    readonly property bool laptop: activeMonitor === macIndex
    readonly property bool windows: !laptop && monitor?.source === "windows"
    readonly property var nativeRows: monitors.filter(m => m.enabled && m.source === "windows")
    function applyLayoutPreset(i) {
        const firstSide = monitors.findIndex(m => m.role !== "center" && m.enabled)
        for(let n=0; n<monitors.length; ++n){
            if(!monitors[n].enabled) continue
            const useWindows = i===3 || (i===1 && n===firstSide) || (i===2 && n===centerIndex)
            dock.edit(n,"source",useWindows ? "windows" : "mac")
        }
    }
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
        if (!board.activeFocus && inputPending) scene.forceActiveFocus()
        selectedRole = index === macIndex ? "macbook" : monitors[index].role
    }
    function targetRows(index) {
        if (index < 0) return monitors.filter(m => m.enabled && m.source !== "windows")
        return monitors[index] && monitors[index].enabled && monitors[index].source !== "windows" ? [monitors[index]] : []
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
    readonly property bool dark: cfg.dark
    property bool individual: false
    readonly property bool locked: dock.busy || dock.connected
    readonly property int timing: cfg.motion ? 160 : 0
    readonly property color base: dark ? "#13181d" : "#eef3f6"
    readonly property color panel: dark ? "#1b232a" : "#ffffff"
    readonly property color raised: dark ? "#25313a" : "#edf0f7"
    readonly property color line: dark ? "#394954" : "#bdcdd6"
    readonly property color fg: dark ? "#f1f8fb" : "#132934"
    readonly property color muted: dark ? "#a5bac6" : "#465e6a"
    readonly property color accent: dark ? "#76dfff" : "#006a8c"
    readonly property color action: dark ? "#78ddfc" : "#00688e"
    readonly property color actionText: dark ? "#062533" : "#ffffff"
    readonly property color danger: dark ? "#ffac9f" : "#b32728"
    readonly property color live: dark ? "#56e0b0" : "#008353"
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
    readonly property var outputChoices: {
        let labels = ["System default"]
        for (const out of dock.outputs) labels.push(out.label)
        if (cfg.outputId && !dock.outputs.some(item => item.id === cfg.outputId))
            labels.push("Unavailable")
        return labels
    }
    onClosing: (event) => {
        if (dock.remote || dock.hasTray || dock.connected) {
            event.accepted = false
            hide()
        } else Qt.quit()
    }
    onPageChanged: { scene.forceActiveFocus(); Qt.callLater(() => { viewport.contentY = 0 }) }
    onActiveFocusItemChanged: {
        if (!activeFocusItem || !viewport || !scene) return
        let child = activeFocusItem
        while (child && child !== scene) child = child.parent
        if (!child) return
        const y = activeFocusItem.mapToItem(scene, 0, 0).y
        if (y < viewport.contentY)
            viewport.contentY = Math.max(0, y - 14)
        else if (y + activeFocusItem.height > viewport.contentY + viewport.height)
            viewport.contentY = Math.min(viewport.contentHeight - viewport.height, y + activeFocusItem.height + 14 - viewport.height)
    }

    component LabelText: Text {
        font.family: win.font.family
        color: win.fg
        textFormat: Text.PlainText
        font.pixelSize: 14
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
    }
    component Caption: LabelText { font.pixelSize: 13; color: win.muted }
    component Title: LabelText { font.pixelSize: 17; font.weight: Font.DemiBold }
    component ButtonBase: Button {
        id: b
        property bool prominent: false
        property bool subtle: false
        property bool alert: false
        focusPolicy: Qt.StrongFocus
        hoverEnabled: true
        leftPadding: 14
        rightPadding: 14
        implicitHeight: 38
        opacity: enabled ? 1 : 0.53
        contentItem: LabelText {
            text: b.text
            color: b.alert ? win.danger : b.prominent ? win.actionText : b.subtle ? win.accent : win.fg
            font.weight: Font.Medium
            horizontalAlignment: Text.AlignHCenter
        }
        background: Rectangle {
            radius: 8
            color: {
                const c = b.prominent ? win.action : b.subtle ? "transparent" : win.raised
                if (b.down) return Qt.darker(b.prominent ? c : win.raised, 1.15)
                if (b.hovered) return Qt.lighter(b.prominent ? c : win.raised, win.dark ? 1.12 : 1.05)
                return c
            }
            border.width: b.visualFocus ? 2 : 0
            border.color: win.fg
            Behavior on color { ColorAnimation { duration: win.timing } }
        }
        HoverHandler { cursorShape: Qt.PointingHandCursor }
    }
    component FieldBox: Rectangle {
        property bool focused: false
        property bool hovered: false
        radius: 6
        color: win.panel
        border.color: focused ? win.accent : hovered ? win.muted : win.line
        border.width: focused ? 2 : 1
        Behavior on border.color { ColorAnimation { duration: win.timing } }
    }
    component Field: TextField {
        id: f
        implicitHeight: 38
        leftPadding: 12
        rightPadding: 10
        color: win.fg
        placeholderTextColor: win.muted
        selectedTextColor: win.actionText
        selectionColor: win.action
        hoverEnabled: true
        selectByMouse: true
        opacity: enabled ? 1 : 0.58
        background: FieldBox { focused: f.activeFocus; hovered: f.hovered }
    }
    component NumberField: Field {
        id: num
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
        onEditingFinished: {
            const parsed = Number(text)
            if (capturedOwner === editOwner && acceptableInput && Number.isInteger(parsed) && parsed !== current)
                edited(parsed)
            text = Qt.binding(() => String(current))
            win.inputPending = false
        }
        Keys.onUpPressed: edited(Math.min(high, current + step))
        Keys.onDownPressed: edited(Math.max(low, current - step))
        onTextEdited: {
            capturedOwner = editOwner
            win.inputPending = text !== String(current)
        }
        onActiveFocusChanged: {
            if (activeFocus) {
                capturedOwner = editOwner
                selectAll()
            } else {
                if (capturedOwner === editOwner && win.inputPending && acceptableInput) edited(Number(text))
                text = Qt.binding(() => String(current))
                win.inputPending = false
            }
        }
    }
    component Pick: ComboBox {
        id: c
        required property int selection
        property int popupWidth: width
        currentIndex: selection
        // A popup opened for an old list must never edit its replacement.
        Connections {
            target: win
            function onTopologyChanged() {
                if (c.popup.visible) c.popup.close()
            }
        }
        // QQuickComboBox resets the index to zero when its data model changes.
        // Language changes and hot-plug events can update the labels alone.
        onModelChanged: Qt.callLater(restoreSelection)
        function restoreSelection() { currentIndex = Qt.binding(() => selection) }
        implicitHeight: 38
        leftPadding: 12
        rightPadding: 30
        hoverEnabled: true
        opacity: enabled ? 1 : 0.58
        contentItem: LabelText { text: c.displayText }
        background: FieldBox { focused: c.visualFocus || c.down; hovered: c.hovered }
        indicator: Item {
            x: c.width - width - 12
            y: c.height / 2 - 4
            width: 10; height: 8
            Repeater {
                model: 2
                Rectangle {
                    required property int index
                    y: 3; width: 7; height: 1.7; radius: 1
                    x: index * 4 - 0.5
                    rotation: index === 0 ? 45 : -45
                    color: win.muted
                }
            }
        }
        delegate: ItemDelegate {
            id: item
            required property int index
            width: c.popupWidth - 10
            height: 38
            highlighted: c.highlightedIndex === index
            contentItem: LabelText { text: c.textAt(item.index); color: item.index === c.currentIndex ? win.accent : win.fg }
            background: Rectangle { color: item.highlighted ? win.raised : win.panel; radius: 5 }
        }
        popup: Popup {
            y: c.height + 4
            width: c.popupWidth
            x: Math.min(0, c.width - width)
            implicitHeight: Math.min(246, contentItem.implicitHeight + 10)
            padding: 5
            topMargin: 8; bottomMargin: 8
            contentItem: ListView {
                clip: true
                implicitHeight: contentHeight
                model: c.popup.visible ? c.delegateModel : null
                currentIndex: c.highlightedIndex
                ScrollIndicator.vertical: ScrollIndicator {}
            }
            background: FieldBox {}
        }
        HoverHandler { cursorShape: Qt.PointingHandCursor }
    }
    component RatePick: Pick {
        id: rate
        required property int target
        required property bool frames
        readonly property string unit: frames ? "FPS" : "Mbps"
        readonly property string key: frames ? "fps" : "bitrate"
        readonly property var choices: frames ? [30, 45, 60, 90, 120, 144, 165, 240]
                                             : [15, 20, 30, 45, 50, 60, 75, 90, 100, 120, 150, 200]
        readonly property var rows: win.targetRows(target)
        readonly property real amount: {
            if (!rows.length || rows.some(m => m[key] !== rows[0][key])) return 0
            return rows[0][key] / (frames ? 1 : 1000000)
        }
        objectName: key + (target < 0 ? "" : target)
        enabled: rows.length > 0
        Layout.fillWidth: true
        Layout.preferredWidth: 160
        Layout.minimumWidth: 116
        model: choices.map(n => n + " " + unit).concat(["Custom…"])
        selection: choices.indexOf(amount)
        displayText: !rows.length ? (target >= 0 && win.monitors[target]?.source === "windows" ? "Windows" : "Off") :
                     amount ? amount + " " + unit : "Mixed"
        Accessible.name: (target < 0 ? "All displays" : win.roles[target]) + (frames ? " frame rate" : " bitrate")
        onActivated: (i) => {
            if (i === choices.length) customRate.begin(target, frames, amount)
            else dock.setRates(target, frames ? choices[i] : 0, frames ? 0 : choices[i])
            restoreSelection()
        }
    }

    component ScopeButton: ButtonBase {
        id: scope
        required property bool separate
        readonly property bool chosen: win.individual === separate
        objectName: separate ? "perDisplay" : "allDisplays"
        text: separate ? "Per display" : "All displays"
        Accessible.checkable: true
        Accessible.checked: chosen
        implicitHeight: 32
        leftPadding: 12; rightPadding: 12
        contentItem: LabelText {
            text: scope.text
            color: scope.chosen ? win.accent : scope.hovered ? win.fg : win.muted
            horizontalAlignment: Text.AlignHCenter
            font.weight: Font.Medium
        }
        background: Rectangle {
            radius: 6
            color: scope.chosen ? win.raised : "transparent"
            border.width: scope.visualFocus ? 1 : 0
            border.color: win.accent
        }
        onClicked: win.individual = separate
    }
    component FormatPick: Pick {
        id: format
        required property int target
        required property bool chroma
        readonly property string key: chroma ? "yuv444" : "hidpi"
        readonly property var rows: win.targetRows(target)
        objectName: key + (target < 0 ? "" : target)
        enabled: rows.length > 0
        Layout.fillWidth: true
        Layout.preferredWidth: 160
        Layout.minimumWidth: 116
        model: chroma ? ["4:2:0", "4:4:4"] : ["1×", "HiDPI 2×"]
        selection: !rows.length || rows.some(m => m[key] !== rows[0][key]) ? -1 : Number(rows[0][key])
        displayText: !rows.length ? (target >= 0 && win.monitors[target]?.source === "windows" ? "Windows" : "Off") :
                     selection < 0 ? "Mixed" : model[selection]
        Accessible.name: (target < 0 ? "All displays" : win.roles[target]) + (chroma ? " chroma" : " scaling")
        onActivated: (i) => {
            dock.setFormat(target, key, i === 1)
            restoreSelection()
        }
    }
    component Dimension: NumberField {
        id: dimension
        required property string field
        readonly property bool position: field === "x" || field === "y"
        objectName: field
        Layout.fillWidth: true
        Layout.preferredWidth: 100
        current: win.monitor[field]
        editOwner: win.topology + "|" + win.selectedRole
        low: position ? -65535 : 640
        high: position ? 65535 : 3840
        step: position ? 1 : 2
        enabled: position ? win.activeMonitor !== win.centerIndex && win.monitor.enabled : !win.laptop
        Accessible.name: field
        onEdited: (next) => dock.edit(win.activeMonitor, field, next)
    }
    component Check: CheckBox {
        id: chk
        spacing: 10
        implicitHeight: 38
        padding: 0
        hoverEnabled: true
        opacity: enabled ? 1 : 0.54
        contentItem: LabelText { text: chk.text; leftPadding: 49 }
        indicator: Rectangle {
            x: 0; y: (chk.height - height) / 2
            width: 39; height: 23; radius: height / 2
            color: chk.checked ? win.action : win.raised
            border.width: chk.visualFocus ? 2 : 1
            border.color: chk.visualFocus ? win.fg : chk.checked ? win.action : chk.hovered ? win.fg : win.muted
            Behavior on color { ColorAnimation { duration: win.timing } }
            Rectangle {
                x: chk.checked ? 19 : 4; y: 3.5
                width: 16; height: 16; radius: 8
                color: chk.checked ? win.actionText : win.muted
                Behavior on x { NumberAnimation { duration: win.timing; easing.type: Easing.OutCubic } }
            }
        }
        HoverHandler { cursorShape: Qt.PointingHandCursor }
    }
    component IconAction: Button {
        id: ic
        required property string glyph
        required property string label
        implicitHeight: 38
        implicitWidth: 38
        hoverEnabled: true
        Accessible.name: label
        ToolTip.visible: hovered || visualFocus
        ToolTip.delay: 450
        ToolTip.text: label
        background: FieldBox { focused: ic.visualFocus; hovered: ic.hovered }
        contentItem: Canvas {
            property color ink: ic.down || ic.hovered ? win.accent : win.fg
            onInkChanged: requestPaint()
            onPaint: {
                const c = getContext("2d")
                c.clearRect(0,0,width,height)
                c.save()
                c.translate(width/2,height/2)
                c.lineWidth = 1.65
                c.lineCap = "round"
                c.lineJoin = "round"
                c.strokeStyle = ink
                c.beginPath()
                if (ic.glyph === "duplicate") {
                    c.rect(-3,-3,10,10)
                    c.moveTo(-6,3); c.lineTo(-7,3); c.lineTo(-7,-7); c.lineTo(3,-7); c.lineTo(3,-6)
                } else {
                    c.moveTo(-8,-5); c.lineTo(8,-5)
                    c.moveTo(-3,-7); c.lineTo(3,-7)
                    c.moveTo(-6,-4); c.lineTo(-5,7); c.lineTo(5,7); c.lineTo(6,-4)
                    for (let x of [-2,2]) { c.moveTo(x,-1); c.lineTo(x,4) }
                }
                c.stroke(); c.restore()
            }
        }
        HoverHandler { cursorShape: Qt.PointingHandCursor }
    }
    component Rule: Rectangle { Layout.fillWidth: true; height: 1; color: win.line }
    component Gap: Item { Layout.fillWidth: true }
    component SettingsRow: RowLayout { Layout.fillWidth: true; spacing: 12 }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        RowLayout {
            Layout.leftMargin: 26; Layout.rightMargin: 26
            Layout.fillWidth: true; Layout.preferredHeight: 70; spacing: 12
            Rectangle {
                width: 41; height: 41; radius: 9; color: "#152f3b"
                Row {
                    anchors.centerIn: parent; spacing: 3
                    Rectangle { y: 4; width: 6; height: 16; radius: 1.5; color: "#76dfff" }
                    Rectangle { y: 4; width: 13; height: 16; radius: 1.5; color: "#76dfff" }
                    Rectangle { width: 6; height: 24; radius: 1.5; color: "#76dfff" }
                }
            }
            ColumnLayout {
                Layout.fillWidth: true; spacing: 3
                LabelText { text: win.title; font.pixelSize: 20; font.weight: Font.DemiBold }
                RowLayout {
                    Layout.fillWidth: true; spacing: 7
                    Rectangle { width: 8; height: 8; radius: 4; color: dock.connected ? win.live : dock.busy ? win.accent : win.muted }
                    Caption {
                        Layout.fillWidth: true
                        text: dock.status || (!win.online ? "Waiting for PC…" : dock.connected ? "Connected" :
                            dock.busy ? "Connecting…" : "Disconnected")
                        ToolTip.visible: statusHover.hovered && truncated
                        ToolTip.text: text
                        HoverHandler { id: statusHover }
                    }
                }
            }
            ButtonBase {
                objectName: "connectButton"
                prominent: !win.locked && !win.edited
                enabled: win.canCommand && (win.locked || (!win.edited && !dock.validation))
                Layout.preferredWidth: 160; Layout.preferredHeight: 42
                text: dock.connected ? "Disconnect" :
                      dock.busy ? "Cancel" : "Connect"
                onClicked: { forceActiveFocus(); if (win.locked || !win.edited) dock.toggle() }
            }
        }
        RowLayout {
            Layout.leftMargin: 26; Layout.rightMargin: 26
            Layout.fillWidth: true; spacing: 26
            Repeater {
                model: ["Displays", "Settings", dock.remote ? "Mac input" : "Keyboard", "Statistics"]
                Button {
                    id: tab
                    required property string modelData
                    required property int index
                    objectName: "tab" + index
                    visible: true
                    text: modelData
                    hoverEnabled: true
                    implicitHeight: 42
                    padding: 0
                    onClicked: win.page = index
                    contentItem: LabelText {
                        text: tab.text
                        color: win.page === tab.index || tab.hovered ? win.fg : win.muted
                        font.weight: Font.Medium
                    }
                    background: Rectangle {
                        color: "transparent"; radius: 4
                        border.color: win.accent; border.width: tab.visualFocus ? 2 : 0
                        Rectangle {
                            anchors.bottom: parent.bottom
                            height: 3; width: parent.width; radius: 1.5
                            color: win.accent
                            opacity: win.page === tab.index ? 1 : 0
                            Behavior on opacity { NumberAnimation { duration: win.timing } }
                        }
                    }
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                }
            }
            Gap {}
        }
        Rule {}
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 70
            color: win.raised
            visible: !dock.remote && dock.pin.length > 0
            RowLayout {
                anchors.fill: parent; anchors.leftMargin: 26; anchors.rightMargin: 26
                LabelText { Layout.fillWidth: true; text: "Enter this PIN in Wireless Dock on your Mac" }
                LabelText { text: dock.pin; font.pixelSize: 30; font.letterSpacing: 7; font.weight: Font.DemiBold; color: win.accent }
            }
        }

        LabelText {
            visible: !dock.remoteLoaded
            horizontalAlignment: Text.AlignHCenter
            Layout.fillWidth: true; Layout.fillHeight: true
            color: win.muted
            text: "Waiting for displays…"
        }
        Flickable {
            id: viewport
            visible: dock.remoteLoaded
            Layout.fillWidth: true; Layout.fillHeight: true
            clip: true
            contentWidth: width
            contentHeight: scene.height
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            Item {
                id: scene
                width: viewport.width
                height: pageStack.implicitHeight + 38
                ColumnLayout {
                    id: pageStack
                    spacing: 0
                    x: 26; y: 18
                    width: parent.width - 52
                    ColumnLayout {
                        id: displaysPage
                        enabled: win.canCommand
                        visible: win.page === 0
                        Layout.fillWidth: true; spacing: 14
                        SettingsRow {
                            visible: !dock.remote
                            Caption { text: "Profile" }
                            Pick {
                                objectName: "profiles"
                                Layout.preferredWidth: win.width < 830 ? 128 : 152
                                model: dock.profiles
                                selection: dock.profiles.indexOf(dock.profile)
                                onActivated: (i) => dock.selectProfile(dock.profiles[i])
                                Accessible.name: "Profile"
                            }
                            IconAction {
                                glyph: "duplicate"
                                label: "Duplicate profile"
                                onClicked: { newName.clear(); createProfile.error = false; createProfile.open(); newName.forceActiveFocus() }
                            }
                            IconAction {
                                visible: dock.profiles.length > 1
                                glyph: "delete"
                                label: "Delete profile"
                                onClicked: { confirm.forget = false; confirm.open() }
                            }
                            Gap {}
                        }
                        SettingsRow {
                            visible: dock.remote
                            Title { text: "Workspace" }
                            Pick {
                                objectName: "workspacePicker"
                                Layout.preferredWidth: win.width < 830 ? 150 : 208
                                selection: dock.workspaces.indexOf(dock.workspace)
                                model: dock.workspaces
                                enabled: dock.workspaces.length > 0
                                displayText: dock.workspace || "Custom"
                                Accessible.name: "Workspace"
                                onActivated: (i) => { dock.loadWorkspace(dock.workspaces[i]); restoreSelection() }
                            }
                            ButtonBase {
                                objectName: "saveWorkspace"
                                text: "Save…"
                                onClicked: {
                                    workspaceName.text = dock.workspace
                                    workspaceKey.currentIndex = dock.workspaceShortcut(dock.workspace)
                                    workspaceSheet.error = false
                                    workspaceSheet.open()
                                    workspaceName.forceActiveFocus()
                                }
                            }
                            Gap {}
                            Pick {
                                objectName: "sourcePresets"
                                Layout.preferredWidth: 168
                                selection: -1
                                displayText: "Source presets"
                                model: ["All macOS", "Hybrid", "Gaming", "All Windows"]
                                Accessible.name: displayText
                                onActivated: (i) => { win.applyLayoutPreset(i); restoreSelection() }
                            }
                        }
                        ColumnLayout {
                            id: ratesBlock
                            visible: win.targetRows(-1).length > 0
                            Layout.fillWidth: true
                            spacing: 12
                            SettingsRow {
                                Title { text: "Stream" }
                                Rectangle {
                                    color: win.panel
                                    radius: 9
                                    implicitWidth: switchRow.implicitWidth + 6
                                    implicitHeight: 38
                                    Row {
                                        id: switchRow
                                        anchors.centerIn: parent
                                        ScopeButton { separate: false }
                                        ScopeButton { separate: true }
                                    }
                                }
                                Gap {}
                                LabelText {
                                    objectName: "totalBitrate"
                                    text: win.totalMbps + " Mbps total"
                                    color: win.muted
                                }
                                Pick {
                                    id: presets
                                    objectName: "presets"
                                    visible: !win.individual || win.streamGrid
                                    Layout.preferredWidth: 124
                                    popupWidth: 268
                                    selection: -1
                                    displayText: "Presets"
                                    Accessible.name: "Stream presets"
                                    readonly property var pairs: [[60,30], [90,45], [120,60], [120,75], [144,90]]
                                    model: win.individual && win.canonical ?
                                        ["45 / 60 / 45 FPS", "60 / 120 / 60 FPS", "144 / 240 / 144 FPS  ·  HEVC",
                                         "30 / 60 / 30 Mbps", "45 / 90 / 45 Mbps", "60 / 120 / 60 Mbps", "75 / 150 / 75 Mbps"] :
                                        pairs.map(p => p[0] + " FPS   ·   " + p[1] + " Mbps")
                                    onActivated: (i) => {
                                        if (!win.individual) dock.setRates(-1, pairs[i][0], pairs[i][1])
                                        else if (win.canonical && i < 3) dock.preset([0,1,4][i])
                                        else if (win.canonical) dock.selectBitrate(i - 3)
                                        restoreSelection()
                                    }
                                }
                            }
                            GridLayout {
                                visible: !win.individual
                                Layout.fillWidth: true
                                columns: 4; columnSpacing: 12; rowSpacing: 6
                                Caption { text: "Frame rate" }
                                Caption { text: "Bitrate per display" }
                                Caption { text: "Chroma" }
                                Caption { text: "Scaling" }
                                RatePick { target: -1; frames: true }
                                RatePick { target: -1; frames: false }
                                FormatPick { target: -1; chroma: true }
                                FormatPick { target: -1; chroma: false }
                            }
                            GridLayout {
                                visible: win.individual && win.streamGrid
                                Layout.fillWidth: true
                                columns: 4; columnSpacing: 12; rowSpacing: 7
                                Item { implicitWidth: 98 }
                                Repeater {
                                    model: win.streamGrid ? win.monitors.length : 0
                                    Caption {
                                        required property int index
                                        text: win.roles[index] || ""
                                        color: win.monitors[index]?.enabled ? win.fg : win.muted
                                    }
                                }
                                LabelText { text: "Frame rate" }
                                Repeater {
                                    model: win.streamGrid ? win.monitors.length : 0
                                    RatePick { required property int index; target: index; frames: true }
                                }
                                LabelText { text: "Bitrate" }
                                Repeater {
                                    model: win.streamGrid ? win.monitors.length : 0
                                    RatePick { required property int index; target: index; frames: false }
                                }
                                LabelText { text: "Chroma" }
                                Repeater {
                                    model: win.streamGrid ? win.monitors.length : 0
                                    FormatPick { required property int index; target: index; chroma: true }
                                }
                                LabelText { text: "Scaling" }
                                Repeater {
                                    model: win.streamGrid ? win.monitors.length : 0
                                    FormatPick { required property int index; target: index; chroma: false }
                                }
                            }
                            // Rows keep all four controls aligned on desks with any
                            // number of screens, even in the narrow settings window.
                            ColumnLayout {
                                visible: win.individual && !win.streamGrid
                                Layout.fillWidth: true
                                spacing: 7
                                SettingsRow {
                                    spacing: win.width < 900 ? 8 : 12
                                    Repeater {
                                        model: ["Display", "Frame rate", "Bitrate", "Chroma", "Scaling"]
                                        Caption {
                                            required property string modelData
                                            Layout.fillWidth: true
                                            Layout.preferredWidth: 160
                                            Layout.minimumWidth: 116
                                            text: modelData
                                        }
                                    }
                                }
                                Repeater {
                                    model: win.streamGrid ? 0 : win.monitors.length
                                    SettingsRow {
                                        id: displayRow
                                        visible: win.monitors[index]?.source !== "windows"
                                        required property int index
                                        spacing: win.width < 900 ? 8 : 12
                                        ButtonBase {
                                            id: rowButton
                                            objectName: "streamDisplay" + displayRow.index
                                            Layout.fillWidth: true
                                            Layout.preferredWidth: 160
                                            Layout.minimumWidth: 116
                                            leftPadding: 8; rightPadding: 8
                                            text: win.roles[displayRow.index] || ""
                                            subtle: win.activeMonitor !== displayRow.index
                                            contentItem: LabelText {
                                                text: rowButton.text
                                                color: rowButton.subtle && !rowButton.hovered ? win.fg : win.accent
                                                font.weight: Font.Medium
                                            }
                                            Accessible.name: "Select " + text
                                            Accessible.checkable: true
                                            Accessible.checked: win.activeMonitor === displayRow.index
                                            ToolTip.visible: hovered && contentItem.truncated
                                            ToolTip.text: text
                                            onClicked: win.selectTile(displayRow.index)
                                        }
                                        RatePick { target: displayRow.index; frames: true }
                                        RatePick { target: displayRow.index; frames: false }
                                        FormatPick { target: displayRow.index; chroma: true }
                                        FormatPick { target: displayRow.index; chroma: false }
                                    }
                                }
                            }
                        }
                        Rule {}
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: win.width < 900 ? 16 : 24
                            ColumnLayout {
                                Layout.fillWidth: true
                                Layout.alignment: Qt.AlignTop
                                spacing: 10
                                SettingsRow {
                                    Title { text: "Arrangement" }
                                    Gap {}
                                    ButtonBase {
                                        objectName: "autoMap"
                                        visible: win.monitors.some(m => !m.autoScreen)
                                        text: "Auto map"
                                        subtle: true
                                        leftPadding: 4; rightPadding: 4
                                        onClicked: dock.resetMapping()
                                    }
                                    ButtonBase {
                                        text: "Reset layout"
                                        subtle: true
                                        rightPadding: 2
                                        onClicked: dock.resetLayout()
                                    }
                                }
                                Rectangle {
                                    Layout.fillWidth: true
                                    readonly property bool compact: win.individual && !win.canonical && win.monitors.length >= 4
                                    Layout.preferredHeight: Math.max(compact ? 166 : 302,
                                        viewport.height - ratesBlock.height - (dock.remote ? 114 : 166))
                                    Layout.maximumHeight: compact ? Layout.preferredHeight : Infinity
                                    radius: 11
                                    color: win.dark ? "#0e151a" : "#e4edf2"
                                    border.color: win.line
                                    clip: true
                                    ScreenMap {
                                        id: board
                                        objectName: "board"
                                        anchors.fill: parent; anchors.margins: 12
                                        clip: true
                                        controller: dock
                                        tiles: win.tiles
                                        labels: win.roles
                                        dark: win.dark
                                        timing: win.timing
                                        accent: win.accent
                                        active: win.activeMonitor
                                        onSelected: (index) => win.selectTile(index)
                                    }
                                }
                            }
                            ColumnLayout {
                                id: inspector
                                Layout.alignment: Qt.AlignTop
                                Layout.preferredWidth: win.width < 900 ? 260 : 308
                                Layout.minimumWidth: Layout.preferredWidth
                                Layout.maximumWidth: Layout.preferredWidth
                                spacing: 12
                                SettingsRow {
                                    Layout.preferredHeight: 38
                                    Title {
                                        objectName: "selectedDisplay"
                                        visible: win.canonical
                                        text: win.roles[win.activeMonitor] || ""
                                    }
                                    Pick {
                                        objectName: "displaySelector"
                                        visible: !win.canonical
                                        Layout.fillWidth: true
                                        popupWidth: Math.max(260, width)
                                        model: win.roles
                                        selection: win.activeMonitor
                                        onActivated: (i) => win.selectTile(i)
                                        Accessible.name: "Edit display"
                                        ToolTip.visible: hovered && contentItem.truncated
                                        ToolTip.text: displayText
                                    }
                                    Caption {
                                        objectName: "assignedOutput"
                                        visible: win.canonical
                                        Layout.fillWidth: true
                                        text: win.laptop ? "" : win.outputIndex < 0 ? "Unassigned" :
                                              dock.displays[win.outputIndex].name
                                        ToolTip.visible: outputHover.hovered && win.outputIndex >= 0
                                        ToolTip.text: win.outputIndex < 0 ? "" : dock.displays[win.outputIndex].label
                                        HoverHandler { id: outputHover }
                                    }
                                    Check {
                                        objectName: "enabled"
                                        visible: !win.laptop && win.activeMonitor !== win.centerIndex
                                        text: checked ? "On" : "Off"
                                        checked: win.monitor.enabled
                                        onClicked: dock.edit(win.activeMonitor, "enabled", checked)
                                    }
                                    Caption {
                                        visible: win.laptop || (win.activeMonitor === win.centerIndex &&
                                                 (!win.cfg.macbook.enabled || !win.monitor.present))
                                        text: !win.laptop && !win.monitor.present ? "Offline" : win.monitor.enabled ? "Primary" : "Off"
                                    }
                                }
                                SettingsRow {
                                    visible: !win.laptop && win.monitor.enabled
                                    LabelText { text: "Source" }
                                    Gap {}
                                    Pick {
                                        objectName: "sourcePicker"
                                        Layout.preferredWidth: 150
                                        selection: win.windows ? 1 : 0
                                        model: ["macOS", "Windows"]
                                        Accessible.name: "Display source"
                                        onActivated: (i) => { dock.edit(win.activeMonitor, "source", i ? "windows" : "mac"); restoreSelection() }
                                    }
                                }
                                SettingsRow {
                                    visible: win.windows && win.monitor.enabled
                                    Caption { text: "Mac desktop" }
                                    Gap {}
                                    Pick {
                                        objectName: "macDesktop"
                                        Layout.preferredWidth: 132
                                        model: ["Release","Suspend"]
                                        selection: win.monitor?.suspend ? 1 : 0
                                        Accessible.name: "Virtual Mac desktop"
                                        onActivated: (i) => { dock.edit(win.activeMonitor,"suspend",i===1); restoreSelection() }
                                    }
                                }
                                Check {
                                    visible: win.windows && win.monitor.enabled
                                    objectName: "macControl"
                                    text: "Control from Mac"
                                    checked: !!win.monitor?.macInput
                                    onClicked: dock.edit(win.activeMonitor,"macInput",checked)
                                }
                                ButtonBase {
                                    visible: dock.remote && win.windows && win.monitor.enabled && win.monitor.macInput
                                    enabled: dock.connected && !win.edited && !dock.busy
                                    text: "Focus Windows"
                                    Layout.fillWidth: true
                                    onClicked: dock.controlWindows(win.monitor.role)
                                }
                                RowLayout {
                                    id: brightnessRow
                                    Layout.fillWidth: true
                                    readonly property string role: win.laptop ? "" : win.monitor.role
                                    readonly property int confirmed: dock.brightness[role] ?? -1
                                    visible: dock.connected && !dock.busy && !win.laptop && confirmed >= 0
                                    spacing: 9
                                    Canvas {
                                        Layout.preferredWidth: 18; Layout.preferredHeight: 18
                                        property color ink: win.accent
                                        onInkChanged: requestPaint()
                                        onPaint: {
                                            const c = getContext("2d")
                                            c.clearRect(0,0,width,height)
                                            c.strokeStyle = ink
                                            c.lineWidth = 1.35
                                            c.lineCap = "round"
                                            c.beginPath()
                                            c.arc(9,9,3.8,0,Math.PI*2,false)
                                            for (let i=0; i<8; ++i) {
                                                const dx=Math.cos(i*Math.PI/4), dy=Math.sin(i*Math.PI/4)
                                                c.moveTo(9+dx*6.4,9+dy*6.4)
                                                c.lineTo(9+dx*8.2,9+dy*8.2)
                                            }
                                            c.stroke()
                                        }
                                        Accessible.ignored: true
                                    }
                                    LabelText {
                                        id: brightnessLabel
                                        text: "Brightness"
                                    }
                                    Slider {
                                        id: brightness
                                        objectName: "brightnessSlider"
                                        Layout.fillWidth: true; Layout.minimumWidth: 75
                                        Layout.preferredHeight: 36
                                        from: 0; to: 100; stepSize: 1
                                        live: false
                                        wheelEnabled: false
                                        property string gestureRole: ""
                                        value: Math.max(0, brightnessRow.confirmed)
                                        Accessible.name: brightnessLabel.text
                                        Accessible.description: "Changes monitor brightness immediately via DDC/CI."
                                        ToolTip.visible: hovered && !pressed
                                        ToolTip.delay: 450
                                        ToolTip.text: Accessible.description
                                        onVisibleChanged: if (!visible) gestureRole = ""
                                        onPressedChanged: {
                                            if (pressed) {
                                                gestureRole = brightnessRow.role
                                                return
                                            }
                                            if (visible && gestureRole !== "" && gestureRole === brightnessRow.role)
                                                dock.requestBrightness(gestureRole, Math.round(position * 100))
                                            gestureRole = ""
                                            // The controller supplies the actual value after a DDC write.
                                            value = Qt.binding(() => Math.max(0, brightnessRow.confirmed))
                                        }
                                        background: Rectangle {
                                            x: brightness.leftPadding; y: brightness.height/2 - 2
                                            width: brightness.availableWidth; height: 4; radius: 2; color: win.line
                                            Rectangle { width: brightness.visualPosition*parent.width; height: 4; radius: 2; color: win.action }
                                        }
                                        handle: Rectangle {
                                            width: 16; height: 16; radius: 8
                                            x: brightness.leftPadding + brightness.visualPosition * (brightness.availableWidth - width)
                                            y: brightness.height/2 - height/2
                                            color: win.action
                                            border.color: win.fg; border.width: brightness.visualFocus ? 2 : 0
                                        }
                                    }
                                    LabelText {
                                        objectName: "brightnessPercent"
                                        Layout.preferredWidth: 44
                                        text: (brightness.pressed ? Math.round(brightness.position * 100) : Math.max(0, brightnessRow.confirmed)) + "%"
                                    }
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 5
                                    visible: !win.windows || win.monitor.suspend
                                    Caption { text: win.windows ? "Mac resolution" : "Resolution" }
                                    SettingsRow {
                                        spacing: 8
                                        Dimension { field: "width" }
                                        Caption { text: "×" }
                                        Dimension { field: "height" }
                                    }
                                }
                                ButtonBase {
                                    visible: win.laptop && win.monitor.enabled
                                    Layout.fillWidth: true
                                    text: "Center below"
                                    onClicked: dock.moveMonitor(win.macIndex, Math.trunc((win.centerDisplay.width - win.cfg.macbook.width)/2),
                                                                win.centerDisplay.height, 0)
                                }
                                ColumnLayout {
                                    visible: !win.laptop && !win.windows
                                    Layout.fillWidth: true
                                    spacing: 5
                                    Caption { text: "Rotation" }
                                    Pick {
                                        objectName: "rotation"
                                        Layout.fillWidth: true
                                        model: ["0°", "90°", "180°", "270°"]
                                        selection: (win.monitor.rotation || 0) / 90
                                        onActivated: (i) => dock.edit(win.activeMonitor, "rotation", i * 90)
                                        Accessible.name: "Clockwise rotation"
                                    }
                                }
                                Rule {}
                                ButtonBase {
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
                                    Caption { visible: !win.laptop; text: "Physical display" }
                                    Pick {
                                        objectName: "physical"
                                        popupWidth: 428
                                        visible: !win.laptop
                                        Layout.fillWidth: true
                                        ToolTip.visible: hovered && contentItem.truncated
                                        ToolTip.text: displayText
                                        model: win.screenChoices
                                        selection: win.monitor.autoScreen ? 0 : !win.monitor.present ? win.screenChoices.length-1 :
                                            win.outputIndex+1
                                        onActivated: (i) => {
                                            if (i <= dock.displays.length) dock.edit(win.activeMonitor, "screen", i ? dock.displays[i-1].name : "")
                                        }
                                        Accessible.name: "Physical screen"
                                    }
                                    Caption { text: "Position" }
                                    SettingsRow {
                                        spacing: 8
                                        Caption { text: "X" }
                                        Dimension { field: "x" }
                                        Caption { text: "Y" }
                                        Dimension { field: "y" }
                                    }
                                }
                            }
                        }
                    }
                    ColumnLayout {
                        visible: win.page === 1
                        enabled: win.canCommand
                        Layout.fillWidth: true; spacing: 13
                        Title { visible: !dock.remote; text: "Connection" }
                        SettingsRow {
                            visible: !dock.remote
                            Caption { text: "Mac" }
                            Field {
                                id: host
                                objectName: "host"
                                Layout.fillWidth: true
                                text: win.cfg.host
                                placeholderText: "Discover automatically or enter Mac address"
                                maximumLength: 255
                                Accessible.name: "Mac hostname or IP"
                                onTextEdited: win.inputPending = text !== win.cfg.host
                                onEditingFinished: {
                                    if (text !== win.cfg.host) dock.change("host", text)
                                    win.inputPending = false
                                }
                            }
                            Caption { text: "Port" }
                            NumberField {
                                Layout.preferredWidth: 83
                                current: win.cfg.port; low: 1; high: 65535
                                onEdited: (next) => dock.change("port", next)
                                Accessible.name: "Port"
                            }
                            Check {
                                text: "Ask when Mac appears"
                                checked: win.cfg.autoConnect
                                onClicked: dock.change("autoConnect", checked)
                            }
                        }
                        Rule { visible: !dock.remote }
                        Title { text: "Streaming" }
                        SettingsRow {
                            LabelText { text: "Codec" }
                            Pick {
                                objectName: "codec"
                                Layout.preferredWidth: 178
                                model: ["Automatic", "H.264", "HEVC", "AV1"]
                                selection: win.cfg.codec
                                onActivated: (i) => dock.change("codec", i)
                                Accessible.name: "Codec"
                            }
                            Gap {}
                            LabelText { visible: !dock.remote; text: "Reconnect grace, s" }
                            NumberField {
                                visible: !dock.remote
                                Layout.preferredWidth: 100
                                current: win.cfg.grace; low: 0; high: 120
                                onEdited: (next) => dock.change("grace", next)
                                Accessible.name: "Reconnect grace in seconds"
                            }
                        }
                        Caption {
                            visible: win.cfg.codec === 3
                            Layout.fillWidth: true
                            text: "AV1 requires hardware encoding."
                            wrapMode: Text.Wrap
                        }
                        SettingsRow {
                            visible: !dock.remote
                            Check {
                                text: "View only"
                                checked: win.cfg.viewOnly
                                onClicked: dock.change("viewOnly", checked)
                            }
                            Gap {}
                            Check {
                                text: "Relative mouse"
                                checked: win.cfg.relative
                                enabled: !win.cfg.viewOnly
                                onClicked: dock.change("relative", checked)
                            }
                            Gap {}
                            Check {
                                text: "Local cursor"
                                checked: win.cfg.localCursor
                                enabled: !win.cfg.viewOnly && !win.cfg.relative
                                onClicked: dock.change("localCursor", checked)
                            }
                        }
                        Caption {
                            Layout.fillWidth: true
                            visible: !dock.remote && win.cfg.localCursor
                            text: "The local cursor uses a standard arrow."
                        }
                        Rule {}
                        Title { text: "Audio" }
                        SettingsRow {
                            Check {
                                text: "Stream audio"
                                checked: win.cfg.audio
                                onClicked: dock.change("audio", checked)
                            }
                            Pick {
                                Layout.fillWidth: true
                                enabled: win.cfg.audio
                                objectName: "audioOutput"
                                model: win.outputChoices
                                selection: !win.cfg.outputId ? 0 : dock.outputs.some(item => item.id === win.cfg.outputId)
                                    ? dock.outputs.findIndex(item => item.id === win.cfg.outputId)+1 : win.outputChoices.length-1
                                onActivated: (i) => { if (i <= dock.outputs.length) dock.change("outputId", i ? dock.outputs[i-1].id : "") }
                                Accessible.name: "Audio output"
                            }
                            Slider {
                                id: vol
                                objectName: "volume"
                                enabled: win.cfg.audio
                                from: 0; to: 100; stepSize: 1
                                Layout.preferredWidth: 156
                                value: win.cfg.volume * 100
                                live: false
                                onMoved: if (!pressed) dock.change("volume", value / 100)
                                onPressedChanged: if (!pressed) dock.change("volume", value / 100)
                                Accessible.name: "Volume"
                                background: Rectangle {
                                    x: vol.leftPadding; y: vol.height/2 - 2
                                    width: vol.availableWidth; height: 4; radius: 2; color: win.line
                                    Rectangle { width: vol.visualPosition*parent.width; height: 4; radius: 2; color: win.action }
                                }
                                handle: Rectangle {
                                    width: 18; height: 18; radius: 9
                                    x: vol.leftPadding + vol.visualPosition * (vol.availableWidth - width)
                                    y: vol.height/2 - height/2
                                    color: win.action
                                    border.color: win.fg; border.width: vol.visualFocus ? 2 : 0
                                }
                            }
                            Caption { Layout.preferredWidth: 46; text: Math.round(vol.position*100) + "%" }
                        }
                        Rule {}
                        Title { text: "Appearance" }
                        SettingsRow {
                            Check { text: "Dark theme"; checked: win.dark; onClicked: dock.change("dark", checked) }
                            Gap {}
                            Check { text: "Animations"; checked: win.cfg.motion; onClicked: dock.change("motion", checked) }
                        }
                        Rule { visible: !dock.remote }
                        SettingsRow {
                            visible: !dock.remote
                            Caption {
                                Layout.fillWidth: true
                                text: "A new PIN will be required for pairing."
                            }
                            ButtonBase {
                                objectName: "forget"
                                text: "Forget Mac"
                                enabled: !win.locked
                                alert: true
                                onClicked: { confirm.forget = true; confirm.open() }
                            }
                        }
                    }

                    ColumnLayout {
                        visible: !dock.remote && win.page === 2
                        Layout.fillWidth: true; spacing: 12
                        Title { text: "Global shortcuts" }
                        Caption {
                            Layout.fillWidth: true; wrapMode: Text.Wrap
                            text: "Select a shortcut and type a new one. Use Ctrl, Alt or Shift with a letter, digit or F1–F24."
                        }
                        Repeater {
                            model: ["Switch control", "Connect or disconnect", "Toggle statistics", "Open settings"]
                            SettingsRow {
                                id: shortcutRow
                                required property int index
                                required property string modelData
                                LabelText { text: shortcutRow.modelData }
                                Gap {}
                                ButtonBase {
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
                        Rule {}
                        Title { text: "Windows modifiers on Mac" }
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
                                    Caption {
                                        text: ["Win","Ctrl","Alt"][mapping.index%3] + (mapping.index < 3 ?
                                            " (left)" : " (right)")
                                    }
                                    Pick {
                                        Layout.fillWidth: true
                                        model: ["Command L","Control L","Option L","Shift L","Command R","Control R","Option R","Shift R"]
                                        selection: mapping.choices.indexOf(mapping.targetKey)
                                        onActivated: (i) => dock.remap(mapping.modelData, mapping.choices[i])
                                        Accessible.name: ["Win L", "Ctrl L", "Alt L", "Win R", "Ctrl R", "Alt R"][mapping.index]
                                    }
                                }
                            }
                        }
                        SettingsRow {
                            Check {
                                text: "Caps Lock → Command"
                                checked: win.cfg.remap["20"] === 91
                                onClicked: dock.remap(20, checked ? 91 : 20)
                            }
                            Caption {
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                text: "Windows can reserve shortcuts that use the Win key."
                            }
                        }
                    }

                    ColumnLayout {
                        visible: dock.remote && win.page === 2
                        Layout.fillWidth: true
                        spacing: 16
                        Title { text: "Windows control" }
                        SettingsRow {
                            LabelText { text: "Return to Mac" }
                            Gap {}
                            Caption { text: "Control + Option + Esc" }
                        }
                        SettingsRow {
                            Check {
                                text: "Switch source under pointer"
                                checked: !!dock.controls.switchKey
                                onClicked: dock.setControl("switchKey", checked ? 1 : 0)
                            }
                            Gap {}
                            Caption { text: "Control + Option + W" }
                        }
                        Rule {}
                        Title { text: "Windows keys" }
                        Repeater {
                            model: ["cmd","option","ctrl"]
                            SettingsRow {
                                id: keyMap
                                required property int index
                                required property string modelData
                                LabelText { text: ["Command","Option","Control"][keyMap.index] }
                                Gap {}
                                Pick {
                                    Layout.preferredWidth: 180
                                    model: ["Ctrl","Alt","Windows"]
                                    selection: dock.controls[keyMap.modelData]
                                    Accessible.name: "Modifier " + keyMap.modelData
                                    onActivated: (i) => { dock.setControl(keyMap.modelData,i); restoreSelection() }
                                }
                            }
                        }
                        Check {
                            text: "Reverse scrolling"
                            checked: !!dock.controls.scroll
                            onClicked: dock.setControl("scroll",checked ? 1 : 0)
                        }
                        Rule {}
                        Title { text: "Sharing" }
                        SettingsRow {
                            Check {
                                text: "Sync clipboard on switch"
                                checked: !!dock.controls.clipboard
                                onClicked: dock.setControl("clipboard", checked ? 1 : 0)
                            }
                            Gap {}
                            RowLayout {
                                enabled: dock.connected && !win.edited && !dock.busy && !!dock.controls.clipboard &&
                                         win.nativeRows.some(m => m.macInput)
                                ButtonBase { text: "Mac → Windows"; onClicked: dock.transferClipboard(true) }
                                ButtonBase { text: "Windows → Mac"; onClicked: dock.transferClipboard(false) }
                            }
                        }
                        SettingsRow {
                            Check {
                                text: "Drag files between computers"
                                checked: !!dock.controls.files
                                onClicked: dock.setControl("files", checked ? 1 : 0)
                            }
                            Gap {}
                            Caption {text:"Downloads / Wireless Dock"}
                        }
                        Rule {}
                        Title { text: "Saved workspaces" }
                        Repeater {
                            model: dock.workspaces
                            SettingsRow {
                                id: savedDesk
                                required property string modelData
                                LabelText { Layout.fillWidth: true; text: savedDesk.modelData; textFormat: Text.PlainText }
                                Caption {
                                    readonly property int n: dock.workspaceShortcut(savedDesk.modelData)
                                    text: n ? "Control + Option + " + n : ""
                                }
                                IconAction {
                                    glyph: "delete"
                                    label: "Delete workspace"
                                    onClicked: { removeWorkspace.name = savedDesk.modelData; removeWorkspace.open() }
                                }
                            }
                        }
                    }
                    ColumnLayout {
                        visible: win.page === 3
                        Layout.fillWidth: true; spacing: 18
                        Title { text: "Session statistics" }
                        TextArea {
                            objectName: "stats"
                            Layout.fillWidth: true
                            Layout.minimumHeight: Math.max(168, viewport.height - 98)
                            text: dock.stats || "No stream data yet."
                            readOnly: true
                            selectByMouse: true
                            wrapMode: TextEdit.Wrap
                            textFormat: TextEdit.PlainText
                            padding: 18
                            font.family: Qt.platform.os === "windows" ? "Consolas" : "Menlo"
                            font.pixelSize: 14
                            color: win.fg; selectedTextColor: win.actionText; selectionColor: win.action
                            background: FieldBox {}
                        }
                    }
                }
            }
        }
        Rule {}
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 26; Layout.rightMargin: 26
            Layout.preferredHeight: 68
            spacing: 12
            LabelText {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                maximumLineCount: 2
                color: win.online && dock.draftValidation ? win.danger : win.edited ? win.fg : win.muted
                text: !win.online ? (win.edited ? "Offline · Draft saved in this window" : "Waiting for PC") :
                      dock.remote && dock.busy ? "Waiting for PC…" :
                      dock.draftValidation || (win.edited ?
                          (dock.connected && dock.bitrateOnly && !win.inputPending ? "No restart required" :
                           dock.connected ? "Applying may restart the stream" : "Unsaved changes") : "")
            }
            ButtonBase {
                objectName: "discardButton"
                Layout.preferredWidth: 112
                text: "Discard"
                enabled: win.edited && (!dock.remote || !dock.busy)
                onClicked: { forceActiveFocus(); dock.discard() }
            }
            ButtonBase {
                objectName: "applyButton"
                Layout.preferredWidth: 138
                text: "Apply"
                prominent: true
                enabled: win.canCommand && win.edited && !dock.busy && (win.inputPending || !dock.draftValidation)
                onClicked: { forceActiveFocus(); dock.apply() }
            }
        }
    }

    component Sheet: Popup {
        anchors.centerIn: Overlay.overlay
        width: 456; padding: 22
        modal: true; focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: FieldBox {}
        Overlay.modal: Rectangle { color: "#84060b18" }
    }
    Sheet {
        id: customRate
        width: 340
        property string role: ""
        property string owner: ""
        property string displayLabel: ""
        readonly property int target: role === "" ? -1 : win.monitors.findIndex(m => m.role === role)
        readonly property bool stale: role === "" ? owner !== win.topology :
            target < 0 || !win.monitors[target]?.enabled || owner !== win.monitors[target].screen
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
            Title {
                Layout.fillWidth: true
                text: customRate.displayLabel + (customRate.frames ? " · Frame rate" : " · Bitrate")
            }
            Caption {
                Layout.fillWidth: true
                text: "Displays changed. Select the display again to edit this value."
                visible: customRate.stale
                color: win.danger
                wrapMode: Text.Wrap
            }
            SettingsRow {
                Field {
                    id: valueField
                    objectName: "customRateValue"
                    Layout.fillWidth: true
                    Accessible.name: customRate.frames ? "Frame rate" : "Bitrate"
                    placeholderText: customRate.low + "–" + customRate.high
                    validator: IntValidator { bottom: customRate.low; top: customRate.high; locale: "C" }
                    onAccepted: customRate.commit()
                }
                LabelText { text: customRate.frames ? "FPS" : "Mbps" }
            }
            SettingsRow {
                Gap {}
                ButtonBase { text: "Cancel"; onClicked: customRate.close() }
                ButtonBase {
                    id: saveRate
                    text: "Set"
                    enabled: win.canCommand && !customRate.stale && valueField.acceptableInput && Number.isInteger(Number(valueField.text))
                    prominent: true
                    onClicked: customRate.commit()
                }
            }
        }
    }
    Sheet {
        id: removeWorkspace
        property string name: ""
        contentItem: ColumnLayout {
            Title { text: "Delete workspace?" }
            LabelText { text: removeWorkspace.name; textFormat: Text.PlainText; Layout.fillWidth: true }
            SettingsRow {
                Gap {}
                ButtonBase { text: "Cancel"; onClicked: removeWorkspace.close() }
                ButtonBase { text: "Delete"; onClicked: { dock.removeWorkspace(removeWorkspace.name); removeWorkspace.close() } }
            }
        }
    }
    Sheet {
        id: workspaceSheet
        property bool error: false
        contentItem: ColumnLayout {
            spacing: 14
            Title { text: "Save workspace" }
            Field {
                id: workspaceName
                Layout.fillWidth: true
                maximumLength: 40
                placeholderText: "Workspace name"
                Accessible.name: placeholderText
            }
            SettingsRow {
                Caption { text: "Shortcut" }
                Gap {}
                Pick {
                    id: workspaceKey
                    selection: 0
                    Layout.preferredWidth: 218
                    Accessible.name: "Workspace shortcut"
                    model: ["None"].concat([1,2,3,4,5,6,7,8,9].map(n => "Control + Option + " + n))
                }
            }
            Caption { visible: workspaceSheet.error; text: "Check the name, shortcut and layout."; color: win.danger }
            SettingsRow {
                Gap {}
                ButtonBase { text: "Cancel"; onClicked: workspaceSheet.close() }
                ButtonBase {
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
    Sheet {
        id: createProfile
        property bool error: false
        contentItem: ColumnLayout {
            spacing: 14
            Title { text: "Duplicate profile" }
            Field {
                id: newName
                Layout.fillWidth: true; maximumLength: 40
                placeholderText: "Profile name"
                Accessible.name: placeholderText
                onAccepted: if (save.enabled) save.clicked()
            }
            Caption { visible: createProfile.error; text: "Name taken or limit of 32 profiles reached."; color: win.danger }
            SettingsRow {
                Gap {}
                ButtonBase { text: "Cancel"; onClicked: createProfile.close() }
                ButtonBase {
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
    Sheet {
        id: confirm
        property bool forget: false
        contentItem: ColumnLayout {
            spacing: 16
            Title {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: confirm.forget ? "Forget the paired Mac?" :
                    ("Delete “" + dock.profile + "”?")
            }
            SettingsRow {
                Gap {}
                ButtonBase { text: "Cancel"; onClicked: confirm.close() }
                ButtonBase {
                    alert: true
                    text: confirm.forget ? "Forget" : "Delete"
                    onClicked: { if (confirm.forget) dock.forgetRequested(); else dock.deleteProfile(); confirm.close() }
                }
            }
        }
    }
}
