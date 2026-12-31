// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import ".."

Button {
    id: ic
    required property string glyph
    required property string label
    implicitHeight: 34
    implicitWidth: 38
    hoverEnabled: true
    Accessible.name: label
    ToolTip.visible: hovered || visualFocus
    ToolTip.delay: 450
    ToolTip.text: label
    background: FieldBox { focused: ic.visualFocus; hovered: ic.hovered }
    contentItem: Canvas {
        property color ink: ic.down || ic.hovered ? Theme.accent : Theme.fg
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
