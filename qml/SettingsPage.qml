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
    signal openControls()

    property int section: 0
    color: Theme.background

    Keys.onEscapePressed: page.closed()
    Component.onCompleted: forceActiveFocus()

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
                        color: Theme.accent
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
                font.pixelSize: 26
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
                    SettingRow {
                        title: qsTr("PSP resolution")
                        description: qsTr("The PSP draws its 3D with the graphics card, so it can render more detail than the console's 480×272. Higher needs a stronger card. Applies at once, also during a game.")
                        ComboBox {
                            width: 220
                            background: Rectangle {
                                implicitHeight: 36
                                radius: Theme.radiusSmall
                                color: parent.hovered ? Theme.surfaceHover : Theme.background
                                border.color: parent.visualFocus ? Theme.accent : Theme.border
                            }
                            model: [qsTr("1× · 480×272 (original)"), "2× · 960×544", "3× · 1440×816",
                                    "4× · 1920×1088", "5× · 2400×1360"]
                            currentIndex: page.settings.pspScale - 1
                            onActivated: (i) => page.settings.pspScale = i + 1
                        }
                    }
                    SettingRow {
                        title: qsTr("PS2 resolution")
                        description: qsTr("How much detail the PS2's 3D is drawn with (the console draws 640×448). Higher needs a stronger graphics card. Applies the next time you start a game.")
                        ComboBox {
                            width: 220
                            background: Rectangle {
                                implicitHeight: 36
                                radius: Theme.radiusSmall
                                color: parent.hovered ? Theme.surfaceHover : Theme.background
                                border.color: parent.visualFocus ? Theme.accent : Theme.border
                            }
                            readonly property var scales: [1, 2, 4, 8]
                            model: [qsTr("1× · 640×448 (original)"), "2× · 1280×896", "4× · 2560×1792", "8× · 5120×3584"]
                            currentIndex: scales.indexOf(page.settings.ps2Scale)
                            onActivated: (i) => page.settings.ps2Scale = scales[i]
                        }
                    }
                    SettingRow {
                        title: qsTr("PSP text and 2D art")
                        description: qsTr("Menus, text and drawings are small images made for the PSP screen: the resolution above doesn't sharpen them, this does (xBRZ upscaling, uses the processor). Videos are recorded at 480×272 and stay that way.")
                        ComboBox {
                            width: 220
                            background: Rectangle {
                                implicitHeight: 36
                                radius: Theme.radiusSmall
                                color: parent.hovered ? Theme.surfaceHover : Theme.background
                                border.color: parent.visualFocus ? Theme.accent : Theme.border
                            }
                            model: [qsTr("Original"), qsTr("Sharper (2×)"), qsTr("Sharper (3×)"), qsTr("Sharpest (4×)")]
                            currentIndex: page.settings.pspTextureScale - 1
                            onActivated: (i) => page.settings.pspTextureScale = i + 1
                        }
                    }
                    SettingRow {
                        title: qsTr("Round blocky PSP text")
                        description: qsTr("Where a game draws text or 2D art with blocky pixels, Emuji rounds the staircases into diagonals. It only touches those blocky areas, never 3D or videos, and nothing can bleed in from other letters.")
                        Switch {
                            checked: page.settings.pspRoundBlocky
                            onToggled: page.settings.pspRoundBlocky = checked
                        }
                    }
                    SettingRow {
                        title: qsTr("Smooth all PSP textures")
                        description: qsTr("Some menus draw their text in blocks that the option above can't reach (it changes every frame). This smooths them; in games with pixel art it can make the graphics softer.")
                        Switch {
                            checked: page.settings.pspSmoothTextures
                            onToggled: page.settings.pspSmoothTextures = checked
                        }
                    }
                    SettingRow {
                        title: qsTr("PSP video sharpening")
                        description: qsTr("PSP videos are recorded at 480×272 and look blurry when enlarged. This filter makes their edges a little crisper without adding halos; it also touches the rest of the picture. Keep it light: strong settings make video blocky.")
                        ComboBox {
                            width: 220
                            background: Rectangle {
                                implicitHeight: 36
                                radius: Theme.radiusSmall
                                color: parent.hovered ? Theme.surfaceHover : Theme.background
                                border.color: parent.visualFocus ? Theme.accent : Theme.border
                            }
                            model: [qsTr("Off", "sharpening"), qsTr("Light", "sharpening"), qsTr("Medium", "sharpening"), qsTr("Strong", "sharpening")]
                            currentIndex: page.settings.pspSharpen
                            onActivated: (i) => page.settings.pspSharpen = i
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
                        title: qsTr("Controllers")
                        description: qsTr("DualSense, DualShock, Xbox, 8BitDo and Switch Pro controllers work without setup, by button position. The PS / Xbox / Home button opens the pause menu.")
                    }
                }

                // --- About -------------------------------------------------
                ColumnLayout {
                    spacing: 10
                    SettingRow {
                        title: "Emuji " + page.settings.appVersion
                        description: qsTr("Desktop-first emulation frontend for Linux. Free software under the GNU GPL 3.0 or later.")
                        PillButton {
                            text: qsTr("Source code")
                            onClicked: Qt.openUrlExternally("https://github.com/giorgiopasq/emuji")
                        }
                    }
                    SettingRow {
                        title: qsTr("Emulators")
                        description: qsTr("Emuji runs libretro emulators and downloads the ones it needs from the libretro project, together with their support files.")
                    }
                }
            }
            Item { Layout.preferredHeight: 24 }
        }
    }
}
