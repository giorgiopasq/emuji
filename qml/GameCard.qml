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
    property int discCount: 1
    property int discNumber: 0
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
        anchors.bottom: caption.top
        anchors.bottomMargin: 10

        // The frame: same size for every game of the system.
        Item {
            id: frame
            width: Math.min(art.width, art.height * card.ratio)
            height: width / card.ratio
            anchors.bottom: parent.bottom
            anchors.horizontalCenter: parent.horizontalCenter
            scale: card.hovered ? 1.03 : 1.0
            Behavior on scale { enabled: !Theme.reduceMotion; NumberAnimation { duration: 140; easing.type: Easing.OutCubic } }

            Item {
                id: content
                anchors.fill: parent
                clip: true
                visible: !card.effects
                Rectangle { // behind letterboxed covers and placeholders
                    anchors.fill: parent
                    color: card.hovered ? Theme.surfaceHover : Theme.surface
                    radius: card.effects ? 0 : Theme.radius
                }
                // A picture far from a box's shape (a PS3 or Vita game's own
                // wide art, a screenshot): fitted in the middle, the rest of the
                // frame filled with the same picture enlarged, blurred and
                // darkened, so every card is a full box.
                readonly property bool offShape: picture.status === Image.Ready && !picture.close
                Image {
                    id: backdrop
                    anchors.fill: parent
                    source: content.offShape ? picture.source : ""
                    asynchronous: true
                    sourceSize.height: 128
                    fillMode: Image.PreserveAspectCrop
                    visible: content.offShape && !card.effects // no blur without shaders
                    opacity: 0.5
                }
                FastBlur {
                    anchors.fill: parent
                    source: backdrop
                    radius: 40
                    visible: content.offShape && card.effects
                }
                Rectangle {
                    anchors.fill: parent
                    color: "black"
                    opacity: 0.35
                    visible: content.offShape && card.effects
                }
                Image {
                    id: picture
                    // Covers through the trimming provider (white margins cut).
                    source: card.cover.toString() !== ""
                            ? "image://cover/" + encodeURIComponent(card.cover.toString())
                            : card.resumeImage
                    asynchronous: true
                    cache: card.cover.toString() !== ""
                    smooth: true
                    mipmap: true
                    sourceSize.height: 512
                    // A scan close to the frame's shape fills it: half of the
                    // difference is taken up by resizing the picture very
                    // slightly (a few % squeeze, not visible), half by trimming
                    // the edges, so logos near the border survive. Scans far
                    // from the frame's shape are fitted inside, nothing cut.
                    property real own: card.ratio
                    onStatusChanged: if (status === Image.Ready && implicitHeight > 0) own = implicitWidth / implicitHeight
                    readonly property bool close: Math.abs(own / card.ratio - 1) < 0.25
                    // Shape shown: between the scan's and the frame's.
                    readonly property real shown: Math.sqrt(own * card.ratio)
                    anchors.centerIn: parent
                    width: !close ? parent.width : (shown > card.ratio ? parent.height * shown : parent.width)
                    height: !close ? parent.height : (shown > card.ratio ? parent.height : parent.width / shown)
                    fillMode: close ? Image.Stretch : Image.PreserveAspectFit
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
                        font.pixelSize: Theme.px(12)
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

    // Title on up to two lines, so that long titles stay apart ("Final
    // Fantasy Origins - Final Fantasy" / "- Final Fantasy II"). Every card
    // keeps room for two lines, so covers line up across the grid.
    FontMetrics { id: titleMetrics; font: titleLabel.font }
    Item {
        id: caption
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: titleMetrics.lineSpacing * 2 + systemLabel.implicitHeight + 2

        Label {
            id: titleLabel
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            horizontalAlignment: Text.AlignHCenter
            text: card.title
            wrapMode: Text.Wrap
            maximumLineCount: 2
            elide: Text.ElideRight
            color: Theme.text
            font.weight: Font.DemiBold
        }
        Label {
            id: systemLabel
            anchors.top: titleLabel.bottom
            anchors.topMargin: 2
            anchors.left: parent.left
            anchors.right: parent.right
            horizontalAlignment: Text.AlignHCenter
            // "PlayStation · 4 discs", or "PlayStation · Disc 2" for a lone disc.
            text: card.discCount > 1 ? card.systemName + " · " + qsTr("%1 discs").arg(card.discCount)
                : card.discNumber > 0 ? card.systemName + " · " + qsTr("Disc %1").arg(card.discNumber)
                : card.systemName
            elide: Text.ElideRight
            color: Theme.textDim
            font.pixelSize: Theme.px(11)
        }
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
