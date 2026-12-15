// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - opening a game that has a resume point: resume it or start over.
// Shown when the "When you open a game you left" setting is "Ask".
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Emuji

Dialog {
    id: dialog

    property string path
    property string gameId
    property string gameTitle
    property url image

    // resume: true to continue, false to start over. remember: "Don't ask again".
    signal chosen(bool resume, bool remember)

    function ask(path, gameId, gameTitle, image) {
        dialog.path = path
        dialog.gameId = gameId
        dialog.gameTitle = gameTitle
        dialog.image = image || ""
        dontAsk.checked = false
        open()
    }

    title: gameTitle !== "" ? gameTitle : qsTr("Resume game")
    modal: true
    anchors.centerIn: parent
    width: Math.min(parent ? parent.width - 48 : 520, 520)
    padding: 20

    onOpened: resumeButton.forceActiveFocus()

    ColumnLayout {
        anchors.fill: parent
        spacing: 14

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: preview.status === Image.Ready ? width * 3 / 4 : 0
            visible: preview.status === Image.Ready
            radius: Theme.radiusSmall
            color: "black"
            clip: true
            Image {
                id: preview
                anchors.fill: parent
                source: dialog.image
                fillMode: Image.PreserveAspectFit
                smooth: true
                asynchronous: true
                cache: false
            }
        }

        Label {
            Layout.fillWidth: true
            text: qsTr("Resume where you left off, or start over?")
            wrapMode: Text.WordWrap
        }

        CheckBox {
            id: dontAsk
            text: qsTr("Don't ask again")
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            Item { Layout.fillWidth: true }
            PillButton {
                id: restartButton
                text: qsTr("Start over")
                onClicked: { dialog.close(); dialog.chosen(false, dontAsk.checked) }
                Keys.onReturnPressed: clicked()
                Keys.onEnterPressed: clicked()
                KeyNavigation.right: resumeButton
            }
            PillButton {
                id: resumeButton
                text: qsTr("Resume")
                highlighted: true
                onClicked: { dialog.close(); dialog.chosen(true, dontAsk.checked) }
                Keys.onReturnPressed: clicked()
                Keys.onEnterPressed: clicked()
                KeyNavigation.left: restartButton
            }
        }

        Label {
            Layout.fillWidth: true
            visible: dontAsk.checked
            text: qsTr("You can change this in Settings → General.")
            color: Theme.textDim
            font.pixelSize: Theme.px(12)
            wrapMode: Text.WordWrap
        }
    }
}
