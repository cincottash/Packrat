// How full or how busy something is: its name, the numbers, and a bar under them. With `opens` it is a button.
import QtQuick
import QtQuick.Controls.Basic

AbstractButton {
    id: meter
    property string value
    property real share: 0                    // %
    property color tone: Theme.accent
    property bool opens: false
    enabled: opens
    focusPolicy: Qt.NoFocus
    implicitHeight: Math.max(opens ? Theme.touch : 0, inside.implicitHeight + (opens ? 14 : 0))
    Accessible.name: text + ", " + value
    background: Item {
        Rectangle { anchors { fill: parent; leftMargin: -8; rightMargin: -8 } radius: 10; color: meter.pressed ? Qt.alpha(Theme.text, 0.07) : "transparent" }
    }
    contentItem: Item {
        Column {
            id: inside
            anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter }
            spacing: 6
            Item {
                width: parent.width
                height: Math.max(name.implicitHeight, number.implicitHeight)
                Words { id: name; width: Math.min(implicitWidth, parent.width * 0.6); text: meter.text; elide: Text.ElideMiddle }
                Muted {
                    id: number
                    anchors { right: parent.right; left: name.right; leftMargin: 10; baseline: name.baseline }
                    horizontalAlignment: Text.AlignRight
                    text: Theme.whole(meter.value)
                    font.pixelSize: Theme.sp(14)
                    fontSizeMode: Text.HorizontalFit          // large text: a little smaller rather than cut off
                    minimumPixelSize: 11
                    elide: Text.ElideRight
                }
            }
            Rectangle {
                width: parent.width
                height: 6
                radius: 3
                color: Theme.track
                Rectangle {
                    visible: meter.value.length > 0
                    width: Math.max(height, parent.width * Math.min(100, Math.max(0, meter.share)) / 100)
                    height: parent.height
                    radius: 3
                    color: meter.tone
                }
            }
        }
    }
}
