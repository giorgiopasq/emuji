// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - colours and shapes, in one place. `dark` is set by the app from
// the user's choice (dark, light, or follow the system).
pragma Singleton
import QtQuick

QtObject {
    property bool dark: true
    // Accessibility (Settings): text size, stronger contrast, no animations.
    property real textScale: 1.0
    property bool highContrast: false
    property bool reduceMotion: false
    // A size in pixels written in the QML, at the chosen text size.
    function px(size) { return Math.round(size * textScale) }
    // A text that names keys, as the keys are on this computer: on a Mac Ctrl
    // is Cmd, and F11 belongs to the system.
    readonly property bool mac: Qt.platform.os === "osx"
    readonly property string fixedFont: mac ? "Menlo" : "monospace"
    function keys(text) {
        return !mac ? text : text.replace(/(Ctrl|Strg)\+/g, "\u2318").replace(/\u2318Shift\+/g, "\u21e7\u2318").replace(/F11/g, "\u2318F")
    }

    readonly property color background: dark ? "#15171b" : "#f3f4f6"
    readonly property color sidebar: dark ? "#1b1e23" : "#e9ebef"
    readonly property color surface: dark ? "#23262d" : "#ffffff"
    readonly property color surfaceHover: dark ? "#2c3038" : "#f6f7f9"
    readonly property color border: highContrast ? (dark ? "#8a93a3" : "#5f6673")
                                                 : (dark ? "#2f333b" : "#d6d9df")
    readonly property color text: highContrast ? (dark ? "#ffffff" : "#000000")
                                               : (dark ? "#eceff4" : "#1d2026")
    readonly property color textDim: highContrast ? (dark ? "#e2e6ee" : "#2a2e35")
                                                  : (dark ? "#9aa1ad" : "#5f6673")
    // The colours of the icon (the chip): mint green for the main actions,
    // a paler mint as a small second accent (the selected entry's bar).
    readonly property color accent: dark ? "#6ee7b7" : "#047857"
    readonly property color accentText: dark ? "#053b2d" : "#ffffff"
    // Something went wrong: readable as text on both themes.
    readonly property color danger: dark ? "#ff8a80" : "#b3261e"
    readonly property color accent2: dark ? "#d1fae5" : "#065f46"
    readonly property color selection: dark ? Qt.rgba(110 / 255, 231 / 255, 183 / 255, 0.14)
                                            : Qt.rgba(4 / 255, 120 / 255, 87 / 255, 0.13)
    readonly property color shadow: dark ? "#a0000000" : "#40000000"
    readonly property color light: dark ? "#3a3f48" : "#ffffff"
    readonly property color midlight: dark ? "#30343c" : "#eceef2"
    readonly property color darkShade: dark ? "#101215" : "#a9aeb8"

    // Line icons drawn in light or dark strokes.
    readonly property string iconBase: dark ? "qrc:/emuji/data/icons/systems/" : "qrc:/emuji/data/icons/systems-dark/"
    function icon(name) { return iconBase + name + ".svg" }

    readonly property int radius: 14
    readonly property int radiusSmall: 9
    readonly property int radiusPill: 999

    // Width / height of a box for each system. Every cover of a system is
    // shown in a frame of this shape, so they all have the same size.
    function coverRatio(systemId) {
        switch (systemId) {
        case "gb": case "gbc": case "gba": return 1.0
        case "nds": return 1.11    // DS boxes are wider than tall (scans ~1.1)
        case "3ds": return 1.13    // so are 3DS ones (scans ~1.13)
        case "nes": return 0.72
        case "snes": return 1.38   // most SNES box scans are the wide US boxes
        case "n64": return 1.38    // N64 boxes are wide, like the SNES ones
        case "gc": case "wii": return 0.71
        case "psx": return 1.0
        case "psp": return 0.58
        case "ps2": return 0.71
        case "ps3": return 0.86
        default: return 0.75
        }
    }
}
