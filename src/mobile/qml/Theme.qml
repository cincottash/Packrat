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
    readonly property color soft: Qt.tint(text, Qt.alpha(bg, 0.16))         // a long text, beside bold names and headings
    readonly property color accent: c.accent
    readonly property color link: c.link                                    // the accent, as easy to read as the text (PhoneApp.cpp)
    readonly property color accentText: c.accent_text
    readonly property color input: c.input
    readonly property color track: c.track
    readonly property color ok: c.ok
    readonly property color okBg: c.ok_bg
    readonly property color warn: c.warn
    readonly property color warnBg: c.warn_bg
    readonly property color lockBg: App.dark ? Qt.tint(card, Qt.alpha(warn, 0.11)) : warnBg     // Read Only, as in the PC app
    readonly property color lockEdge: Qt.tint(card, Qt.alpha(warn, App.dark ? 0.5 : 0.7))
    readonly property color err: c.err
    readonly property color errBg: c.err_bg
    readonly property color errText: c.err_text                             // on a red button
    readonly property color chosenBg: c.chosen_bg                           // the chosen one in a row
    readonly property color chosenText: c.chosen_text
    readonly property color tagBg: c.tag_bg
    readonly property color tagText: c.tag_text
    readonly property color quiet: c.quiet                                  // muted, on the track's ground

    // A file's color by its kind (kindOf in PhoneFiles.cpp), the same as in the PC app.
    function kindColor(kind) {
        const dark = App.dark
        switch (kind) {
        case "folder": return link
        case "video": return dark ? "#B99AFF" : "#6D45C9"
        case "image": return dark ? "#5FD6A8" : "#117A52"
        case "audio": return dark ? "#FF9CC2" : "#B82D68"
        case "archive":
        case "disc": return dark ? "#F0C06A" : "#8F5D00"
        }
        return muted
    }

    function sp(px) { return Math.round(px * App.fontScale) }
    readonly property int small: sp(13)
    readonly property int body: sp(15)
    readonly property int medium: sp(16)
    readonly property int title: sp(19)

    // A number and its unit stay on one line: "126 MB", "2 GB in".
    function whole(text) { return String(text ?? "").replace(/(\d) (?=([KMGTP]i?)?B\b)/g, "$1\u00a0") }

    readonly property int touch: 48           // the smallest comfortable touch target
    readonly property int radius: 12
    readonly property int margin: 16
    readonly property int widest: 640         // a tablet, or the phone turned: lines don't get longer than this
}
