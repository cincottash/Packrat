// Colors (the PC app's themes) and sizes, which follow the phone's own text size.
pragma Singleton
import QtQuick

QtObject {
    readonly property var c: App.colors
    readonly property color bg: c.bg
    readonly property color card: c.card
    readonly property color border: c.border
    readonly property color text: c.text
    readonly property color muted: c.muted
    readonly property color accent: c.accent
    readonly property color link: c.accent_hover
    readonly property color accentText: c.accent_text
    readonly property color input: c.input
    readonly property color track: c.track
    readonly property color ok: c.ok
    readonly property color okBg: c.ok_bg
    readonly property color warn: c.warn
    readonly property color warnBg: c.warn_bg
    readonly property color err: c.err
    readonly property color errBg: c.err_bg

    function sp(px) { return Math.round(px * App.fontScale) }
    readonly property int small: sp(13)
    readonly property int body: sp(15)
    readonly property int medium: sp(16)
    readonly property int title: sp(19)

    readonly property int touch: 48           // the smallest comfortable touch target
    readonly property int radius: 12
    readonly property int margin: 16
    readonly property int widest: 640         // a tablet, or the phone turned: lines don't get longer than this
}
