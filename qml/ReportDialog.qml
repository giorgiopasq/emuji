// SPDX-License-Identifier: GPL-3.0-or-later
// "Report a problem": the user says what happened; Emuji adds what the
// computer is and, if they want, its logs (names taken out), and sends it all
// to its own server. Nothing leaves before Send; all of it can be read first.
// One window, opened from the sidebar or from Settings, over the page the
// user is on.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Dialog {
    id: dialog
    property string privacyUrl: "https://emuji.org/privacy/"
    property var bugReport: null
    readonly property bool sending: bugReport ? bugReport.sending : false
    readonly property string reportId: bugReport ? bugReport.reportId : ""
    readonly property string failure: bugReport ? bugReport.error : ""
    readonly property bool arrived: reportId !== ""
    readonly property int bytes: bugReport ? bugReport.messageBytes(comment.text) : 0
    readonly property int maxBytes: bugReport ? bugReport.maxMessageBytes : 0
    property bool showAll: false

    title: qsTr("Report a problem")
    modal: true
    anchors.centerIn: parent
    width: Math.min(parent ? parent.width - 48 : 640, 640)
    height: Math.min(parent ? parent.height - 48 : implicitHeight, implicitHeight)
    // Over whatever page the user is on, not the settings.
    parent: Overlay.overlay
    padding: 20
    // A click beside the window must not throw a text away, or stop a report.
    closePolicy: sending ? Popup.NoAutoClose : Popup.CloseOnEscape
    onAboutToShow: {
        // The text of a report that didn't get through is still here.
        if (arrived) {
            comment.text = ""
            email.text = ""
        }
        showAll = false
        if (bugReport)
            bugReport.prepare()
    }
    onOpened: comment.forceActiveFocus()
    onClosed: if (bugReport) bugReport.cancel()

    component Field: Rectangle {
        property bool active: false
        radius: Theme.radiusSmall
        color: Theme.surface
        border.color: active ? Theme.accent : Theme.border
        border.width: 1
    }

    contentItem: ColumnLayout {
        spacing: 12

        // Before: what happened, and what will be sent. In a small window, or
        // with large text, this part scrolls: the buttons below always show.
        Flickable {
            id: page
            objectName: "reportPage"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: form.implicitHeight
            Layout.minimumHeight: 0
            visible: !dialog.arrived
            clip: true
            contentHeight: form.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {
                policy: page.contentHeight > page.height + 1 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
            }
            // Keys and controllers move the focus: what has it is in sight.
            function show(item) {
                for (let up = item; up; up = up.parent) {
                    if (up !== form)
                        continue
                    const y = item.mapToItem(form, 0, 0).y
                    if (y < contentY)
                        contentY = Math.max(0, y - 8)
                    else if (y + item.height > contentY + height)
                        contentY = Math.min(contentHeight - height, Math.max(0, y + Math.min(item.height, height) - height + 8))
                    return
                }
            }
            Connections {
                target: page.Window.window
                function onActiveFocusItemChanged() {
                    if (page.visible && page.Window.window)
                        page.show(page.Window.window.activeFocusItem)
                }
            }
        ColumnLayout {
            id: form
            width: page.width - (page.contentHeight > page.height + 1 ? 14 : 0)
            enabled: !dialog.sending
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
                    objectName: "reportMessage"
                    wrapMode: TextArea.Wrap
                    textFormat: TextEdit.PlainText
                    background: Field { active: comment.activeFocus }
                    placeholderText: qsTr("For example: Ys VIII (Vita) starts, but the characters are invisible.")
                    Accessible.name: qsTr("What happened? Which game, and what did you do just before?")
                }
            }
            Label {
                Layout.fillWidth: true
                visible: dialog.bytes > dialog.maxBytes
                text: qsTr("The text is too long: shorten it a little.")
                color: Theme.danger
                wrapMode: Text.WordWrap
            }
            TextField {
                id: email
                objectName: "reportEmail"
                Layout.fillWidth: true
                implicitHeight: 38
                leftPadding: 10
                rightPadding: 10
                verticalAlignment: TextInput.AlignVCenter
                background: Field { active: email.activeFocus }
                inputMethodHints: Qt.ImhEmailCharactersOnly | Qt.ImhNoAutoUppercase
                maximumLength: 254
                placeholderText: qsTr("Email (optional): only if you want an answer")
                Accessible.name: placeholderText
            }
            CheckBox {
                id: withLogs
                objectName: "reportLogs"
                checked: true
                text: qsTr("Attach Emuji's logs")
            }
            PillButton {
                text: dialog.showAll ? qsTr("Hide what is sent") : qsTr("Show what is sent")
                objectName: "reportShow"
                onClicked: dialog.showAll = !dialog.showAll
            }
            // Line by line: the logs can be long.
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 200
                visible: dialog.showAll
                radius: Theme.radiusSmall
                color: Theme.surface
                ListView {
                    objectName: "reportPreview"
                    anchors.fill: parent
                    anchors.margins: 8
                    clip: true
                    model: dialog.showAll && dialog.bugReport
                           ? dialog.bugReport.preview(comment.text, email.text, withLogs.checked) : []
                    ScrollBar.vertical: ScrollBar {}
                    delegate: Text {
                        required property string modelData
                        width: ListView.view.width - 12
                        text: modelData
                        textFormat: Text.PlainText
                        color: Theme.text
                        font.family: Theme.fixedFont
                        font.pixelSize: 11
                        wrapMode: Text.WrapAnywhere
                    }
                }
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("It goes to Emuji's developers (report.emuji.org) when you press Send, not before. Your user name is taken out of folder names; the names of your games stay in the logs.")
                color: Theme.textDim
                wrapMode: Text.WordWrap
            }
            Label {
                objectName: "reportPrivacy"
                text: qsTr("Privacy: who receives it, and how to have it deleted")
                color: Theme.accent2
                font.underline: privacyMouse.containsMouse
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                MouseArea {
                    id: privacyMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: Qt.openUrlExternally(dialog.privacyUrl)
                }
            }
        }
        }
        Label {
            objectName: "reportFailure"
            Layout.fillWidth: true
            visible: !dialog.arrived && dialog.failure !== ""
            text: dialog.failure
            textFormat: Text.PlainText
            color: Theme.danger
            wrapMode: Text.WordWrap
        }
        RowLayout {
            Layout.fillWidth: true
            visible: !dialog.arrived
            spacing: 10
            BusyIndicator {
                running: dialog.sending
                visible: running
                Layout.preferredHeight: 28
                Layout.preferredWidth: 28
            }
            Label {
                visible: dialog.sending
                text: qsTr("Sending…")
                color: Theme.textDim
            }
            Item { Layout.fillWidth: true }
            PillButton {
                objectName: "reportCancel"
                text: qsTr("Cancel")
                onClicked: dialog.sending ? dialog.bugReport.cancel() : dialog.close()
            }
            PillButton {
                objectName: "reportSend"
                text: dialog.failure !== "" ? qsTr("Try again") : qsTr("Send")
                highlighted: true
                enabled: !dialog.sending && dialog.bytes > 0 && dialog.bytes <= dialog.maxBytes
                onClicked: dialog.bugReport.send(comment.text, email.text, withLogs.checked)
            }
        }

        // After: its code.
        ColumnLayout {
            Layout.fillWidth: true
            visible: dialog.arrived
            spacing: 12
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("Thank you, the report has arrived. This is its code, should you want to mention it:")
            }
            RowLayout {
                Layout.fillWidth: true
                TextField {
                    id: code
                    objectName: "reportCode"
                    Layout.fillWidth: true
                    implicitHeight: 38
                    leftPadding: 10
                    verticalAlignment: TextInput.AlignVCenter
                    readOnly: true
                    text: dialog.reportId
                    font.weight: Font.DemiBold
                    background: Field {}
                }
                PillButton {
                    text: qsTr("Copy")
                    onClicked: {
                        code.selectAll()
                        code.copy()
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
