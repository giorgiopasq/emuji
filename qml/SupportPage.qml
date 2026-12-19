// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - "Support us": why to support Emuji and one card per way to donate.
// A new way is one more entry in `ways`.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: support

    // Left from the first card: back to the sidebar.
    signal leave()

    readonly property var ways: [
        {
            name: "Liberapay",
            icon: "donate",
            tag: qsTr("Recurring"),
            description: qsTr("A weekly, monthly or yearly donation, through a non-profit platform."),
            url: "https://liberapay.com/giorgiopasq"
        },
        {
            name: "Ko-fi",
            icon: "tip",
            tag: qsTr("One-time"),
            description: qsTr("A single donation, of the amount you choose."),
            url: "https://ko-fi.com/giorgiopasq"
        }
    ]

    // Cards side by side are as tall as the tallest, buttons in one line.
    property real cardHeight: 0
    function fitCards() {
        let h = 0
        for (let i = 0; i < cards.count; ++i)
            if (cards.itemAt(i))
                h = Math.max(h, cards.itemAt(i).natural)
        cardHeight = h
    }

    function focusFirst() {
        const first = cards.itemAt(0)
        if (first)
            first.focusButton()
    }

    Flickable {
        id: flick
        anchors.fill: parent
        contentWidth: width
        contentHeight: column.implicitHeight + 96
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}

        ColumnLayout {
            id: column
            x: Math.max(40, (flick.width - width) / 2)
            y: 56
            width: Math.min(flick.width - 80, 1000)
            spacing: 0

            Rectangle { // the badge
                Layout.alignment: Qt.AlignHCenter
                radius: Theme.radiusSmall
                color: Theme.accent
                implicitWidth: badge.implicitWidth + 32
                implicitHeight: badge.implicitHeight + 14
                Label {
                    id: badge
                    anchors.centerIn: parent
                    text: qsTr("Support us").toUpperCase()
                    color: Theme.accentText
                    font.pixelSize: Theme.px(13)
                    font.weight: Font.Bold
                    font.letterSpacing: 2
                }
            }
            Label {
                Layout.fillWidth: true
                Layout.topMargin: 22
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: qsTr("Help us make Emuji even better")
                color: Theme.text
                font.pixelSize: Theme.px(40)
                font.weight: Font.Bold
            }
            Label {
                Layout.alignment: Qt.AlignHCenter
                Layout.preferredWidth: Math.min(column.width, 720)
                Layout.topMargin: 16
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                lineHeight: 1.3
                text: qsTr("Emuji is free and open source, with no ads and no tracking, and always will be. "
                           + "Your support gives its development more time: fixing problems, trying it on more "
                           + "hardware, and building what people ask for.")
                color: Theme.textDim
                font.pixelSize: Theme.px(16)
            }

            Label {
                Layout.topMargin: 56
                text: qsTr("Donations")
                color: Theme.text
                font.pixelSize: Theme.px(28)
                font.weight: Font.Bold
            }
            Label {
                Layout.fillWidth: true
                Layout.topMargin: 6
                wrapMode: Text.WordWrap
                text: qsTr("Choose how you'd like to support Emuji's development.")
                color: Theme.textDim
                font.pixelSize: Theme.px(15)
            }

            Flow {
                Layout.fillWidth: true
                Layout.topMargin: 24
                spacing: 18

                Repeater {
                    id: cards
                    model: support.ways
                    delegate: Rectangle {
                        id: card
                        required property var modelData
                        required property int index
                        function focusButton() { open.forceActiveFocus(Qt.TabFocusReason) }

                        // As many side by side as there are ways, sharing the
                        // whole width; one under the other when that's under 280.
                        readonly property real shared: (column.width - 18 * (cards.count - 1)) / Math.max(1, cards.count)
                        width: shared >= 280 ? shared : column.width
                        readonly property real natural: body.implicitHeight + 56
                        onNaturalChanged: support.fitCards()
                        Component.onCompleted: support.fitCards()
                        implicitHeight: Math.max(natural, support.cardHeight)
                        radius: Theme.radius
                        color: Theme.surface
                        border.width: 1
                        border.color: Theme.border

                        ColumnLayout {
                            id: body
                            anchors.fill: parent
                            anchors.margins: 28
                            spacing: 0

                            RowLayout {
                                Layout.fillWidth: true
                                Rectangle {
                                    implicitWidth: 52
                                    implicitHeight: 52
                                    radius: Theme.radiusSmall
                                    color: Theme.background
                                    Image {
                                        anchors.centerIn: parent
                                        source: Theme.icon(card.modelData.icon)
                                        sourceSize: Qt.size(26, 26)
                                    }
                                }
                                Item { Layout.fillWidth: true }
                                Rectangle { // what kind of donation
                                    Layout.alignment: Qt.AlignTop
                                    radius: Theme.radiusSmall
                                    color: Theme.selection
                                    implicitWidth: tag.implicitWidth + 22
                                    implicitHeight: tag.implicitHeight + 10
                                    Label {
                                        id: tag
                                        anchors.centerIn: parent
                                        text: card.modelData.tag
                                        color: Theme.accent
                                        font.pixelSize: Theme.px(13)
                                        font.weight: Font.DemiBold
                                    }
                                }
                            }
                            Label {
                                Layout.topMargin: 20
                                text: card.modelData.name
                                color: Theme.text
                                font.pixelSize: Theme.px(22)
                                font.weight: Font.Bold
                            }
                            Label {
                                Layout.fillWidth: true
                                Layout.topMargin: 8
                                wrapMode: Text.WordWrap
                                lineHeight: 1.25
                                text: card.modelData.description
                                color: Theme.textDim
                                font.pixelSize: Theme.px(15)
                            }
                            Item { Layout.fillHeight: true }
                            PillButton {
                                id: open
                                Layout.fillWidth: true
                                Layout.topMargin: 24
                                implicitHeight: 46
                                text: "↗  " + qsTr("Open")
                                onClicked: Qt.openUrlExternally(card.modelData.url)
                                Keys.onLeftPressed: {
                                    if (card.index === 0)
                                        support.leave()
                                    else
                                        cards.itemAt(card.index - 1).focusButton()
                                }
                                Keys.onRightPressed: if (card.index + 1 < cards.count) cards.itemAt(card.index + 1).focusButton()
                            }
                        }
                    }
                }
            }
        }
    }
}
