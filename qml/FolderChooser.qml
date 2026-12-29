// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - choosing a folder: the desktop's window, or ours where that one can
// stop everything (see src/app/FolderPicker.h).
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Emuji

Item {
    id: chooser

    property alias title: picker.title
    property alias folder: picker.folder // where it opens
    signal picked(string path)

    function open() {
        if (!picker.ours) {
            picker.openNative()
            return
        }
        picker.start()
        dialog.open()
    }

    FolderPicker {
        id: picker
        onPicked: (path) => chooser.picked(path)
    }

    Dialog {
        id: dialog
        title: picker.title
        modal: true
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent ? parent.width - 48 : 640, 640)
        height: Math.min(parent ? parent.height - 48 : 560, 560)
        padding: 20
        onOpened: list.forceActiveFocus()

        ColumnLayout {
            anchors.fill: parent
            spacing: 12

            Flow {
                Layout.fillWidth: true
                spacing: 8
                Repeater {
                    model: picker.places
                    PillButton {
                        required property var modelData
                        implicitHeight: 32
                        text: modelData.name !== "" ? modelData.name : qsTr("Home")
                        onClicked: picker.go(modelData.path)
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                PillButton {
                    text: "↑"
                    Accessible.name: qsTr("Folder above")
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Folder above")
                    enabled: picker.path !== "/"
                    onClicked: picker.up()
                }
                TextField {
                    id: where
                    Layout.fillWidth: true
                    implicitHeight: 38
                    leftPadding: 10
                    text: picker.path
                    Accessible.name: qsTr("Folder")
                    onAccepted: picker.go(text)
                    Connections {
                        target: picker
                        function onChanged() { where.text = picker.path }
                    }
                }
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                radius: 10
                color: Theme.background
                border.width: 1
                border.color: Theme.border

                ListView {
                    id: list
                    anchors.fill: parent
                    anchors.margins: 6
                    clip: true
                    model: picker.folders
                    keyNavigationEnabled: true
                    activeFocusOnTab: true
                    ScrollBar.vertical: ScrollBar {}
                    Keys.onReturnPressed: if (currentItem) currentItem.clicked()
                    Keys.onEnterPressed: if (currentItem) currentItem.clicked()
                    Keys.onSpacePressed: if (currentItem) currentItem.clicked()
                    delegate: ItemDelegate {
                        id: row
                        required property string modelData
                        required property int index
                        width: ListView.view.width
                        height: 36
                        highlighted: ListView.isCurrentItem && list.activeFocus
                        contentItem: RowLayout {
                            spacing: 10
                            Image {
                                source: Theme.iconBase + "folder.svg"
                                sourceSize: Qt.size(18, 18)
                            }
                            Label {
                                Layout.fillWidth: true
                                text: row.modelData
                                textFormat: Text.PlainText
                                elide: Text.ElideMiddle
                            }
                        }
                        background: Rectangle {
                            radius: 8
                            color: row.highlighted ? Theme.selection : row.hovered ? Theme.surface : "transparent"
                        }
                        onClicked: picker.enter(modelData)
                    }
                }
                Label {
                    anchors.centerIn: parent
                    width: parent.width - 40
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    visible: text !== ""
                    color: Theme.textDim
                    text: picker.reading ? (slow.late ? qsTr("This folder doesn't answer. If it is on a network or in the cloud, check that it is connected: you can go elsewhere in the meantime.") : "")
                        : picker.failed ? qsTr("This folder isn't there, or can't be read.")
                        : picker.folders.length === 0 ? qsTr("No other folders in here.") : ""
                    Timer {
                        id: slow
                        property bool late: false
                        interval: 2500
                        running: picker.reading && !late
                        onTriggered: late = true
                        property Connections asked: Connections {
                            target: picker
                            function onReadingChanged() { slow.late = false }
                        }
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Item { Layout.fillWidth: true }
                PillButton { text: qsTr("Cancel"); onClicked: dialog.close() }
                PillButton {
                    text: qsTr("Use this folder")
                    highlighted: true
                    enabled: !picker.reading && !picker.failed
                    onClicked: {
                        dialog.close()
                        chooser.picked(picker.path)
                    }
                }
            }
        }
    }
}
