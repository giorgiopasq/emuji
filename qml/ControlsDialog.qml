// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - controls: click an action, then press the new key, or the new
// button of the controller. Those of the controller are for games only:
// Emuji's menus always answer the same ones.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Emuji

Dialog {
    id: dialog

    required property Settings settings
    required property var navigator // GamepadNavigator
    required property var emulator
    property string capturing: "" // action id waiting for a key or a button
    // Profile shown; opening the dialog in game shows the running system's one.
    property string profile: "nintendo"
    property bool controller: false

    title: qsTr("Controls")
    modal: true
    standardButtons: Dialog.Close
    width: Math.min(parent ? parent.width - 64 : 520, 520)
    height: Math.min(parent ? parent.height - 64 : 700, 700)
    anchors.centerIn: parent

    onClosed: capture("")

    // In a game (paused) its process has the controllers, else the app.
    function capture(action) {
        capturing = action
        const pad = controller && action !== ""
        navigator.capture(pad && !emulator.running)
        if (emulator.running)
            emulator.capturePad(pad)
        if (action !== "")
            catcher.forceActiveFocus()
    }
    function captured(button) {
        if (!controller || capturing === "")
            return
        settings.setPadBinding(profile, capturing, button)
        const row = list.currentIndex
        capture("")
        if (list.itemAtIndex(row))
            list.itemAtIndex(row).focusButton()
    }
    Connections {
        target: dialog.navigator
        function onCaptured(button) { dialog.captured(button) }
    }
    Connections {
        target: dialog.emulator
        function onPadCaptured(button) { dialog.captured(button) }
    }
    // Nobody pressed anything (no controller, or a change of mind with no
    // keyboard at hand): it isn't waited for.
    Timer {
        interval: 6000
        running: dialog.controller && dialog.capturing !== ""
        onTriggered: dialog.capture("")
    }

    // Grabs the next key while an action is being changed.
    Item {
        id: catcher
        focus: dialog.capturing !== ""
        Keys.onPressed: (event) => {
            event.accepted = true
            if (event.key === Qt.Key_Escape) {
                dialog.capture("")
                return
            }
            if (dialog.controller || dialog.settings.isReservedKey(event.key))
                return
            dialog.settings.setKeyBinding(dialog.profile, dialog.capturing, event.key)
            dialog.capture("")
        }
    }

    // Which one is open, at a glance: there are two rows of them.
    component Tab: TabButton {
        id: tab
        font.weight: checked ? Font.DemiBold : Font.Normal
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 2
            visible: tab.checked
            color: Theme.accent
        }
    }

    contentItem: ColumnLayout {
        spacing: 8

        TabBar {
            Layout.fillWidth: true
            currentIndex: dialog.controller ? 1 : 0
            Tab {
                text: qsTr("Keyboard")
                onClicked: { dialog.capture(""); dialog.controller = false }
            }
            Tab {
                text: qsTr("Controller")
                onClicked: { dialog.capture(""); dialog.controller = true }
            }
        }

        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            opacity: 0.7
            text: !dialog.controller
                  ? Theme.keys(qsTr("Click an action, then press the key you want. If the key is already in use, the two actions swap keys. Fast forward is the same for every system. Esc and F11 are reserved."))
                  : dialog.navigator.controllers === 0 && !dialog.emulator.running
                    ? qsTr("Connect a controller to change its buttons.")
                    : qsTr("Choose an action, then press the button you want on the controller. If it is already in use, the two actions swap buttons. It is for games: Emuji's menus don't change.")
        }

        TabBar {
            id: tabs
            Layout.fillWidth: true
            currentIndex: dialog.profile === "playstation" ? 1 : 0
            Repeater {
                model: dialog.settings.keyboardProfiles
                delegate: Tab {
                    required property var modelData
                    text: modelData.name
                    onClicked: {
                        dialog.capture("")
                        dialog.profile = modelData.id
                    }
                }
            }
        }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            // The rows stay the same ones when a button changes: only what is
            // written on them does, and the place in the list isn't lost.
            readonly property var rows: dialog.controller ? dialog.settings.padBindings[dialog.profile]
                                                          : dialog.settings.keyBindings[dialog.profile]
            model: rows.length
            ScrollBar.vertical: ScrollBar {}

            delegate: RowLayout {
                id: row
                required property int index
                readonly property var action: list.rows[index]
                readonly property bool waiting: dialog.capturing === action.id
                function focusButton() { change.forceActiveFocus() }
                width: list.width - 16
                height: 40

                Label {
                    Layout.fillWidth: true
                    text: row.action.label
                }
                Button {
                    id: change
                    Layout.preferredWidth: 200
                    highlighted: row.waiting
                    text: row.waiting ? (dialog.controller ? qsTr("Press a button…") : qsTr("Press a key…"))
                        : !dialog.controller ? row.action.keyName
                        : (dialog.navigator.look, dialog.navigator.buttonName(row.action.button))
                    Accessible.name: row.action.label + ": " + text
                    onActiveFocusChanged: if (activeFocus) list.positionViewAtIndex(row.index, ListView.Contain)
                    onClicked: {
                        list.currentIndex = row.index
                        dialog.capture(row.action.id)
                    }
                }
            }
        }

        Button {
            text: qsTr("Restore defaults")
            onClicked: {
                dialog.capture("")
                if (dialog.controller)
                    dialog.settings.resetPadBindings(dialog.profile)
                else
                    dialog.settings.resetKeyBindings(dialog.profile)
            }
        }
    }
}
