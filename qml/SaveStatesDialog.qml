// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - save states of the running game: create, load, overwrite, rename, delete.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Emuji

Dialog {
    id: dialog

    required property Emulator emulator

    title: qsTr("Saves of %1").arg(emulator.gameTitle)
    modal: true
    standardButtons: Dialog.Close
    width: parent ? Math.min(parent.width - 48, 900) : 800
    height: parent ? Math.min(parent.height - 48, 640) : 600
    anchors.centerIn: parent

    onAboutToShow: {
        failure.text = ""
        states.directory = emulator.stateDirectory
        states.refresh()
    }

    SaveStatesModel { id: states }

    Connections {
        target: dialog.emulator
        function onStateSaved(name, ok) { states.refresh() }
    }

    // --- rename ----------------------------------------------------------
    Dialog {
        id: renameDialog
        property string name
        title: qsTr("Rename save")
        modal: true
        anchors.centerIn: parent
        standardButtons: Dialog.Ok | Dialog.Cancel
        TextField {
            id: renameField
            width: 320
            onAccepted: renameDialog.accept()
        }
        onOpened: { renameField.selectAll(); renameField.forceActiveFocus() }
        onAccepted: states.rename(name, renameField.text)
    }

    // --- delete ----------------------------------------------------------
    Dialog {
        id: deleteDialog
        property string name
        property string saveTitle
        title: qsTr("Delete save")
        modal: true
        anchors.centerIn: parent
        standardButtons: Dialog.Yes | Dialog.No
        Label { text: qsTr("Delete \"%1\"? This cannot be undone.").arg(deleteDialog.saveTitle) }
        onAccepted: failure.text = states.remove(name) ? "" : qsTr("“%1” could not be deleted: it is still there.").arg(saveTitle)
    }

    Menu {
        id: stateMenu
        property string name
        property string saveTitle
        property int kind
        MenuItem {
            text: qsTr("Load")
            onTriggered: { dialog.emulator.loadStateNamed(stateMenu.name); dialog.close() }
        }
        MenuItem {
            text: qsTr("Overwrite with the current game")
            visible: stateMenu.kind !== SaveStatesModel.Resume
            height: visible ? implicitHeight : 0
            onTriggered: dialog.emulator.saveStateAs(stateMenu.name)
        }
        MenuItem {
            text: qsTr("Rename…")
            visible: stateMenu.kind === SaveStatesModel.User
            height: visible ? implicitHeight : 0
            onTriggered: {
                renameDialog.name = stateMenu.name
                renameField.text = stateMenu.saveTitle
                renameDialog.open()
            }
        }
        MenuSeparator {}
        MenuItem {
            text: qsTr("Delete…")
            onTriggered: {
                deleteDialog.name = stateMenu.name
                deleteDialog.saveTitle = stateMenu.saveTitle
                deleteDialog.open()
            }
        }
    }

    contentItem: ColumnLayout {
        spacing: 10

        Label {
            id: failure
            Layout.fillWidth: true
            visible: text !== ""
            color: "#e53935"
            wrapMode: Text.WordWrap
        }

        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                opacity: 0.7
                text: qsTr("Double-click a save to load it; right-click for more. The resume point is written every time you close the game.")
            }
            PillButton {
                text: qsTr("New save")
                highlighted: true
                onClicked: dialog.emulator.saveStateAs(states.newName())
            }
        }

        GridView {
            id: grid
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: states
            cellWidth: 210
            cellHeight: 200
            ScrollBar.vertical: ScrollBar {}

            delegate: ItemDelegate {
                id: card
                required property int index
                required property string name
                required property string title
                required property int kind
                required property string image
                required property string date

                width: grid.cellWidth - 10
                height: grid.cellHeight - 10
                highlighted: GridView.isCurrentItem

                contentItem: ColumnLayout {
                    spacing: 4
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        color: "black"
                        radius: 4
                        clip: true
                        Image {
                            anchors.fill: parent
                            source: card.image
                            fillMode: Image.PreserveAspectFit
                            cache: false
                            asynchronous: true
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        text: card.title
                        elide: Text.ElideRight
                        font.weight: card.kind === SaveStatesModel.User ? Font.Normal : Font.DemiBold
                    }
                    Label {
                        Layout.fillWidth: true
                        text: card.date
                        elide: Text.ElideRight
                        opacity: 0.6
                        font.pixelSize: Theme.px(11)
                    }
                }

                onClicked: grid.currentIndex = index
                onDoubleClicked: { dialog.emulator.loadStateNamed(name); dialog.close() }
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: {
                        grid.currentIndex = card.index
                        stateMenu.name = card.name
                        stateMenu.saveTitle = card.title
                        stateMenu.kind = card.kind
                        stateMenu.popup()
                    }
                }
            }
        }

        Label {
            visible: states.count === 0
            Layout.alignment: Qt.AlignHCenter
            opacity: 0.6
            text: qsTr("No saves yet for this game.")
        }
    }
}
