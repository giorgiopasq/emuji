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
    required property CoreDownloader coreDownloader

    property bool showSettings: false

    width: 1100
    height: 760
    visible: true
    title: emulator.running ? emulator.gameTitle + " — Emuji" : "Emuji"

    readonly property bool inGame: emulator.running && settings.onboardingDone && !showSettings

    // Menus and dialogs pause the game while open, and restore it afterwards.
    property int menuPauseDepth: 0
    property bool pausedBeforeMenu: false
    function menuOpened() {
        if (menuPauseDepth++ === 0) {
            pausedBeforeMenu = emulator.paused
            emulator.setPaused(true)
        }
    }
    function menuClosed() {
        if (menuPauseDepth > 0 && --menuPauseDepth === 0) {
            if (!pausedBeforeMenu)
                emulator.setPaused(false)
            if (inGame)
                view.forceActiveFocus()
        }
    }
    // Alt alone: open the first menu (Game), as KDE apps do.
    function openMenuBar() {
        if (!appMenuBar.visible)
            return
        const item = appMenuBar.itemAt(0)
        if (item && !item.menu.visible)
            item.triggered()
    }

    function openSettingsPage() {
        pausedBeforeMenu = true
        showSettings = true
    }

    function toggleFullScreen() {
        root.visibility = root.visibility === Window.FullScreen ? Window.Windowed : Window.FullScreen
    }

    function showToast(text) {
        toastLabel.text = text
        toast.opacity = 1
        toastTimer.restart()
    }

    function play(path, resume, gameId) {
        gameId = gameId || ""
        // Missing emulator: fetch it first, then start the game.
        const missing = root.coreDownloader.missingCoreFor(path)
        if (missing !== "") {
            root.coreDownloader.download(missing, JSON.stringify({ path: path, resume: resume, gameId: gameId }))
            return
        }
        if (!root.emulator.start(path, resume, gameId))
            root.showToast(root.emulator.errorString)
        else
            view.forceActiveFocus()
    }

    Connections {
        target: root.library
        function onGamesRenamed(count) {
            root.showToast(qsTr("%n renamed game(s) recognised: saves updated", "", count))
        }
    }

    Connections {
        target: root.coreDownloader
        function onFinished(ok, error, context) {
            if (!ok) {
                root.showToast(error)
                return
            }
            const c = JSON.parse(context)
            root.play(c.path, c.resume, c.gameId)
        }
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
        onPlay: (path, resume, gameId) => root.play(path, resume, gameId)
        onOpenSettings: root.openSettingsPage()
        onCoverError: root.showToast(qsTr("This image cannot be used as a cover"))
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
                if (event.key === root.settings.fastForwardKey) {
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
                } else if (event.key === Qt.Key_S && ctrl && (event.modifiers & Qt.ShiftModifier)) {
                    saveStatesDialog.open()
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
                if (event.key === root.settings.fastForwardKey)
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
            visible: root.emulator.paused && root.menuPauseDepth === 0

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
                Button { Layout.fillWidth: true; text: qsTr("Saves…"); onClicked: saveStatesDialog.open() }
                Button { Layout.fillWidth: true; text: qsTr("Restart game"); onClicked: { root.emulator.reset(); root.emulator.setPaused(false); view.forceActiveFocus() } }
                Button { Layout.fillWidth: true; text: root.visibility === Window.FullScreen ? qsTr("Exit full screen") : qsTr("Full screen"); onClicked: root.toggleFullScreen() }
                Button { Layout.fillWidth: true; text: qsTr("Close game"); onClicked: root.emulator.stop() }
            }
        }
    }

    // Right-click menu in game.
    Menu {
        id: gameMenu
        width: 300
        onAboutToShow: root.menuOpened()
        onAboutToHide: root.menuClosed()

        MenuItem {
            text: root.pausedBeforeMenu ? qsTr("Resume") : qsTr("Pause")
            onTriggered: root.pausedBeforeMenu = !root.pausedBeforeMenu
        }
        MenuSeparator {}
        MenuItem { text: qsTr("Quick save"); onTriggered: root.emulator.saveState(1) }
        MenuItem { text: qsTr("Load quick save"); onTriggered: root.emulator.loadState(1) }
        MenuItem { text: qsTr("Saves…"); onTriggered: saveStatesDialog.open() }
        MenuItem { text: qsTr("Restart game"); onTriggered: root.emulator.reset() }
        MenuSeparator {}
        MenuItem {
            text: root.visibility === Window.FullScreen ? qsTr("Exit full screen") : qsTr("Full screen")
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
        MenuItem { text: qsTr("Keyboard controls…"); onTriggered: controlsDialog.open() }
        MenuItem { text: qsTr("Settings…"); onTriggered: root.openSettingsPage() }
        MenuItem { text: qsTr("Close game"); onTriggered: root.emulator.stop() }
    }

    // Top menu bar (hidden in full screen and during setup).
    menuBar: MenuBar {
        id: appMenuBar
        visible: root.settings.onboardingDone && !root.showSettings && root.visibility !== Window.FullScreen

        Menu {
            title: qsTr("&Game")
            width: 300
            onAboutToShow: root.menuOpened()
            onAboutToHide: root.menuClosed()
            MenuItem {
                enabled: root.emulator.running
                text: root.pausedBeforeMenu ? qsTr("Resume") : qsTr("Pause")
                onTriggered: root.pausedBeforeMenu = !root.pausedBeforeMenu
            }
            MenuSeparator {}
            MenuItem { enabled: root.emulator.running; text: qsTr("Quick save"); onTriggered: root.emulator.saveState(1) }
            MenuItem { enabled: root.emulator.running; text: qsTr("Load quick save"); onTriggered: root.emulator.loadState(1) }
            MenuItem { enabled: root.emulator.running; text: qsTr("Saves…"); onTriggered: saveStatesDialog.open() }
            MenuItem { enabled: root.emulator.running; text: qsTr("Restart game"); onTriggered: root.emulator.reset() }
            MenuSeparator {}
            MenuItem { enabled: root.emulator.running; text: qsTr("Close game"); onTriggered: root.emulator.stop() }
            MenuItem { text: qsTr("Quit Emuji"); onTriggered: Qt.quit() }
        }
        Menu {
            title: qsTr("&View")
            width: 300
            onAboutToShow: root.menuOpened()
            onAboutToHide: root.menuClosed()
            MenuItem { text: qsTr("Full screen"); onTriggered: root.toggleFullScreen() }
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
        }
        Menu {
            id: settingsMenu
            title: qsTr("&Settings")
            width: 320
            onAboutToShow: root.menuOpened()
            onAboutToHide: root.menuClosed()
            MenuItem { text: qsTr("Keyboard controls…"); onTriggered: controlsDialog.open() }
            MenuItem {
                text: qsTr("Download cover art automatically")
                checkable: true
                checked: root.settings.autoCovers
                onTriggered: root.settings.autoCovers = checked
            }
            Menu {
                id: languageMenu
                title: qsTr("Language")
                Instantiator {
                    model: root.settings.languages
                    delegate: MenuItem {
                        required property var modelData
                        text: modelData.name
                        checkable: true
                        checked: root.settings.language === modelData.code
                        onTriggered: root.settings.setLanguage(modelData.code)
                    }
                    onObjectAdded: (index, object) => languageMenu.insertItem(index, object)
                    onObjectRemoved: (index, object) => languageMenu.removeItem(object)
                }
            }
            MenuSeparator {}
            MenuItem { text: qsTr("Folders and language…"); onTriggered: root.openSettingsPage() }
        }
    }

    SaveStatesDialog {
        id: saveStatesDialog
        emulator: root.emulator
        onOpened: root.menuOpened()
        onClosed: root.menuClosed()
    }

    ControlsDialog {
        id: controlsDialog
        settings: root.settings
        onAboutToShow: profile = root.emulator.running ? root.emulator.keyboardProfile : profile
        onOpened: root.menuOpened()
        onClosed: root.menuClosed()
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

    // Emulator download
    Rectangle {
        anchors.fill: parent
        z: 15
        color: "#c0000000"
        visible: root.coreDownloader.busy
        MouseArea { anchors.fill: parent } // block clicks underneath

        ColumnLayout {
            anchors.centerIn: parent
            width: Math.min(parent.width - 64, 420)
            spacing: 12
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                color: "white"
                font.pixelSize: 18
                text: qsTr("Downloading the %1 emulator…").arg(root.coreDownloader.systemName)
            }
            ProgressBar {
                Layout.fillWidth: true
                from: 0; to: 1
                indeterminate: root.coreDownloader.progress < 0
                value: Math.max(0, root.coreDownloader.progress)
            }
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                color: "#bdbdbd"
                text: qsTr("Only the first time: the game starts as soon as it is ready.")
            }
            Button {
                Layout.alignment: Qt.AlignHCenter
                text: qsTr("Cancel")
                onClicked: root.coreDownloader.cancel()
            }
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
