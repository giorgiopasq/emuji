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
    // Opened from the sidebar's "Report a problem": the report only; closing
    // it goes back to where the user was.
    property bool reportOnly: false
    signal openControls()
    signal addBios()
    property bool biosComplete: false
    property var bugReport: null

    property int section: 0
    color: Theme.background

    Keys.onEscapePressed: page.closed()
    Component.onCompleted: {
        forceActiveFocus()
        if (reportOnly)
            Qt.callLater(() => reportDialog.open())
    }

    FolderDialog {
        id: folderDialog
        title: qsTr("Where is the Emuji folder?")
        currentFolder: "file://" + page.settings.rootDir
        onAccepted: {
            folderError.text = ""
            const path = page.settings.urlToPath(selectedFolder)
            if (page.settings.resolveRoot(path) === "" || !page.settings.completeOnboarding(path))
                folderError.text = qsTr("Could not use this folder. Check the path and the permissions.")
        }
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
                    { name: qsTr("Video"), icon: "display" },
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
                                     + qsTr("Games, BIOS files and saves. Choosing another folder does not move your data: move the Emuji folder yourself, then pick its new place here.")
                        Row {
                            spacing: 8
                            PillButton { text: qsTr("Open"); onClicked: page.settings.openFolder(page.settings.rootDir) }
                            PillButton { text: qsTr("Change…"); onClicked: folderDialog.open() }
                        }
                    }
                    SettingRow {
                        title: qsTr("Console BIOS")
                        description: page.biosComplete
                                     ? qsTr("The PS1 and PS2 BIOS are in place. You can add another one, for example a European BIOS besides an American one.")
                                     : qsTr("PS1 and PS2 games need the console's BIOS: add the one from your console.")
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

                // --- Video -------------------------------------------------
                ColumnLayout {
                    spacing: 10
                    SettingRow {
                        title: qsTr("Smooth pixels")
                        description: qsTr("Softens the edges when the picture is enlarged.")
                        Switch {
                            checked: page.settings.smoothPixels
                            onToggled: page.settings.smoothPixels = checked
                        }
                    }
                    SettingRow {
                        title: qsTr("Integer scaling")
                        description: qsTr("Enlarges the picture only by whole steps: every pixel the same size, black borders around.")
                        Switch {
                            checked: page.settings.integerScaling
                            onToggled: page.settings.integerScaling = checked
                        }
                    }
                }

                // --- Controls ----------------------------------------------
                ColumnLayout {
                    spacing: 10
                    SettingRow {
                        title: qsTr("Keyboard")
                        description: qsTr("Keys for Nintendo and PlayStation systems, and for fast forward.")
                        PillButton { text: qsTr("Change keys…"); onClicked: page.openControls() }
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
                                        text: modelData[0]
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
                    SettingRow {
                        title: qsTr("Controllers")
                        description: qsTr("DualSense, DualShock, Xbox, 8BitDo and Switch Pro controllers work without setup, by button position. The PS / Xbox / Home button opens the pause menu.")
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
                        description: qsTr("Desktop-first emulation frontend for Linux. Free software under the GNU GPL 3.0 or later.")
                        PillButton {
                            text: qsTr("Source code")
                            onClicked: Qt.openUrlExternally("https://github.com/giorgiopasq/emuji")
                        }
                    }
                    SettingRow {
                        title: qsTr("Report a problem")
                        description: qsTr("Emuji is in beta: telling us about a game that won't start, a crash or a wrong picture on your computer helps make it better for everyone.")
                        PillButton {
                            text: qsTr("Report")
                            onClicked: reportDialog.open()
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

    // "Report a problem": the user says what happened; Emuji adds what the
    // computer is and its logs (names taken out), in a zip in Downloads, and
    // opens the GitHub page already filled in.
    Dialog {
        id: reportDialog
        property string info
        property string zip
        property bool sent: false

        title: qsTr("Report a problem")
        modal: true
        anchors.centerIn: parent
        width: Math.min(parent ? parent.width - 48 : 640, 640)
        padding: 20
        onAboutToShow: {
            sent = false
            zip = ""
            comment.text = ""
            info = page.bugReport ? page.bugReport.systemInfo() : ""
        }
        onOpened: comment.forceActiveFocus()
        onClosed: if (page.reportOnly) page.closed()

        ColumnLayout {
            anchors.fill: parent
            spacing: 12

            // Before: what happened, and what will be sent.
            ColumnLayout {
                Layout.fillWidth: true
                visible: !reportDialog.sent
                spacing: 12
                Label {
                    Layout.fillWidth: true
                    text: qsTr("What happened? Which game, and what did you do just before?")
                    wrapMode: Text.WordWrap
                }
                ScrollView {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 120
                    TextArea {
                        id: comment
                        wrapMode: TextArea.Wrap
                        background: Rectangle {
                            radius: Theme.radiusSmall
                            color: Theme.surface
                            border.color: comment.activeFocus ? Theme.accent : Theme.border
                            border.width: 1
                        }
                        placeholderText: qsTr("For example: Ys VIII (Vita) starts, but the characters are invisible.")
                    }
                }
                CheckBox {
                    id: withLogs
                    checked: true
                    text: qsTr("Attach Emuji's logs")
                }
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Sent with it (your user name is taken out of folder names):")
                    color: Theme.textDim
                    wrapMode: Text.WordWrap
                }
                ScrollView {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 110
                    TextArea {
                        readOnly: true
                        text: reportDialog.info
                        background: Rectangle {
                            radius: Theme.radiusSmall
                            color: Theme.surface
                            opacity: 0.6
                        }
                        font.family: "monospace"
                        font.pixelSize: 11
                        wrapMode: TextArea.Wrap
                    }
                }
                Label {
                    Layout.fillWidth: true
                    text: qsTr("The report opens on GitHub, in your browser: you need a free GitHub account to send it.")
                    color: Theme.textDim
                    wrapMode: Text.WordWrap
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10
                    Item { Layout.fillWidth: true }
                    PillButton {
                        text: qsTr("Cancel")
                        onClicked: reportDialog.close()
                    }
                    PillButton {
                        text: qsTr("Prepare the report")
                        highlighted: true
                        enabled: comment.text.trim() !== ""
                        onClicked: {
                            reportDialog.zip = page.bugReport.send(comment.text, withLogs.checked)
                            reportDialog.sent = true
                        }
                    }
                }
            }

            // After: what to do in the browser.
            ColumnLayout {
                Layout.fillWidth: true
                visible: reportDialog.sent
                spacing: 12
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: reportDialog.zip !== ""
                          ? qsTr("The report is open in your browser, already filled in. Drag the file %1 from the folder that just opened into the report's Logs box, then press Create.")
                                .arg(reportDialog.zip.substring(reportDialog.zip.lastIndexOf("/") + 1))
                          : qsTr("The report is open in your browser, already filled in: press Create to send it.")
                }
                RowLayout {
                    Layout.fillWidth: true
                    Item { Layout.fillWidth: true }
                    PillButton {
                        text: qsTr("Done")
                        highlighted: true
                        onClicked: reportDialog.close()
                    }
                }
            }
        }
    }
}
