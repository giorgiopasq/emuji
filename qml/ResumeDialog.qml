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
    property string date
    property string why // "": it can be resumed; "changed", "updated": it can't

    // resume: true to continue, false to start over. remember: "Don't ask again".
    signal chosen(bool resume, bool remember)

    // info: what Emulator.resumeInfo() says.
    function ask(path, gameId, gameTitle, info) {
        dialog.path = path
        dialog.gameId = gameId
        dialog.gameTitle = gameTitle
        dialog.image = info.image || ""
        dialog.date = info.date || ""
        dialog.why = info.status === "valid" ? "" : info.status
        dontAsk.checked = false
        open()
    }

    title: gameTitle !== "" ? gameTitle : qsTr("Resume game")
    modal: true
    anchors.centerIn: parent
    width: Math.min(parent ? parent.width - 48 : 520, 520)
    padding: 20

    onOpened: (why === "" ? resumeButton : cancelButton).forceActiveFocus()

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
            text: dialog.why === "updated"
                  ? qsTr("The emulator was updated since you left, and can't go on from there: the game starts from the beginning, with its own saves. The point you left stays among the saves of the game.")
                  : dialog.why === "changed"
                  ? qsTr("The game's files have changed since you left: the game starts from the beginning, with its own saves. The point you left stays among the saves of the game.")
                  : qsTr("Resume where you left off, or start over?")
            wrapMode: Text.WordWrap
        }
        Label {
            Layout.fillWidth: true
            visible: dialog.date !== ""
            text: qsTr("Left on %1").arg(dialog.date)
            color: Theme.textDim
            font.pixelSize: Theme.px(12)
        }

        CheckBox {
            id: dontAsk
            visible: dialog.why === ""
            text: qsTr("Don't ask again")
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            Item { Layout.fillWidth: true }
            PillButton {
                id: cancelButton
                visible: dialog.why !== ""
                text: qsTr("Cancel")
                onClicked: dialog.close()
                KeyNavigation.right: restartButton
            }
            PillButton {
                id: restartButton
                highlighted: dialog.why !== ""
                text: dialog.why === "" ? qsTr("Start over") : qsTr("Start from the beginning")
                onClicked: { dialog.close(); dialog.chosen(false, dontAsk.checked) }
                KeyNavigation.right: resumeButton
            }
            PillButton {
                id: resumeButton
                visible: dialog.why === ""
                text: qsTr("Resume")
                highlighted: true
                onClicked: { dialog.close(); dialog.chosen(true, dontAsk.checked) }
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
