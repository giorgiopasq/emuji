// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - the saves a game had before, to go back to.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Emuji

Dialog {
    id: dialog

    required property var keeper
    property string gameTitle
    property var versions: []

    function ask(systemId, gameId, path, title) {
        dialog.gameTitle = title
        dialog.versions = dialog.keeper.versions(systemId, gameId, path)
        open()
    }

    title: qsTr("Previous saves of “%1”").arg(gameTitle)
    modal: true
    anchors.centerIn: parent
    width: Math.min(parent ? parent.width - 48 : 600, 600)
    padding: 20
    onOpened: closeButton.forceActiveFocus()

    ColumnLayout {
        anchors.fill: parent
        spacing: 12

        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: dialog.versions.length > 0
                  ? qsTr("Emuji keeps the game's saves every time you finish playing. Choose where to go back to: the saves of now are kept too.")
                  : qsTr("There are none yet: Emuji keeps the game's saves every time you finish playing.")
        }
        ListView {
            id: list
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(contentHeight, 340)
            visible: count > 0
            clip: true
            spacing: 6
            model: dialog.versions
            ScrollBar.vertical: ScrollBar {}
            delegate: Rectangle {
                required property var modelData
                width: ListView.view.width
                height: row.implicitHeight + 16
                radius: Theme.radiusSmall
                color: Theme.surface
                border.color: Theme.border
                RowLayout {
                    id: row
                    anchors.fill: parent
                    anchors.leftMargin: 14
                    anchors.rightMargin: 8
                    spacing: 10
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 1
                        Label { text: modelData.date; font.weight: Font.DemiBold }
                        Label {
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            color: Theme.textDim
                            font.pixelSize: Theme.px(12)
                            textFormat: Text.PlainText
                            text: [modelData.name, modelData.size, modelData.computer].filter(t => t !== "").join(" · ")
                        }
                    }
                    PillButton {
                        text: qsTr("Go back to this")
                        onClicked: {
                            dialog.close()
                            dialog.keeper.goBack(modelData.file)
                        }
                    }
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Item { Layout.fillWidth: true }
            PillButton {
                id: closeButton
                text: qsTr("Close")
                onClicked: dialog.close()
            }
        }
    }
}
