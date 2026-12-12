// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - provisional library: the games found in the library folder.
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Emuji

Page {
    id: page

    required property LibraryModel library
    required property Settings settings

    signal play(string path, bool resume, string gameId)
    signal openSettings()
    signal coverError()

    header: ToolBar {
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 6
            Label {
                text: qsTr("Library")
                font.pixelSize: 18
                font.weight: Font.DemiBold
            }
            Label {
                Layout.fillWidth: true
                elide: Text.ElideMiddle
                opacity: 0.6
                text: page.settings.gamesDir
            }
            BusyIndicator {
                visible: page.library.scanning
                running: visible
                Layout.preferredHeight: 28
                Layout.preferredWidth: 28
            }
            ToolButton {
                text: qsTr("Refresh")
                onClicked: page.rescan()
            }
            ToolButton {
                text: qsTr("Open folder")
                onClicked: page.settings.openFolder(page.settings.gamesDir)
            }
            ToolButton {
                text: qsTr("Settings")
                onClicked: page.openSettings()
            }
        }
    }

    function rescan() {
        library.rescan(settings.gamesDir)
    }

    Component.onCompleted: rescan()
    Connections {
        target: page.settings
        function onChanged() { page.rescan() }
    }

    Label {
        anchors.centerIn: parent
        width: Math.min(parent.width - 64, 520)
        visible: page.library.count === 0 && !page.library.scanning
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.WordWrap
        opacity: 0.7
        text: qsTr("No games yet.\nCopy your games into %1 (subfolders are fine), or drop a game onto this window.")
                  .arg(page.settings.gamesDir)
    }

    FileDialog {
        id: coverDialog
        property string gamePath
        title: qsTr("Choose a cover")
        nameFilters: [qsTr("Images (*.png *.jpg *.jpeg *.webp *.bmp)")]
        onAccepted: {
            if (!page.library.setCustomCover(gamePath, selectedFile))
                page.coverError()
        }
    }

    Menu {
        id: gameMenu
        width: 280
        property string path
        property string gameId
        property bool customCover
        MenuItem { text: qsTr("Play"); onTriggered: page.play(gameMenu.path, true, gameMenu.gameId) }
        MenuItem { text: qsTr("Play from the start"); onTriggered: page.play(gameMenu.path, false, gameMenu.gameId) }
        MenuSeparator {}
        MenuItem {
            text: qsTr("Choose cover…")
            onTriggered: {
                coverDialog.gamePath = gameMenu.path
                coverDialog.open()
            }
        }
        MenuItem {
            visible: gameMenu.customCover
            height: visible ? implicitHeight : 0
            text: qsTr("Use the automatic cover")
            onTriggered: page.library.resetCover(gameMenu.path)
        }
        MenuItem {
            visible: !gameMenu.customCover
            height: visible ? implicitHeight : 0
            text: qsTr("Look for the cover again")
            onTriggered: page.library.retryCover(gameMenu.path)
        }
        MenuItem {
            text: qsTr("Show in folder")
            onTriggered: page.settings.openFolder(gameMenu.path.substring(0, gameMenu.path.lastIndexOf("/")))
        }
    }

    GridView {
        id: grid
        anchors.fill: parent
        anchors.margins: 16
        clip: true
        model: page.library
        cellWidth: 200
        cellHeight: 290
        focus: true
        keyNavigationEnabled: true
        ScrollBar.vertical: ScrollBar {}
        Keys.onReturnPressed: if (currentItem) page.play(currentItem.path, true, currentItem.gameId)
        Keys.onEnterPressed: if (currentItem) page.play(currentItem.path, true, currentItem.gameId)

        delegate: ItemDelegate {
            id: card
            required property int index
            required property string title
            required property string path
            required property string systemName
            required property string resumeImage
            required property string cover
            required property string displayTitle
            required property bool customCover
            required property string gameId

            width: grid.cellWidth - 12
            height: grid.cellHeight - 12
            highlighted: GridView.isCurrentItem

            contentItem: ColumnLayout {
                spacing: 6
                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    radius: 6
                    color: "#26000000"
                    clip: true
                    Image {
                        id: coverImage
                        anchors.fill: parent
                        anchors.margins: 4
                        source: card.cover
                        visible: status === Image.Ready
                        fillMode: Image.PreserveAspectFit
                        smooth: true
                        mipmap: true
                        asynchronous: true
                        sourceSize.height: 400
                    }
                    Image {
                        anchors.fill: parent
                        source: card.cover === "" ? card.resumeImage : ""
                        visible: status === Image.Ready
                        fillMode: Image.PreserveAspectFit
                        smooth: false
                        cache: false
                        asynchronous: true
                    }
                    Label {
                        anchors.centerIn: parent
                        visible: card.cover === "" && card.resumeImage === ""
                        text: card.systemName
                        opacity: 0.6
                        width: parent.width - 16
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.WordWrap
                    }
                }
                Label {
                    Layout.fillWidth: true
                    text: card.displayTitle
                    elide: Text.ElideRight
                    font.weight: Font.DemiBold
                }
                Label {
                    Layout.fillWidth: true
                    text: card.systemName
                    elide: Text.ElideRight
                    opacity: 0.6
                    font.pixelSize: 11
                }
            }

            onClicked: grid.currentIndex = index
            onDoubleClicked: page.play(path, true, gameId)

            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: {
                    grid.currentIndex = card.index
                    gameMenu.path = card.path
                    gameMenu.gameId = card.gameId
                    gameMenu.customCover = card.customCover
                    gameMenu.popup()
                }
            }
        }
    }
}
