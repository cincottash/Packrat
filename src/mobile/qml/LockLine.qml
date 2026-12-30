// A sentence about Read Only on its amber ground: at the top of a menu, over the console.
import QtQuick

Rectangle {
    id: line
    property string text
    implicitHeight: label.implicitHeight + 16
    color: Theme.lockBg
    border.color: Theme.lockEdge
    Icon { id: mark; x: 12; y: 8 + (firstLine.height - height) / 2; width: Theme.sp(16); height: width; name: "lock"; color: Theme.warn }
    TextMetrics { id: firstLine; font: label.font; text: "Read" }
    Words {
        id: label
        anchors { left: mark.right; leftMargin: 10; right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
        text: line.text
        font.pixelSize: Theme.small
        wrapMode: Text.Wrap
    }
}
