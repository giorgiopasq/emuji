// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - main window: onboarding, library, game.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import QtQuick.Window
import Emuji

ApplicationWindow {
    id: root

    required property Emulator emulator
    required property Settings settings
    required property LibraryModel library
    required property CoreDownloader coreDownloader
    property string lastGamePath: ""
    required property SbiFetcher sbiFetcher
    required property GamepadNavigator navigator
    required property var importer  // GameImporter: "Add games"
    required property var bugReport // BugReport: "Report a problem"
    required property var updateNotice // UpdateNotice: a newer Emuji
    required property var keeper // SaveKeeper: export, import, previous versions, sync of the saves
    // Emuji's site in the user's language.
    readonly property string site: "https://emuji.org/" + (["it", "fr", "de", "es"].includes(root.settings.language) ? root.settings.language + "/" : "")
    function openDownloads() { Qt.openUrlExternally(root.site + "#download") }
    required property var mover // FolderMover: the Emuji folder to another place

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

    // Accessibility (Settings > Accessibility), applied at once.
    Binding { target: Theme; property: "textScale"; value: root.settings.textScale / 100 }
    Binding { target: Theme; property: "highContrast"; value: root.settings.highContrast }
    Binding { target: Theme; property: "reduceMotion"; value: root.settings.reduceMotion }
    // Outfit (medium) or the desktop's font, at the chosen size; every
    // control and label takes it from the window.
    readonly property font baseFont: root.settings.systemFont ? root.settings.desktopFont : root.settings.appFont
    font.family: baseFont.family
    font.weight: baseFont.weight
    font.pointSize: baseFont.pointSize * Theme.textScale

    // The same colours for the whole application, so that windows of their
    // own (file dialogs and the like) never mix Emuji's background with the
    // desktop's text colour.
    readonly property var appColors: ({
        window: Theme.sidebar, text: Theme.text, textDim: Theme.textDim, base: Theme.surface,
        alternateBase: Theme.background, accent: Theme.accent, accentText: Theme.accentText,
        light: Theme.light, midlight: Theme.midlight, border: Theme.border, dark: Theme.darkShade
    })
    onAppColorsChanged: root.settings.applyPalette(appColors)
    // Whether the PS2 BIOS is in place (the PS1 can do without), checked on disk: at
    // start (an update, a folder that already had them), after imports and
    // after a change of folder.
    property bool biosComplete: false
    function checkBios() {
        root.biosComplete = root.importer.biosPresent("ps2")
    }
    Component.onCompleted: {
        root.settings.applyPalette(appColors)
        root.checkBios()
    }
    Connections {
        target: root.settings
        function onChanged() { root.checkBios() }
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
    title: emulator.running ? (playingTitle !== "" ? playingTitle : emulator.gameTitle) + " — Emuji" : "Emuji"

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
            // After the menu has finished closing: a menu bar item that kept
            // the focus would take Space (fast forward) as a click. Not if
            // another menu opened meanwhile (arrow keys along the bar).
            if (inGame)
                Qt.callLater(() => { if (root.inGame && root.menuPauseDepth === 0) view.forceActiveFocus() })
        }
    }

    function openSettingsPage() {
        pausedBeforeMenu = true
        showSettings = true
    }
    // "Report a problem", from the sidebar or Settings: over the page the
    // user is on.
    function openReport() {
        reportDialog.open()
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
        fullScreenForGame = false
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

    // Opened by its path alone: once the library knows its games, and so
    // which saves are this one's.
    property var openLater: null
    function open(path, resume) {
        // Asked twice (a double click taken as two, Emuji started again): the
        // game already being played goes on.
        if (root.emulator.running && path === root.lastGamePath)
            return
        if (root.library.scanned())
            root.play(path, resume, root.library.gameIdFor(path))
        else
            root.openLater = { path: path, resume: resume }
    }
    // Emuji started again while it is open.
    function openedAgain(path, resume) {
        if (path === "")
            return
        root.showSettings = false
        root.open(path, resume)
    }
    Connections {
        target: root.library
        function onScanningChanged() {
            if (!root.openLater || !root.library.scanned())
                return
            const game = root.openLater
            root.openLater = null
            // After the scan has begun to look at the names (gameReady).
            Qt.callLater(root.open, game.path, game.resume)
        }
    }

    function play(path, resume, gameId) {
        if (root.mover.busy)
            return
        gameId = gameId || ""
        // Moved since the last scan (into a folder of its own, say): look
        // for it again, then start it from where it is now.
        if (!root.library.fileExists(path)) {
            movedGame.resume = resume
            root.library.findMovedGame(path, gameId, root.settings.gamesDir)
            return
        }
        // Renamed a moment ago: its saves are about to follow it.
        if (!root.library.gameReady(path)) {
            preparing.path = path
            preparing.resume = resume
            preparing.gameId = gameId
            root.showToast(qsTr("Looking for the saves of this game…"))
            root.library.prepareGame(path)
            return
        }
        // Missing emulator: fetch it first, then start the game.
        const missing = root.coreDownloader.missingCoreFor(path)
        if (missing !== "") {
            root.coreDownloader.download(missing, JSON.stringify({ path: path, resume: resume, gameId: gameId }))
            return
        }
        // PS3, PS Vita: the system software, from Sony's servers.
        const firmware = root.coreDownloader.missingFirmwareFor(path)
        if (firmware !== "") {
            root.coreDownloader.downloadFirmware(firmware, JSON.stringify({ path: path, resume: resume, gameId: gameId }))
            return
        }
        // PlayStation, PlayStation 2: a BIOS only the user can add.
        const biosFor = root.coreDownloader.biosNeededFor(path)
        if (biosFor !== "") {
            biosDialog.ask(biosFor, path, resume, gameId)
            return
        }
        // PAL PlayStation discs with LibCrypt: their .sbi from Redump first.
        if (root.sbiFetcher.needsLookup(path)) {
            root.sbiFetcher.lookup(path, JSON.stringify({ path: path, resume: resume, gameId: gameId }))
            return
        }
        // Its saves from the other computers, before anything looks at them.
        // (Asked again while they are on their way: one answer will do.)
        if (root.waitingForSaves)
            return
        if (root.keeper.syncOn && root.syncedFor !== path) {
            // The game of now ends first, its saves written: until then
            // nobody else touches the saves, and this would wait for ever.
            if (root.emulator.running)
                root.emulator.stopAndWait()
            root.waitingForSaves = true
            root.keeper.beforeGame(root.library.systemOf(path), gameId, path, JSON.stringify({ path: path, resume: resume, gameId: gameId }))
            return
        }
        root.syncedFor = ""
        // Resume point: only if made from these very files, then as the
        // user chose ("ask", "always", "never").
        if (resume) {
            const info = root.emulator.resumeInfo(path, gameId)
            // Made with a version that isn't here (Emuji reinstalled, saves
            // from another computer): looked for once, then it is what it is.
            const wanted = path + " " + info.made
            if (info.status === "updated" && root.settings.resumeBehavior !== "never" && root.olderTried !== wanted) {
                root.olderTried = wanted
                root.coreDownloader.fetchOlder(info.system, info.made, JSON.stringify({ path: path, resume: resume, gameId: gameId }))
                return
            }
            root.olderTried = ""
            // It can't be used: said before the game starts, not after. (Not
            // to who never resumes. It is kept among the saves in any case.)
            if ((info.status === "changed" || info.status === "updated") && root.settings.resumeBehavior !== "never") {
                resumeDialog.ask(path, gameId, root.library.titleFor(path), info)
                return
            }
            if (info.status !== "valid" || root.settings.resumeBehavior === "never") {
                resume = false
            } else if (root.settings.resumeBehavior === "ask") {
                resumeDialog.ask(path, gameId, root.library.titleFor(path), info)
                return
            }
        }
        root.startGame(path, resume, gameId)
    }

    // The game's name as the library shows it (cleaned or renamed), for the
    // pause menu; the emulator only knows the file's.
    property string playingTitle: ""
    property bool fullScreenForGame: false
    property bool controllerAtStart: false
    // From one game to another: the window stays as it is, in full screen.
    property bool changingGame: false
    function restoreWindowAfterGame() {
        if (root.changingGame)
            return
        if (root.fullScreenForGame && root.visibility === Window.FullScreen)
            root.visibility = Window.Windowed
        root.fullScreenForGame = false
    }
    Connections {
        target: root.emulator
        function onRunningChanged() {
            if (root.emulator.running) {
                gameHint.opacity = 1
                gameHintTimer.restart()
            } else {
                gameHint.opacity = 0
                root.restoreWindowAfterGame()
            }
        }
    }
    property string olderTried: ""
    // A save made with a version of the emulator that an update has replaced.
    Connections {
        target: root.emulator
        function onOlderCoreNeeded(system, made, state) {
            root.emulator.setPaused(true)
            root.coreDownloader.fetchOlder(system, made, JSON.stringify({ state: state }))
        }
        function onRestartIntoState(gameId, state) { root.startGame(root.lastGamePath, false, gameId, state) }
    }
    property var toldNoBios: ({})
    property string syncedFor: ""
    property bool waitingForSaves: false
    Connections {
        target: root.keeper
        function onReady(context) {
            root.waitingForSaves = false
            if (context === "")
                return
            const c = JSON.parse(context)
            root.syncedFor = c.path
            root.play(c.path, c.resume, c.gameId)
        }
        function onConflict(title, here, there, computer) {
            const when = (ms) => new Date(ms).toLocaleString(Qt.locale(), Locale.ShortFormat)
            const mine = { text: qsTr("Those of this computer, %1").arg(when(here)), value: "here" }
            const other = { text: (computer !== "" ? qsTr("Those of %1, %2").arg(computer).arg(when(there)) : qsTr("Those of the other computer, %1").arg(when(there))), value: "there" }
            conflictDialog.title = title
            conflictDialog.choices = there > here ? [other, mine] : [mine, other]
            conflictDialog.open()
        }
        function onNotice(text) { root.showToast(text) }
        function onSavesChanged() {
            root.library.rescan(root.settings.gamesDir)
            root.library.refreshResumeImages()
        }
    }
    ChoiceDialog {
        id: conflictDialog
        text: qsTr("You went on with this game on two computers. Which saves do you want to use?")
        note: qsTr("The others aren't lost: they are among the game's previous saves.")
        onChosen: (value) => root.keeper.resolve(value)
        onDismissed: {
            root.waitingForSaves = false
            root.syncedFor = ""
        }
    }
    VersionsDialog {
        id: versionsDialog
        keeper: root.keeper
    }

    function startGame(path, resume, gameId, state = "") {
        if (!root.keeper.hold()) {
            root.keeper.release()
            root.showToast(qsTr("Emuji is still working on your saves. Try again in a moment."))
            return false
        }
        const why = root.library.claimGame(path, gameId)
        if (why !== "") {
            root.showToast(why)
            root.keeper.release()
            return false
        }
        root.playingTitle = root.library.titleFor(path)
        // Read before the game takes the controllers over.
        root.controllerAtStart = root.navigator.controllers > 0
        // Games start in full screen; back to the window when the game
        // closes, if it was Emuji that went full screen.
        if (root.visibility !== Window.FullScreen) {
            root.fullScreenForGame = true
            root.visibility = Window.FullScreen
        }
        root.changingGame = root.emulator.running
        const started = root.emulator.start(path, resume, gameId, state)
        root.changingGame = false
        if (!started) {
            root.restoreWindowAfterGame()
            root.showToast(root.emulator.errorString)
            root.keeper.release()
            return false
        }
        root.library.markPlayed(path, gameId)
        // PlayStation without its BIOS: it plays with a free one, and a few
        // games want the real one. Said once for each game.
        if (root.emulator.systemId === "psx" && !root.importer.biosPresent("psx") && !root.toldNoBios[path]) {
            root.toldNoBios[path] = true
            root.showToast(qsTr("If this game doesn't start, add the BIOS of your PlayStation: a few games need it."))
        }
        root.lastGamePath = path
        view.forceActiveFocus()
        return true
    }

    Connections {
        target: root.library
        function onGamesRenamed(count) {
            root.showToast(qsTr("%n renamed game(s) recognised: saves updated", "", count))
        }
        function onSavesSetAside(name, keptAs) {
            root.showToast(qsTr("There were already saves of another game called \"%1\". They are kept as \"%2\".").arg(name).arg(keptAs))
        }
    }

    Connections {
        target: root.coreDownloader
        function onUpdateFailed(systemName, error) {
            root.showToast(qsTr("The emulator of %1 could not be updated: the one you have is used. (%2)").arg(systemName).arg(error))
        }
        function onFinished(ok, error, context) {
            if (!ok) {
                root.showToast(error)
                return
            }
            const c = JSON.parse(context)
            root.play(c.path, c.resume, c.gameId)
        }
        function onOlderFinished(ok, error, context) {
            const c = JSON.parse(context)
            if (!c.state) {
                root.play(c.path, c.resume, c.gameId) // the dialog says it, if it isn't here
                return
            }
            root.emulator.setPaused(false)
            if (ok)
                root.emulator.loadStateNamed(c.state)
            else if (error !== "")
                root.showToast(qsTr("This save needs an earlier version of the emulator, which could not be downloaded: %1").arg(error))
        }
    }

    // Controllers in the menus: read by the app with no game running (and the
    // window in front), by the game process while it is paused.
    Binding {
        target: root.navigator
        property: "active"
        value: !root.emulator.running && Qt.application.state === Qt.ApplicationActive
    }
    Connections {
        target: root.emulator
        function onNavigationKey(key) {
            if (Qt.application.state === Qt.ApplicationActive)
                root.navigator.sendKey(key)
        }
    }

    Connections {
        target: root.sbiFetcher
        function onFinished(context) {
            const c = JSON.parse(context)
            root.play(c.path, c.resume, c.gameId)
        }
    }

    Connections {
        target: root.emulator
        function onMessage(text) { root.showToast(text) }
        function onFinished() {
            root.keeper.gameEnded(root.emulator.systemId, root.emulator.gameTitle, root.changingGame)
            root.library.refreshResumeImages()
            // PS3 / Vita: the emulator installed the game on its first start,
            // and that copy may have the art the game's folder keeps encrypted.
            if (root.lastGamePath !== "" && !root.library.hasCover(root.lastGamePath))
                root.library.retryCover(root.lastGamePath)
            // Not between one game and the next.
            if (!root.changingGame && root.visibility === Window.FullScreen)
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
            importer: root.importer
        }
    }

    ReportDialog {
        id: reportDialog
        bugReport: root.bugReport
        privacyUrl: root.site + "privacy/"
    }

    // --- Settings --------------------------------------------------------------
    Loader {
        anchors.fill: parent
        active: root.settings.onboardingDone && root.showSettings
        z: 10
        sourceComponent: SettingsPage {
            settings: root.settings
            bugReport: root.bugReport
            keeper: root.keeper
            onMoveFolder: (path) => {
                if (root.emulator.running)
                    root.showToast(qsTr("Close the game first, then move the folder."))
                else if (!root.importer.busy && !root.keeper.busy)
                    root.mover.moveTo(path)
            }
            onReportProblem: root.openReport()
            newVersion: root.updateNotice.available
            onOpenDownloads: root.openDownloads()
            biosComplete: root.biosComplete
            onAddBios: root.addBios()
            onClosed: {
                root.showSettings = false
                if (root.inGame)
                    view.forceActiveFocus()
                else
                    libraryPage.takeFocus()
            }
            onOpenControls: (controller) => {
                controlsDialog.controller = controller
                controlsDialog.profile = root.emulator.running ? root.emulator.keyboardProfile : "nintendo"
                controlsDialog.open()
            }
        }
    }

    // --- Library -----------------------------------------------------------
    LibraryPage {
        id: libraryPage
        anchors.fill: parent
        visible: root.settings.onboardingDone && !root.emulator.running && !root.showSettings
        library: root.library
        settings: root.settings
        onPlay: (path, resume, gameId) => root.play(path, resume, gameId)
        onOpenSettings: root.openSettingsPage()
        onReportProblem: root.openReport()
        newVersion: root.updateNotice.available
        onOpenDownloads: root.openDownloads()
        onAddGames: root.addGames()
        onAddBios: root.addBios()
        biosComplete: root.biosComplete
        consoleMode: root.visibility === Window.FullScreen
        onCoverError: root.showToast(qsTr("This image cannot be used as a cover"))
        onNotice: (text) => root.showToast(text)
        onPreviousSaves: (path, gameId, title) => versionsDialog.ask(root.library.systemOf(path), gameId, path, title)
    }

    // --- Game ----------------------------------------------------------------
    Rectangle {
        anchors.fill: parent
        color: "black"
        visible: root.inGame

      Item {
        id: gamePicture
        anchors.fill: parent

        readonly property bool shadersAvailable: GraphicsInfo.api !== GraphicsInfo.Software

        // What PlayStation and PSP games have drawn beforehand (text, menus,
        // backgrounds, videos), made as clean as the 3D around it, that is
        // left alone: see shaders/drawn.frag. Not without a graphics card: the
        // processor alone would take longer than a frame lasts.
        ShaderEffect {
            id: drawnParts
            readonly property bool active: root.emulator.running && ["psx", "psp"].includes(root.emulator.systemId)
                                           && root.emulator.detail > 0
                                           && gamePicture.shadersAvailable && view.frameSize.width > 0
            visible: active
            x: view.picture.x
            y: view.picture.y
            width: view.picture.width
            height: view.picture.height
            property var source: view
            property vector2d frameSize: Qt.vector2d(view.frameSize.width, view.frameSize.height)
            // Frame pixels for one of the console. (An emulator that couldn't
            // use the graphics card draws at the console's own.)
            readonly property real detail: root.emulator.detail
            property real block: detail > 0 && view.frameSize.width / detail >= 240 ? Math.max(1, Math.round(detail)) : 1
            fragmentShader: "qrc:/emuji/shaders/drawn.frag.qsb"
        }

        // The consoles of big pixels: each on something like its own screen
        // (shaders/screen.frag). One look for each, chosen here.
        ShaderEffect {
            id: consoleScreen
            readonly property var looks: ({
                gb: { colors: 0, grid: 0.10, scan: 0 },
                gbc: { colors: 1, grid: 0.10, scan: 0 },
                gba: { colors: 2, grid: 0.10, scan: 0 },
                nds: { colors: 0, grid: 0.05, scan: 0 },
                nes: { colors: 0, grid: 0, scan: 0.12 },
                snes: { colors: 0, grid: 0, scan: 0.12 }
            })
            readonly property var look: looks[root.emulator.systemId] || null
            readonly property bool active: root.emulator.running && look !== null && gamePicture.shadersAvailable
                                           && view.frameSize.width > 0
            visible: active
            x: view.picture.x
            y: view.picture.y
            width: view.picture.width
            height: view.picture.height
            property var source: view
            property real colors: look ? look.colors : 0
            property real grid: look ? look.grid : 0
            property real scan: look ? look.scan : 0
            property vector2d frameSize: Qt.vector2d(view.frameSize.width, view.frameSize.height)
            property vector2d outSize: Qt.vector2d(width * Screen.devicePixelRatio, height * Screen.devicePixelRatio)
            fragmentShader: "qrc:/emuji/shaders/screen.frag.qsb"
        }

        GameView {
            id: view
            anchors.fill: parent
            emulator: root.emulator
            focus: root.inGame
            drawFrame: !drawnParts.active && !consoleScreen.active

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
                    if (root.emulator.saveStates)
                        saveStatesDialog.open()
                } else if (event.key === Qt.Key_S && ctrl) {
                    if (root.emulator.saveStates)
                        root.emulator.saveState(1)
                } else if (event.key === Qt.Key_L && ctrl && root.emulator.saveStates) {
                    root.emulator.loadState(1)
                } else if (event.key === Qt.Key_R && ctrl) {
                    root.emulator.reset()
                } else if (event.key === Qt.Key_W && ctrl) {
                    root.emulator.stop()
                } else if (event.key === Qt.Key_D && ctrl) {
                    root.nextDisc()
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
            // Keyboard and controller: the menu takes the focus, Resume first,
            // up and down move along it (wrapping); Esc (B on a controller)
            // resumes, through the window's Esc handling.
            // Closed (Esc, the controller, a button): the keys go back to the
            // game. Since Qt 6.12 a hidden button keeps the focus, so Space -
            // fast forward - pressed the menu's last button again (another
            // quick save, another load).
            onVisibleChanged: {
                if (visible)
                    Qt.callLater(() => resumeButton.forceActiveFocus(Qt.TabFocusReason))
                else if (root.inGame && !root.emulator.paused) // not a window opened over it
                    view.forceActiveFocus()
            }
            function step(forward) {
                const items = pauseColumn.children.filter(c => c.hasOwnProperty("shortcut") && c.visible)
                if (!items.length)
                    return // menu not shown (keys arriving as it closes)
                let i = items.findIndex(c => c.activeFocus)
                i = i < 0 ? 0 : (i + (forward ? 1 : items.length - 1)) % items.length
                items[i].forceActiveFocus(Qt.TabFocusReason)
            }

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
                width: 340
                spacing: 10
                Keys.onUpPressed: parent.step(false)
                Keys.onDownPressed: parent.step(true)

                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                    text: root.playingTitle !== "" ? root.playingTitle : root.emulator.gameTitle
                    color: "white"
                    font.pixelSize: Theme.px(26)
                    font.weight: Font.DemiBold
                }
                Label {
                    Layout.alignment: Qt.AlignHCenter
                    text: root.emulator.systemName
                    color: "#bdbdbd"
                }
                Item { Layout.preferredHeight: 8 }
                PillButton { id: resumeButton; Layout.fillWidth: true; selectionFill: true; text: qsTr("Resume"); shortcut: "Esc"; onClicked: { root.emulator.setPaused(false); view.forceActiveFocus() } }
                // PS3 and PS Vita: the game saves itself, the emulator can't.
                PillButton { Layout.fillWidth: true; selectionFill: true; visible: root.emulator.saveStates; text: qsTr("Quick save"); shortcut: "Ctrl+S"; onClicked: root.emulator.saveState(1) }
                PillButton { Layout.fillWidth: true; selectionFill: true; visible: root.emulator.saveStates; text: qsTr("Load quick save"); shortcut: "Ctrl+L"; onClicked: root.emulator.loadState(1) }
                PillButton { Layout.fillWidth: true; selectionFill: true; visible: root.emulator.saveStates; text: qsTr("Saves…"); shortcut: "Ctrl+Shift+S"; onClicked: saveStatesDialog.open() }
                PillButton {
                    id: discButton
                    Layout.fillWidth: true
                    selectionFill: true
                    visible: root.emulator.discLabels.length > 1
                    text: qsTr("Change disc")
                    shortcut: "Ctrl+D"
                    onClicked: discMenuPause.popup(discButton, 0, discButton.height)
                }
                PillButton { Layout.fillWidth: true; selectionFill: true; text: qsTr("Restart game"); shortcut: "Ctrl+R"; onClicked: { root.emulator.reset(); root.emulator.setPaused(false); view.forceActiveFocus() } }
                PillButton { Layout.fillWidth: true; selectionFill: true; text: root.visibility === Window.FullScreen ? qsTr("Exit full screen") : qsTr("Full screen"); shortcut: "F11"; onClicked: root.toggleFullScreen() }
                PillButton { Layout.fillWidth: true; selectionFill: true; text: qsTr("Close game"); shortcut: "Ctrl+W"; onClicked: root.emulator.stop() }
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
    DiscMenu { id: discMenuPause }

    // The next disc of a multi-disc game (Ctrl+D).
    function nextDisc() {
        const n = root.emulator.discLabels.length
        if (!root.emulator.running || n < 2)
            return
        const next = (root.emulator.discIndex + 1) % n
        root.emulator.setDisc(next) // the emulator announces the new disc
    }

    // Shortcuts that work everywhere (the rest are in the game view's keys).
    Shortcut {
        sequences: ["Ctrl+Q"]
        onActivated: Qt.quit()
    }
    Shortcut {
        sequences: ["Ctrl+,", "Ctrl+Shift+,"]
        enabled: root.settings.onboardingDone && !root.showSettings
        onActivated: root.openSettingsPage()
    }

    QtObject {
        id: movedGame
        property bool resume
    }
    QtObject {
        id: preparing
        property string path
        property string gameId
        property bool resume
    }
    Connections {
        target: root.library
        function onMovedGameFound(path, gameId) {
            if (path !== "")
                root.play(path, movedGame.resume, gameId)
            else
                root.showToast(qsTr("This game is no longer where it was: the library has been updated"))
        }
        function onGamePrepared(path) {
            if (path !== preparing.path)
                return
            preparing.path = ""
            root.play(path, preparing.resume, preparing.gameId)
        }
        function onSavesInUse(path) {
            if (path !== preparing.path)
                return
            preparing.path = ""
            root.showToast(qsTr("Another Emuji is open and is using the same saves. Close it, then start the game again."))
        }
        function onSavesNotReady(path, why) {
            if (path !== preparing.path)
                return
            preparing.path = ""
            root.showToast(why)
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

    BiosDialog {
        id: biosDialog
        property bool waiting: false // the BIOS dialog's game starts after an import
        onAddBios: { waiting = true; root.addBios() }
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
        navigator: root.navigator
        emulator: root.emulator
        onAboutToShow: profile = root.emulator.running ? root.emulator.keyboardProfile : profile
        onOpened: root.menuOpened()
        onClosed: root.menuClosed()
    }

    // Drop a game anywhere to play it.
    DropArea {
        anchors.fill: parent
        enabled: root.settings.onboardingDone && !root.showSettings
        // Files dropped on the library are added to it, as "Add games" does.
        onDropped: (drop) => {
            if (drop.hasUrls && !root.emulator.running)
                root.importer.importFiles(drop.urls, root.settings.gamesDir)
        }
    }

    // --- Add games ------------------------------------------------------------
    function addGames() {
        if (!root.importer.busy)
            addGamesDialog.open()
    }
    FileDialog {
        id: addGamesDialog
        title: qsTr("Add games (an archive is deleted once all its games are added)")
        fileMode: FileDialog.OpenFiles
        currentFolder: root.importer.downloadsFolder()
        nameFilters: root.importer.nameFilters()
        onAccepted: root.importer.importFiles(selectedFiles, root.settings.gamesDir)
    }
    // BIOS and system software: the same import (it recognises them), with
    // its own button so nobody has to know that.
    function addBios() {
        if (!root.importer.busy)
            addBiosDialog.open()
    }
    FileDialog {
        id: addBiosDialog
        title: qsTr("Add BIOS")
        fileMode: FileDialog.OpenFiles
        currentFolder: root.importer.downloadsFolder()
        nameFilters: root.importer.biosNameFilters()
        onAccepted: root.importer.importFiles(selectedFiles, root.settings.gamesDir)
        onRejected: biosDialog.waiting = false
    }
    Shortcut {
        sequences: [StandardKey.Open]
        enabled: root.settings.onboardingDone && !root.emulator.running && !root.showSettings
        onActivated: root.addGames()
    }
    Connections {
        target: root.importer
        function onFinished(results) {
            root.library.rescan(root.settings.gamesDir)
            root.checkBios()
            // The BIOS a game was waiting for: the game starts.
            if (biosDialog.waiting) {
                biosDialog.waiting = false
                if (root.coreDownloader.biosNeededFor(biosDialog.path) === "") {
                    root.play(biosDialog.path, biosDialog.resume, biosDialog.gameId)
                    return
                }
            }
            importResults.results = results
            importResults.open()
        }
    }
    Connections {
        target: root.mover
        function onFinished(moved, error) {
            root.checkBios()
            if (error !== "") {
                moveResult.text = error
                moveResult.open()
            } else if (moved) {
                root.showToast(qsTr("Done: Emuji's folder is now %1").arg(root.settings.rootDir))
            }
        }
    }
    ChoiceDialog {
        id: moveResult
        title: qsTr("Move the Emuji folder")
        choices: [{ text: qsTr("OK"), value: "" }]
    }
    // While it works: unpacking a big archive takes a while.
    Rectangle {
        anchors.fill: parent
        z: 15
        color: "#c0000000"
        visible: root.mover.busy || root.importer.busy || root.keeper.busy || root.waitingForSaves && !conflictDialog.visible
        MouseArea { anchors.fill: parent; hoverEnabled: true; onWheel: (wheel) => wheel.accepted = true }
        ColumnLayout {
            anchors.centerIn: parent
            width: Math.min(parent.width - 64, 420)
            spacing: 14
            BusyIndicator { Layout.alignment: Qt.AlignHCenter; running: parent.visible }
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: root.mover.busy ? qsTr("Moving the Emuji folder…") : root.importer.busy ? qsTr("Adding your games…") : root.waitingForSaves ? qsTr("Looking for your latest saves…") : qsTr("One moment, working on your saves…")
                color: "white"
                font.pixelSize: Theme.px(18)
                font.weight: Font.DemiBold
            }
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideMiddle
                text: root.mover.busy ? root.mover.target : root.importer.status
                color: "#d0d0d0"
            }
            ProgressBar {
                Layout.fillWidth: true
                visible: root.mover.busy && root.mover.progress >= 0
                value: root.mover.progress
            }
            PillButton {
                Layout.alignment: Qt.AlignHCenter
                Layout.topMargin: 6
                visible: root.mover.busy
                text: qsTr("Cancel")
                onVisibleChanged: if (visible) forceActiveFocus()
                onClicked: root.mover.stop()
            }
        }
    }
    Dialog {
        id: importResults
        property var results: []
        readonly property var added: results.filter(r => r.status === "added" || r.status === "bios")
        readonly property var others: results.filter(r => r.status !== "added" && r.status !== "bios")
        anchors.centerIn: parent
        width: Math.min(root.width - 80, 560)
        modal: true
        title: added.length > 0 ? qsTr("Added: %1").arg(added.length) : qsTr("Nothing added")
        standardButtons: Dialog.Ok
        background: Rectangle { color: Theme.surface; radius: Theme.radius; border.color: Theme.border }
        contentItem: ColumnLayout {
            spacing: 6
            Label {
                Layout.fillWidth: true
                visible: importResults.results.length === 0
                wrapMode: Text.WordWrap
                text: qsTr("Nothing to add in what you picked.")
            }
            Label {
                readonly property var deleted: importResults.results.filter(r => r.archiveDeleted).map(r => r.archiveDeleted)
                readonly property var kept: importResults.results.filter(r => r.archiveKept).map(r => r.archiveKept)
                Layout.fillWidth: true
                Layout.bottomMargin: 6
                visible: text !== ""
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                color: Theme.textDim
                text: [deleted.length > 0 ? qsTr("Deleted, everything in it is in Emuji now: %1").arg(deleted.join(", ")) : "",
                       kept.length > 0 ? qsTr("Left where it was, not everything in it was added: %1").arg(kept.join(", ")) : ""].filter(t => t !== "").join("\n")
            }
            ListView {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(contentHeight, root.height * 0.5)
                clip: true
                model: importResults.added.concat(importResults.others)
                delegate: RowLayout {
                    required property var modelData
                    width: ListView.view.width
                    spacing: 10
                    Label {
                        readonly property bool ok: modelData.status === "added" || modelData.status === "bios"
                        text: ok ? "✓" : (modelData.status === "exists" || modelData.status === "biosExists") ? "=" : "✕"
                        color: ok ? Theme.accent : Theme.textDim
                        font.weight: Font.Bold
                        Layout.preferredWidth: 16
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Label { Layout.fillWidth: true; text: modelData.name; elide: Text.ElideRight; font.weight: Font.DemiBold }
                        Label {
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            color: Theme.textDim
                            text: modelData.status === "added" ? qsTr("%1 · in Games/%2").arg(modelData.system).arg(modelData.detail)
                                : modelData.status === "bios" ? qsTr("%1 BIOS · in %2").arg(modelData.system).arg(modelData.detail)
                                : modelData.status === "biosExists" ? qsTr("This BIOS is already there")
                                : modelData.status === "exists" ? qsTr("Already in your library")
                                : modelData.status === "unknown" ? qsTr("Not a game Emuji knows: left where it was")
                                : qsTr("Could not be added: %1").arg(modelData.detail)
                        }
                    }
                }
            }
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
                font.pixelSize: Theme.px(18)
                text: root.coreDownloader.firmware
                      ? qsTr("Downloading the %1 system software from PlayStation's servers…").arg(root.coreDownloader.systemName)
                      : qsTr("Downloading the %1 emulator…").arg(root.coreDownloader.systemName)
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
                text: root.coreDownloader.firmware
                      ? qsTr("Sony's official files, a few hundred MB, only the first time: the game starts as soon as they are ready.")
                      : qsTr("Only the first time: the game starts as soon as it is ready.")
            }
            Button {
                Layout.alignment: Qt.AlignHCenter
                text: qsTr("Cancel")
                onClicked: root.coreDownloader.cancel()
            }
        }
    }

    // At the start of every game: how to get out of it.
    Rectangle {
        id: gameHint
        z: 19
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: 28
        radius: Theme.radiusPill
        color: "#ee23262d"
        border.color: Theme.border
        opacity: 0
        visible: opacity > 0 && root.inGame
        width: Math.min(gameHintLabel.implicitWidth + 40, root.width - 48)
        height: gameHintLabel.implicitHeight + 22
        Behavior on opacity { enabled: !Theme.reduceMotion; NumberAnimation { duration: 400 } }
        Label {
            id: gameHintLabel
            anchors.centerIn: parent
            width: Math.min(implicitWidth, root.width - 80)
            wrapMode: Text.WordWrap
            horizontalAlignment: Text.AlignHCenter
            color: "white"
            // A controller in hand: the game is played like on a console, so
            // only the controller's way to the menu. Otherwise the keyboard's.
            text: root.controllerAtStart
                  ? qsTr("Press Start + Select to open the Emuji menu.")
                  : Theme.keys(qsTr("Press F11 to exit full screen. Press Esc to open the Emuji menu."))
        }
        Timer {
            id: gameHintTimer
            interval: 6000
            onTriggered: gameHint.opacity = 0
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
        Behavior on opacity { enabled: !Theme.reduceMotion; NumberAnimation { duration: 200 } }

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
