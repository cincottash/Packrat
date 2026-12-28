// A short message over the bottom of the screen. It goes away by itself, or when it's tapped.
import QtQuick

Rectangle {
    id: toast
    property alias text: label.text
    function say(t) {
        label.text = t
        shown = true
        timer.interval = Math.min(9000, 2600 + t.length * 45)
        timer.restart()
    }
    property bool shown: false
    visible: opacity > 0
    opacity: shown ? 1 : 0
    Behavior on opacity { NumberAnimation { duration: 140 } }
    width: Math.min(label.implicitWidth + 36, parent.width - 32, 520)
    height: label.height + 26
    radius: 14
    color: Theme.text
    Words {
        id: label
        anchors.centerIn: parent
        width: Math.min(implicitWidth, toast.parent.width - 68, 484)
        color: Theme.bg
        wrapMode: Text.Wrap
        maximumLineCount: 8
        elide: Text.ElideRight
    }
    TapHandler { onTapped: toast.shown = false }
    Timer { id: timer; onTriggered: toast.shown = false }
}
