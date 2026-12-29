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
    property string action: qsTr("Use this folder")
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
                    model: picker
                    currentIndex: picker.currentRow
                    onCurrentIndexChanged: if (currentIndex >= 0) Qt.callLater(positionViewAtIndex, currentIndex, ListView.Contain)
                    highlightFollowsCurrentItem: false
                    activeFocusOnTab: true
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar {}
                    // As in every tree: right opens, left closes.
                    Keys.onUpPressed: picker.setCurrent(currentIndex - 1)
                    Keys.onDownPressed: picker.setCurrent(currentIndex + 1)
                    Keys.onRightPressed: if (currentItem && !currentItem.open) picker.toggle(currentIndex)
                    Keys.onLeftPressed: {
                        if (!currentItem)
                            return
                        if (currentItem.open) {
                            picker.toggle(currentIndex)
                            return
                        }
                        const depth = currentItem.depth
                        for (let i = currentIndex - 1; i >= 0 && depth > 0; --i)
                            if (picker.data(picker.index(i, 0), FolderPicker.Depth) < depth) {
                                picker.setCurrent(i)
                                break
                            }
                    }
                    Keys.onReturnPressed: if (use.enabled) use.clicked()
                    Keys.onEnterPressed: if (use.enabled) use.clicked()
                    delegate: Rectangle {
                        id: row
                        required property string name
                        required property int depth
                        required property bool open
                        required property bool childless
                        required property int index
                        readonly property bool chosen: index === picker.currentRow
                        width: ListView.view.width
                        height: 32
                        radius: 6
                        color: chosen ? Theme.selection : mouse.containsMouse ? Theme.surface : "transparent"
                        border.width: chosen && list.activeFocus ? 1 : 0
                        border.color: Theme.accent
                        Accessible.role: Accessible.TreeItem
                        Accessible.name: folderName.text

                        MouseArea {
                            id: mouse
                            anchors.fill: parent
                            hoverEnabled: true
                            onClicked: { list.forceActiveFocus(); picker.setCurrent(row.index) }
                            onDoubleClicked: if (!row.childless) picker.toggle(row.index)
                        }
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 4 + row.depth * 20
                            anchors.rightMargin: 10
                            spacing: 6
                            Item {
                                Layout.preferredWidth: 24
                                Layout.fillHeight: true
                                Label {
                                    anchors.centerIn: parent
                                    visible: !row.childless
                                    text: "›"
                                    rotation: row.open ? 90 : 0
                                    font.pixelSize: Theme.px(20)
                                    color: Theme.textDim
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    enabled: !row.childless
                                    onClicked: { list.forceActiveFocus(); picker.toggle(row.index) }
                                }
                            }
                            Image {
                                source: Theme.iconBase + "folder.svg"
                                sourceSize: Qt.size(18, 18)
                            }
                            Label {
                                id: folderName
                                Layout.fillWidth: true
                                text: row.name !== "" ? row.name : qsTr("Home")
                                textFormat: Text.PlainText
                                elide: Text.ElideMiddle
                            }
                        }
                    }
                }
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WrapAnywhere
                textFormat: Text.PlainText
                color: Theme.textDim
                text: picker.reading && slow.late ? qsTr("This folder doesn't answer. If it is on a network, check that it is connected: you can choose another one in the meantime.")
                    : picker.failed ? qsTr("This folder isn't there, or can't be read.") : picker.current
                Timer {
                    id: slow
                    property bool late: false
                    interval: 2500
                    running: picker.reading && !late
                    onTriggered: late = true
                    property Connections asked: Connections {
                        target: picker
                        function onCurrentChanged() { slow.late = false }
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Item { Layout.fillWidth: true }
                PillButton { text: qsTr("Cancel"); onClicked: dialog.close() }
                PillButton {
                    id: use
                    text: chooser.action
                    highlighted: true
                    enabled: !picker.reading && !picker.failed
                    onClicked: {
                        dialog.close()
                        chooser.picked(picker.current)
                    }
                }
            }
        }
    }
}
