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
    property string location: ""
    readonly property string emujiRoot: settings.resolveRoot(location)
    readonly property bool foldersValid: emujiRoot !== ""

    Component.onCompleted: location = editing ? settings.rootDir : settings.defaultLocation

    FolderDialog {
        id: locationDialog
        title: qsTr("Where should the Emuji folder go?")
        currentFolder: "file://" + (page.location !== "" ? page.location : page.settings.defaultLocation)
        onAccepted: page.location = page.settings.urlToPath(selectedFolder)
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
                : qsTr("Step 2 of 2 · Where Emuji keeps your data")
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

            // --- Step 2: the Emuji folder ------------------------------
            ColumnLayout {
                spacing: 10

                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: qsTr("Choose where to put the Emuji folder. It holds everything that is yours: games, BIOS files and saves.")
                }
                RowLayout {
                    Layout.fillWidth: true
                    TextField {
                        Layout.fillWidth: true
                        text: page.location
                        onEditingFinished: page.location = text
                    }
                    Button {
                        text: qsTr("Browse…")
                        onClicked: locationDialog.open()
                    }
                }

                // What will be created
                Frame {
                    Layout.fillWidth: true
                    visible: page.foldersValid
                    GridLayout {
                        anchors.fill: parent
                        columns: 2
                        columnSpacing: 12
                        rowSpacing: 4
                        Label { Layout.columnSpan: 2; text: page.emujiRoot; font.weight: Font.DemiBold; elide: Text.ElideMiddle; Layout.fillWidth: true }
                        Label { text: "  Bios"; font.family: "monospace" }
                        Label { Layout.fillWidth: true; wrapMode: Text.WordWrap; opacity: 0.7
                                text: qsTr("console firmware, one folder per emulator that needs it (%1)").arg("ps1, ps2, ps3") }
                        Label { text: "  Games"; font.family: "monospace" }
                        Label { Layout.fillWidth: true; wrapMode: Text.WordWrap; opacity: 0.7
                                text: qsTr("your games, subfolders are fine") }
                        Label { text: "  Saves"; font.family: "monospace" }
                        Label { Layout.fillWidth: true; wrapMode: Text.WordWrap; opacity: 0.7
                                text: qsTr("saves and quick saves") }
                    }
                }

                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: qsTr("Tip: back up the whole Emuji folder regularly, or put it in a synced folder (kDrive, Nextcloud…): your games and saves will follow you to every computer.")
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
                    text: qsTr("Choosing another folder does not move your data: move the Emuji folder yourself, then pick its new place here.")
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
            PillButton {
                visible: page.editing
                text: qsTr("Cancel")
                onClicked: page.cancelled()
            }
            Item { Layout.fillWidth: true }
            PillButton {
                visible: page.step > 0
                text: qsTr("Back")
                onClicked: page.step--
            }
            PillButton {
                highlighted: true
                text: page.step === 0 ? qsTr("Next") : (page.editing ? qsTr("Save") : qsTr("Start playing"))
                enabled: page.step === 0 || page.foldersValid
                onClicked: {
                    if (page.step === 0) {
                        page.step = 1
                        return
                    }
                    errorLabel.text = ""
                    if (page.settings.completeOnboarding(page.location))
                        page.done()
                    else
                        errorLabel.text = qsTr("Could not create the folder. Check the path and the permissions.")
                }
            }
        }
    }
}
