// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - a question with its answers as buttons, one below the other. Closed
// without choosing: `dismissed`.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Emuji

Dialog {
    id: dialog

    property string text
    property string note
    property var choices: [] // [{ text, detail, value }], the first one is the main one
    property bool answered: false
    signal chosen(string value)
    signal dismissed()

    modal: true
    anchors.centerIn: parent
    width: Math.min(parent ? parent.width - 48 : 560, 560)
    padding: 20
    onAboutToShow: answered = false
    onOpened: if (buttons.count > 0) buttons.itemAt(0).forceActiveFocus()
    onClosed: if (!answered) dismissed()

    ColumnLayout {
        anchors.fill: parent
        spacing: 12

        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: dialog.text
            textFormat: Text.PlainText
        }
        Label {
            Layout.fillWidth: true
            visible: text !== ""
            wrapMode: Text.WordWrap
            text: dialog.note
            textFormat: Text.PlainText
            color: Theme.textDim
        }
        Repeater {
            id: buttons
            model: dialog.choices
            PillButton {
                required property var modelData
                required property int index
                Layout.fillWidth: true
                text: modelData.text
                highlighted: index === 0
                KeyNavigation.down: index + 1 < buttons.count ? buttons.itemAt(index + 1) : null
                KeyNavigation.up: index > 0 ? buttons.itemAt(index - 1) : null
                onClicked: {
                    dialog.answered = true
                    dialog.close()
                    dialog.chosen(modelData.value)
                }
            }
        }
    }
}
