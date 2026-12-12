// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - keyboard controls: click an action, press the new key.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Emuji

Dialog {
    id: dialog

    required property Settings settings
    property string capturing: "" // action id waiting for a key

    title: qsTr("Keyboard controls")
    modal: true
    standardButtons: Dialog.Close
    width: Math.min(parent ? parent.width - 64 : 480, 480)
    height: Math.min(parent ? parent.height - 64 : 640, 640)
    anchors.centerIn: parent

    onClosed: capturing = ""

    // Grabs the next key while an action is being changed.
    Item {
        id: catcher
        focus: dialog.capturing !== ""
        Keys.onPressed: (event) => {
            event.accepted = true
            if (event.key === Qt.Key_Escape) {
                dialog.capturing = ""
                return
            }
            if (dialog.settings.isReservedKey(event.key))
                return
            dialog.settings.setKeyBinding(dialog.capturing, event.key)
            dialog.capturing = ""
        }
    }

    contentItem: ColumnLayout {
        spacing: 8

        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            opacity: 0.7
            text: qsTr("Click an action, then press the key you want. If the key is already in use, the two actions swap keys. Esc and F11 are reserved.")
        }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: dialog.settings.keyBindings
            ScrollBar.vertical: ScrollBar {}

            delegate: RowLayout {
                required property var modelData
                width: list.width - 16
                height: 40

                Label {
                    Layout.fillWidth: true
                    text: modelData.label
                }
                Button {
                    Layout.preferredWidth: 180
                    checkable: false
                    highlighted: dialog.capturing === modelData.id
                    text: dialog.capturing === modelData.id ? qsTr("Press a key…") : modelData.keyName
                    onClicked: {
                        dialog.capturing = modelData.id
                        catcher.forceActiveFocus()
                    }
                }
            }
        }

        Button {
            text: qsTr("Restore defaults")
            onClicked: {
                dialog.capturing = ""
                dialog.settings.resetKeyBindings()
            }
        }
    }
}
