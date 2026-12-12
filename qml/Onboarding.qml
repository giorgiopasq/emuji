// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - first-run setup, also reused as the settings page.
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Emuji

Page {
    id: page

    required property Settings settings
    // true when opened again from the menu: prefill, allow cancelling
    property bool editing: false

    signal done()
    signal cancelled()

    property int step: 0
    property bool sameFolder: true
    property string libraryDir: ""
    property string saveDir: ""

    readonly property string effectiveSaveDir: sameFolder
        ? (libraryDir !== "" ? libraryDir + "/" + settings.embeddedSaveFolder : "")
        : saveDir
    readonly property bool foldersValid: libraryDir !== "" && (sameFolder || saveDir !== "")

    Component.onCompleted: {
        if (editing) {
            libraryDir = settings.libraryDir
            sameFolder = settings.sameFolder
            saveDir = settings.sameFolder ? "" : settings.saveDir
        } else {
            libraryDir = settings.defaultLibraryDir
        }
    }

    FolderDialog {
        id: libraryDialog
        title: qsTr("Choose the games folder")
        currentFolder: "file://" + (page.libraryDir !== "" ? page.libraryDir : page.settings.defaultLibraryDir)
        onAccepted: page.libraryDir = page.settings.urlToPath(selectedFolder)
    }
    FolderDialog {
        id: saveDialog
        title: qsTr("Choose the saves folder")
        currentFolder: "file://" + (page.saveDir !== "" ? page.saveDir : page.libraryDir)
        onAccepted: page.saveDir = page.settings.urlToPath(selectedFolder)
    }

    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(page.width - 64, 620)
        spacing: 18

        Label {
            text: page.editing ? qsTr("Settings") : qsTr("Welcome to Emuji")
            font.pixelSize: 30
            font.weight: Font.DemiBold
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            opacity: 0.7
            text: page.step === 0
                ? qsTr("Step 1 of 2 · Language")
                : qsTr("Step 2 of 2 · Where your games and saves live")
        }

        StackLayout {
            id: steps
            Layout.fillWidth: true
            currentIndex: page.step
            // Size to the visible step, not to the tallest one.
            Layout.preferredHeight: children[currentIndex] ? children[currentIndex].implicitHeight : 0

            // --- Step 1: language --------------------------------------
            ColumnLayout {
                spacing: 6
                ButtonGroup { id: languageGroup }
                Repeater {
                    model: page.settings.languages
                    delegate: RadioButton {
                        required property var modelData
                        text: modelData.name
                        checked: page.settings.language === modelData.code
                        ButtonGroup.group: languageGroup
                        onClicked: page.settings.setLanguage(modelData.code)
                    }
                }
            }

            // --- Step 2: folders ---------------------------------------
            ColumnLayout {
                spacing: 10

                RadioButton {
                    text: qsTr("One folder for everything")
                    checked: page.sameFolder
                    onClicked: page.sameFolder = true
                }
                Label {
                    Layout.fillWidth: true
                    Layout.leftMargin: 32
                    wrapMode: Text.WordWrap
                    opacity: 0.7
                    text: qsTr("Simplest: sync a single folder (kDrive, Nextcloud…) and you have games and saves everywhere.")
                }
                RadioButton {
                    text: qsTr("Games and saves in separate folders")
                    checked: !page.sameFolder
                    onClicked: page.sameFolder = false
                }
                Label {
                    Layout.fillWidth: true
                    Layout.leftMargin: 32
                    wrapMode: Text.WordWrap
                    opacity: 0.7
                    text: qsTr("Useful when the games sit on a large disk or a NAS and only the saves should be synced.")
                }

                Item { Layout.preferredHeight: 4 }

                Label { text: page.sameFolder ? qsTr("Emuji folder") : qsTr("Games folder") }
                RowLayout {
                    Layout.fillWidth: true
                    TextField {
                        Layout.fillWidth: true
                        text: page.libraryDir
                        onEditingFinished: page.libraryDir = text
                    }
                    Button {
                        text: qsTr("Browse…")
                        onClicked: libraryDialog.open()
                    }
                }

                Label { visible: !page.sameFolder; text: qsTr("Saves folder") }
                RowLayout {
                    Layout.fillWidth: true
                    visible: !page.sameFolder
                    TextField {
                        Layout.fillWidth: true
                        text: page.saveDir
                        placeholderText: qsTr("Choose a folder")
                        onEditingFinished: page.saveDir = text
                    }
                    Button {
                        text: qsTr("Browse…")
                        onClicked: saveDialog.open()
                    }
                }

                // What will end up where
                Frame {
                    Layout.fillWidth: true
                    visible: page.foldersValid
                    GridLayout {
                        anchors.fill: parent
                        columns: 2
                        columnSpacing: 12
                        Label { text: qsTr("Games"); opacity: 0.7 }
                        Label { Layout.fillWidth: true; elide: Text.ElideMiddle; text: page.libraryDir + qsTr(" (any subfolder)") }
                        Label { text: qsTr("BIOS"); opacity: 0.7 }
                        Label { Layout.fillWidth: true; elide: Text.ElideMiddle; text: page.libraryDir + "/BIOS" }
                        Label { text: qsTr("Saves"); opacity: 0.7 }
                        Label { Layout.fillWidth: true; elide: Text.ElideMiddle; text: page.effectiveSaveDir }
                    }
                }
                CheckBox {
                    text: qsTr("Download cover art automatically")
                    checked: page.settings.autoCovers
                    onToggled: page.settings.autoCovers = checked
                }
                Label {
                    Layout.fillWidth: true
                    Layout.leftMargin: 32
                    wrapMode: Text.WordWrap
                    opacity: 0.7
                    text: qsTr("Games are recognised from their file and the box art comes from the libretro-thumbnails archive.")
                }
                Label {
                    Layout.fillWidth: true
                    visible: page.editing
                    wrapMode: Text.WordWrap
                    opacity: 0.7
                    text: qsTr("Changing the saves folder does not move existing saves: copy them yourself if needed.")
                }
            }
        }

        Label {
            id: errorLabel
            Layout.fillWidth: true
            visible: text !== ""
            color: "#e53935"
            wrapMode: Text.WordWrap
        }

        RowLayout {
            Layout.fillWidth: true
            Button {
                visible: page.editing
                text: qsTr("Cancel")
                onClicked: page.cancelled()
            }
            Item { Layout.fillWidth: true }
            Button {
                visible: page.step > 0
                text: qsTr("Back")
                onClicked: page.step--
            }
            Button {
                highlighted: true
                text: page.step === 0 ? qsTr("Next") : (page.editing ? qsTr("Save") : qsTr("Start playing"))
                enabled: page.step === 0 || page.foldersValid
                onClicked: {
                    if (page.step === 0) {
                        page.step = 1
                        return
                    }
                    errorLabel.text = ""
                    if (page.settings.completeOnboarding(page.libraryDir, page.sameFolder, page.saveDir))
                        page.done()
                    else
                        errorLabel.text = qsTr("Could not create the folder. Check the path and the permissions.")
                }
            }
        }
    }
}
