// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - rounded button; `highlighted` makes it the green main action,
// `shortcut` shows its key on the right ("Ctrl+S").
import QtQuick
import QtQuick.Controls

Button {
    id: control
    implicitHeight: 38
    leftPadding: 18
    rightPadding: 18
    font.weight: highlighted ? Font.DemiBold : Font.Normal
    property string shortcut: ""
    // Menus: the green fill is the selection itself and moves with it (no
    // ring around another button).
    property bool selectionFill: false
    highlighted: selectionFill && activeFocus
    // Return as well as Space: keyboards, and the controller's confirm.
    Keys.onReturnPressed: clicked()
    Keys.onEnterPressed: clicked()

    contentItem: Item {
        implicitWidth: label.implicitWidth + (hint.visible ? hint.implicitWidth * 2 + 24 : 0)
        implicitHeight: label.implicitHeight
        Label {
            id: label
            anchors.fill: parent
            anchors.leftMargin: hint.visible ? hint.implicitWidth + 12 : 0
            anchors.rightMargin: hint.visible ? hint.implicitWidth + 12 : 0
            text: control.text
            font: control.font
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
            color: control.highlighted ? Theme.accentText : Theme.text
            opacity: control.enabled ? 1 : 0.45
        }
        Label {
            id: hint
            visible: control.shortcut !== ""
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            text: Theme.keys(control.shortcut)
            font.pointSize: control.font.pointSize * 0.85
            color: control.highlighted ? Theme.accentText : Theme.textDim
            opacity: 0.7
        }
    }
    background: Rectangle {
        radius: Theme.radiusPill
        color: control.highlighted
               ? (control.down ? Qt.darker(Theme.accent, 1.15) : Theme.accent)
               : (control.down ? Theme.border : (control.hovered ? Theme.surfaceHover : Theme.surface))
        border.width: control.selectionFill ? (control.highlighted ? 0 : 1)
                                            : (control.visualFocus ? 2 : (control.highlighted ? 0 : 1))
        border.color: control.visualFocus ? Theme.accent : Theme.border
        opacity: control.enabled ? 1 : 0.6
    }
}
