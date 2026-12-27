// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - first-run setup (language, Emuji folder, PlayStation BIOS). Later
// changes go through the settings page.
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Emuji

Page {
    id: page

    required property Settings settings
    required property var importer // GameImporter: the BIOS page

    // BIOS page: per console "" (to do), "done" or "skipped".
    property var biosState: ({ psx: "", ps2: "" })
    property var biosDetail: ({ psx: "", ps2: "" })
    property string biosPending: "" // the console whose file dialog is open
    readonly property bool biosDecided: biosState.psx !== "" && biosState.ps2 !== ""

    function setBios(system, state, detail) {
        const s = Object.assign({}, biosState); s[system] = state; biosState = s
        const d = Object.assign({}, biosDetail); d[system] = detail || ""; biosDetail = d
    }

    property int step: 0
    property string location: ""
    readonly property string emujiRoot: settings.resolveRoot(location)
    readonly property bool foldersValid: emujiRoot !== ""

    Component.onCompleted: location = settings.defaultLocation

    FolderDialog {
        id: locationDialog
        title: qsTr("Where should the Emuji folder go?")
        currentFolder: "file://" + (page.location !== "" ? page.location : page.settings.defaultLocation)
        onAccepted: page.location = page.settings.urlToPath(selectedFolder)
    }

    FileDialog {
        id: biosFileDialog
        title: page.biosPending === "psx" ? qsTr("BIOS PS1") : qsTr("BIOS PS2")
        fileMode: FileDialog.OpenFile
        currentFolder: page.importer.downloadsFolder()
        nameFilters: page.importer.biosNameFilters()
        onAccepted: {
            const system = page.biosPending
            const r = page.importer.addBios(selectedFile, system, page.settings.gamesDir)
            if (r.status === "bios" || r.status === "biosExists")
                page.setBios(system, "done", qsTr("Added: %1").arg(r.name))
            else if (r.status === "wrong")
                page.setBios(system, page.biosState[system] === "skipped" ? "skipped" : "",
                             qsTr("%1 is not a %2 BIOS").arg(r.name).arg(system === "psx" ? "PS1" : "PS2"))
            else
                page.setBios(system, page.biosState[system], qsTr("Could not add %1").arg(r.name))
        }
    }

    Dialog {
        id: skipDialog
        property string system: "psx"
        title: qsTr("BIOS %1 not added").arg(system === "psx" ? "PS1" : "PS2")
        modal: true
        anchors.centerIn: parent
        width: Math.min(page.width - 48, 460)
        padding: 20
        ColumnLayout {
            anchors.fill: parent
            spacing: 14
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("You won't be able to start %1 games until this step is done. You can add the BIOS whenever you like with Add BIOS.")
                      .arg(skipDialog.system === "psx" ? "PS1" : "PS2")
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                PillButton {
                    highlighted: true
                    text: qsTr("Got it")
                    onClicked: skipDialog.close()
                }
            }
        }
    }

    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(page.width - 64, 620)
        spacing: 18

        Label {
            text: qsTr("Welcome to Emuji")
            font.pixelSize: Theme.px(30)
            font.weight: Font.DemiBold
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            opacity: 0.7
            text: page.step === 0 ? qsTr("Step 1 of 3 · Language")
                : page.step === 1 ? qsTr("Step 2 of 3 · Where Emuji keeps your data")
                : qsTr("Step 3 of 3 · Console BIOS")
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
            }

            // --- Step 3: PlayStation and PlayStation 2 BIOS -------------
            ColumnLayout {
                spacing: 12

                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: qsTr("PlayStation and PlayStation 2 games need the console's BIOS. It is Sony's software: Emuji can't include it or download it. Add the one from your console.")
                }

                Repeater {
                    model: [
                        { system: "psx", label: "BIOS PS1", examples: "SCPH5502.bin, SCPH7502.bin, SCPH1001.bin" },
                        { system: "ps2", label: "BIOS PS2", examples: "SCPH-70004.bin, SCPH-77004.bin, SCPH-39004.bin" }
                    ]
                    delegate: RowLayout {
                        id: biosRow
                        required property var modelData
                        readonly property string rowState: page.biosState[modelData.system]
                        readonly property string detail: page.biosDetail[modelData.system]
                        Layout.fillWidth: true
                        spacing: 12
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Label { text: biosRow.modelData.label; font.weight: Font.DemiBold }
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                opacity: biosRow.detail !== "" || biosRow.rowState !== "" ? 1 : 0.7
                                color: biosRow.rowState === "done" ? Theme.accent : palette.windowText
                                text: biosRow.detail !== "" ? biosRow.detail
                                      : biosRow.rowState === "skipped" ? qsTr("Skipped: %1 games won't start").arg(biosRow.modelData.system === "psx" ? "PS1" : "PS2")
                                      : qsTr("Example: %1").arg(biosRow.modelData.examples)
                            }
                        }
                        PillButton {
                            highlighted: biosRow.rowState !== "done"
                            text: biosRow.rowState === "done" ? qsTr("Change") : qsTr("Load")
                            onClicked: { page.biosPending = biosRow.modelData.system; biosFileDialog.open() }
                        }
                        PillButton {
                            visible: biosRow.rowState !== "done"
                            text: qsTr("Skip")
                            onClicked: {
                                page.setBios(biosRow.modelData.system, "skipped", "")
                                skipDialog.system = biosRow.modelData.system
                                skipDialog.open()
                            }
                        }
                    }
                }

                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    opacity: 0.7
                    text: qsTr("PS3 and PS Vita need nothing: Emuji downloads their system software from Sony the first time.")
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
            Item { Layout.fillWidth: true }
            PillButton {
                visible: page.step > 0
                text: qsTr("Back")
                onClicked: {
                    // Back from the BIOS page: another folder may be chosen,
                    // so the BIOS rows are checked again against it.
                    if (page.step === 2) {
                        page.biosState = { psx: "", ps2: "" }
                        page.biosDetail = { psx: "", ps2: "" }
                    }
                    page.step--
                }
            }
            PillButton {
                highlighted: true
                text: page.step < 2 ? qsTr("Next") : qsTr("Start playing")
                // The BIOS page goes on once each console is loaded or skipped.
                enabled: page.step === 0 || (page.step === 1 && page.foldersValid) || (page.step === 2 && page.biosDecided)
                onClicked: {
                    errorLabel.text = ""
                    if (page.step === 0) {
                        page.step = 1
                        return
                    }
                    if (page.step === 1) {
                        if (!page.settings.setupFolders(page.location)) {
                            errorLabel.text = qsTr("Could not use this folder, or save Emuji's settings. Check the path, the permissions and the free space.")
                            return
                        }
                        // An Emuji folder that already has its BIOS.
                        for (const system of ["psx", "ps2"])
                            if (page.importer.biosPresent(system) && page.biosState[system] !== "done")
                                page.setBios(system, "done", qsTr("Already in your Emuji folder"))
                        page.step = 2
                        return
                    }
                    if (!page.settings.completeOnboarding(page.location))
                        errorLabel.text = qsTr("Could not use this folder, or save Emuji's settings. Check the path, the permissions and the free space.")
                }
            }
        }
    }
}
