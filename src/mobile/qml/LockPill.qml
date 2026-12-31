// Read Only is on for a server: an amber padlock, with the words where there's room for them.
import QtQuick

Rectangle {
    id: pill
    property bool words: true
    readonly property real whole: mark.width + row.spacing + label.implicitWidth + 22      // its width with the words
    implicitWidth: words ? whole : implicitHeight
    implicitHeight: Math.max(28, label.implicitHeight + 10)
    radius: height / 2
    color: Theme.lockBg
    border.color: Theme.lockEdge
    Row {
        id: row
        anchors.centerIn: parent
        spacing: 6
        Icon { id: mark; anchors.verticalCenter: parent.verticalCenter; width: Theme.sp(15); height: width; name: "lock"; color: Theme.warn }
        Words {
            id: label
            visible: pill.words
            anchors.verticalCenter: parent.verticalCenter
            text: "Read Only"
            color: Theme.warn
            font.pixelSize: Theme.small
            font.weight: Font.DemiBold
        }
    }
}
