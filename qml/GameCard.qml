// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - a game in the library: the cover (rounded, standing on a common
// baseline like on a shelf) and its title.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Qt5Compat.GraphicalEffects

Item {
    id: card

    property string title
    property string systemName
    property string systemId
    property url cover
    property url resumeImage
    property bool current: false

    signal clicked()
    signal doubleClicked()
    signal contextMenuRequested()

    readonly property bool hovered: mouse.containsMouse
    // Shader effects need a GPU backend; with software rendering, plain images.
    readonly property bool effects: GraphicsInfo.api !== GraphicsInfo.Software

    // --- picture area ------------------------------------------------------
    Item {
        id: art
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: titleLabel.top
        anchors.bottomMargin: 10

        // Cover or resume screenshot, at its own aspect ratio, bottom-aligned.
        Image {
            id: picture
            source: card.cover.toString() !== "" ? card.cover : card.resumeImage
            visible: !card.effects && status === Image.Ready
            asynchronous: true
            cache: card.cover.toString() !== ""
            smooth: true
            mipmap: true
            sourceSize.height: 512
            readonly property real ratio: implicitHeight > 0 ? implicitWidth / implicitHeight : 0.72
            width: Math.min(art.width, art.height * ratio)
            height: width / ratio
            anchors.bottom: parent.bottom
            anchors.horizontalCenter: parent.horizontalCenter
        }
        Rectangle {
            id: mask
            anchors.fill: picture
            radius: Theme.radius
            visible: false
        }
        DropShadow {
            anchors.fill: picture
            source: rounded
            visible: card.effects && picture.status === Image.Ready
            radius: card.hovered || card.current ? 18 : 10
            samples: 25
            verticalOffset: card.hovered ? 6 : 3
            color: "#a0000000"
        }
        OpacityMask {
            id: rounded
            anchors.fill: picture
            source: picture
            maskSource: mask
            visible: card.effects && picture.status === Image.Ready
            scale: card.hovered ? 1.03 : 1.0
            Behavior on scale { NumberAnimation { duration: 140; easing.type: Easing.OutCubic } }
        }
        // Selection ring
        Rectangle {
            anchors.fill: picture
            anchors.margins: -4
            radius: Theme.radius + 4
            color: "transparent"
            border.width: 3
            border.color: Theme.accent
            visible: card.current && picture.status === Image.Ready
        }

        // No picture yet: a tile with the console icon.
        Rectangle {
            visible: picture.status !== Image.Ready
            width: Math.min(art.width, art.height * 0.72)
            height: width / 0.72
            anchors.bottom: parent.bottom
            anchors.horizontalCenter: parent.horizontalCenter
            radius: Theme.radius
            color: card.hovered ? Theme.surfaceHover : Theme.surface
            border.width: card.current ? 3 : 1
            border.color: card.current ? Theme.accent : Theme.border
            ColumnLayout {
                anchors.centerIn: parent
                width: parent.width - 24
                spacing: 10
                Image {
                    Layout.alignment: Qt.AlignHCenter
                    source: "qrc:/emuji/data/icons/systems/" + card.systemId + ".svg"
                    sourceSize: Qt.size(56, 56)
                    opacity: 0.8
                }
                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    text: card.systemName
                    color: Theme.textDim
                    font.pixelSize: 12
                }
            }
        }
    }

    // --- text ----------------------------------------------------------------
    Label {
        id: titleLabel
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: systemLabel.top
        horizontalAlignment: Text.AlignHCenter
        text: card.title
        elide: Text.ElideRight
        color: Theme.text
        font.weight: Font.DemiBold
    }
    Label {
        id: systemLabel
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        horizontalAlignment: Text.AlignHCenter
        text: card.systemName
        elide: Text.ElideRight
        color: Theme.textDim
        font.pixelSize: 11
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        cursorShape: Qt.PointingHandCursor
        onClicked: (m) => m.button === Qt.RightButton ? card.contextMenuRequested() : card.clicked()
        onDoubleClicked: (m) => { if (m.button === Qt.LeftButton) card.doubleClicked() }
    }
}
