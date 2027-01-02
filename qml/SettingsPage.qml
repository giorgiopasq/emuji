// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - settings: every preference in one page, by section. (The
// onboarding is only for the first run.)
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Emuji

Rectangle {
    id: page

    required property Settings settings
    signal closed()
    // "Report a problem" here opens the same window as the sidebar's.
    signal reportProblem()
    property string newVersion: "" // of Emuji, when there is one
    signal openDownloads()
    signal openControls(bool controller)
    signal addBios()
    signal moveFolder(string path)
    property bool biosComplete: false
    property var bugReport: null
    property var keeper: null // SaveKeeper

    property int section: 0
    color: Theme.background

    Keys.onEscapePressed: page.closed()
    Component.onCompleted: forceActiveFocus()

    FolderChooser {
        id: folderDialog
        title: qsTr("Where is the Emuji folder?")
        folder: page.settings.rootDir
        onPicked: (path) => {
            folderError.text = ""
            if (page.settings.resolveRoot(path) === "" || !page.settings.completeOnboarding(path))
                folderError.text = qsTr("Could not use this folder, or save Emuji's settings. Check the path, the permissions and the free space.")
        }
    }

    FolderChooser {
        id: moveDialog
        title: qsTr("Where do you want to move the Emuji folder?")
        action: qsTr("Move here")
        folder: page.settings.rootDir.replace(/[\/\\][^\/\\]*$/, "")
        onPicked: (path) => page.moveFolder(path)
    }

    FileDialog {
        id: exportDialog
        title: qsTr("Export your saves")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "zip"
        nameFilters: ["Zip (*.zip)"]
        onAccepted: page.keeper.exportTo(selectedFile)
    }
    FileDialog {
        id: importDialog
        title: qsTr("Import saves")
        nameFilters: ["Zip (*.zip)"]
        onAccepted: page.keeper.inspect(selectedFile)
    }
    ChoiceDialog {
        id: importChoice
        title: qsTr("Import saves")
        note: qsTr("What gives way isn't lost: it is among the game's previous saves, or still in the file.")
        choices: [{ text: qsTr("For each game, the saves played last"), value: "newest" },
                  { text: qsTr("Those of the file"), value: "theirs" },
                  { text: qsTr("Those that are here"), value: "mine" }]
        onChosen: (value) => page.keeper.importInspected(value)
    }
    ChoiceDialog {
        id: importResult
        title: qsTr("Import saves")
        choices: [{ text: qsTr("OK"), value: "" }]
        function show(what) { text = what; open() }
    }

    // --- sections ------------------------------------------------------------
    Rectangle {
        id: sidebar
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        width: 240
        color: Theme.sidebar

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 10
            anchors.topMargin: 14
            spacing: 2

            // Back to the library
            ItemDelegate {
                Layout.fillWidth: true
                Layout.bottomMargin: 8
                text: "‹  " + qsTr("Back")
                onClicked: page.closed()
                background: Rectangle {
                    radius: Theme.radiusSmall
                    color: parent.hovered ? Theme.surface : "transparent"
                }
            }

            Repeater {
                model: [
                    { name: qsTr("General"), icon: "general" },
                    { name: qsTr("Library and folders"), icon: "library" },
                    { name: qsTr("Saves"), icon: "saves" },
                    { name: qsTr("Sync"), icon: "sync" },
                    { name: qsTr("Controls"), icon: "keyboard" },
                    { name: qsTr("Accessibility"), icon: "accessibility" },
                    { name: qsTr("About Emuji"), icon: "info" }
                ]
                delegate: Item {
                    id: entry
                    required property var modelData
                    required property int index
                    readonly property bool selected: page.section === index
                    Layout.fillWidth: true
                    implicitHeight: 40

                    Rectangle {
                        anchors.fill: parent
                        radius: Theme.radiusSmall
                        color: entry.selected ? Theme.selection : (entryMouse.containsMouse ? Theme.surface : "transparent")
                    }
                    Rectangle {
                        visible: entry.selected
                        anchors.left: parent.left
                        anchors.verticalCenter: parent.verticalCenter
                        width: 3
                        height: 18
                        radius: 2
                        color: Theme.accent2
                    }
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 12
                        anchors.rightMargin: 10
                        spacing: 12
                        Image {
                            source: Theme.icon(entry.modelData.icon)
                            sourceSize: Qt.size(22, 22)
                            opacity: entry.selected ? 1 : 0.85
                        }
                        Label {
                            Layout.fillWidth: true
                            text: entry.modelData.name
                            elide: Text.ElideRight
                            font.weight: entry.selected ? Font.DemiBold : Font.Normal
                        }
                    }
                    MouseArea {
                        id: entryMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: page.section = entry.index
                    }
                }
            }
            Item { Layout.fillHeight: true }
        }
    }

    // --- content -------------------------------------------------------------
    ScrollView {
        id: scroll
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.left: sidebar.right
        anchors.right: parent.right
        contentWidth: availableWidth
        clip: true

        ColumnLayout {
            width: Math.min(scroll.availableWidth - 64, 760)
            x: 32
            spacing: 10

            Label {
                Layout.topMargin: 24
                Layout.bottomMargin: 8
                text: qsTr("Settings")
                font.pixelSize: Theme.px(26)
                font.weight: Font.DemiBold
            }

            StackLayout {
                Layout.fillWidth: true
                currentIndex: page.section
                Layout.preferredHeight: children[currentIndex] ? children[currentIndex].implicitHeight : 0

                // --- General ---------------------------------------------
                ColumnLayout {
                    spacing: 10
                    SettingRow {
                        title: qsTr("Language")
                        ComboBox {
                            width: 220
                            background: Rectangle {
                                implicitHeight: 36
                                radius: Theme.radiusSmall
                                color: parent.hovered ? Theme.surfaceHover : Theme.background
                                border.color: parent.visualFocus ? Theme.accent : Theme.border
                            }
                            model: page.settings.languages
                            textRole: "name"
                            currentIndex: {
                                const list = page.settings.languages
                                for (let i = 0; i < list.length; ++i)
                                    if (list[i].code === page.settings.language)
                                        return i
                                return -1
                            }
                            onActivated: (i) => page.settings.setLanguage(page.settings.languages[i].code)
                        }
                    }
                    SettingRow {
                        title: qsTr("Appearance")
                        description: qsTr("“Follow the system” uses the colours of your desktop (read when Emuji starts).")
                        ComboBox {
                            width: 220
                            background: Rectangle {
                                implicitHeight: 36
                                radius: Theme.radiusSmall
                                color: parent.hovered ? Theme.surfaceHover : Theme.background
                                border.color: parent.visualFocus ? Theme.accent : Theme.border
                            }
                            readonly property var codes: ["dark", "light", "system"]
                            model: [qsTr("Dark"), qsTr("Light"), qsTr("Follow the system")]
                            currentIndex: codes.indexOf(page.settings.theme)
                            onActivated: (i) => page.settings.theme = codes[i]
                        }
                    }
                    SettingRow {
                        title: qsTr("When you open a game you left")
                        description: qsTr("Emuji keeps where you left each game. It is never offered if the game files changed since.")
                        ComboBox {
                            width: 220
                            background: Rectangle {
                                implicitHeight: 36
                                radius: Theme.radiusSmall
                                color: parent.hovered ? Theme.surfaceHover : Theme.background
                                border.color: parent.visualFocus ? Theme.accent : Theme.border
                            }
                            readonly property var codes: ["ask", "always", "never"]
                            model: [qsTr("Ask"), qsTr("Always resume"), qsTr("Always start over")]
                            currentIndex: codes.indexOf(page.settings.resumeBehavior)
                            onActivated: (i) => page.settings.resumeBehavior = codes[i]
                        }
                    }
                }

                // --- Library and folders ---------------------------------
                ColumnLayout {
                    spacing: 10
                    SettingRow {
                        title: qsTr("Emuji folder")
                        description: page.settings.rootDir + "\n"
                                     + qsTr("Games, BIOS files and saves. “Move…” takes everything to another folder or disk. “Change…” moves nothing: it is for an Emuji folder that is somewhere else already.")
                        Row {
                            spacing: 8
                            PillButton { text: qsTr("Open"); onClicked: page.settings.openFolder(page.settings.rootDir) }
                            PillButton { text: qsTr("Change…"); onClicked: folderDialog.open() }
                            PillButton { text: qsTr("Move…"); highlighted: true; onClicked: moveDialog.open() }
                        }
                    }
                    SettingRow {
                        title: qsTr("Console BIOS")
                        description: page.biosComplete
                                     ? qsTr("The PlayStation 2 BIOS is in place. You can add others: a European one besides an American one, or the PlayStation's, that a few games need.")
                                     : qsTr("PlayStation 2 games need the console's BIOS: add the one from your console. PlayStation games play without, and a few need it.")
                        PillButton { text: qsTr("Add BIOS"); onClicked: page.addBios() }
                    }
                    Label {
                        id: folderError
                        Layout.fillWidth: true
                        visible: text !== ""
                        color: "#e53935"
                        wrapMode: Text.WordWrap
                    }
                    SettingRow {
                        title: qsTr("Download cover art automatically")
                        description: qsTr("Games are recognised from their file and the box art comes from the libretro-thumbnails archive.")
                        Switch {
                            checked: page.settings.autoCovers
                            onToggled: page.settings.autoCovers = checked
                        }
                    }
                    SettingRow {
                        title: qsTr("Cover size")
                        Slider {
                            width: 220
                            from: 120
                            to: 340
                            value: page.settings.coverSize
                            onMoved: page.settings.coverSize = Math.round(value)
                        }
                    }
                }

                // --- Saves: by hand, a file ----------------------------------
                ColumnLayout {
                    spacing: 10
                    SettingRow {
                        title: qsTr("Export your saves")
                        description: qsTr("Saves, quick saves, trophies and the covers you chose, of every game, in one file: a zip that opens without Emuji too. Games and BIOS files aren't in it.")
                        PillButton {
                            text: qsTr("Export…")
                            onClicked: { exportDialog.selectedFile = page.keeper.suggestedExport(); exportDialog.open() }
                        }
                    }
                    SettingRow {
                        title: qsTr("Import saves")
                        description: qsTr("From a file exported by Emuji, on this computer or another. Each game finds its own, whatever its file is called. What is replaced stays among the game's previous saves.")
                        PillButton { text: qsTr("Import…"); onClicked: importDialog.open() }
                    }
                }

                // --- Sync: by itself, on every computer ----------------------
                ColumnLayout {
                    id: syncSection
                    spacing: 10
                    readonly property bool synced: page.keeper !== null && page.keeper.syncOn
                    onVisibleChanged: if (visible && page.keeper !== null) page.keeper.lookForStore()
                    SettingRow {
                        title: qsTr("What is synced")
                        description: qsTr("For every game: saves, quick saves and where you left it, trophies, the title and the cover you chose, when you last played. Games, BIOS files and emulators aren't: they stay on each computer.")
                    }
                    SettingRow {
                        visible: syncSection.synced
                        title: page.keeper && page.keeper.syncing ? qsTr("Syncing…") : qsTr("Sync is on")
                        description: page.keeper === null ? "" : [page.keeper.syncAddress + (page.keeper.syncUser !== "" ? " (" + page.keeper.syncUser + ")" : ""), page.keeper.syncStatus,
                                      qsTr("If you delete all the saves of a game from this computer, they come back from the server."),
                                      page.keeper.passwordInFile ? qsTr("This system has no password store: the password is in a file that only your user can read, not encrypted.") : ""].filter(t => t !== "").join("\n")
                        Row {
                            spacing: 8
                            PillButton { text: qsTr("Sync now"); enabled: page.keeper !== null && !page.keeper.syncing; onClicked: page.keeper.syncNow() }
                            PillButton { text: qsTr("Disconnect"); onClicked: page.keeper.disconnectSync() }
                        }
                    }
                    SettingRow {
                        visible: !syncSection.synced
                        title: qsTr("Go on playing on another computer")
                        description: qsTr("Through your own space: Nextcloud, kDrive, a NAS, any service with WebDAV. Emuji takes the latest saves before a game and sends yours after it, by itself. The address is in your service's help pages; in Nextcloud, in the settings of Files.")
                        ColumnLayout {
                            width: 300
                            spacing: 8
                            enabled: !connecting.running
                            TextField { id: davAddress; Layout.fillWidth: true; implicitHeight: 36; leftPadding: 10; placeholderText: qsTr("WebDAV address (https://…)"); inputMethodHints: Qt.ImhUrlCharactersOnly }
                            TextField { id: davUser; Layout.fillWidth: true; implicitHeight: 36; leftPadding: 10; placeholderText: qsTr("User name") }
                            TextField { id: davPassword; Layout.fillWidth: true; implicitHeight: 36; leftPadding: 10; placeholderText: qsTr("Password"); echoMode: TextInput.Password; onAccepted: if (connectButton.enabled) connectButton.clicked() }
                            Label {
                                Layout.fillWidth: true
                                visible: page.keeper !== null && page.keeper.noStore
                                text: qsTr("This system has no password store: Emuji will keep the password in a file, readable only by your user but not encrypted. A password made for apps is best.")
                                color: Theme.textDim
                                font.pixelSize: Theme.px(12)
                                wrapMode: Text.WordWrap
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                BusyIndicator { id: connecting; running: false; visible: running; implicitHeight: 30; implicitWidth: 30 }
                                Item { Layout.fillWidth: true }
                                PillButton {
                                    id: connectButton
                                    text: qsTr("Connect")
                                    enabled: davAddress.text.trim() !== "" && !connecting.running
                                    onClicked: {
                                        davError.text = ""
                                        connecting.running = true
                                        page.keeper.connectTo(davAddress.text, davUser.text, davPassword.text)
                                    }
                                }
                            }
                        }
                    }
                    Label {
                        id: davError
                        Layout.fillWidth: true
                        visible: text !== ""
                        color: "#e53935"
                        wrapMode: Text.WordWrap
                    }
                    Connections {
                        target: page.keeper
                        function onConnected(ok, error) {
                            connecting.running = false
                            davPassword.text = ""
                            davError.text = error
                        }
                        function onInspected(ok, error, fresh, same, different) {
                            davError.text = ""
                            if (!ok) {
                                importResult.show(error)
                            } else if (different.length > 0) {
                                importChoice.text = qsTr("%n game(s) have other saves here than in the file:", "", different.length)
                                                    + "\n" + different.slice(0, 8).join("\n") + (different.length > 8 ? "\n…" : "")
                                importChoice.open()
                            } else if (fresh === 0) {
                                importResult.show(same > 0 ? qsTr("Everything in this file is here already.") : qsTr("There is nothing to import in this file."))
                            } else {
                                page.keeper.importInspected("newest")
                            }
                        }
                    }
                }

                // --- Controls ----------------------------------------------
                ColumnLayout {
                    spacing: 10
                    SettingRow {
                        title: qsTr("Keyboard")
                        description: qsTr("Keys for Nintendo and PlayStation systems, and for fast forward.")
                        PillButton { text: qsTr("Change keys…"); onClicked: page.openControls(false) }
                    }
                    SettingRow {
                        title: qsTr("Controllers")
                        description: qsTr("DualSense, DualShock, Xbox, 8BitDo and Switch Pro controllers work without setup, by button position. The PS / Xbox / Home button opens the pause menu.")
                        PillButton { text: qsTr("Change buttons…"); onClicked: page.openControls(true) }
                    }
                    SettingRow {
                        title: qsTr("Shortcuts")
                        description: qsTr("Emuji has no menus: these keys do the rest. In a game, Esc or the PS / Xbox / Home button also opens the pause menu with the same actions.")
                        ColumnLayout {
                            spacing: 4
                            Repeater {
                                model: [
                                    ["Esc", qsTr("Pause and resume (hold: leave full screen)")],
                                    [qsTr("Space (hold)"), qsTr("Fast forward")],
                                    ["Ctrl+S", qsTr("Quick save")],
                                    ["Ctrl+L", qsTr("Load quick save")],
                                    ["Ctrl+Shift+S", qsTr("Saves")],
                                    ["Ctrl+R", qsTr("Restart game")],
                                    ["Ctrl+D", qsTr("Next disc")],
                                    ["Ctrl+W", qsTr("Close game")],
                                    ["F11", qsTr("Full screen")],
                                    ["Ctrl+,", qsTr("Settings")],
                                    ["Ctrl+Q", qsTr("Quit Emuji")]
                                ]
                                delegate: RowLayout {
                                    required property var modelData
                                    spacing: 12
                                    Label {
                                        Layout.preferredWidth: 110
                                        text: Theme.keys(modelData[0])
                                        font.weight: Font.DemiBold
                                    }
                                    Label {
                                        text: modelData[1]
                                        color: Theme.textDim
                                    }
                                }
                            }
                        }
                    }
                }

                // --- Accessibility -----------------------------------------
                ColumnLayout {
                    spacing: 10
                    SettingRow {
                        title: qsTr("Text size")
                        description: qsTr("Every text in Emuji, menus and pause menu included.")
                        ComboBox {
                            width: 220
                            background: Rectangle {
                                implicitHeight: 36
                                radius: Theme.radiusSmall
                                color: parent.hovered ? Theme.surfaceHover : Theme.background
                                border.color: parent.visualFocus ? Theme.accent : Theme.border
                            }
                            readonly property var codes: [100, 115, 130]
                            model: [qsTr("Normal"), qsTr("Large"), qsTr("Larger")]
                            currentIndex: codes.indexOf(page.settings.textScale)
                            onActivated: (i) => page.settings.textScale = codes[i]
                        }
                    }
                    SettingRow {
                        title: qsTr("High contrast")
                        description: qsTr("Brighter text and clearer borders.")
                        Switch {
                            checked: page.settings.highContrast
                            onToggled: page.settings.highContrast = checked
                        }
                    }
                    SettingRow {
                        title: qsTr("Reduce motion")
                        description: qsTr("No animations in the interface.")
                        Switch {
                            checked: page.settings.reduceMotion
                            onToggled: page.settings.reduceMotion = checked
                        }
                    }
                    SettingRow {
                        title: qsTr("Use the desktop's font")
                        description: qsTr("Instead of Emuji's own font: the one you chose for your desktop, if you read it better.")
                        Switch {
                            checked: page.settings.systemFont
                            onToggled: page.settings.systemFont = checked
                        }
                    }
                }

                // --- About -------------------------------------------------
                ColumnLayout {
                    spacing: 10
                    SettingRow {
                        title: "Emuji " + page.settings.appVersion + " " + qsTr("beta")
                        description: qsTr("Desktop-first emulation frontend for Linux, Windows and macOS. Free software under the GNU GPL 3.0 or later.")
                        PillButton {
                            text: qsTr("Source code")
                            onClicked: Qt.openUrlExternally("https://github.com/giorgiopasq/emuji")
                        }
                    }
                    SettingRow {
                        visible: page.newVersion !== ""
                        title: qsTr("Emuji %1 is available").arg(page.newVersion)
                        description: qsTr("Your games and saves stay as they are.")
                        PillButton {
                            text: qsTr("Download")
                            onClicked: page.openDownloads()
                        }
                    }
                    SettingRow {
                        title: qsTr("Tell me when there is a new Emuji")
                        description: qsTr("Once a day Emuji reads the list of its versions on GitHub. It sends nothing about you or your games.")
                        Switch {
                            checked: page.settings.updateNotice
                            onToggled: page.settings.updateNotice = checked
                        }
                    }
                    SettingRow {
                        title: qsTr("Report a problem")
                        description: qsTr("Emuji is in beta: telling us about a game that won't start, a crash or a wrong picture on your computer helps make it better for everyone.")
                        PillButton {
                            text: qsTr("Report")
                            onClicked: page.reportProblem()
                        }
                    }
                    SettingRow {
                        title: qsTr("Support Emuji")
                        description: qsTr("Emuji is free, with no ads and no tracking. If you'd like to support its development, you can donate through Liberapay (recurring) or Ko-fi (one-time).")
                        Row {
                            spacing: 8
                            PillButton {
                                text: "Liberapay"
                                onClicked: Qt.openUrlExternally("https://liberapay.com/giorgiopasq")
                            }
                            PillButton {
                                text: "Ko-fi"
                                onClicked: Qt.openUrlExternally("https://ko-fi.com/giorgiopasq")
                            }
                        }
                    }
                    SettingRow {
                        title: qsTr("Emulators")
                        description: qsTr("Emuji runs libretro emulators, built from their published source code by the emuji-cores project, and downloads the ones it needs together with their support files.")
                    }
                }
            }
            Item { Layout.preferredHeight: 24 }
        }
    }
}
