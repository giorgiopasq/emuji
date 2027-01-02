// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - the library: sidebar with the systems, search, cover grid.
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Emuji

Rectangle {
    id: page

    required property LibraryModel library
    required property Settings settings
    // Both PS1 and PS2 BIOS are in place: no Add BIOS button (Settings
    // still has it, to change one).
    property bool biosComplete: false
    // Console mode (full screen, for the couch): Quit shows in the sidebar.
    property bool consoleMode: false
    property string newVersion: "" // of Emuji, when there is one
    signal previousSaves(string path, string gameId, string title)
    signal openDownloads()

    // A sidebar entry chosen, by click, Return or the controller's confirm.
    function activateRow(index) {
        const entry = systemList.model[index]
        if (!entry || entry.id === "-")
            return
        if (entry.id === "@settings") {
            page.openSettings()
            return
        }
        if (entry.id === "@report") {
            page.reportProblem()
            return
        }
        if (entry.id === "@quit") {
            Qt.quit()
            return
        }
        systemList.currentIndex = index
        page.selectedSystem = entry.id
        page.selectedName = entry.name
        page.selectedExperimental = entry.experimental === true
        grid.currentIndex = -1
    }

    signal play(string path, bool resume, string gameId)
    signal openSettings()
    signal reportProblem()
    signal addGames()
    signal addBios()
    signal coverError()
    signal notice(string text)

    color: Theme.background

    // Sidebar selection: "" = every game, "@recent" = recently played,
    // "@support" = the Support us page, else a system id.
    property string selectedSystem: ""
    property string selectedName: qsTr("Library")
    property bool selectedExperimental: false

    // Smallest width/height ratio among the systems on screen.
    readonly property real tallestRatio: {
        if (selectedSystem !== "" && selectedSystem !== "@recent")
            return Theme.coverRatio(selectedSystem)
        let r = 1.0
        for (const s of library.systems)
            if (s.count > 0)
                r = Math.min(r, Theme.coverRatio(s.id))
        return r
    }

    // Back from the settings: the keys and the controller go to the games again.
    function takeFocus() {
        if (page.selectedSystem === "@support")
            systemList.forceActiveFocus()
        else
            grid.forceActiveFocus()
    }
    function rescan() {
        library.rescan(settings.gamesDir)
    }
    Component.onCompleted: rescan()
    // Back to Emuji after moving or adding games in the file manager: the
    // library catches up (unchanged, it stays as it is).
    property double lastFocusScan: 0
    Connections {
        target: Qt.application
        function onStateChanged() {
            if (Qt.application.state !== Qt.ApplicationActive || !page.visible)
                return
            const now = Date.now()
            if (now - page.lastFocusScan < 5000)
                return
            page.lastFocusScan = now
            page.rescan()
        }
    }
    Connections {
        target: page.settings
        function onChanged() { page.rescan() }
    }

    LibraryFilter {
        id: filtered
        sourceModel: page.library
        systemId: page.selectedSystem
        searchText: search.text
    }

    FileDialog {
        id: coverDialog
        property string gamePath
        title: qsTr("Choose a cover")
        nameFilters: [qsTr("Images (*.png *.jpg *.jpeg *.webp *.bmp)")]
        onAccepted: {
            if (!page.library.setCustomCover(gamePath, selectedFile))
                page.coverError()
        }
    }

    Menu {
        id: gameMenu
        width: 280
        property string path
        property string gameId
        property bool customCover
        property string gameTitle
        MenuItem { text: qsTr("Play"); onTriggered: page.play(gameMenu.path, true, gameMenu.gameId) }
        MenuItem { text: qsTr("Play from the start"); onTriggered: page.play(gameMenu.path, false, gameMenu.gameId) }
        MenuSeparator {}
        MenuItem {
            text: qsTr("Choose cover…")
            onTriggered: {
                coverDialog.gamePath = gameMenu.path
                coverDialog.open()
            }
        }
        MenuItem {
            visible: gameMenu.customCover
            height: visible ? implicitHeight : 0
            text: qsTr("Use the automatic cover")
            onTriggered: page.library.resetCover(gameMenu.path)
        }
        MenuItem {
            visible: !gameMenu.customCover
            height: visible ? implicitHeight : 0
            text: qsTr("Look for the cover again")
            onTriggered: page.library.retryCover(gameMenu.path)
        }
        MenuItem {
            text: qsTr("Show in folder")
            onTriggered: page.settings.openFolder(gameMenu.path.substring(0, gameMenu.path.lastIndexOf("/")))
        }
        MenuItem {
            text: qsTr("Rename…")
            onTriggered: renameDialog.ask(gameMenu.path, gameMenu.gameTitle)
        }
        MenuItem {
            text: qsTr("Sort as…")
            onTriggered: renameDialog.askSort(gameMenu.path)
        }
        MenuItem {
            text: qsTr("Previous saves…")
            onTriggered: page.previousSaves(gameMenu.path, gameMenu.gameId, gameMenu.gameTitle)
        }
        MenuSeparator {}
        MenuItem {
            text: qsTr("Remove game…")
            onTriggered: removeDialog.ask(gameMenu.path, gameMenu.gameTitle)
        }
    }

    // Renaming: the name shown in the library, kept with the saves. Empty
    // gives the automatic name back. The saves keep their own names.
    Dialog {
        id: renameDialog
        property string path

        // The same dialog sets "Sort as": a name used only for the order.
        property bool sorting: false

        function ask(path, current) {
            renameDialog.path = path
            renameDialog.sorting = false
            nameField.text = current
            open()
        }
        function askSort(path) {
            renameDialog.path = path
            renameDialog.sorting = true
            nameField.text = page.library.sortNameFor(path)
            open()
        }
        function save() {
            if (renameDialog.sorting)
                page.library.setSortName(renameDialog.path, nameField.text)
            else
                page.library.renameGame(renameDialog.path, nameField.text)
            close()
        }

        title: sorting ? qsTr("Sort as") : qsTr("Rename game")
        modal: true
        anchors.centerIn: parent
        width: Math.min(parent ? parent.width - 48 : 520, 520)
        padding: 20
        onOpened: { nameField.forceActiveFocus(); nameField.selectAll() }

        ColumnLayout {
            anchors.fill: parent
            spacing: 14
            TextField {
                id: nameField
                Layout.fillWidth: true
                placeholderText: renameDialog.sorting ? qsTr("e.g. Final Fantasy 1") : ""
                maximumLength: 200
                onAccepted: renameDialog.save()
                Keys.onEscapePressed: renameDialog.close()
            }
            Label {
                Layout.fillWidth: true
                text: renameDialog.sorting
                      ? qsTr("The library is put in order by this name instead of the title, which stays as it is: "
                             + "\"Final Fantasy 1\" puts Final Fantasy Origins before Final Fantasy II. "
                             + "Leave it empty to order by the title.")
                      : qsTr("Leave it empty to go back to the automatic name.")
                color: Theme.textDim
                wrapMode: Text.WordWrap
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                Item { Layout.fillWidth: true }
                PillButton {
                    text: qsTr("Cancel")
                    onClicked: renameDialog.close()
                }
                PillButton {
                    text: qsTr("Save")
                    highlighted: true
                    onClicked: renameDialog.save()
                }
            }
        }
    }

    // Removing a game: its files go to the trash, its saves stay.
    Dialog {
        id: removeDialog
        property string path
        property string gameTitle

        property var extras: [] // files in its folder that may not be the game's

        function remove(permanently) {
            removeDialog.close()
            const error = page.library.removeGame(removeDialog.path, page.settings.gamesDir, permanently,
                                                  extrasBox.checked)
            page.rescan()
            if (error !== "")
                page.notice(error)
            else
                page.notice(permanently ? qsTr("“%1” deleted").arg(removeDialog.gameTitle)
                                        : qsTr("“%1” moved to the trash").arg(removeDialog.gameTitle))
        }

        function ask(path, gameTitle) {
            removeDialog.path = path
            removeDialog.gameTitle = gameTitle
            removeDialog.extras = page.library.removalExtras(path, page.settings.gamesDir)
            extrasBox.checked = false
            open()
        }

        title: qsTr("Remove “%1”?").arg(gameTitle)
        modal: true
        anchors.centerIn: parent
        width: Math.min(parent ? parent.width - 48 : 600, 600)
        padding: 20
        onOpened: cancelButton.forceActiveFocus()

        ColumnLayout {
            anchors.fill: parent
            spacing: 14

            Label {
                Layout.fillWidth: true
                text: qsTr("Move the game's files to the trash, where you can still get them back, "
                           + "or delete them for good to free the space now. "
                           + "Your saves stay: add the game again and you carry on where you were.")
                wrapMode: Text.WordWrap
            }
            // What else is in its folder stays, unless the user says so.
            Label {
                Layout.fillWidth: true
                visible: removeDialog.extras.length > 0
                text: qsTr("In its folder there are also files that may not be part of the game. They stay where they are:")
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                visible: removeDialog.extras.length > 0
                text: removeDialog.extras.slice(0, 6).join("\n")
                      + (removeDialog.extras.length > 6 ? "\n" + qsTr("and %n more", "", removeDialog.extras.length - 6) : "")
                textFormat: Text.PlainText
                color: Theme.textDim
                elide: Text.ElideMiddle
            }
            CheckBox {
                id: extrasBox
                visible: removeDialog.extras.length > 0
                text: qsTr("Remove these too")
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                Item { Layout.fillWidth: true }
                PillButton {
                    id: cancelButton
                    text: qsTr("Cancel")
                    onClicked: removeDialog.close()
                    KeyNavigation.right: trashButton
                }
                PillButton {
                    id: trashButton
                    text: qsTr("Move to trash")
                    KeyNavigation.left: cancelButton
                    KeyNavigation.right: deleteButton
                    onClicked: removeDialog.remove(false)
                }
                PillButton {
                    id: deleteButton
                    text: qsTr("Delete for good")
                    highlighted: true
                    KeyNavigation.left: trashButton
                    onClicked: removeDialog.remove(true)
                }
            }
        }
    }

    // --- sidebar -------------------------------------------------------------
    Rectangle {
        id: sidebar
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        width: 240
        color: Theme.sidebar

        // The app's icon at the top, as launchers do.
        Image {
            id: sidebarLogo
            anchors.top: parent.top
            anchors.topMargin: 22
            anchors.horizontalCenter: parent.horizontalCenter
            source: "qrc:/emuji/data/icons/io.github.emuji.Emuji.svg"
            sourceSize: Qt.size(64, 64)
            width: 64
            height: 64
        }
        // Public beta: said where everyone sees it.
        Rectangle {
            id: betaBadge
            anchors.top: sidebarLogo.bottom
            anchors.topMargin: 6
            anchors.horizontalCenter: parent.horizontalCenter
            width: betaText.implicitWidth + 14
            height: betaText.implicitHeight + 4
            radius: height / 2
            color: Theme.accent
            Label {
                id: betaText
                anchors.centerIn: parent
                text: qsTr("BETA")
                color: Theme.accentText
                font.pixelSize: Theme.px(10)
                font.weight: Font.Bold
                font.letterSpacing: 1
            }
        }

        // A newer Emuji: one line, no window in the way.
        Label {
            id: newVersionLink
            objectName: "newVersion"
            anchors.top: betaBadge.bottom
            anchors.topMargin: visible ? 8 : 0
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.margins: 10
            visible: page.newVersion !== ""
            height: visible ? implicitHeight : 0
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            text: qsTr("Emuji %1 is available").arg(page.newVersion)
            color: Theme.accent2
            font.underline: newVersionMouse.containsMouse
            MouseArea {
                id: newVersionMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: page.openDownloads()
            }
        }

        ListView {
            id: systemList
            anchors.top: newVersionLink.bottom
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.margins: 10
            anchors.topMargin: 18
            spacing: 2
            clip: true
            currentIndex: 0
            // Keyboard and controller: up and down along the entries (over the
            // separator), Return opens one, right goes to the games.
            activeFocusOnTab: true
            function move(step) {
                let i = currentIndex
                do { i += step } while (i >= 0 && i < count && model[i].id === "-")
                if (i >= 0 && i < count)
                    currentIndex = i
            }
            Keys.onUpPressed: move(-1)
            Keys.onDownPressed: move(1)
            Keys.onReturnPressed: page.activateRow(currentIndex)
            Keys.onEnterPressed: page.activateRow(currentIndex)
            Keys.onRightPressed: {
                if (page.selectedSystem === "@support") {
                    supportPage.focusFirst()
                    return
                }
                grid.forceActiveFocus(Qt.TabFocusReason)
                if (grid.currentIndex < 0 && grid.count > 0)
                    grid.currentIndex = 0
            }
            model: [
                { id: "", name: qsTr("Library"), count: page.library.count, icon: "library" },
                { id: "@recent", name: qsTr("Recently played"), count: -1, icon: "recent" },
                // Actions, not lists: they open the settings or quit.
                { id: "@settings", name: qsTr("Settings"), count: -1, icon: "settings" },
                { id: "@report", name: qsTr("Report a problem"), count: -1, icon: "report" },
                { id: "@support", name: qsTr("Support us"), count: -1, icon: "support" },
                { id: "@quit", name: qsTr("Quit"), count: -1, icon: "quit" },
                { id: "-", name: "", count: -1, icon: "" }
            ].filter(e => e.id !== "@quit" || page.consoleMode).concat(page.library.systems.map(s => ({ id: s.id, name: s.name, count: s.count, icon: s.id, experimental: s.experimental })))

            delegate: Item {
                id: row
                required property var modelData
                required property int index
                readonly property bool separator: modelData.id === "-"
                readonly property bool selected: ListView.isCurrentItem
                width: systemList.width
                height: separator ? 18 : 40

                Rectangle {
                    visible: row.separator
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    height: 1
                    color: Theme.border
                }

                Rectangle {
                    visible: !row.separator
                    anchors.fill: parent
                    radius: Theme.radiusSmall
                    color: row.selected ? Theme.selection : (rowMouse.containsMouse ? Theme.surface : "transparent")
                    border.width: row.selected && systemList.activeFocus ? 2 : 0
                    border.color: Theme.accent
                }
                Rectangle { // accent bar on the selected entry
                    visible: row.selected && !row.separator
                    anchors.left: parent.left
                    anchors.verticalCenter: parent.verticalCenter
                    width: 3
                    height: 18
                    radius: 2
                    color: Theme.accent2
                }

                RowLayout {
                    visible: !row.separator
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 10
                    spacing: 12
                    Image {
                        source: row.modelData.icon !== "" ? Theme.icon(row.modelData.icon) : ""
                        sourceSize: Qt.size(22, 22)
                        opacity: row.modelData.count === 0 ? 0.4 : (row.selected ? 1 : 0.85)
                    }
                    Label {
                        Layout.fillWidth: true
                        text: row.modelData.name
                        elide: Text.ElideRight
                        color: row.modelData.count === 0 ? Theme.textDim : Theme.text
                        font.weight: row.selected ? Font.DemiBold : Font.Normal
                    }
                    Label { // PS3, PS Vita: emulation still experimental
                        visible: row.modelData.experimental === true
                        text: qsTr("exp.")
                        color: Theme.textDim
                        font.pixelSize: Theme.px(10)
                        font.italic: true
                    }
                    Rectangle { // count pill
                        visible: row.modelData.count > 0
                        radius: Theme.radiusPill
                        color: row.selected ? Theme.accent : Theme.surface
                        implicitWidth: countLabel.implicitWidth + 14
                        implicitHeight: 20
                        Label {
                            id: countLabel
                            anchors.centerIn: parent
                            text: row.modelData.count
                            font.pixelSize: Theme.px(11)
                            color: row.selected ? Theme.accentText : Theme.textDim
                        }
                    }
                }

                MouseArea {
                    id: rowMouse
                    anchors.fill: parent
                    enabled: !row.separator
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: page.activateRow(row.index)
                }
            }
        }
    }

    // --- header --------------------------------------------------------------
    Item {
        id: header
        visible: page.selectedSystem !== "@support"
        anchors.top: parent.top
        anchors.left: sidebar.right
        anchors.right: parent.right
        height: 72

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 28
            anchors.rightMargin: 20
            spacing: 14

            Label {
                text: page.selectedName
                color: Theme.text
                font.pixelSize: Theme.px(24)
                font.weight: Font.Bold
            }
            Label {
                text: filtered.count
                color: Theme.textDim
                font.pixelSize: Theme.px(15)
                Layout.alignment: Qt.AlignBaseline
            }
            Label { // PS3, PS Vita
                visible: page.selectedExperimental
                text: qsTr("Experimental: many games don't work yet, and a powerful computer is needed")
                color: Theme.textDim
                font.pixelSize: Theme.px(12)
                Layout.alignment: Qt.AlignBaseline
                elide: Text.ElideRight
                Layout.maximumWidth: 380
            }
            BusyIndicator {
                visible: page.library.scanning
                running: visible
                Layout.preferredHeight: 26
                Layout.preferredWidth: 26
            }
            Item { Layout.fillWidth: true }

            SearchField {
                id: search
                Layout.preferredWidth: 260
            }

            // Cover size
            RowLayout {
                spacing: 4
                Rectangle { width: 8; height: 11; radius: 2; color: "transparent"; border.color: Theme.textDim; border.width: 1.4 }
                Slider {
                    id: sizeSlider
                    Layout.preferredWidth: 110
                    from: 120; to: 340
                    value: page.settings.coverSize
                    onMoved: page.settings.coverSize = value
                }
                Rectangle { width: 12; height: 16; radius: 3; color: "transparent"; border.color: Theme.textDim; border.width: 1.4 }
            }

            PillButton {
                visible: !page.biosComplete
                text: qsTr("+ Add BIOS")
                onClicked: page.addBios()
                ToolTip.visible: hovered
                ToolTip.text: qsTr("The console BIOS or system software files you have: Emuji recognises them and puts them where the emulators look")
            }
            PillButton {
                highlighted: true
                text: qsTr("+ Add games")
                onClicked: page.addGames()
                ToolTip.visible: hovered
                ToolTip.text: Theme.keys(qsTr("Games you downloaded: they are put in the right place (Ctrl+O)"))
            }
            ToolButton {
                icon.source: Theme.icon("refresh")
                icon.width: 20
                icon.height: 20
                onClicked: page.rescan()
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Refresh")
            }
            ToolButton {
                icon.source: Theme.icon("folder")
                icon.width: 20
                icon.height: 20
                onClicked: page.settings.openFolder(page.settings.gamesDir)
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Open folder")
            }
            ToolButton {
                // Light / dark in one click; the settings page also has "follow the system".
                icon.source: Theme.icon(Theme.dark ? "sun" : "moon")
                icon.width: 20
                icon.height: 20
                onClicked: page.settings.theme = Theme.dark ? "light" : "dark"
                ToolTip.visible: hovered
                ToolTip.text: Theme.dark ? qsTr("Light mode") : qsTr("Dark mode")
            }
        }
    }

    // --- grid ----------------------------------------------------------------
    GridView {
        id: grid
        visible: page.selectedSystem !== "@support"
        anchors.top: header.bottom
        anchors.bottom: parent.bottom
        anchors.left: sidebar.right
        anchors.right: parent.right
        anchors.leftMargin: 20
        anchors.rightMargin: 8
        clip: true
        model: filtered
        currentIndex: -1
        focus: true
        keyNavigationEnabled: true

        // Fill the row evenly: as many columns of about the chosen size as fit.
        readonly property int columns: Math.max(1, Math.floor(width / (page.settings.coverSize + 28)))
        cellWidth: Math.floor(width / columns)
        // Tall enough for the most upright box shown (all boxes of a system match).
        cellHeight: Math.round((cellWidth - 28) / page.tallestRatio) + 90 // + two-line titles
        bottomMargin: 24
        ScrollBar.vertical: ScrollBar {}

        Keys.onReturnPressed: if (currentItem) page.play(currentItem.path, true, currentItem.gameId)
        // Left from the first column: to the sidebar.
        Keys.onLeftPressed: (event) => {
            if (currentIndex < 0 || currentIndex % columns === 0)
                systemList.forceActiveFocus(Qt.TabFocusReason)
            else
                moveCurrentIndexLeft()
        }
        // First key from the keyboard or a controller: the first game.
        onActiveFocusChanged: if (activeFocus && currentIndex < 0 && count > 0) currentIndex = 0
        Keys.onEnterPressed: if (currentItem) page.play(currentItem.path, true, currentItem.gameId)

        delegate: Item {
            id: cell
            required property int index
            required property string displayTitle
            required property string path
            required property string systemId
            required property string systemName
            required property string resumeImage
            required property string cover
            required property bool customCover
            required property string gameId
            required property int discCount
            required property int discNumber

            width: grid.cellWidth
            height: grid.cellHeight

            GameCard {
                anchors.fill: parent
                anchors.margins: 14
                anchors.topMargin: 10
                title: cell.displayTitle
                systemName: cell.systemName
                systemId: cell.systemId
                discCount: cell.discCount
                discNumber: cell.discNumber
                cover: cell.cover
                resumeImage: cell.resumeImage
                current: cell.GridView.isCurrentItem
                onClicked: { grid.currentIndex = cell.index; grid.forceActiveFocus() }
                onDoubleClicked: page.play(cell.path, true, cell.gameId)
                onContextMenuRequested: {
                    grid.currentIndex = cell.index
                    gameMenu.path = cell.path
                    gameMenu.gameId = cell.gameId
                    gameMenu.customCover = cell.customCover
                    gameMenu.gameTitle = cell.displayTitle
                    gameMenu.popup()
                }
            }
        }
    }

    // --- Support us: a page of its own in place of the games -----------------
    SupportPage {
        id: supportPage
        visible: page.selectedSystem === "@support"
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.left: sidebar.right
        anchors.right: parent.right
        onLeave: systemList.forceActiveFocus(Qt.TabFocusReason)
    }

    // --- empty states --------------------------------------------------------
    ColumnLayout {
        anchors.centerIn: grid
        width: Math.min(grid.width - 48, 520)
        visible: filtered.count === 0 && !page.library.scanning && page.selectedSystem !== "@support"
        spacing: 14
        Image {
            Layout.alignment: Qt.AlignHCenter
            source: Theme.icon(page.selectedSystem === "" ? "library"
                               : page.selectedSystem === "@recent" ? "recent" : page.selectedSystem)
            sourceSize: Qt.size(64, 64)
            opacity: 0.35
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            color: Theme.textDim
            text: search.text !== "" ? qsTr("No games match \"%1\".").arg(search.text)
                : page.selectedSystem === "@recent" ? qsTr("Games you play will appear here.")
                : page.library.count === 0
                  ? qsTr("No games yet. Add the games you downloaded: Emuji recognises them and puts them in the right place.")
                  : qsTr("No games for this system yet.")
        }
        PillButton {
            Layout.alignment: Qt.AlignHCenter
            visible: search.text === "" && page.library.count === 0
            highlighted: true
            text: qsTr("+ Add games")
            onClicked: page.addGames()
        }
    }
}
