// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - main window: onboarding, library, game.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import Emuji

ApplicationWindow {
    id: root

    required property Emulator emulator
    required property Settings settings
    required property LibraryModel library

    property bool showSettings: false

    width: 1100
    height: 760
    visible: true
    title: emulator.running ? emulator.gameTitle + " — Emuji" : "Emuji"

    readonly property bool inGame: emulator.running && settings.onboardingDone && !showSettings

    function toggleFullScreen() {
        root.visibility = root.visibility === Window.FullScreen ? Window.Windowed : Window.FullScreen
    }

    function showToast(text) {
        toastLabel.text = text
        toast.opacity = 1
        toastTimer.restart()
    }

    function play(path, resume) {
        if (!root.emulator.start(path, resume))
            root.showToast(root.emulator.errorString)
        else
            view.forceActiveFocus()
    }

    Connections {
        target: root.emulator
        function onMessage(text) { root.showToast(text) }
        function onFinished() {
            root.library.refreshResumeImages()
            if (root.visibility === Window.FullScreen)
                root.visibility = Window.Windowed
        }
    }

    onActiveChanged: if (!active) root.emulator.clearKeys()

    // --- Onboarding / settings -------------------------------------------
    Loader {
        anchors.fill: parent
        active: !root.settings.onboardingDone || root.showSettings
        z: 10
        sourceComponent: Onboarding {
            settings: root.settings
            editing: root.settings.onboardingDone
            onDone: root.showSettings = false
            onCancelled: root.showSettings = false
        }
    }

    // --- Library -----------------------------------------------------------
    LibraryPage {
        anchors.fill: parent
        visible: root.settings.onboardingDone && !root.emulator.running && !root.showSettings
        library: root.library
        settings: root.settings
        onPlay: (path, resume) => root.play(path, resume)
        onOpenSettings: root.showSettings = true
    }

    // --- Game ----------------------------------------------------------------
    Rectangle {
        anchors.fill: parent
        color: "black"
        visible: root.inGame

        GameView {
            id: view
            anchors.fill: parent
            emulator: root.emulator
            focus: root.inGame
            smooth: root.settings.smoothPixels
            integerScaling: root.settings.integerScaling

            Keys.onPressed: (event) => {
                if (event.isAutoRepeat) { event.accepted = true; return }
                if (event.key === Qt.Key_Space) {
                    root.emulator.fastForward = true
                    event.accepted = true
                    return
                }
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
                } else if (event.key === Qt.Key_W && ctrl) {
                    root.emulator.stop()
                } else {
                    root.emulator.keyEvent(event.key, true)
                }
                event.accepted = true
            }
            Keys.onReleased: (event) => {
                if (event.isAutoRepeat) { event.accepted = true; return }
                if (event.key === Qt.Key_Space)
                    root.emulator.fastForward = false
                else
                    root.emulator.keyEvent(event.key, false)
                event.accepted = true
            }

            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: gameMenu.popup()
            }
        }

        // Fast-forward badge
        Rectangle {
            anchors.top: parent.top
            anchors.right: parent.right
            anchors.margins: 16
            radius: 6
            color: "#c0202020"
            visible: root.emulator.fastForward && !root.emulator.paused
            width: ffLabel.implicitWidth + 20
            height: ffLabel.implicitHeight + 10
            Label {
                id: ffLabel
                anchors.centerIn: parent
                color: "white"
                font.weight: Font.DemiBold
                text: "▶▶ ×" + root.emulator.fastForwardSpeed
            }
        }

        // Pause overlay (Esc, or the PS / Xbox / Home button)
        Rectangle {
            anchors.fill: parent
            color: "#b0000000"
            visible: root.emulator.paused && !gameMenu.visible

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
                Button { Layout.fillWidth: true; text: qsTr("Resume"); onClicked: { root.emulator.setPaused(false); view.forceActiveFocus() } }
                Button { Layout.fillWidth: true; text: qsTr("Quick save"); onClicked: root.emulator.saveState(1) }
                Button { Layout.fillWidth: true; text: qsTr("Load quick save"); onClicked: root.emulator.loadState(1) }
                Button { Layout.fillWidth: true; text: qsTr("Restart game"); onClicked: { root.emulator.reset(); root.emulator.setPaused(false); view.forceActiveFocus() } }
                Button { Layout.fillWidth: true; text: root.visibility === Window.FullScreen ? qsTr("Exit full screen") : qsTr("Full screen"); onClicked: root.toggleFullScreen() }
                Button { Layout.fillWidth: true; text: qsTr("Close game"); onClicked: root.emulator.stop() }
            }
        }
    }

    // Right-click menu in game. The game pauses while the menu is open.
    Menu {
        id: gameMenu
        property bool wasPaused: false

        onAboutToShow: {
            wasPaused = root.emulator.paused
            root.emulator.setPaused(true)
        }
        onAboutToHide: {
            if (!wasPaused)
                root.emulator.setPaused(false)
            view.forceActiveFocus()
        }

        MenuItem {
            text: gameMenu.wasPaused ? qsTr("Resume") : qsTr("Pause")
            onTriggered: gameMenu.wasPaused = !gameMenu.wasPaused
        }
        MenuSeparator {}
        MenuItem { text: qsTr("Quick save"); onTriggered: root.emulator.saveState(1) }
        MenuItem { text: qsTr("Load quick save"); onTriggered: root.emulator.loadState(1) }
        MenuItem { text: qsTr("Restart game"); onTriggered: root.emulator.reset() }
        MenuSeparator {}
        MenuItem {
            text: (root.visibility === Window.FullScreen ? qsTr("Exit full screen") : qsTr("Full screen"))
            onTriggered: root.toggleFullScreen()
        }
        MenuItem {
            text: qsTr("Integer scaling")
            checkable: true
            checked: root.settings.integerScaling
            onTriggered: root.settings.integerScaling = checked
        }
        MenuItem {
            text: qsTr("Smooth pixels")
            checkable: true
            checked: root.settings.smoothPixels
            onTriggered: root.settings.smoothPixels = checked
        }
        MenuSeparator {}
        MenuItem {
            text: qsTr("Settings…")
            onTriggered: { gameMenu.wasPaused = true; root.showSettings = true }
        }
        MenuItem { text: qsTr("Close game"); onTriggered: root.emulator.stop() }
    }

    // Drop a game anywhere to play it.
    DropArea {
        anchors.fill: parent
        enabled: root.settings.onboardingDone && !root.showSettings
        onDropped: (drop) => {
            if (drop.hasUrls)
                root.play(root.settings.urlToPath(drop.urls[0]), true)
        }
    }

    // Toast
    Rectangle {
        id: toast
        z: 20
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 32
        radius: 8
        color: "#e0202020"
        opacity: 0
        visible: opacity > 0
        width: Math.min(toastLabel.implicitWidth + 32, root.width - 48)
        height: toastLabel.implicitHeight + 18
        Behavior on opacity { NumberAnimation { duration: 200 } }

        Label {
            id: toastLabel
            anchors.centerIn: parent
            width: Math.min(implicitWidth, root.width - 80)
            wrapMode: Text.WordWrap
            color: "white"
        }
        Timer {
            id: toastTimer
            interval: 3000
            onTriggered: toast.opacity = 0
        }
    }
}
