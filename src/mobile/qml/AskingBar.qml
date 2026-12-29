// A thin line that breathes while something is being asked for.
import QtQuick

Rectangle {
    id: bar
    property bool on: false
    height: 2
    color: Theme.accent
    visible: on
    SequentialAnimation on opacity {
        running: bar.visible
        loops: Animation.Infinite
        NumberAnimation { from: 1; to: 0.25; duration: 600 }
        NumberAnimation { from: 0.25; to: 1; duration: 600 }
    }
}
