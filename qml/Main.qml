// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - prototype player window.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import Emuji

ApplicationWindow {
    id: root

    required property Emulator emulator
    property string startupError: ""

    width: 960
    height: 720
    visible: true
    color: "black"
    title: emulator.running ? emulator.gameTitle + " — Emuji" : "Emuji"

    function toggleFullScreen() {
        root.visibility = root.visibility === Window.FullScreen ? Window.Windowed : Window.FullScreen
    }

    function showToast(text) {
        toastLabel.text = text
        toast.opacity = 1
        toastTimer.restart()
    }

    Connections {
        target: root.emulator
        function onMessage(text) { root.showToast(text) }
    }

    onActiveChanged: if (!active) root.emulator.clearKeys()

    GameView {
        id: view
        anchors.fill: parent
        emulator: root.emulator
        focus: true

        Keys.onPressed: (event) => {
            if (event.isAutoRepeat) { event.accepted = true; return }
            const ctrl = event.modifiers & Qt.ControlModifier
            if (event.key === Qt.Key_F11 || (event.key === Qt.Key_F && ctrl)) {
                root.toggleFullScreen()
            } else if (event.key === Qt.Key_Escape) {
                if (root.visibility === Window.FullScreen && !root.emulator.paused)
                    root.toggleFullScreen()
                else
                    root.emulator.togglePause()
            } else if (event.key === Qt.Key_P && ctrl) {
                root.emulator.togglePause()
            } else if (event.key === Qt.Key_S && ctrl) {
                root.emulator.saveState(1)
            } else if (event.key === Qt.Key_L && ctrl) {
                root.emulator.loadState(1)
            } else if (event.key === Qt.Key_R && ctrl) {
                root.emulator.reset()
            } else {
                root.emulator.keyEvent(event.key, true)
            }
            event.accepted = true
        }
        Keys.onReleased: (event) => {
            if (!event.isAutoRepeat)
                root.emulator.keyEvent(event.key, false)
            event.accepted = true
        }
    }

    // Drop a game anywhere to play it.
    DropArea {
        anchors.fill: parent
        onDropped: (drop) => {
            if (drop.hasUrls) {
                const path = decodeURIComponent(drop.urls[0].toString().replace(/^file:\/\//, ""))
                root.startupError = ""
                root.emulator.start(path, true)
            }
        }
    }

    // Empty state / errors
    ColumnLayout {
        anchors.centerIn: parent
        visible: !root.emulator.running
        spacing: 12
        width: Math.min(parent.width - 48, 560)

        Label {
            Layout.alignment: Qt.AlignHCenter
            text: "Emuji"
            font.pixelSize: 40
            font.weight: Font.DemiBold
            color: "#eeeeee"
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            color: root.emulator.errorString !== "" ? "#ff8a80" : "#9e9e9e"
            text: root.emulator.errorString !== "" ? root.emulator.errorString
                                                   : qsTr("Trascina qui un gioco per iniziare")
        }
    }

    // Pause overlay (Esc, or the PS / Xbox / Home button)
    Rectangle {
        anchors.fill: parent
        color: "#b0000000"
        visible: root.emulator.running && root.emulator.paused

        ColumnLayout {
            anchors.centerIn: parent
            spacing: 10

            Label {
                Layout.alignment: Qt.AlignHCenter
                text: root.emulator.gameTitle
                color: "white"
                font.pixelSize: 26
                font.weight: Font.DemiBold
            }
            Label {
                Layout.alignment: Qt.AlignHCenter
                text: root.emulator.systemName
                color: "#bdbdbd"
            }
            Item { Layout.preferredHeight: 8 }
            Button { Layout.fillWidth: true; text: qsTr("Riprendi"); onClicked: { root.emulator.setPaused(false); view.forceActiveFocus() } }
            Button { Layout.fillWidth: true; text: qsTr("Salvataggio rapido"); onClicked: root.emulator.saveState(1) }
            Button { Layout.fillWidth: true; text: qsTr("Carica salvataggio rapido"); onClicked: root.emulator.loadState(1) }
            Button { Layout.fillWidth: true; text: qsTr("Riavvia il gioco"); onClicked: { root.emulator.reset(); root.emulator.setPaused(false); view.forceActiveFocus() } }
            Button { Layout.fillWidth: true; text: root.visibility === Window.FullScreen ? qsTr("Esci dallo schermo intero") : qsTr("Schermo intero"); onClicked: root.toggleFullScreen() }
            Button { Layout.fillWidth: true; text: qsTr("Chiudi il gioco"); onClicked: root.emulator.stop() }
        }
    }

    // Toast
    Rectangle {
        id: toast
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 32
        radius: 8
        color: "#e0202020"
        opacity: 0
        width: toastLabel.implicitWidth + 32
        height: toastLabel.implicitHeight + 18
        Behavior on opacity { NumberAnimation { duration: 200 } }

        Label {
            id: toastLabel
            anchors.centerIn: parent
            color: "white"
        }
        Timer {
            id: toastTimer
            interval: 2500
            onTriggered: toast.opacity = 0
        }
    }
}
