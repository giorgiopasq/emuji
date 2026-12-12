// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - a game in the library. Every cover of a system sits in a frame of
// the same shape and size (Theme.coverRatio), standing on a common baseline
// like on a shelf: small differences between scans are trimmed away, a cover
// of a different shape (e.g. a US box of a PAL system) is fitted inside.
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
    // Shader effects need a GPU backend; with software rendering, no rounding/shadow.
    readonly property bool effects: GraphicsInfo.api !== GraphicsInfo.Software
    readonly property real ratio: Theme.coverRatio(systemId)

    Item {
        id: art
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: titleLabel.top
        anchors.bottomMargin: 10

        // The frame: same size for every game of the system.
        Item {
            id: frame
            width: Math.min(art.width, art.height * card.ratio)
            height: width / card.ratio
            anchors.bottom: parent.bottom
            anchors.horizontalCenter: parent.horizontalCenter
            scale: card.hovered ? 1.03 : 1.0
            Behavior on scale { NumberAnimation { duration: 140; easing.type: Easing.OutCubic } }

            Item {
                id: content
                anchors.fill: parent
                visible: !card.effects
                Rectangle { // behind letterboxed covers and placeholders
                    anchors.fill: parent
                    color: card.hovered ? Theme.surfaceHover : Theme.surface
                    radius: card.effects ? 0 : Theme.radius
                }
                Image {
                    id: picture
                    anchors.fill: parent
                    source: card.cover.toString() !== "" ? card.cover : card.resumeImage
                    asynchronous: true
                    cache: card.cover.toString() !== ""
                    smooth: true
                    mipmap: true
                    sourceSize.height: 512
                    // Within 15% of the frame's shape: fill it (trims a few pixels).
                    // Otherwise: fit inside, so nothing important is cut.
                    property real own: card.ratio
                    onStatusChanged: if (status === Image.Ready && implicitHeight > 0) own = implicitWidth / implicitHeight
                    fillMode: Math.abs(own / card.ratio - 1) < 0.15 ? Image.PreserveAspectCrop : Image.PreserveAspectFit
                }
                ColumnLayout { // no picture yet: the console icon
                    anchors.centerIn: parent
                    width: parent.width - 24
                    visible: picture.status !== Image.Ready
                    spacing: 10
                    Image {
                        Layout.alignment: Qt.AlignHCenter
                        source: Theme.icon(card.systemId)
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

            Rectangle {
                id: mask
                anchors.fill: parent
                radius: Theme.radius
                visible: false
            }
            OpacityMask {
                id: rounded
                anchors.fill: parent
                source: content
                maskSource: mask
                visible: false
            }
            DropShadow {
                anchors.fill: parent
                source: rounded
                visible: card.effects
                radius: card.hovered || card.current ? 18 : 10
                samples: 25
                verticalOffset: card.hovered ? 6 : 3
                color: Theme.shadow
            }
            Rectangle { // outline for placeholders, ring for the selected game
                anchors.fill: parent
                anchors.margins: card.current ? -4 : 0
                radius: Theme.radius + (card.current ? 4 : 0)
                color: "transparent"
                border.width: card.current ? 3 : 1
                border.color: card.current ? Theme.accent : Theme.border
                opacity: card.current ? 1 : (picture.status === Image.Ready ? 0 : 1)
            }
        }
    }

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
