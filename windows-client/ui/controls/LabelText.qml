// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound
import QtQuick
import ".."

Text {
    font.family: Theme.family
    color: Theme.fg
    textFormat: Text.PlainText
    font.pixelSize: 14
    elide: Text.ElideRight
    verticalAlignment: Text.AlignVCenter
}
