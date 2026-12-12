// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - rounded search field.
import QtQuick
import QtQuick.Controls

TextField {
    id: field
    placeholderText: qsTr("Search games")
    color: Theme.text
    placeholderTextColor: Theme.textDim
    leftPadding: 36
    rightPadding: clearButton.visible ? 30 : 14
    implicitHeight: 36
    selectByMouse: true

    background: Rectangle {
        radius: Theme.radiusPill
        color: Theme.surface
        border.width: field.activeFocus ? 2 : 1
        border.color: field.activeFocus ? Theme.accent : Theme.border
    }

    // magnifier
    Item {
        anchors.left: parent.left
        anchors.leftMargin: 13
        anchors.verticalCenter: parent.verticalCenter
        width: 14
        height: 14
        Rectangle {
            width: 10; height: 10; radius: 5
            color: "transparent"
            border.color: Theme.textDim
            border.width: 1.6
        }
        Rectangle {
            x: 8.5; y: 9
            width: 6; height: 1.8; radius: 1
            color: Theme.textDim
            rotation: 45
            transformOrigin: Item.Left
        }
    }

    Label {
        id: clearButton
        anchors.right: parent.right
        anchors.rightMargin: 12
        anchors.verticalCenter: parent.verticalCenter
        visible: field.text.length > 0
        text: "✕"
        color: Theme.textDim
        MouseArea {
            anchors.fill: parent
            anchors.margins: -6
            cursorShape: Qt.PointingHandCursor
            onClicked: field.clear()
        }
    }

    Keys.onEscapePressed: clear()
}
