// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound
import QtQuick

// One drawing in desk coordinates, clipped to each external display and the laptop.
// Drag previews stay in this component until release. Nothing on the wire
// changes until the parent applies the draft.
Item {
    id: map
    required property var controller
    required property var tiles
    required property var labels
    required property bool dark
    required property int active
    required property int timing
    required property color accent
    signal selected(int index)

    readonly property int macIndex: tiles.length - 1
    readonly property int centerIndex: Math.max(0, tiles.findIndex(m => m.role === "center"))
    readonly property string topology: JSON.stringify(tiles.map(m => [m.role, m.screen, m.present]))
    onTopologyChanged: {
        // A reindexed drag must not move the display that took its place.
        moving = -1
        preview = null
    }
    readonly property real minX: Math.min(...tiles.map(m => m.x))
    readonly property real minY: Math.min(...tiles.map(m => m.y))
    readonly property real spanX: Math.max(...tiles.map(m => m.x + m.width)) - minX
    readonly property real spanY: Math.max(...tiles.map(m => m.y + m.height)) - minY
    readonly property real zoom: Math.max(0.001, Math.min((width-28) / spanX, (height-28) / spanY))
    readonly property real dx: Math.round((width-spanX*zoom)/2 - minX*zoom)
    readonly property real dy: Math.round((height-spanY*zoom)/2 - minY*zoom - 3)
    readonly property color guide: dark ? "#58f0de" : "#008579"
    property var preview: null
    property int moving: -1
    readonly property bool conflict: {
        if (!preview || moving < 0 || !tiles[moving]?.enabled) return false
        const m = tiles[moving]
        return tiles.some((t,i) => i !== moving && t.enabled &&
            t.x + t.width > preview.x && t.x < preview.x + m.width &&
            t.y + t.height > preview.y && t.y < preview.y + m.height)
    }

    Canvas {
        anchors.fill: parent
        property color dots: map.dark ? "#30404a" : "#c0d0da"
        onDotsChanged: requestPaint()
        onPaint: {
            const c = getContext("2d")
            c.clearRect(0,0,width,height)
            c.fillStyle = dots
            for (let x = Math.round(width/2)%20; x < width; x += 20)
                for (let y = Math.round(height/2)%20; y < height; y += 20)
                    c.fillRect(x,y,1.3,1.3)
        }
        Accessible.ignored: true
    }

    Repeater {
        model: map.tiles.length
        Item {
            id: tile
            required property int index
            objectName: "display" + index
            visible: index < map.tiles.length
            // Retiring delegates can live until the current binding pass ends.
            readonly property var m: map.tiles[index] || map.tiles[map.macIndex]
            readonly property bool selected: map.active === index
            readonly property bool laptop: index === map.macIndex
            readonly property bool moving: map.moving === index && !!map.preview
            readonly property bool live: m.enabled && (laptop || m.present !== false)
            readonly property var stream: laptop ? null : map.controller.liveFormats[m.role]
            readonly property string issue: laptop ? "" : (map.controller.issues[m.role] || stream?.issue || "")
            readonly property string format: stream?.["native"] ? "Windows" : stream ? (stream.yuv444 ? "4:4:4" : "4:2:0")
                                                    + (stream.hidpi ? " · 2×" : " · 1×") : ""
            readonly property color ink: live || map.dark ? "#eefaff" : "#203744"
            readonly property color trim: moving && map.conflict ? "#ff8d80" : moving ? map.guide :
                selected ? map.accent : pointer.hovered ? (map.dark ? "#b9dbe8" : "#315c74") :
                map.dark ? "#647783" : "#8194a2"
            readonly property int drawX: moving ? map.preview.x : m.x
            readonly property int drawY: moving ? map.preview.y : m.y
            x: Math.round(map.dx + drawX * map.zoom) + 3
            y: Math.round(map.dy + drawY * map.zoom) + 3
            width: Math.max(8, Math.round(m.width * map.zoom) - 6)
            height: Math.max(8, Math.round(m.height * map.zoom) - 6)
            z: moving ? 4 : selected ? 2 : 1
            activeFocusOnTab: true
            Accessible.role: Accessible.Button
            Accessible.name: map.labels[index] + " " + m.width + " × " + m.height + (issue ? " " + issue : stream ? " Live " + format : "")
            Accessible.onPressAction: map.selected(index)
            Keys.onReturnPressed: map.selected(index)
            Keys.onSpacePressed: map.selected(index)
            Keys.onPressed: (event) => {
                let x = 0, y = 0
                switch (event.key) {
                case Qt.Key_Left: x = -1; break
                case Qt.Key_Right: x = 1; break
                case Qt.Key_Up: y = -1; break
                case Qt.Key_Down: y = 1; break
                default: return
                }
                const step = event.modifiers & Qt.ShiftModifier ? 10 : 1
                map.selected(index)
                map.controller.moveMonitor(index, m.x + x*step, m.y + y*step, 0)
                event.accepted = true
            }
            Rectangle {
                anchors.fill: parent
                anchors.margins: -3
                radius: 8
                color: "transparent"
                border.width: 1
                border.color: tile.trim
                opacity: tile.activeFocus ? 1 : tile.moving ? 0.6 : tile.selected ? 0.26 : 0
                Behavior on opacity { NumberAnimation { duration: map.timing } }
            }
            Rectangle {
                anchors.fill: parent
                radius: tile.laptop ? 7 : 5
                color: tile.live ? "#080f14" : map.dark ? "#1b2830" : "#dce6ec"
                border.width: tile.selected || tile.moving ? 2 : 1
                border.color: tile.trim
                Behavior on border.color { ColorAnimation { duration: map.timing } }
            }
            Canvas {
                id: panorama
                anchors.fill: parent
                anchors.margins: Math.min(tile.laptop ? 5 : 4, Math.floor(Math.min(tile.width,tile.height)/3))
                visible: tile.live && width > 1 && height > 1
                property var layout: map.tiles
                onLayoutChanged: requestPaint()
                onPaint: {
                    if (width <= 0 || height <= 0) return
                    const c = getContext("2d")
                    c.clearRect(0,0,width,height)
                    const x0 = map.minX, x1 = x0+map.spanX
                    const center = layout[map.centerIndex] || layout[0]
                    const h = center.height
                    const top = tile.m.y, left = tile.m.x
                    const blue = c.createLinearGradient(0,0,0,height)
                    blue.addColorStop(0, tile.m.source === "windows" ? "#211e4c" : "#102735")
                    blue.addColorStop(1, tile.m.source === "windows" ? "#52418c" : "#124367")
                    c.fillStyle = blue
                    c.fillRect(0,0,width,height)
                    // Continuous luminous contour lines in the monitor plane.
                    // Geometry is derived from the editor, independent of DPI.
                    c.save()
                    c.scale(width/tile.m.width, height/tile.m.height)
                    c.translate(-left,-top)
                    const colors = c.createLinearGradient(x0,0,x1,0)
                    colors.addColorStop(0, "#36d6ce")
                    colors.addColorStop(0.34, "#2499e0")
                    colors.addColorStop(0.59, "#99f2fc")
                    colors.addColorStop(0.82, "#54a3f6")
                    colors.addColorStop(1, "#6bdfda")
                    c.strokeStyle = colors
                    for (let layer = 0; layer < 2; ++layer) {
                        for (let i=0; i<35; ++i) {
                            const a = i/34
                            const offset = (layer === 0 ? 0.48 : 0.92) + a * 0.76
                            c.globalAlpha = layer ? 0.33*(1-a)+0.08 : 0.61*(1-a)+0.02
                            c.lineWidth = Math.max(1.0, 0.8 / map.zoom)
                            c.beginPath()
                            c.moveTo(x0, h * (offset + 0.09))
                            c.bezierCurveTo(x0 + map.spanX*0.28, h * (offset + 1.17 - a*0.56),
                                center.width*0.04, h * (offset - 0.52 + a*0.32),
                                center.width*0.5, h * (offset + 0.23 + a*0.18))
                            c.bezierCurveTo(center.width*0.84, h * (offset + 0.76 - a*0.89),
                                center.width*1.05, h * (offset - 0.71 - a*0.5),
                                x1, h * (offset + 0.15 + a*0.55))
                            c.stroke()
                        }
                    }
                    c.restore()
                    // Tint underneath the live labels so the drawing stays legible.
                    const shade = c.createRadialGradient(width/2,height/2,1,width/2,height/2,Math.max(width,height)*0.46)
                    shade.addColorStop(0,"#c2091926")
                    shade.addColorStop(1,"#00091926")
                    c.fillStyle = shade
                    c.fillRect(0,0,width,height)
                }
                Accessible.ignored: true
            }
            Rectangle {
                visible: tile.laptop && tile.live
                anchors.top: parent.top
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.topMargin: 3
                width: parent.width * 0.16; height: 6
                radius: 3; color: "#070d13"
            }
            Rectangle {
                visible: tile.laptop
                anchors.top: parent.bottom
                anchors.topMargin: 1
                anchors.horizontalCenter: parent.horizontalCenter
                width: parent.width + 14; height: 5
                radius: 2.5
                color: tile.selected ? map.accent : map.dark ? "#97a9b5" : "#566f82"
                Rectangle {
                    anchors.top: parent.top; anchors.horizontalCenter: parent.horizontalCenter
                    width: parent.width*0.18; height: 2; radius: 1; color: "#556671"
                }
            }
            Column {
                anchors.centerIn: parent
                width: parent.width - 8
                spacing: 4
                visible: tile.width > 40 && tile.height > 32
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    font.family: Qt.platform.os === "windows" ? "Segoe UI Variable" : Qt.application.font.family
                    font.pixelSize: tile.width < 102 || tile.height < 88 ? 14 : 18
                    font.weight: Font.DemiBold
                    text: {
                        const name = map.labels[tile.index] || ""
                        if (tile.laptop) return tile.width > 71 ? "MacBook" : "Mac"
                        if (tile.width < 58 || (tile.width < 102 && name.startsWith("Display ")))
                            return name.startsWith("Display ") ? name.substring(8) : String(tile.index+1)
                        return name
                    }
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    color: tile.ink
                }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    visible: tile.width > 80 && tile.height > 57
                    text: !tile.live ? (tile.m.enabled ? "Offline" : "Off") : tile.laptop ? "Primary" :
                          tile.m.source === "windows" ? "Windows" : tile.m.width + " × " + tile.m.height
                    font.pixelSize: tile.width < 110 ? 11 : 13
                    color: tile.live ? "#d0effe" : tile.ink
                }
                Text {
                    objectName: "liveFormat" + tile.index
                    anchors.horizontalCenter: parent.horizontalCenter
                    visible: (!!tile.stream || !!tile.issue) && tile.width > 96 && tile.height > 82
                    text: tile.issue ? "Unavailable" : tile.stream?.["native"] && tile.m.source === "windows" ? (tile.stream.park ? "Suspended" : "Native") : tile.stream ? "Live  " + tile.format : ""
                    font.pixelSize: tile.width < 114 ? 10 : 12
                    font.weight: Font.Medium
                    color: tile.issue ? "#ffac9f" : tile.live ? "#94f3db" : tile.ink
                }
            }
            Rectangle {
                visible: !tile.laptop && tile.live && tile.width > 70 &&
                         tile.height > (tile.stream ? 128 : 105) && tile.m.rotation !== 0
                anchors.top: parent.top; anchors.topMargin: 9
                anchors.right: parent.right; anchors.rightMargin: 10
                width: 39; height: 20; radius: 4; color: "#be0a1823"
                Text {
                    anchors.centerIn: parent; text: (tile.m.rotation || 0) + "°"
                    font.pixelSize: 12; color: "#c4efff"
                }
            }
            HoverHandler { id: pointer; cursorShape: tile.moving ? Qt.ClosedHandCursor : Qt.OpenHandCursor }
            TapHandler {
                property string pressedLayout: ""
                onPressedChanged: if (pressed) pressedLayout = map.topology
                onTapped: if (pressedLayout === map.topology) map.selected(tile.index)
            }
            DragHandler {
                id: drag
                target: null
                cursorShape: Qt.ClosedHandCursor
                property string gestureLayout: ""
                function update() {
                    if (map.moving !== tile.index || gestureLayout !== map.topology) return
                    map.preview = map.controller.snapMonitor(tile.index,
                       Math.round(tile.m.x + activeTranslation.x / map.zoom),
                       Math.round(tile.m.y + activeTranslation.y / map.zoom),
                       Math.round(9 / map.zoom))
                }
                onActiveTranslationChanged: if (active && (activeTranslation.x || activeTranslation.y)) update()
                onActiveChanged: {
                    if (active) {
                        gestureLayout = map.topology
                        map.selected(tile.index)
                        map.moving = tile.index
                        update()
                    } else if (map.moving === tile.index) {
                        const snappedPoint = map.preview
                        map.moving = -1
                        map.preview = null
                        if (snappedPoint && gestureLayout === map.topology)
                            map.controller.moveMonitor(tile.index, snappedPoint.x, snappedPoint.y, 0)
                    }
                }
            }
        }
    }
    Rectangle {
        objectName: "guideX"
        visible: !!map.preview && map.preview.guideX !== undefined
        z: 5; width: 1; height: parent.height
        color: map.guide
        x: visible ? Math.round(map.dx + map.preview.guideX * map.zoom) : 0
    }
    Rectangle {
        objectName: "guideY"
        visible: !!map.preview && map.preview.guideY !== undefined
        z: 5; height: 1; width: parent.width
        color: map.guide
        y: visible ? Math.round(map.dy + map.preview.guideY * map.zoom) : 0
    }
}
