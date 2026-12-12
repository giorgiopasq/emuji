// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - colours and shapes, in one place.
pragma Singleton
import QtQuick

QtObject {
    // Dark, like a console menu: the covers are what should stand out.
    readonly property color background: "#15171b"
    readonly property color sidebar: "#1b1e23"
    readonly property color surface: "#23262d"
    readonly property color surfaceHover: "#2c3038"
    readonly property color border: "#2f333b"
    readonly property color text: "#eceff4"
    readonly property color textDim: "#9aa1ad"
    readonly property color accent: "#f5c518"      // the yellow of the icon
    readonly property color accentText: "#15171b"
    readonly property color selection: Qt.rgba(245 / 255, 197 / 255, 24 / 255, 0.16)

    readonly property int radius: 14
    readonly property int radiusSmall: 9
    readonly property int radiusPill: 999
}
