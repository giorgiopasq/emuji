// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - rounded button; `highlighted` makes it the yellow main action.
import QtQuick
import QtQuick.Controls

Button {
    id: control
    implicitHeight: 38
    leftPadding: 18
    rightPadding: 18
    font.weight: highlighted ? Font.DemiBold : Font.Normal

    contentItem: Label {
        text: control.text
        font: control.font
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        color: control.highlighted ? Theme.accentText : Theme.text
        opacity: control.enabled ? 1 : 0.45
    }
    background: Rectangle {
        radius: Theme.radiusPill
        color: control.highlighted
               ? (control.down ? Qt.darker(Theme.accent, 1.15) : Theme.accent)
               : (control.down ? Theme.border : (control.hovered ? Theme.surfaceHover : Theme.surface))
        border.width: control.visualFocus ? 2 : (control.highlighted ? 0 : 1)
        border.color: control.visualFocus ? Theme.accent : Theme.border
        opacity: control.enabled ? 1 : 0.6
    }
}
