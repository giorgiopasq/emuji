// SPDX-License-Identifier: GPL-3.0-or-later
// "Report a problem": the user says what happened; Emuji adds what the
// computer is and its logs (names taken out), in a zip in Downloads, and
// opens the GitHub page already filled in.
// One window, opened from the sidebar or from Settings, over the page the
// user is on.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Dialog {
    id: dialog
    property var bugReport: null
    property string info
    property string zip
    property bool sent: false
    property bool browserOpened: true // the browser opened the report
    property string url        // to copy by hand when it didn't

    title: qsTr("Report a problem")
    modal: true
    anchors.centerIn: parent
    width: Math.min(parent ? parent.width - 48 : 640, 640)
    // Over whatever page the user is on, not the settings.
    parent: Overlay.overlay
    padding: 20
    onAboutToShow: {
        sent = false
        zip = ""
        browserOpened = true
        url = ""
        comment.text = ""
        info = dialog.bugReport ? dialog.bugReport.systemInfo() : ""
    }
    onOpened: comment.forceActiveFocus()

    ColumnLayout {
        anchors.fill: parent
        spacing: 12

        // Before: what happened, and what will be sent.
        ColumnLayout {
            Layout.fillWidth: true
            visible: !dialog.sent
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
                    text: dialog.info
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
                    onClicked: dialog.close()
                }
                PillButton {
                    text: qsTr("Prepare the report")
                    highlighted: true
                    enabled: comment.text.trim() !== ""
                    onClicked: {
                        const r = dialog.bugReport.send(comment.text, withLogs.checked)
                        dialog.zip = r.zip
                        dialog.browserOpened = r.opened
                        dialog.url = r.url
                        dialog.sent = true
                    }
                }
            }
        }

        // After: what to do in the browser.
        ColumnLayout {
            Layout.fillWidth: true
            visible: dialog.sent
            spacing: 12
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: dialog.browserOpened
                text: dialog.zip !== ""
                      ? qsTr("The report is open in your browser, already filled in. Drag the file %1 from the folder that just opened into the report's Logs box, then press Create.")
                            .arg(dialog.zip.substring(dialog.zip.lastIndexOf("/") + 1))
                      : qsTr("The report is open in your browser, already filled in: press Create to send it.")
            }
            // The browser didn't open: the address, to copy into one.
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: !dialog.browserOpened
                text: qsTr("The browser couldn't be opened. Copy this address into your browser to open the report, already filled in:")
            }
            RowLayout {
                Layout.fillWidth: true
                visible: !dialog.browserOpened
                TextField {
                    id: address
                    Layout.fillWidth: true
                    readOnly: true
                    text: dialog.url
                }
                PillButton {
                    text: qsTr("Copy")
                    onClicked: {
                        address.selectAll()
                        address.copy()
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                PillButton {
                    text: qsTr("Done")
                    highlighted: true
                    onClicked: dialog.close()
                }
            }
        }
    }
}
