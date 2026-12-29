// A round check mark: chosen or not.
import QtQuick

Rectangle {
    id: tick
    property bool on: false
    property bool overPicture: false          // readable on any poster
    implicitWidth: 24
    implicitHeight: 24
    radius: width / 2
    color: on ? Theme.accent : overPicture ? "#66000000" : "transparent"
    border.width: on ? 0 : 2
    border.color: overPicture ? "#E6FFFFFF" : Theme.muted
    Icon {
        anchors.centerIn: parent
        visible: tick.on
        width: 16
        height: 16
        name: "check"
        color: Theme.accentText
    }
}
