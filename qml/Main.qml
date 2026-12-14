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

    width: 1240
    height: 800
    visible: true
    color: Theme.background

    // Dark, light, or the system's choice.
    Binding {
        target: Theme
        property: "dark"
        value: root.settings.theme === "dark"
               || (root.settings.theme === "system" && root.settings.systemPrefersDark)
    }

    // Palette for every control (menus, dialogs, buttons), from the theme.
    palette.window: Theme.sidebar
    palette.windowText: Theme.text
    palette.base: Theme.surface
    palette.alternateBase: Theme.background
    palette.text: Theme.text
    palette.button: Theme.surface
    palette.buttonText: Theme.text
    palette.brightText: Theme.text
    palette.highlight: Theme.accent
    palette.highlightedText: Theme.accentText
    palette.placeholderText: Theme.textDim
    palette.toolTipBase: Theme.surface
    palette.toolTipText: Theme.text
    palette.light: Theme.light
    palette.midlight: Theme.midlight
    palette.mid: Theme.border
    palette.dark: Theme.darkShade
    palette.shadow: "#000000"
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
        if (root.visibility === Window.FullScreen) {
            leaveFullScreen()
        } else {
            root.visibility = Window.FullScreen
            showToast(qsTr("Hold Esc for 2 seconds to leave full screen"), 4500)
        }
    }
    // Esc: a short press pauses or resumes the game, but only if it started
    // in the game itself (not to close a menu or dialog); held for 2 s it
    // leaves full screen instead.
    property bool escapeForGame: false
    function escapePressed() {
        escapeForGame = inGame && menuPauseDepth === 0
    }
    function escapeTapped() {
        if (escapeForGame && inGame && menuPauseDepth === 0)
            emulator.togglePause()
        escapeForGame = false
    }
    function leaveFullScreen() {
        escapeForGame = false
        if (root.visibility === Window.FullScreen)
            root.visibility = Window.Windowed
    }

    function showToast(text, duration) {
        toastLabel.text = text
        toast.opacity = 1
        // Long messages stay longer: about 60 ms a character, at least 3 s.
        toastTimer.interval = duration || Math.max(3000, text.length * 60)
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
        // Resume point: only if made from these very files, then as the
        // user chose ("ask", "always", "never").
        if (resume) {
            const info = root.emulator.resumeInfo(path, gameId)
            if (info.status === "changed") {
                if (root.startGame(path, false, gameId))
                    root.showToast(qsTr("The game files have changed: starting from the beginning"))
                return
            }
            if (info.status !== "valid" || root.settings.resumeBehavior === "never") {
                resume = false
            } else if (root.settings.resumeBehavior === "ask") {
                resumeDialog.ask(path, gameId, root.library.titleFor(path), info.image)
                return
            }
        }
        root.startGame(path, resume, gameId)
    }

    function startGame(path, resume, gameId) {
        if (!root.emulator.start(path, resume, gameId)) {
            root.showToast(root.emulator.errorString)
            return false
        }
        root.library.markPlayed(path, gameId)
        view.forceActiveFocus()
        return true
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

    // --- Onboarding (first run only) -----------------------------------------
    Loader {
        anchors.fill: parent
        active: !root.settings.onboardingDone
        z: 10
        sourceComponent: Onboarding {
            settings: root.settings
        }
    }

    // --- Settings --------------------------------------------------------------
    Loader {
        anchors.fill: parent
        active: root.settings.onboardingDone && root.showSettings
        z: 10
        sourceComponent: SettingsPage {
            settings: root.settings
            onClosed: {
                root.showSettings = false
                if (root.inGame)
                    view.forceActiveFocus()
            }
            onOpenControls: {
                controlsDialog.profile = root.emulator.running ? root.emulator.keyboardProfile : "nintendo"
                controlsDialog.open()
            }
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

      Item {
        id: gamePicture
        anchors.fill: parent

        // PSP sharpening (mostly for videos, which are 480x272 enlarged):
        // a pass over the finished picture, on the graphics card.
        // Kept gentle: stronger amounts turn the blur into steps (blocky video).
        readonly property real sharpenAmount: [0, 0.3, 0.5, 0.8][root.settings.pspSharpen]
        readonly property bool shadersAvailable: GraphicsInfo.api !== GraphicsInfo.Software
        layer.enabled: sharpenAmount > 0 && root.emulator.running && root.emulator.systemId === "psp" && shadersAvailable
        layer.textureSize: Qt.size(Math.round(width * Screen.devicePixelRatio),
                                   Math.round(height * Screen.devicePixelRatio))
        layer.smooth: true
        layer.effect: ShaderEffect {
            readonly property real dpr: Screen.devicePixelRatio
            // Width of the picture inside the view (black bars excluded).
            readonly property real pictureWidth: Math.min(width, height * Math.max(0.1, root.emulator.aspectRatio)) * dpr
            property vector2d texel: Qt.vector2d(1 / Math.max(1, width * dpr), 1 / Math.max(1, height * dpr))
            // Half a PSP pixel, in screen pixels: the width of the video's blur.
            property real radius: Math.max(1, pictureWidth / 480 * 0.5)
            property real amount: gamePicture.sharpenAmount
            fragmentShader: "qrc:/emuji/shaders/sharpen.frag.qsb"
        }

        // Blocky PSP text and 2D art, rounded on the frame itself (before
        // scaling to the screen): see shaders/smooth.frag. 3D is left alone.
        ShaderEffect {
            id: blockyRounding
            readonly property bool active: root.settings.pspRoundBlocky && root.emulator.running
                                           && root.emulator.systemId === "psp" && gamePicture.shadersAvailable
                                           && view.frameSize.width > 0
            visible: active
            x: view.picture.x
            y: view.picture.y
            width: view.picture.width
            height: view.picture.height
            property var source: view
            property vector2d frameSize: Qt.vector2d(view.frameSize.width, view.frameSize.height)
            // Frame pixels per PSP pixel: the rendering resolution.
            property real block: Math.max(1, Math.round(view.frameSize.width / 480))
            property real strength: 1.0
            fragmentShader: "qrc:/emuji/shaders/smooth.frag.qsb"
        }

        GameView {
            id: view
            anchors.fill: parent
            emulator: root.emulator
            focus: root.inGame
            smooth: root.settings.smoothPixels
            integerScaling: root.settings.integerScaling
            drawFrame: !blockyRounding.active

            Keys.onPressed: (event) => {
                if (event.isAutoRepeat) { event.accepted = true; return }
                if (event.key === root.settings.fastForwardKey) {
                    root.emulator.fastForward = true
                    event.accepted = true
                    return
                }
                const ctrl = event.modifiers & Qt.ControlModifier
                if (event.key === Qt.Key_Escape) {
                    // Decided on release by the window filter: see escapeTapped().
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
            color: "#a0000000"
            visible: root.emulator.paused && root.menuPauseDepth === 0

            Rectangle { // rounded panel behind the menu
                anchors.centerIn: pauseColumn
                width: pauseColumn.width + 56
                height: pauseColumn.height + 48
                radius: Theme.radius + 6
                color: Theme.sidebar
                border.color: Theme.border
            }

            ColumnLayout {
                id: pauseColumn
                anchors.centerIn: parent
                width: 300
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
                PillButton { Layout.fillWidth: true; highlighted: true; text: qsTr("Resume"); onClicked: { root.emulator.setPaused(false); view.forceActiveFocus() } }
                PillButton { Layout.fillWidth: true; text: qsTr("Quick save"); onClicked: root.emulator.saveState(1) }
                PillButton { Layout.fillWidth: true; text: qsTr("Load quick save"); onClicked: root.emulator.loadState(1) }
                PillButton { Layout.fillWidth: true; text: qsTr("Saves…"); onClicked: saveStatesDialog.open() }
                PillButton { Layout.fillWidth: true; text: qsTr("Restart game"); onClicked: { root.emulator.reset(); root.emulator.setPaused(false); view.forceActiveFocus() } }
                PillButton { Layout.fillWidth: true; text: root.visibility === Window.FullScreen ? qsTr("Exit full screen") : qsTr("Full screen"); onClicked: root.toggleFullScreen() }
                PillButton { Layout.fillWidth: true; text: qsTr("Close game"); onClicked: root.emulator.stop() }
            }
        }
    }

    // "Disc" submenus, shown only for multi-disc games (one per parent menu:
    // a Menu can't live in two places).
    component DiscMenu: Menu {
        id: discMenu
        title: qsTr("Disc")
        Instantiator {
            model: root.emulator.discLabels
            delegate: MenuItem {
                required property var modelData
                required property int index
                text: modelData
                checkable: true
                checked: root.emulator.discIndex === index
                onTriggered: root.emulator.setDisc(index)
            }
            onObjectAdded: (index, object) => discMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => discMenu.removeItem(object)
        }
    }
    DiscMenu { id: discMenuInGame }
    DiscMenu { id: discMenuInBar }
    property bool discMenusShown: false
    function updateDiscMenus() {
        const want = root.emulator.running && root.emulator.discCount > 1
        if (want === discMenusShown)
            return
        if (want) {
            gameMenu.insertMenu(6, discMenuInGame)       // after "Restart game"
            gameMenuBar.insertMenu(6, discMenuInBar)
        } else {
            gameMenu.removeMenu(discMenuInGame)
            gameMenuBar.removeMenu(discMenuInBar)
        }
        discMenusShown = want
    }
    Connections {
        target: root.emulator
        function onDiscsChanged() { root.updateDiscMenus() }
        function onRunningChanged() { root.updateDiscMenus() }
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
        background: Rectangle {
            color: Theme.sidebar
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }
        }
        visible: root.settings.onboardingDone && !root.showSettings && root.visibility !== Window.FullScreen

        Menu {
            id: gameMenuBar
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
            Menu {
                id: pspMenu
                title: qsTr("PSP resolution")
                Instantiator {
                    model: [qsTr("1× · 480×272 (original)"), "2× · 960×544", "3× · 1440×816", "4× · 1920×1088", "5× · 2400×1360"]
                    delegate: MenuItem {
                        required property var modelData
                        required property int index
                        text: modelData
                        checkable: true
                        checked: root.settings.pspScale === index + 1
                        onTriggered: root.settings.pspScale = index + 1
                    }
                    onObjectAdded: (index, object) => pspMenu.insertItem(index, object)
                    onObjectRemoved: (index, object) => pspMenu.removeItem(object)
                }
            }
            Menu {
                id: ps2Menu
                title: qsTr("PS2 resolution")
                Instantiator {
                    model: [qsTr("1× · 640×448 (original)"), "2× · 1280×896", "4× · 2560×1792", "8× · 5120×3584"]
                    delegate: MenuItem {
                        required property var modelData
                        required property int index
                        readonly property int scale: [1, 2, 4, 8][index]
                        text: modelData
                        checkable: true
                        checked: root.settings.ps2Scale === scale
                        onTriggered: root.settings.ps2Scale = scale
                    }
                    onObjectAdded: (index, object) => ps2Menu.insertItem(index, object)
                    onObjectRemoved: (index, object) => ps2Menu.removeItem(object)
                }
            }
            Menu {
                id: pspTexMenu
                title: qsTr("PSP text and 2D art")
                Instantiator {
                    model: [qsTr("Original"), qsTr("Sharper (2×)"), qsTr("Sharper (3×)"), qsTr("Sharpest (4×)")]
                    delegate: MenuItem {
                        required property var modelData
                        required property int index
                        text: modelData
                        checkable: true
                        checked: root.settings.pspTextureScale === index + 1
                        onTriggered: root.settings.pspTextureScale = index + 1
                    }
                    onObjectAdded: (index, object) => pspTexMenu.insertItem(index, object)
                    onObjectRemoved: (index, object) => pspTexMenu.removeItem(object)
                }
            }
            MenuItem {
                text: qsTr("Round blocky PSP text")
                checkable: true
                checked: root.settings.pspRoundBlocky
                onTriggered: root.settings.pspRoundBlocky = checked
            }
            MenuItem {
                text: qsTr("Smooth all PSP textures")
                checkable: true
                checked: root.settings.pspSmoothTextures
                onTriggered: root.settings.pspSmoothTextures = checked
            }
            Menu {
                id: pspSharpMenu
                title: qsTr("PSP video sharpening")
                Instantiator {
                    model: [qsTr("Off", "sharpening"), qsTr("Light", "sharpening"), qsTr("Medium", "sharpening"), qsTr("Strong", "sharpening")]
                    delegate: MenuItem {
                        required property var modelData
                        required property int index
                        text: modelData
                        checkable: true
                        checked: root.settings.pspSharpen === index
                        onTriggered: root.settings.pspSharpen = index
                    }
                    onObjectAdded: (index, object) => pspSharpMenu.insertItem(index, object)
                    onObjectRemoved: (index, object) => pspSharpMenu.removeItem(object)
                }
            }
            MenuSeparator {}
            Menu {
                title: qsTr("Appearance")
                MenuItem { text: qsTr("Dark"); checkable: true; checked: root.settings.theme === "dark"; onTriggered: root.settings.theme = "dark" }
                MenuItem { text: qsTr("Light"); checkable: true; checked: root.settings.theme === "light"; onTriggered: root.settings.theme = "light" }
                MenuItem { text: qsTr("Follow the system"); checkable: true; checked: root.settings.theme === "system"; onTriggered: root.settings.theme = "system" }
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
            MenuItem { text: qsTr("Settings…"); onTriggered: root.openSettingsPage() }
        }
    }

    ResumeDialog {
        id: resumeDialog
        onChosen: (resume, remember) => {
            if (remember)
                root.settings.resumeBehavior = resume ? "always" : "never"
            root.startGame(path, resume, gameId)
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
        radius: Theme.radiusPill
        color: "#ee23262d"
        border.color: Theme.border
        opacity: 0
        visible: opacity > 0
        width: Math.min(toastLabel.implicitWidth + 40, root.width - 48)
        height: toastLabel.implicitHeight + 22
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
