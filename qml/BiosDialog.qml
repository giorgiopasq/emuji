// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - a game whose console needs a BIOS that Emuji can't provide
// (PlayStation, PlayStation 2): asks the user to get it and add it.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Emuji

Dialog {
    id: dialog

    property string systemName
    // The game to start once the BIOS is there.
    property string path
    property bool resume
    property string gameId

    signal addBios()

    function ask(systemName, path, resume, gameId) {
        dialog.systemName = systemName
        dialog.path = path
        dialog.resume = resume
        dialog.gameId = gameId
        open()
    }

    title: qsTr("%1 BIOS needed").arg(systemName)
    modal: true
    anchors.centerIn: parent
    width: Math.min(parent ? parent.width - 48 : 520, 520)
    padding: 20

    onOpened: addButton.forceActiveFocus()

    ColumnLayout {
        anchors.fill: parent
        spacing: 14

        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("To play %1 games, Emuji needs the console's BIOS. It is Sony's software: Emuji can't include it or download it for you.").arg(dialog.systemName)
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("Get the BIOS of your console, then add it here: Emuji recognises it, puts it in the right place and starts the game.")
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            Item { Layout.fillWidth: true }
            PillButton {
                id: cancelButton
                text: qsTr("Not now")
                onClicked: dialog.close()
                Keys.onReturnPressed: clicked()
                Keys.onEnterPressed: clicked()
                KeyNavigation.right: addButton
            }
            PillButton {
                id: addButton
                text: qsTr("Add BIOS")
                highlighted: true
                onClicked: { dialog.close(); dialog.addBios() }
                Keys.onReturnPressed: clicked()
                Keys.onEnterPressed: clicked()
                KeyNavigation.left: cancelButton
            }
        }
    }
}
